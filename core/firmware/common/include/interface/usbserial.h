// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      usbserial.h
//      Purpose :   USB serial adapter (CDC ACM, CP210x, CH34x, FTDI, PL2303) on the
//                  USB host port, e.g. an ESP32 running ESP-AT as a WiFi bridge.
//
// ***************************************************************************************
// ***************************************************************************************

#ifndef _USBSERIAL_H
#define _USBSERIAL_H

bool USBSIsConnected(void);  													// Adapter plugged in ?
void USBSGetID(uint16_t *vid,uint16_t *pid);  									// Its USB vendor/product
bool USBSSetFormat(uint32_t baudRate,uint32_t protocol);  						// 8N1 only (protocol 0)
bool USBSSetControlLines(bool dtr,bool rts);  									// Modem control lines
bool USBSWrite(const uint8_t *data,uint16_t size);  							// Send bytes
uint16_t USBSAvailable(void);  													// Bytes waiting
uint16_t USBSRead(uint8_t *data,uint16_t size);  								// Read up to size bytes
bool PCLIsActive(void);  														// PC link (USB device mode) ?
void PCLInitialise(void);  														// Choose device or host role
void PCLHostRestart(void);  													// The USB host again (rescue.cpp)
void PCLPortHold(void);  													// SE0 through a restart (rescue.cpp)
void PCLSync(void);  															// Poll the PC link
uint32_t PCLDiskSize(void);  													// The PC's disk, in sectors
bool PCLDiskRead(uint8_t *buffer,uint32_t lba,uint32_t count);
bool PCLDiskWrite(const uint8_t *buffer,uint32_t lba,uint32_t count);
void USBSReset(void);  															// Discard buffered input

#endif

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//		17-12-26 	First version
//
// ***************************************************************************************
