// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      usb_storage.cpp
//      Author :    Veselin Sladkov
//      Date :      20th November 2023
//      Reviewed :  No
//      Purpose :   USB MSC Storage / FATFS link from Apple/Oric emulators.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include <inttypes.h>
#include "tusb.h"
#include "ff.h"
#include "diskio.h"

//
//      FatFs drives (0: .. FF_VOLUMES-1:) are allocated to USB devices as they are mounted.
//      USB device addresses go up to CFG_TUH_DEVICE_MAX+CFG_TUH_HUB, so they cannot be
//      used as the drive number / array index directly.
//
static FATFS msc_fatfs_volumes[FF_VOLUMES];
static volatile bool msc_volume_busy[FF_VOLUMES];
static uint8_t msc_volume_dev_addr[FF_VOLUMES];                                 // USB device on each drive, 0 = free
static volatile bool msc_volume_dead[FF_VOLUMES];                               // Gave no answer: left out until unplugged
static volatile uint8_t msc_volume_result[FF_VOLUMES];                          // How the last transfer ended (XR_..)
static uint8_t msc_volume_budget[FF_VOLUMES];                                   // Recoveries left for this stick
static uint32_t msc_volume_again[FF_VOLUMES];                                   // VID:PID to attach again (recovery)
static volatile uint32_t msc_stage_failed = 0;                                  // Bit n: a stage failed on device n
static bool recovering = false;
#define XR_GOOD         0
#define XR_DEVICE       1                                                       // the stick said no (CSW status 1)
#define XR_TRANSPORT    2                                                       // a stage failed, a bad CSW, a short
#define XR_TIMEOUT      3                                                       // transfer; no answer in time
#define RECOVER_BUDGET  4
static scsi_inquiry_resp_t msc_inquiry_resp;
bool msc_inquiry_complete = false;

// ***************************************************************************************
//
//                                  Storage initialise
//
// ***************************************************************************************

void STOInitialise(void) {
}

// ***************************************************************************************
//
//    Wait for USB to 'settle' ; not quite sure why this is required, time to process 
//    USB Messages ?
//
// ***************************************************************************************

static bool pcl_disk = false;                                                   // The PC link's disk is drive 0
static void _STOWait(uint32_t ms);
static bool _STOMounted(void);

void STOSynchronise(void) {
    if (PCLIsActive()) {                                                        // Storage from the PC
        CONWriteString("PC Storage\r");
        if (PCLDiskSize() > 0) {
            pcl_disk = true;
            if (f_mount(&msc_fatfs_volumes[0], "0:", 1) == FR_OK) {
                f_chdrive("0:");f_chdir("/");
                msc_inquiry_complete = true;
            } else {
                CONWriteString("PC disk: no FAT volume\r");
            }
        } else {
            CONWriteString("PC link: no disk served\r");
        }
        RESCUEUSBDone(false,true);
        return;
    }
    CONWriteString("USB Storage\r");
    RESCUEMark(RS_STORE_WAIT);
    uint8_t expect = RESCUEUSBExpected();                                       // After a restart that had a
    _STOWait(expect ? 5000 : 3000);                                             // stick (bit 0) or a device
    while (expect != 0) {                                                       // (bit 1): if none comes, the
        bool silent = RESCUEInjectSilent();                                     // ladder (rescue.cpp). (A fault
        if (!silent && ((expect & 1) ? msc_inquiry_complete : RESCUEDevices() > 0)) break;   // injection:
        if (!RESCUELadder()) break;                                             // the stick seems silent;
        if (silent) msc_inquiry_complete = _STOMounted();                       // still there after the step,
        _STOWait(5000);                                                         // or found again)
    }
    RESCUEUSBDone(msc_inquiry_complete,false);
}

static bool _STOMounted(void) {                                                 // A stick mounted now
    for (int vol = 0;vol < FF_VOLUMES;vol++)
        if (msc_volume_dev_addr[vol] != 0 && tuh_msc_mounted(msc_volume_dev_addr[vol])) return true;
    return false;
}

