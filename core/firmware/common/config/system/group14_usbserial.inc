// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group14_usbserial.inc
//      Date :      17th December 2026
//      Reviewed :  No
//      Purpose :   USB serial adapter on the USB host port.
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
//                                  Group 14 (USB Serial)
//
// ***************************************************************************************

GROUP 14 USB Serial
    FUNCTION 1 USB Serial Status
        {
            uint16_t vid,pid;
            USBSGetID(&vid,&pid);
            DPARAMS[0] = USBSIsConnected() ? 1 : 0;
            DSPSetInt16(DPARAMS,1,vid);DSPSetInt16(DPARAMS,3,pid);
        }
    DOCUMENTATION
        Parameter:0 is non zero if a USB serial adapter is plugged in (CDC ACM, CP210x, CH34x, FTDI
        or PL2303, for example an ESP32 board). Parameters:1,2 and 3,4 are its USB vendor and product IDs.
        The first adapter plugged in is used; it starts at 115200 baud, 8N1.

    FUNCTION 2 USB Serial Set Speed and Protocol
        *DERROR = USBSSetFormat(DSPGetInt32(DPARAMS,0),DPARAMS[4]) ? 0 : 1;
    DOCUMENTATION
        Set the baud rate in Parameters:0..3 and the protocol in Parameter:4 (only 8N1, protocol 0).
        Sets the error flag if no adapter is plugged in.

    FUNCTION 3 USB Serial Write Byte
        *DERROR = USBSWrite(DPARAMS,1) ? 0 : 1;
    DOCUMENTATION
        Send the byte in Parameter:0. Sets the error flag if it could not be sent.

    FUNCTION 4 USB Serial Read Byte
        *DERROR = (USBSRead(DPARAMS,1) == 1) ? 0 : 1;
    DOCUMENTATION
        Read a received byte into Parameter:0. Sets the error flag if there is none.

    FUNCTION 5 USB Serial Bytes Available
        DSPSetInt16(DPARAMS,0,USBSAvailable());
    DOCUMENTATION
        Parameters:0,1 are the number of received bytes waiting (up to 2047 are buffered).

    FUNCTION 6 USB Serial Read Block
        DSPSetInt16(DPARAMS,2,USBSRead(cpuMemory+DSPGetInt16(DPARAMS,0),DSPClampSize(DSPGetInt16(DPARAMS,0),DSPGetInt16(DPARAMS,2))));
    DOCUMENTATION
        Read up to Parameters:2,3 received bytes to memory at Parameters:0,1, without waiting.
        Parameters:2,3 are set to the number of bytes read.

    FUNCTION 7 USB Serial Write Block
        *DERROR = USBSWrite(cpuMemory+DSPGetInt16(DPARAMS,0),DSPClampSize(DSPGetInt16(DPARAMS,0),DSPGetInt16(DPARAMS,2))) ? 0 : 1;
    DOCUMENTATION
        Send Parameters:2,3 bytes from memory at Parameters:0,1. Sets the error flag if they
        could not all be sent.

    FUNCTION 8 USB Serial Set Control Lines
        *DERROR = USBSSetControlLines((DPARAMS[0] & 1) != 0,(DPARAMS[0] & 2) != 0) ? 0 : 1;
    DOCUMENTATION
        Set the modem control lines: bit 0 of Parameter:0 is DTR, bit 1 is RTS. On ESP32 boards these
        drive EN and BOOT through the auto-reset circuit, so RTS alone holds the ESP32 in reset.

    FUNCTION 9 USB Serial Clear Input
        USBSReset();
    DOCUMENTATION
        Discard all received bytes waiting in the buffer.

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//		17-12-26 	First version
//
// ***************************************************************************************
