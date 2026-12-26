#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
#include <cstddef>
#include <functional>
#define PROGMEM
#define PSTR(x) x
#define PGM_P const char*
#define IRAM_ATTR
struct FH; 
#define F(x) ((const FH*)(x))
#define FPSTR(x) ((const FH*)(x))
#define pgm_read_word(p) (*(const uint16_t*)(p))
#define pgm_read_byte(p) (*(const uint8_t*)(p))
struct String{std::string s;String(const char*c=""):s(c){} String(const FH*f):s((const char*)f){} String(int v):s(std::to_string(v)){}
 size_t length()const{return s.size();} char operator[](size_t i)const{return s[i];} const char*c_str()const{return s.c_str();} long toInt()const{return atol(s.c_str());}
 String&operator+=(char c){s+=c;return*this;} String&operator+=(const String&o){s+=o.s;return*this;} bool operator==(const char*c)const{return s==c;}};
inline String operator+(const String&a,const String&b){String r=a;r.s+=b.s;return r;} inline String operator+(const String&a,const char*b){return a+String(b);} inline String operator+(const char*a,const String&b){return String(a)+b;} inline String operator+(const String&a,const FH*b){return a+String(b);}
extern uint32_t MS; inline uint32_t millis(){return MS;} inline void delay(int d){MS+=d;} inline void yield(){}
enum{LOW,HIGH,INPUT_PULLUP,OUTPUT,INPUT}; extern int PIN[20]; inline int digitalRead(int p){return PIN[p];} extern int PM[20];inline void pinMode(int p,int v){PM[p]=v;}
inline size_t strlcpy(char*d,const char*s,size_t n){size_t l=strlen(s);if(n){size_t c=l<n-1?l:n-1;memcpy(d,s,c);d[c]=0;}return l;}
extern uint32_t GPI;
struct Ser{void begin(int,int=0,int=0){} void println(const FH*f){puts((const char*)f);} template<class...A>void printf_P(const char*f,A...a){printf(f,a...);}}; extern Ser Serial;
struct TW{void begin(int,int){}void setClock(int){}void beginTransmission(int){}int endTransmission(){return 0;}void write(uint8_t){}void write(const uint8_t*,size_t){}}; extern TW Wire;
struct EE{uint8_t m[512]{};void begin(int){}bool commit(){return true;}template<class T>void get(int o,T&t){memcpy(&t,m+o,sizeof t);}template<class T>void put(int o,const T&t){memcpy(m+o,&t,sizeof t);}}; extern EE EEPROM;
extern int RST;
struct ES{uint32_t getVcc(){return 3304;}String getSketchMD5(){return "abc";}void restart(){RST++;}uint32_t rtc[128]={0};bool rtcUserMemoryRead(uint32_t a,uint32_t*p,int n){memcpy(p,rtc+a,n);return true;}bool rtcUserMemoryWrite(uint32_t a,uint32_t*p,int n){memcpy(rtc+a,p,n);return true;}uint32_t getFreeHeap(){return 23456;}uint32_t getFreeSketchSpace(){return 1600000;}uint32_t getFlashChipRealSize(){return 4194304;}uint32_t getSketchSize(){return 400000;}}; extern ES ESP;
enum wl_status_t{WL_CONNECTED=3,WL_WRONG_PASSWORD=6}; enum{WIFI_OFF,WIFI_STA,WIFI_AP_STA}; 
#define WIFI_SCAN_FAILED (-2)
struct WF{void persistent(bool){}void setAutoReconnect(bool){}int md=0;void mode(int m){md=m;}int getMode(){return md;}bool softAP(const char*,const char*){return true;}int scanComplete(){return 0;}void scanDelete(){}int scanNetworks(bool){return 0;}String SSID(int=0){return "Домашняя";}int RSSI(int){return -50;}void begin(const char*,const char*){}wl_status_t status(){return WL_CONNECTED;}bool disconnect(bool){return true;}void forceSleepBegin(){}}; extern WF WiFi;
extern int LEFT;extern bool ALIVE;struct WiFiClient{int available(){return LEFT>1500?1500:LEFT;}int read(uint8_t*b,size_t n){memset(b,0,n);if(LEFT>400000&&n>100)memcpy(b,"FEN8858:ESP8266:OK",18);LEFT-=n;return n;}}; struct WiFiClientSecure:WiFiClient{void setInsecure(){}bool probeMaxFragmentLength(const char*,int,int){return true;}void setBufferSizes(int,int){}};
struct HTTPClient{void setTimeout(int){}bool begin(WiFiClient&,const String&){return true;}int GET(){return 200;}String getString(){return "0.2 0123456789abcdef0123456789abcdef 412345";}void end(){}int getSize(){return 412345;}WiFiClient*getStreamPtr(){static WiFiClient c;return&c;}bool connected(){return ALIVE;}};
enum{U_FLASH}; struct UP_{bool begin(size_t,int){return true;}size_t write(uint8_t*,size_t n){return n;}bool end(){return true;}bool setMD5(const char*){return true;}size_t progress(){return 1;}String getErrorString()const{return "err";}}; extern UP_ Update;
enum{HTTP_GET,HTTP_POST}; enum{UPLOAD_FILE_START,UPLOAD_FILE_WRITE,UPLOAD_FILE_END,UPLOAD_FILE_ABORTED};
struct HTTPUpload{int status;String filename;size_t totalSize,currentSize;uint8_t buf[2048];};
extern std::string LAST_;
struct ESP8266WebServer{ESP8266WebServer(int){}typedef std::function<void()>H;void on(const char*,int,H,H=nullptr){}void onNotFound(H){}void begin(){}void stop(){}void handleClient(){}void sendHeader(const FH*,const FH*){}void send_P(int,PGM_P,PGM_P,size_t){}void send(int,const FH*,const String&b){LAST_=b.s;}String arg(const char*){return "";}bool hasArg(const char*){return false;}HTTPUpload&upload(){static HTTPUpload u;return u;}};

