// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      GamepadController.h
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      25th March 2024
//      Reviewed :  No
//      Purpose :   Gamepad Controller class.
//
// ***************************************************************************************
// ***************************************************************************************

#pragma once

#include "gamepads/Gamepad.h"

#include <cstdint>
#include <cstddef>
#include <unordered_map>
#include <memory>

//
//		The controllers are kept in an unordered_map as they always were (so they are
//		counted in the same order), but nothing comes from the heap: the map's nodes and
//		bucket arrays from a small fixed arena, the controller objects from fixed slots.
//		tinyusb mounts CFG_TUH_HID interfaces at most, so a few of each are enough.
//
void *GMPArenaAllocate(std::size_t bytes);
void GMPArenaFree(void *p);

template <class T> struct GamepadArenaAllocator {
	typedef T value_type;
	GamepadArenaAllocator() noexcept {}
	template <class U> GamepadArenaAllocator(const GamepadArenaAllocator<U> &) noexcept {}
	T *allocate(std::size_t n) { return static_cast<T *>(GMPArenaAllocate(n * sizeof(T))); }
	void deallocate(T *p,std::size_t) noexcept { GMPArenaFree(p); }
	template <class U> bool operator==(const GamepadArenaAllocator<U> &) const noexcept { return true; }
	template <class U> bool operator!=(const GamepadArenaAllocator<U> &) const noexcept { return false; }
};

struct GamepadSlotDeleter {  													// Ends a controller, frees its slot
	void operator()(Gamepad *g) const noexcept;
};
typedef std::unique_ptr<Gamepad,GamepadSlotDeleter> GamepadPtr;

class GamepadController {
public:
	bool add(uint16_t vid, uint16_t pid, uint8_t dev_addr, uint8_t instance, uint8_t const *desc_report, uint16_t desc_len);
	bool remove(uint8_t dev_addr, uint8_t instance);
	bool update(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len);
	uint8_t getCount();
	uint32_t readDigital(uint8_t index);

private:
	std::unordered_map<uint16_t,GamepadPtr,std::hash<uint16_t>,std::equal_to<uint16_t>,
			GamepadArenaAllocator<std::pair<const uint16_t,GamepadPtr>>> m_gamepads;
};