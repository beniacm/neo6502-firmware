// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      GamepadController.cpp
//      Authors :   Sascha Schneider
//      Date :      25th March 2024
//      Reviewed :  No
//      Purpose :   Gamepad controller class
//
// ***************************************************************************************
// ***************************************************************************************

#include "GamepadController.h"

#include "gamepads/Gamepad054C0CDA.h"
#include "gamepads/Gamepad054C09CC.h"
#include "gamepads/Gamepad081FE401.h"
#include "gamepads/Gamepad0079181C.h"
#include "gamepads/Gamepad00790006.h"
#include "gamepads/Gamepad07382217.h"
#include "gamepads/Gamepad007918D2.h"
#include "gamepads/Gamepad04284001.h"
#include "gamepads/Gamepad1c59002X.h"
#include "gamepads/Gamepad05832060.h"

#include "interface/console.h"
#include "pico.h"
#include "tusb_config.h"
#include <new>

// ***************************************************************************************
//
//		The fixed memory: an arena of 16 byte blocks for the map, slots for the controllers
//
// ***************************************************************************************

#define GMP_BLOCK 		16
#define GMP_BLOCKS 		24  													// Nodes (12 bytes), bucket arrays
#define GMP_SLOTS 		(CFG_TUH_HID+2)  										// (one more while a key is added
																				// again)
static uint32_t arena[GMP_BLOCKS][GMP_BLOCK/4];
static uint8_t arenaUsed[GMP_BLOCKS];  											// Blocks in the run starting here

void *GMPArenaAllocate(std::size_t bytes) {
	int need = (bytes + GMP_BLOCK - 1) / GMP_BLOCK;
	for (int i = 0;i + need <= GMP_BLOCKS;) {  									// First fit
		int run = 0;
		while (run < need && arenaUsed[i+run] == 0) run++;
		if (run == need) {
			arenaUsed[i] = need;
			for (int j = 1;j < need;j++) arenaUsed[i+j] = 0xFF;
			return arena[i];
		}
		i += run;
		while (i < GMP_BLOCKS && arenaUsed[i] != 0) i += (arenaUsed[i] == 0xFF) ? 1 : arenaUsed[i];
	}
	panic("Gamepad arena full");
}

void GMPArenaFree(void *p) {
	int i = ((uint32_t (*)[GMP_BLOCK/4])p) - arena;
	int n = arenaUsed[i];
	for (int j = 0;j < n;j++) arenaUsed[i+j] = 0;
}

template <class A,class... R> struct _maxSize { static constexpr std::size_t v = sizeof(A) > _maxSize<R...>::v ? sizeof(A) : _maxSize<R...>::v; };
template <class A> struct _maxSize<A> { static constexpr std::size_t v = sizeof(A); };
#define GMP_SLOT_SIZE (_maxSize<Gamepad00790006,Gamepad0079181C,Gamepad007918D2,Gamepad04284001,Gamepad054C0CDA, \
							Gamepad054C09CC,Gamepad05832060,Gamepad07382217,Gamepad081FE401,Gamepad1c590026>::v)
static uint32_t __attribute__((section(".scratch_x.gmpslots")))                   // (in the room below core 1's
                slots[GMP_SLOTS][(GMP_SLOT_SIZE+3)/4];                          // stack: RAM for the heap)
static bool slotUsed[GMP_SLOTS];

template <class T> static GamepadPtr _make(void) {
	for (int i = 0;i < GMP_SLOTS;i++) {
		if (!slotUsed[i]) {
			slotUsed[i] = true;
			return GamepadPtr(new (slots[i]) T());  							// (placement new: no heap)
		}
	}
	panic("Gamepad slots full");
}

void GamepadSlotDeleter::operator()(Gamepad *g) const noexcept {
	g->~Gamepad();
	slotUsed[((uint32_t (*)[(GMP_SLOT_SIZE+3)/4])(void *)g) - slots] = false;
}

// ***************************************************************************************
//
//				Map device information to key for controller dictionary
//
// ***************************************************************************************

inline static uint16_t key(uint8_t dev_addr, uint8_t instance) {
	 return dev_addr + ((uint16_t)instance << 8);
}

// ***************************************************************************************
//
//		  Add (possibly) a new controller device. All unknown USBs register here
//
// ***************************************************************************************

bool GamepadController::add(uint16_t vid, uint16_t pid, uint8_t dev_addr, uint8_t instance, uint8_t const *desc_report, uint16_t desc_len) {
	auto old_gamepad_count = m_gamepads.size();

	switch (vid)
	{
	case 0x0079:
		switch (pid) {
		case 0x0006:
				m_gamepads.insert({key(dev_addr, instance), _make<Gamepad00790006>()}); break;
		case 0x181C:
				m_gamepads.insert({key(dev_addr, instance), _make<Gamepad0079181C>()}); break;
		case 0x18D2:
				m_gamepads.insert({key(dev_addr, instance), _make<Gamepad007918D2>()}); break;
		}
		break;

	case 0x0428:
		switch (pid) {
		case 0x4001: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad04284001>()}); break;
		}
		break;

	case 0x054C:
		switch (pid) {
		case 0x0CDA: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad054C0CDA>()}); break;
		case 0x09CC: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad054C09CC>()}); break;
		}
		break;

	case 0x0583:
		switch (pid) {
		case 0x2060: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad05832060>()}); break;
		}
		break;

	case 0x0738:
		switch (pid) {
		case 0x2217: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad07382217>()}); break;
		}
		break;

	case 0x081F:
		switch (pid) {
		case 0xE401: m_gamepads.insert({key(dev_addr, instance), _make<Gamepad081FE401>()}); break;
		}
		break;

	case 0x1c59:
		switch (pid) {
		case 0x0024: // THEC64 Joystick
		case 0x0026: // THECXSTICK, THEPAD
		    m_gamepads.insert({key(dev_addr, instance), _make<Gamepad1c590026>()}); break;
		}
		break;

	}

	auto driver_found = old_gamepad_count < m_gamepads.size();
	for (const char *m = driver_found ? "Gamepad driver found":"No driver found for";*m != '\0';m++) CONWrite(*m);	// (no printf: this runs in TinyUSB's callback)
	CONWriteHex(vid);CONWriteHex(pid);CONWrite('\r');
	return true;
}

// ***************************************************************************************
//
//						Controller (or other USB device) removed
//
// ***************************************************************************************

bool GamepadController::remove(uint8_t dev_addr, uint8_t instance) {
	m_gamepads.erase(key(dev_addr, instance));
	return true;
}

// ***************************************************************************************
//
//							Update the status of device
//
// ***************************************************************************************

bool GamepadController::update(uint8_t dev_addr, uint8_t instance, uint8_t const *report, uint16_t len) {
	if (auto search = m_gamepads.find(key(dev_addr, instance)); search != m_gamepads.end()) {
		search->second->update(dev_addr, instance, report, len);
		return true;
	}
	return false;
}

// ***************************************************************************************
//
//								Return the number of controllers
//
// ***************************************************************************************

uint8_t GamepadController::getCount() {
	return m_gamepads.size();
}

// ***************************************************************************************
//
//		Return the status of digital controller buttons, or analogue sticks mapped to
//		digital directions.
//
// ***************************************************************************************

uint32_t GamepadController::readDigital(uint8_t index) {
	uint32_t state = 0;
	for (const auto& [key, gamepad] : m_gamepads) {
		if (index == 0) return gamepad->getState();
		index--;
	}
	return 0;
}