static void _STOWait(uint32_t ms) {                                             // 2000 polls (more for a
    uint16_t timeOut = (ms > 3000) ? 0xFFFF : 2000;                             // stick expected), and at
    uint64_t until = time_us_64() + (uint64_t)ms * 1000;                        // most ms, however long a
    while (!msc_inquiry_complete && timeOut > 0 && time_us_64() < until) {      // poll takes
        KBDSync();
        sleep_us(1000);
        timeOut--;
    }
}

// ***************************************************************************************
//
//                              USB Key found, initialised.
//
// ***************************************************************************************

//
//      Mounting reads the stick, and a read waits for USB with tuh_task(), which can call
//      any callback again. So (NEO_DEFER_MOUNT) the callback only notes the stick, and
//      STOPoll() mounts it from the main loop's USB poll, outside TinyUSB's callbacks
//      (core 0's stack is 2 KB). Otherwise it is mounted in the callback, as before.
//
static void _STOMount(uint8_t dev_addr);
#if NEO_DEFER_MOUNT
static volatile uint32_t mountWanted = 0;                                       // Bit n: device n waits to be mounted
static bool mounting = false;
#endif

bool inquiry_complete_cb(uint8_t dev_addr, tuh_msc_complete_data_t const *cb_data) {
    RESCUEMarkDev(RS_MSC_INQUIRY,dev_addr,cb_data->csw->status);
    if (cb_data->csw->status != 0) {
        //CONWriteString("MSC SCSI inquiry failed\r\n");
        return false;
    }
    if (recovering) {                                                           // A stick that was there before
        uint16_t vid = 0,pid = 0;                                               // the recovery: its drive again,
        tuh_vid_pid_get(dev_addr,&vid,&pid);                                    // still mounted (FatFs and the
        uint32_t id = ((uint32_t)vid << 16) | pid;                              // open files go on)
        for (int vol = 0;vol < FF_VOLUMES;vol++) {
            if (msc_volume_again[vol] == id && msc_volume_dev_addr[vol] == 0) {
                msc_volume_dev_addr[vol] = dev_addr;msc_volume_again[vol] = 0;
                msc_volume_dead[vol] = false;
                return true;
            }
        }
    }
#if NEO_DEFER_MOUNT
    if (RESCUESwitches() & SW_NODEFER) _STOMount(dev_addr);                     // (a start switch)
    else if (dev_addr < 32) mountWanted |= 1u << dev_addr;
#else
    _STOMount(dev_addr);
#endif
    return true;
}

void STOPoll(void) {
#if NEO_DEFER_MOUNT
    if (mountWanted == 0 || mounting || PCLIsActive()) return;
    mounting = true;                                                            // (a mount polls USB itself)
    for (uint8_t a = 1;a < 32;a++) {
        if (mountWanted & (1u << a)) {
            mountWanted &= ~(1u << a);
            if (tuh_msc_mounted(a)) _STOMount(a);                               // Still there ?
        }
    }
    mounting = false;
#endif
}

