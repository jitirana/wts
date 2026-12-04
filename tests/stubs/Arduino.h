#pragma once
#include <stdint.h>
#include <stddef.h>
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define LSBFIRST 0
#define A0 14
#define F(s) (s)
void digitalWrite(uint8_t, uint8_t); void pinMode(uint8_t, uint8_t);
void shiftOut(uint8_t, uint8_t, uint8_t, uint8_t);
uint32_t millis(); uint32_t micros(); void delay(uint32_t);
int analogRead(uint8_t); long random(long); void randomSeed(unsigned long);
struct SerialT { void begin(long); template<class T> void print(T); template<class T> void println(T); void println(); };
extern SerialT Serial;
