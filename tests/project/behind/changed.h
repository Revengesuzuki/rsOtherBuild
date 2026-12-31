// True where this file was compiled with the other kind of char.
#pragma once
#include "../native_char.h"
static inline bool changed() { return (static_cast<char>(-1) < 0) != natively_signed; }