static void _STOMount(uint8_t dev_addr) {
    uint16_t vid, pid;
    tuh_vid_pid_get(dev_addr, &vid, &pid);
    CONWriteString("USB Key found %04x %04x\r",vid,pid);

    int vol = -1;                                                               // Find a free drive.
    for (int i = 0;i < FF_VOLUMES && vol < 0;i++) {
        if (msc_volume_dev_addr[i] == 0) vol = i;
    }
    if (vol < 0) {
        CONWriteString("No free drive\r");
        return;
    }
    msc_volume_dev_addr[vol] = dev_addr;                                        // Claim it before mounting (disk_ functions use it)
    msc_volume_dead[vol] = false;
    msc_volume_budget[vol] = RECOVER_BUDGET;
    char drive_path[3] = "0:";
    drive_path[0] += vol;
#if NEO_BOOT_TRACE
    CONWriteString("[mount");
#endif
    RESCUEMarkDev(RS_MOUNT,dev_addr,vol);
    FRESULT result = f_mount(&msc_fatfs_volumes[vol], drive_path, 1);
    RESCUEMarkDev(RS_MOUNT_DONE,dev_addr,result);
#if NEO_BOOT_TRACE
    CONWriteString(" %d]\r",(int)result);
#endif
    if (result != FR_OK) {
        // CONWriteString("MSC filesystem mount failed\r\n");
        msc_volume_dev_addr[vol] = 0;
        return;
    }

#if FF_VOLUMES >= 2                                                             // The new stick is the current drive.
    f_chdrive(drive_path);                                                      // (This was "if f_getcwd(s,2) fails",
    f_chdir("/");                                                               // which it always does with 2 drives
#else                                                                           // or more: the drive prefix does not
    char s[2];                                                                  // fit; it read the old drive's
    if (FR_OK != f_getcwd(s, 2)) {                                              // directories first, on 400 bytes of
        f_chdrive(drive_path);                                                  // stack.)
        f_chdir("/");
    }
#endif

    msc_inquiry_complete = true;
    RESCUEStickMounted();
}

// ***************************************************************************************
//
//                              Mount and unmount devices
//
// ***************************************************************************************

void tuh_msc_mount_cb(uint8_t dev_addr) {
    uint8_t const lun = 0;
    RESCUEMarkDev(RS_MSC_MOUNT,dev_addr,0);
    //CONWriteString("MSC mounted, inquiring\r\n");
    tuh_msc_inquiry(dev_addr, lun, &msc_inquiry_resp, inquiry_complete_cb, 0);
}

void tuh_msc_umount_cb(uint8_t dev_addr) {
#if NEO_DEFER_MOUNT
    if (dev_addr < 32) mountWanted &= ~(1u << dev_addr);                        // Gone before it was mounted
#endif
    for (int vol = 0;vol < FF_VOLUMES;vol++) {
        if (msc_volume_dev_addr[vol] == dev_addr) {
            char drive_path[3] = "0:";
            drive_path[0] += vol;
            if (!(recovering && msc_volume_again[vol] != 0)) f_unmount(drive_path);   // (recovery: kept)
            msc_volume_dev_addr[vol] = 0;
            msc_volume_busy[vol] = false;                                       // Stop any wait for a transfer.
            msc_volume_dead[vol] = false;                                       // (TinyUSB's MSC state is cleared
                                                                                // too: a replug starts afresh)
        }
    }
}

// ***************************************************************************************
//
//                                  sInterface to FATFS
//
// ***************************************************************************************

//
//      NEO_STICK_TIMEOUT (ms, 0: wait for ever, as before): a transfer that has not ended
//      by then is given up. TinyUSB does not call back when the command stage of a transfer
//      fails, so without this the firmware waited for good (at start: frozen after "USB Key
//      found").
//
//      A transfer is good only if every stage went through (msch_xfer_cb is wrapped: TinyUSB
//      reads the status after a failed data stage and passes it on as if all were well), the
//      status block is valid, and it says done with nothing left over. Status 1 (the stick
//      refused) is an error as before. Anything else (a stage failed, also a data sequence
//      error, rescue.cpp; a bad or short status; no answer) is a failed transfer: the USB
//      host starts again, the sticks are found again and go back to their drives, still
//      mounted, and the transfer is made again; at most 2 times a transfer, 4 times a stick
//      (start switch SW_NORECOVER: none). If that does not bring it back, the stick is left
//      out, its drive reports not ready (file calls fail at once), until it is unplugged;
//      plugged in again it is set up afresh.
//
extern "C" bool __real_msch_xfer_cb(uint8_t dev_addr,uint8_t ep_addr,xfer_result_t event,uint32_t xferred_bytes);
extern "C" bool __wrap_msch_xfer_cb(uint8_t dev_addr,uint8_t ep_addr,xfer_result_t event,uint32_t xferred_bytes) {
    if (event != XFER_RESULT_SUCCESS && dev_addr < 32) msc_stage_failed |= 1u << dev_addr;
    return __real_msch_xfer_cb(dev_addr,ep_addr,event,xferred_bytes);
}

