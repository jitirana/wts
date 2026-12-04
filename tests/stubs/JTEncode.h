#pragma once
#include <stdint.h>
#define WSPR_SYMBOL_COUNT 162
struct JTEncode { void wspr_encode(const char*, const char*, const uint8_t, uint8_t*); };
