// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      cxxruntime.cpp
//      Purpose :   What the firmware would otherwise take from the C++ library's error
//                  handling.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      The firmware is built without exceptions, but the library's error functions
//      (allocation failed, length too great) throw: linking them brings in the whole of
//      the exception machinery, the unwinder, an emergency pool of 1088 bytes taken from
//      the heap at start, and the verbose terminate handler with the symbol demangler.
//      Here they stop the firmware instead, which is what an exception nobody catches
//      would have done.
//
// ***************************************************************************************

#include "pico.h"

namespace std {
    void __throw_bad_alloc(void) { panic("C++: bad_alloc"); }
    void __throw_bad_array_new_length(void) { panic("C++: bad_array_new_length"); }
    void __throw_length_error(const char *s) { panic("C++: %s",s); }
}

namespace __gnu_cxx {
    void __verbose_terminate_handler(void) { panic("C++: terminate"); }
}
