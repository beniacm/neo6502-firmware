// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      usbserial_emu.cpp
//      Purpose :   USB serial adapter for the emulator. The emulator option
//                  usbserial:<device> (e.g. usbserial:/dev/ttyUSB0) connects a serial
//                  port of the host; without it no adapter is plugged in.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"

#if defined(LINUX) || defined(MACOS)
#define USBS_HOST_SUPPORT
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <poll.h>
#endif

#define USBS_RX_BUFFER_SIZE 	(2048)

static int portHandle = -1;
static uint8_t rxBuffer[USBS_RX_BUFFER_SIZE];
static uint16_t writeAddress,readAddress;

#ifdef USBS_HOST_SUPPORT

static speed_t _USBSSpeed(uint32_t baudRate) {
	switch(baudRate) {
		case 1200: return B1200;case 2400: return B2400;case 4800: return B4800;
		case 9600: return B9600;case 19200: return B19200;case 38400: return B38400;
		case 57600: return B57600;case 115200: return B115200;case 230400: return B230400;
#ifdef B460800
		case 460800: return B460800;case 921600: return B921600;
#endif
	}
	return 0;
}

static bool _USBSConfigure(uint32_t baudRate) {
	speed_t speed = _USBSSpeed(baudRate);
	struct termios tio;
	if (portHandle < 0 || speed == 0 || tcgetattr(portHandle,&tio) != 0) return false;
	cfmakeraw(&tio);
	tio.c_cflag |= CLOCAL | CREAD;
	tio.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS | HUPCL);
	tio.c_cc[VMIN] = 0;tio.c_cc[VTIME] = 0;
	cfsetispeed(&tio,speed);cfsetospeed(&tio,speed);
	return tcsetattr(portHandle,TCSANOW,&tio) == 0;
}

void USBSOpenHostPort(const char *device) {
	portHandle = open(device,O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (portHandle < 0) {
		fprintf(stderr,"usbserial: cannot open %s\n",device);
		return;
	}
	_USBSConfigure(115200);
	int lines = TIOCM_DTR | TIOCM_RTS;  										// As on the Neo: lines off,
	ioctl(portHandle,TIOCMBIC,&lines);  										// so an ESP32 runs.
	tcflush(portHandle,TCIOFLUSH);
	printf("USB serial adapter: %s\n",device);
}

static void _USBSCollect(void) {
	if (portHandle < 0) return;
	uint8_t data[256];
	while (true) {
		uint16_t space = (readAddress - writeAddress - 1) & (USBS_RX_BUFFER_SIZE-1);
		if (space == 0) return;
		int n = read(portHandle,data,space < sizeof(data) ? space : sizeof(data));
		if (n <= 0) return;
		for (int i = 0;i < n;i++) {
			rxBuffer[writeAddress] = data[i];
			writeAddress = (writeAddress + 1) & (USBS_RX_BUFFER_SIZE-1);
		}
	}
}

bool USBSSetFormat(uint32_t baudRate,uint32_t protocol) {
	return protocol == 0 && _USBSConfigure(baudRate);
}

bool USBSSetControlLines(bool dtr,bool rts) {
	if (portHandle < 0) return false;
	int set = (dtr ? TIOCM_DTR : 0) | (rts ? TIOCM_RTS : 0);
	int clear = (TIOCM_DTR | TIOCM_RTS) & ~set;
	return ioctl(portHandle,TIOCMBIS,&set) == 0 && ioctl(portHandle,TIOCMBIC,&clear) == 0;
}

bool USBSWrite(const uint8_t *data,uint16_t size) {
	while (size > 0) {
		if (portHandle < 0) return false;
		int n = write(portHandle,data,size);
		if (n < 0) {
			struct pollfd p = { portHandle, POLLOUT, 0 };
			if (poll(&p,1,250) <= 0) return false;
			continue;
		}
		data += n;size -= n;
	}
	return true;
}

#else

void USBSOpenHostPort(const char *device) {
	fprintf(stderr,"usbserial: not supported on this platform\n");
}
static void _USBSCollect(void) {}
bool USBSSetFormat(uint32_t baudRate,uint32_t protocol) { return false; }
bool USBSSetControlLines(bool dtr,bool rts) { return false; }
bool USBSWrite(const uint8_t *data,uint16_t size) { return false; }

#endif

bool USBSIsConnected(void) {
	return portHandle >= 0;
}

void USBSGetID(uint16_t *vid,uint16_t *pid) {
	*vid = *pid = 0;  															// Not known for a host port
}

uint16_t USBSAvailable(void) {
	_USBSCollect();
	return (writeAddress - readAddress) & (USBS_RX_BUFFER_SIZE-1);
}

uint16_t USBSRead(uint8_t *data,uint16_t size) {
	uint16_t count = 0;
	_USBSCollect();
	while (count < size && readAddress != writeAddress) {
		data[count++] = rxBuffer[readAddress];
		readAddress = (readAddress + 1) & (USBS_RX_BUFFER_SIZE-1);
	}
	return count;
}

void USBSReset(void) {
	_USBSCollect();
	readAddress = writeAddress = 0;
}

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//		17-12-26 	First version
//
// ***************************************************************************************
