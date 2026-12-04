#pragma once
#include <stdint.h>
struct SoftwareSerial { SoftwareSerial(uint8_t,uint8_t); void begin(long); int available(); int read(); bool listen(); bool stopListening(); };
