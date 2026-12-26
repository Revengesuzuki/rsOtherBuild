// Whether plain char is signed on this kind of machine, before anyone passes a flag.
#pragma once
#ifdef __aarch64__
constexpr bool natively_signed = false;
#else
constexpr bool natively_signed = true;
#endif
