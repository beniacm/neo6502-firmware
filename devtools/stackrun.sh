#!/bin/bash
# stackrun.sh ELF ROOTS... [stackan.py options]: the worst stack depth from each root (e.g.
# main, core1_main, an interrupt handler) with the firmware's indirect calls resolved to
# their real targets (driver tables, callbacks whose address is taken). Needs the ARM
# toolchain (arm-none-eabi-objdump, -nm) and python3. Its working files go next to the ELF.
H=$(cd "$(dirname "$0")" && pwd)
ELF=$1; shift
D=$ELF.dis; FF=$ELF.funcs; TK=$ELF.taken
arm-none-eabi-objdump -d --no-show-raw-insn "$ELF" > "$D"
arm-none-eabi-nm -l "$ELF" 2>/dev/null | awk '$2 ~ /^[tTW]$/ && NF>=4 {split($4,a,":"); n=split(a[1],b,"/"); print $3, b[n]}' > "$FF"
python3 "$H/taken.py" "$ELF" > "$TK"
ff() { awk -v f="$1" '$2==f{printf "%s ", $1}' $FF; }
tk() { grep -E "$1" $TK | awk '{printf "%s ", $1}'; }
E=""
add() { local from=$1; shift; for t in "$@"; do E="$E,$from=$t"; done; }
add _ZL22internalBLTComplexCopyhPK11BlitterAreaS1_ $(ff blitter.cpp | tr ' ' '\n' | grep "copy_\|solid_")
add _Z12FIOReadBlockPFhPhES_Pb $(grep -o "^[^ ]*FIOReadByte[^ ]*" $FF)
for f in _vsnprintf _etoa _out_rev _ftoa _out_fct; do add $f _out_buffer _out_null _out_char _out_fct; done
GP="$(grep -o "^_ZN15Gamepad[^ ]*" $FF | tr '\n' ' ')"
for f in _ZN17GamepadController11readDigitalEh _ZN17GamepadController3addEtthhPKht _ZN17GamepadController6removeEhh _ZN17GamepadController6updateEhhPKht; do add $f $GP _Z16GMPArenaAllocatej; done
# Device side (PC link): the one class driver, CDC
add tud_rhport_init cdcd_init; add tud_deinit cdcd_deinit; add configuration_reset cdcd_reset
add process_set_config cdcd_open; add invoke_class_control cdcd_control_xfer_cb
for f in usbd_control_xfer_cb process_setup_received process_std_device_request; do add $f cdcd_control_xfer_cb tud_vendor_control_xfer_cb; done
add tud_task_ext cdcd_xfer_cb usbd_control_xfer_cb hw_endpoint_abort_xfer reset_non_control_endpoints
# Host side: four class drivers, five serial drivers, control and transfer callbacks
add tuh_rhport_init hub_init hidh_init msch_init cdch_init
add remove_device_tree hub_close hidh_close msch_close cdch_close
add process_enumeration hub_open hidh_open msch_open cdch_open
add usbh_driver_set_config_complete hub_set_config hidh_set_config msch_set_config cdch_set_config
# control transfer callbacks, and the MSC bulk command callbacks (msch_xfer_cb calls those)
CB="$(tk '_internal_control_complete|^cdch_process_set_config|cdch_set_line_coding_stage|config_get_hub_descriptor|config_port_power_complete|config_set_port_power|control_xfer_sync_complete|port_get_status_complete|^process_enumeration|process_new_status|^process_set_config|config_get_maxlun_complete')"
MSCB="$(tk 'config_(read_capacity|request_sense|test_unit)|inquiry_complete_cb|disk_io_complete')"
add tuh_task_ext.part.0 hub_xfer_cb hidh_xfer_cb msch_xfer_cb cdch_xfer_cb enum_delay_async $CB
for f in control_xfer_complete usbh_control_xfer_cb.isra.0; do add $f $CB; done
add msch_xfer_cb $MSCB
# callbacks that pass on to the caller's callback: only the blocking wait, enumeration or hub status
for f in port_get_status_complete cdch_internal_control_complete cdch_set_line_coding_stage1_baudrate_complete cdch_set_line_coding_stage2_data_format_complete; do add $f control_xfer_sync_complete process_enumeration process_new_status; done
add cdch_open acm_open ftdi_open cp210x_open ch34x_open pl2303_open
for f in cdch_process_set_config cdch_set_config; do add $f acm_process_set_config ftdi_process_set_config cp210x_process_set_config ch34x_process_set_config pl2303_process_set_config; done
for f in tuh_cdc_set_line_coding tuh_cdc_set_control_line_state cdch_set_line_coding_stage1_baudrate_complete; do add $f $(tk '^(acm|ftdi|cp210x|ch34x|pl2303)_set_'); done
python3 "$H/stackan.py" "$D" "$@" --edge "${E#,}" --cut panic,__panic_veneer,hard_assertion_failure${CUTX} --extra "_Z14CONWriteStringPKcz=${VLA:-320},flash_range_erase=64,flash_range_program=64,flash_enable_xip_via_boot2=64,rom_reset_usb_boot=64,rom_func_lookup=16,i2c_read_blocking_internal=32,i2c_write_blocking_internal=32"
