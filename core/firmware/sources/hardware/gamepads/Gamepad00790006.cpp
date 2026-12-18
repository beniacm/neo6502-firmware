// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      Gamepad00790006.cpp
//      Purpose :   Gamepad interface (DragonRise 0079:0006: generic USB joysticks, twin
//                  shock pads, arcade stick boards)
//
// ***************************************************************************************
// ***************************************************************************************

#include "Gamepad00790006.h"

// ***************************************************************************************
//
//		The report: 0,1 the left stick X,Y (0..255, 128 at rest); 2..4 other axes; 5 low
//		half the hat (0 up, then clockwise to 7; 15 at rest), high half the buttons 1..4;
//		6 the buttons 5..12. With the pad's "analog" light off the cross moves X,Y to
//		their ends; with it on the cross is the hat and the stick moves X,Y.
//
//		Buttons 1..4 are top, right, bottom, left of the four (triangle, circle, cross,
//		square), read as X A B Y, as the other pads here are. Above bit 7 the state
//		has the buttons 5..12 (shoulders, select, start, sticks) in bits 8..15.
//
// ***************************************************************************************

uint32_t Gamepad00790006::getState() {
	return m_state;
}

void Gamepad00790006::update(uint8_t dev_addr, uint8_t instance, uint8_t const *report, uint16_t len) {
	static const uint8_t hat[8] = { 0x4,0x6,0x2,0xA,0x8,0x9,0x1,0x5 }; 				// up, up right, right ..
	if (len < 7) return;
	uint32_t state = 0;
	if (report[0] < 0x40) state |= 0x1; 											// left
	if (report[0] > 0xC0) state |= 0x2; 											// right
	if (report[1] < 0x40) state |= 0x4; 											// up
	if (report[1] > 0xC0) state |= 0x8; 											// down
	if ((report[5] & 0x0F) < 8) state |= hat[report[5] & 0x0F];
	if (report[5] & 0x20) state |= 0x10; 											// A: right (circle)
	if (report[5] & 0x40) state |= 0x20; 											// B: bottom (cross)
	if (report[5] & 0x10) state |= 0x40; 											// X: top (triangle)
	if (report[5] & 0x80) state |= 0x80; 											// Y: left (square)
	state |= ((uint32_t)report[6]) << 8; 											// the other 8
	m_state = state;
}