extern int BEEPS; enum{TIM_DIV16,TIM_EDGE,TIM_LOOP}; extern uint32_t GPOS,GPOC; extern bool T1ON; extern void(*T1F)();
#define ADC_MODE(x)
#define READ_PERI_REG(x) (RTCV)
extern uint32_t RTCV;inline uint32_t system_rtc_clock_cali_proc(){return 6*4096;}inline void timer1_isr_init(){}
#define __asm__
#define __volatile__(...) (void)(c=0)
inline void timer1_disable(){T1ON=false;} inline void timer1_attachInterrupt(void(*f)()){T1F=f;} inline void timer1_enable(int,int,int){} inline void timer1_write(int v){T1ON=v==1000;BEEPS++;} extern int DW[20];inline void digitalWrite(int p,int v){DW[p]=v;}

extern int STANDB,READY,LONGB;inline int startWaveform(int p,uint32_t h,uint32_t l,uint32_t d){if(p!=12||h+l!=400)abort();LONGB++;return 1;}inline void tone(int p,int f,int d){if(p!=12)abort();if(d==110)READY++;else if(f==1625&&d==90)STANDB++;else BEEPS++;}

#define FUNCTION_1 0x18
#define SERIAL_8N1 0
#define SERIAL_TX_ONLY 1
#define ETS_SLC_INTR_DISABLE()
#define I2S_CLK_ENABLE()
inline void i2s_set_dividers(int,int){}
extern uint32_t SLCC0,SLCIC,SLCIE,SLCRXDC,SLCTXL,SLCRXL,I2SIC,I2SIE,I2SC,I2SFC,I2SCC;
#define SLCRXLR 1
#define SLCTXLR 1
#define SLCMM 1
#define SLCM 1
#define SLCBINR 1
#define SLCBTNR 1
#define SLCBRXFE 1
#define SLCBRXEM 1
#define SLCBRXFM 1
#define SLCTXLAM 1
#define SLCTXLA 1
#define SLCRXLAM 1
#define SLCRXLA 1
#define SLCRXLS 1
#define I2SRST 1
#define I2SDE 1
#define I2STXFMM 1
#define I2STXFM 1
#define I2SRXFMM 1
#define I2SRXFM 1
#define I2STXCMM 1
#define I2STXCM 1
#define I2SRXCMM 1
#define I2SRXCM 1
#define I2STXS 1
#define SLCTXLS 1

template<class T>T max(T a,T b){return a>b?a:b;}

extern int ADCV;
#define A0 17
int analogRead(int);

#include <cmath>
struct Ticker{void(*f)()=0;void attach_ms(int,void(*g)()){f=g;}};
