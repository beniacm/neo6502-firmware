// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      Gamepad00790006.h
//      Purpose :   Gamepad interface (DragonRise 0079:0006: generic USB joysticks, twin
//                  shock pads, arcade stick boards)
//
// ***************************************************************************************
// ***************************************************************************************

#pragma once
#include "Gamepad.h"

class Gamepad00790006 : public Gamepad {
public:
	uint32_t getState() override;
	void update(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len) override;

private:
	uint32_t m_state = 0;
};
