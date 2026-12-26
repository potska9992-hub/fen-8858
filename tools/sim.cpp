#include "all.h"
uint32_t MS=0;int PIN[20];uint32_t GPI;Ser Serial;TW Wire;EE EEPROM;ES ESP;WF WiFi;UP_ Update;int BEEPS=0,STANDB=0,READY=0,LONGB=0,RST=0,LEFT=0;bool ALIVE=true;uint32_t RTCV,GPOS,GPOC;bool T1ON;void(*T1F)();
int PM[20],DW[20];uint32_t SLCC0,SLCIC,SLCIE,SLCRXDC,SLCTXL,SLCRXL,I2SIC,I2SIE,I2SC,I2SFC,I2SCC;
int ADCV=0;std::string LAST_;
#include "fen.ino"
#include <cassert>