static uint8_t wait_for_disk_io(BYTE pdrv,bool silent) {                        // (silent: a fault injection,
    uint8_t dev_addr = msc_volume_dev_addr[pdrv];                               // its answer is not seen)
    uint32_t bit = dev_addr < 32 ? 1u << dev_addr : 0;
#if NEO_STICK_TIMEOUT > 0
    uint64_t until = time_us_64() + (uint64_t)NEO_STICK_TIMEOUT * 1000;
    bool stageFailed = false;
    if (silent) {
        while (time_us_64() < until) { tuh_task();RESCUEPoll(); }
        return XR_TIMEOUT;
    }
#else
    (void)silent;
#endif
    while (msc_volume_busy[pdrv] && tuh_msc_mounted(dev_addr)) {                // Give up if unplugged.
        tuh_task();
#if NEO_STICK_TIMEOUT > 0
        RESCUEPoll();                                                           // (a wait with a limit)
        if (!stageFailed && (msc_stage_failed & bit)) {                         // A stage failed: the status
            stageFailed = true;                                                 // comes soon, or never (the
            uint64_t soon = time_us_64() + 200000;                              // command stage)
            if (soon < until) until = soon;
        }
        if (msc_volume_busy[pdrv] && time_us_64() > until) return XR_TIMEOUT;
#endif
    }
    if (msc_volume_busy[pdrv]) return XR_TRANSPORT;                             // (unplugged)
    return msc_volume_result[pdrv];
}

static bool disk_io_complete(uint8_t dev_addr, tuh_msc_complete_data_t const *cb_data) {
    BYTE pdrv = (BYTE)cb_data->user_arg;                                        // Drive passed as the user argument.
    msc_csw_t const *csw = cb_data->csw;
    uint8_t r = XR_TRANSPORT;
    if (csw->signature == MSC_CSW_SIGNATURE && csw->tag == cb_data->cbw->tag &&
        !(dev_addr < 32 && (msc_stage_failed & (1u << dev_addr)))) {
        if (csw->status == MSC_CSW_STATUS_PASSED && csw->data_residue == 0) r = XR_GOOD;
        else if (csw->status == MSC_CSW_STATUS_FAILED) r = XR_DEVICE;
    }
    msc_volume_result[pdrv] = r;
    msc_volume_busy[pdrv] = false;
    return true;
}

static bool _STORecover(BYTE pdrv) {                                            // USB again; the sticks back
    if (recovering || PCLIsActive() || (RESCUESwitches() & SW_NORECOVER) || msc_volume_budget[pdrv] == 0) return false;
    for (int v = 0;v < FF_VOLUMES;v++) {                                        // Each mounted stick by VID:PID
        msc_volume_again[v] = 0;                                                // (two alike: they could swap
        if (msc_volume_dev_addr[v] == 0) continue;                              // drives, so no recovery)
        uint16_t vid = 0,pid = 0;
        tuh_vid_pid_get(msc_volume_dev_addr[v],&vid,&pid);
        msc_volume_again[v] = ((uint32_t)vid << 16) | pid;
        for (int w = 0;w < v;w++) if (msc_volume_again[w] == msc_volume_again[v]) return false;
    }
    if (msc_volume_again[pdrv] == 0) return false;
    msc_volume_budget[pdrv]--;
    RESCUEMarkDev(RS_RECOVER,msc_volume_dev_addr[pdrv],pdrv);
    recovering = true;
    PCLHostRestart();                                                           // (their drives stay mounted)
    uint64_t until = time_us_64() + 5000000;
    bool waiting = true;
    while (waiting && time_us_64() < until) {
        tuh_task();
        RESCUEPoll();
        waiting = false;
        for (int v = 0;v < FF_VOLUMES;v++) if (msc_volume_again[v] != 0) waiting = true;
    }
    recovering = false;
    for (int v = 0;v < FF_VOLUMES;v++) {                                        // Not back: unmounted now
        if (msc_volume_again[v] != 0) {
            char drive_path[3] = "0:";
            drive_path[0] += v;
            f_unmount(drive_path);
            msc_volume_again[v] = 0;
            msc_volume_dev_addr[v] = 0;
        }
    }
    bool ok = msc_volume_dev_addr[pdrv] != 0;
    RESCUERecovered(ok);
    return ok;
}

