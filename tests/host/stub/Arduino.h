#pragma once
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <algorithm>
using std::min; using std::max;
#define PROGMEM
#define F(x) (reinterpret_cast<const __FlashStringHelper*>(x))
#define __attribute__(x)
class __FlashStringHelper;
#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
constexpr uint8_t A0=14,A1=15,A2=16,A3=17,A4=18,A5=19;
extern int g_pin[32];
extern std::string g_log;
extern int g_toneOn; extern unsigned g_toneStarts;
extern int g_pinMode[32];
// Called after each digitalWrite: (pin, new level, old level). Used by device models.
extern void (*g_pinHook)(uint8_t,int,int);
inline void pinMode(uint8_t p,uint8_t m){g_pinMode[p]=m;}
inline void digitalWrite(uint8_t p,uint8_t v){int old=g_pin[p];g_pin[p]=v;if(g_pinHook)g_pinHook(p,v,old);}
inline void delayMicroseconds(unsigned){}
inline int digitalRead(uint8_t p){return g_pin[p];}
inline void tone(uint8_t,unsigned){ if(!g_toneOn) g_toneStarts++; g_toneOn=1;}
inline void noTone(uint8_t){g_toneOn=0;}
inline uint8_t pgm_read_byte(const void*p){return *(const uint8_t*)p;}
inline uint16_t pgm_read_word(const void*p){return *(const uint16_t*)p;}
struct SerialStub{
  void print(const __FlashStringHelper*s){g_log+=(const char*)s;}
  void print(char c){g_log+=c;}
  void print(const char*s){g_log+=s;}
  void print(long v){g_log+=std::to_string(v);}
  void print(unsigned long v){g_log+=std::to_string(v);}
  void print(int v){g_log+=std::to_string(v);}
  void print(unsigned v){g_log+=std::to_string(v);}
  void print(double v,int){char b[32];snprintf(b,32,"%.1f",v);g_log+=b;}
  template<class T> void println(T v){print(v);g_log+='\n';}
  void println(){g_log+='\n';}
};
extern SerialStub Serial;
