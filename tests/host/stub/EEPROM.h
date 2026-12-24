#pragma once
#include <cstring>
extern unsigned char g_eeprom[1024]; extern unsigned g_eepromWrites;
struct EEPROMStub{
  template<class T> void get(int a,T&t){memcpy(&t,g_eeprom+a,sizeof(T));}
  template<class T> void put(int a,const T&t){memcpy(g_eeprom+a,&t,sizeof(T));g_eepromWrites++;}
};
extern EEPROMStub EEPROM;