static DRESULT _STOTries(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count, bool write, uint8_t inj, uint8_t *made) {
    for (int tries = 0;;tries++) {
        *made = tries + 1;
        if (msc_volume_dead[pdrv]) return RES_NOTRDY;
        uint8_t const dev_addr = msc_volume_dev_addr[pdrv];
        if (dev_addr == 0) return RES_NOTRDY;
        uint8_t const lun = 0;
        if (dev_addr < 32) msc_stage_failed &= ~(1u << dev_addr);
        msc_volume_busy[pdrv] = true;msc_volume_result[pdrv] = XR_TRANSPORT;
        bool submitted = write ? tuh_msc_write10(dev_addr, lun, buff, sector, (uint16_t)count, disk_io_complete, pdrv)
                               : tuh_msc_read10(dev_addr, lun, buff, sector, (uint16_t)count, disk_io_complete, pdrv);
        uint8_t r = submitted ? wait_for_disk_io(pdrv,inj == INJ_STICK_SILENT) : XR_TRANSPORT;
        if (!submitted) msc_volume_busy[pdrv] = false;
        if (inj == INJ_STICK_FAIL && tries == 0) r = XR_TRANSPORT;              // (a fault injection)
        if (r == XR_GOOD) return RES_OK;
        if (r == XR_DEVICE || msc_volume_dev_addr[pdrv] == 0) return RES_ERROR; // (refused; unplugged)
        if (tries < 2 && _STORecover(pdrv)) continue;
        if (r == XR_TIMEOUT && msc_volume_dev_addr[pdrv] != 0) {
            uint16_t vid = 0,pid = 0;
            tuh_vid_pid_get(msc_volume_dev_addr[pdrv],&vid,&pid);
            msc_volume_dead[pdrv] = true;
            CONWriteString("USB Key %04x %04x: no answer, left out\r",vid,pid);
        }
        return RES_ERROR;
    }
}

static DRESULT _STOTransfer(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count, bool write) {
    uint8_t a = msc_volume_dev_addr[pdrv],made = 0;
    uint8_t inj = (a != 0 && !msc_volume_dead[pdrv]) ? RESCUEInjectStick(a) : 0;   // (a fault injection
    DRESULT r = _STOTries(pdrv,buff,sector,count,write,inj,&made);              // fires on it: rescue.cpp)
    if (inj != 0) RESCUEInjectDone(made,(uint8_t)r,msc_volume_dead[pdrv]);
    return r;
}

//
//      Before a reset (main.cpp): each stick is asked to write its cache (SYNCHRONIZE CACHE,
//      whatever it answers, 1 s at most), then 250 ms more. A stick that is still writing to
//      its flash when the port is reset can lock up until its power goes.
//
static volatile bool flushBusy;
static bool _STOFlushDone(uint8_t dev_addr, tuh_msc_complete_data_t const *cb_data) {
    (void)dev_addr;(void)cb_data;
    flushBusy = false;
    return true;
}

