// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      usbserial.cpp
//      Purpose :   USB serial adapter on the USB host port (TinyUSB CDC host). The
//                  first adapter plugged in is used. Received data is moved from
//                  TinyUSB's buffer into a ring buffer whenever USB is serviced.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "tusb.h"

#ifdef NEO_USBS_RX  																// (set by the build)
#define USBS_RX_BUFFER_SIZE 	(NEO_USBS_RX)
#else
#define USBS_RX_BUFFER_SIZE 	(2048)
#endif  										// Must be a power of 2
#define USBS_TIMEOUT_MS 		(250)  											// Give up writing after

static int cdcIndex = -1;  														// TinyUSB CDC index, -1 = none
static cdc_line_coding_t lastCoding;  											// What the program set, set
static bool haveCoding = false;  												// again when the adapter is
static int32_t lastLines = -1;  												// found again (a USB recovery)
static uint8_t rxBuffer[USBS_RX_BUFFER_SIZE];
static volatile uint16_t writeAddress,readAddress;

// ***************************************************************************************
//
//								Service USB, collect input
//
// ***************************************************************************************

static void _USBSCollect(void) {
	if (cdcIndex < 0) return;
	uint8_t data[64];
	uint32_t n;
	while ((n = tuh_cdc_read_available(cdcIndex)) != 0) {
		uint16_t space = (readAddress - writeAddress - 1) & (USBS_RX_BUFFER_SIZE-1);
		if (space == 0) return;  												// Leave the rest in TinyUSB
		if (n > sizeof(data)) n = sizeof(data);
		if (n > space) n = space;
		n = tuh_cdc_read(cdcIndex,data,n);
		if (n == 0) return;
		for (uint32_t i = 0;i < n;i++) {
			rxBuffer[writeAddress] = data[i];
			writeAddress = (writeAddress + 1) & (USBS_RX_BUFFER_SIZE-1);
		}
	}
}

static void _USBSService(void) {
	if (PCLIsActive()) return;  												// No USB host on a PC link
	if (tuh_task_event_ready()) tuh_task_ext(0,false);
	_USBSCollect();
}

// ***************************************************************************************
//
//									TinyUSB callbacks
//
// ***************************************************************************************

static void _USBSAgainDone(tuh_xfer_t *x) { (void)x; }

static void _USBSAgainLines(tuh_xfer_t *x) {
	(void)x;
	if (lastLines >= 0 && cdcIndex >= 0) tuh_cdc_set_control_line_state(cdcIndex,(uint16_t)lastLines,_USBSAgainDone,0);
}

void tuh_cdc_mount_cb(uint8_t idx) {
	RESCUEMarkDev(RS_CDC_MOUNT,0,idx);
	if (cdcIndex < 0) {
		cdcIndex = idx;
		USBSReset();
		if (haveCoding) tuh_cdc_set_line_coding(idx,&lastCoding,_USBSAgainLines,0);
		else _USBSAgainLines(NULL);
	}
}

void tuh_cdc_umount_cb(uint8_t idx) {
	if (cdcIndex == idx) cdcIndex = -1;
}

void tuh_cdc_rx_cb(uint8_t idx) {
	if (idx == cdcIndex) _USBSCollect();
}

// ***************************************************************************************
//
//									  Interface
//
// ***************************************************************************************

bool USBSIsConnected(void) {
	return cdcIndex >= 0 && tuh_cdc_mounted(cdcIndex);
}

void USBSGetID(uint16_t *vid,uint16_t *pid) {
	*vid = *pid = 0;
	tuh_itf_info_t info;
	if (USBSIsConnected() && tuh_cdc_itf_get_info(cdcIndex,&info)) {
		tuh_vid_pid_get(info.daddr,vid,pid);
	}
}

//
//		Control requests to the adapter wait 1 s at most (TinyUSB's own wait has no limit).
//
static volatile int8_t ctrlResult;
static uintptr_t ctrlNumber = 0;

static void _USBSCtrlDone(tuh_xfer_t *x) {
	if (x->user_data == ctrlNumber) ctrlResult = (x->result == XFER_RESULT_SUCCESS) ? 1 : 0;
}

static bool _USBSCtrlWait(void) {
	uint64_t until = time_us_64() + 1000000;
	while (ctrlResult < 0 && time_us_64() < until) { tuh_task();RESCUEPoll(); }
	return ctrlResult == 1;
}

bool USBSSetFormat(uint32_t baudRate,uint32_t protocol) {
	if (!USBSIsConnected() || protocol != 0) return false;
	cdc_line_coding_t coding = { baudRate, CDC_LINE_CODING_STOP_BITS_1, CDC_LINE_CODING_PARITY_NONE, 8 };
	lastCoding = coding;haveCoding = true;
	ctrlResult = -1;
	return tuh_cdc_set_line_coding(cdcIndex,&coding,_USBSCtrlDone,++ctrlNumber) && _USBSCtrlWait();
}

bool USBSSetControlLines(bool dtr,bool rts) {
	if (!USBSIsConnected()) return false;
	uint16_t state = (dtr ? CDC_CONTROL_LINE_STATE_DTR : 0) | (rts ? CDC_CONTROL_LINE_STATE_RTS : 0);
	lastLines = state;
	ctrlResult = -1;
	return tuh_cdc_set_control_line_state(cdcIndex,state,_USBSCtrlDone,++ctrlNumber) && _USBSCtrlWait();
}

bool USBSWrite(const uint8_t *data,uint16_t size) {
	uint32_t start = to_ms_since_boot(get_absolute_time());
	while (size > 0) {
		if (!USBSIsConnected()) return false;
		uint32_t n = tuh_cdc_write(cdcIndex,data,size);
		data += n;size -= n;
		tuh_cdc_write_flush(cdcIndex);
		if (size > 0) {  														// Buffer full, let USB send
			_USBSService();
			if (to_ms_since_boot(get_absolute_time()) - start > USBS_TIMEOUT_MS) return false;
		}
	}
	return true;
}

uint16_t USBSAvailable(void) {
	if (writeAddress == readAddress) _USBSService();  							// Look for more first
	return (writeAddress - readAddress) & (USBS_RX_BUFFER_SIZE-1);
}

uint16_t USBSRead(uint8_t *data,uint16_t size) {
	uint16_t count = 0;
	USBSAvailable();
	while (count < size && readAddress != writeAddress) {
		data[count++] = rxBuffer[readAddress];
		readAddress = (readAddress + 1) & (USBS_RX_BUFFER_SIZE-1);
	}
	_USBSCollect();  															// Refill from TinyUSB
	return count;
}

void USBSReset(void) {
	readAddress = 0;writeAddress = 0;
}

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//		17-12-26 	First version
//
// ***************************************************************************************