void STOFlush(void) {
    if (PCLIsActive()) return;
    for (int vol = 0;vol < FF_VOLUMES;vol++) {
        uint8_t a = msc_volume_dev_addr[vol];
        if (a == 0 || msc_volume_dead[vol] || !tuh_msc_mounted(a)) continue;
        msc_cbw_t cbw;
        memset(&cbw,0,sizeof(cbw));
        cbw.signature = MSC_CBW_SIGNATURE;cbw.tag = 0x54555342;
        cbw.total_bytes = 0;cbw.dir = TUSB_DIR_OUT;cbw.cmd_len = 10;
        cbw.command[0] = 0x35;                                                  // SYNCHRONIZE CACHE (10)
        flushBusy = true;
        if (!tuh_msc_scsi_command(a,&cbw,NULL,_STOFlushDone,0)) continue;
        uint64_t until = time_us_64() + 1000000;
        while (flushBusy && tuh_msc_mounted(a) && time_us_64() < until) tuh_task();
    }
    uint64_t until = time_us_64() + 250000;
    while (time_us_64() < until) tuh_task();
}

DSTATUS disk_status(BYTE pdrv) {
    if (PCLIsActive()) return (pdrv == 0 && pcl_disk) ? 0 : STA_NODISK;
    if (pdrv >= FF_VOLUMES || msc_volume_dev_addr[pdrv] == 0) return STA_NODISK;
    if (msc_volume_dead[pdrv]) return STA_NOINIT;
    return tuh_msc_mounted(msc_volume_dev_addr[pdrv]) ? 0 : STA_NODISK;
}

DSTATUS disk_initialize(BYTE pdrv) {
    return (pdrv < FF_VOLUMES && msc_volume_dead[pdrv] && !PCLIsActive()) ? STA_NOINIT : 0;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv >= FF_VOLUMES) return RES_PARERR;
    if (PCLIsActive()) return (pdrv == 0 && pcl_disk && PCLDiskRead(buff, sector, count)) ? RES_OK : RES_ERROR;
    return _STOTransfer(pdrv, buff, sector, count, false);
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv >= FF_VOLUMES) return RES_PARERR;
    if (PCLIsActive()) return (pdrv == 0 && pcl_disk && PCLDiskWrite(buff, sector, count)) ? RES_OK : RES_ERROR;
    return _STOTransfer(pdrv, (BYTE *)buff, sector, count, true);
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    if (pdrv >= FF_VOLUMES) return RES_PARERR;
    if (PCLIsActive()) {                                                        // The PC's disk image
        switch (cmd) {
            case CTRL_SYNC:         return RES_OK;
            case GET_SECTOR_COUNT:  *((LBA_t *)buff) = (LBA_t)PCLDiskSize();return RES_OK;
            case GET_SECTOR_SIZE:   *((WORD *)buff) = 512;return RES_OK;
            case GET_BLOCK_SIZE:    *((DWORD *)buff) = 1;return RES_OK;
            default:                return RES_PARERR;
        }
    }
    uint8_t const dev_addr = msc_volume_dev_addr[pdrv];
    uint8_t const lun = 0;
    switch (cmd) {
        case CTRL_SYNC:
            return RES_OK;
        case GET_SECTOR_COUNT:
            *((LBA_t *)buff) = (LBA_t)tuh_msc_get_block_count(dev_addr, lun);  // Was cast to WORD (16 bits).
            return RES_OK;
        case GET_SECTOR_SIZE:
            *((WORD *)buff) = (WORD)tuh_msc_get_block_size(dev_addr, lun);
            return RES_OK;
        case GET_BLOCK_SIZE:
            *((DWORD *)buff) = 1;  // 1 sector
            return RES_OK;
        default:
            return RES_PARERR;
    }
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//      30-11-26    Drives allocated per device (dev_addr overran arrays/FF_VOLUMES),
//                  transfer errors reported, no hang if unplugged, sector count not truncated.
//
// ***************************************************************************************
