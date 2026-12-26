// Фен 8858, рабочая прошивка.  Плата: ESP-12F (NodeMCU 1.0), флеш 4 МБ, раскладка 4M2M.
// Логика: docs/logic.md в репозитории potska9992-hub/fen-8858
//
// GPIO5  нагрев, прямо на оптопару CT3063 (P1: 7), 47 кОм на GND
// GPIO3  вентилятор, затвор AO3400A, ШИМ через I2S (P1: 8)
// ADC    термопара (P1: 5) через 47 кОм, 0,1 мкФ на GND
// GPIO16 стойка (P1: 6): 0 = на стойке;   GPIO12 пищалка (P1: 4)
// GPIO0 Down, GPIO4 Setup, GPIO2 Up;      GPIO14 SCL, GPIO13 SDA экрана
//
// Нагрев возможен только при выключенном Wi-Fi и работающем вентиляторе.
// Задержек delay нет: все ожидания по millis.

#include <core_esp8266_waveform.h>
#include <Wire.h>
#include <EEPROM.h>
#include <Ticker.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Updater.h>
#include <core_esp8266_i2s.h>
#include "i2s_reg.h"

#define FW_VER "1.0"
#define AP_NAME "FEN-8858"
#define AP_PASS "88888888"
#define GH_URL "https://raw.githubusercontent.com/potska9992-hub/fen-8858/firmware/fen/"

// Метка: по ней отличаем свою прошивку от чужой (например, от пульта)
const char MARK[] PROGMEM = "FEN8858:ESP8266:OK";

const uint8_t PIN_SDA = 13, PIN_SCL = 14;
const uint8_t PIN_BEEP = 12, PIN_HEAT = 5, PIN_STAND = 16, PIN_FAN = 3;
const uint8_t BTN[3] = { 0, 4, 2 };          // Down, Setup, Up
enum { DN, MID, UP };

//@DATA@
// ---------------------------------------------------------------- экран
uint8_t oled = 0;
uint8_t buf[512];

void oledCmd(const uint8_t *c, uint8_t n) {
  Wire.beginTransmission(oled);
  Wire.write((uint8_t)0x00);
  Wire.write(c, n);
  Wire.endTransmission();
}

void oledInit() {
  static const uint8_t c[] = {
    0xAE, 0xD5, 0x80, 0xA8, 0x1F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00,
    0xA0, 0xC0, 0xDA, 0x02, 0x81, 0x8F, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0x2E, 0xAF };
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);
  for (uint8_t a = 0x3C; a <= 0x3D && !oled; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) oled = a;
  }
  if (!oled) { Serial.println(F("Экран не найден")); oled = 0x3C; }
  oledCmd(c, sizeof(c));
}

void show() {
  static const uint8_t w[] = { 0x21, 0, 127, 0x22, 0, 3 };
  oledCmd(w, sizeof(w));
  for (int i = 0; i < 512; i += 16) {
    Wire.beginTransmission(oled);
    Wire.write((uint8_t)0x40);
    Wire.write(buf + i, 16);
    Wire.endTransmission();
  }
}

// Экран вклеен чуть вбок, правые 10 точек закрыты корпусом: рисуем только в первых 118
const int SW = 118;

void clr() { memset(buf, 0, sizeof(buf)); }

void px(int x, int y, bool on) {
  if (x < 0 || x > 127 || y < 0 || y > 31) return;
  if (on) buf[x + (y >> 3) * 128] |= 1 << (y & 7);
  else buf[x + (y >> 3) * 128] &= ~(1 << (y & 7));
}

void fill(int x, int y, int w, int h, bool on) {
  for (int i = 0; i < w; i++) for (int j = 0; j < h; j++) px(x + i, y + j, on);
}

void frame(int x, int y, int w, int h) {
  fill(x, y, w, 1, true); fill(x, y + h - 1, w, 1, true);
  fill(x, y, 1, h, true); fill(x + w - 1, y, 1, h, true);
}

// Следующий символ UTF-8 -> номер в шрифте
int glyph(const char *&s) {
  uint16_t c = (uint8_t)*s++;
  if (c >= 0xC0 && *s) c = ((c & 0x1F) << 6) | ((uint8_t)*s++ & 0x3F);
  if (c >= 32 && c < 127) return c - 32;
  if (c >= 0x410 && c <= 0x44F) return 95 + c - 0x410;
  if (c == 0x401) return 159;
  if (c == 0x451) return 160;
  if (c == 0xB0) return 161;               // градус
  return '?' - 32;
}

// Печать, возвращает ширину. draw=false: только измерить
int text(int x, int y, const char *s, bool on, bool draw) {
  int x0 = x;
  while (*s) {
    int g = glyph(s);
    uint16_t a = pgm_read_word(&FPOS[g]), b = pgm_read_word(&FPOS[g + 1]);
    for (; a < b; a++, x++) {
      uint16_t col = pgm_read_word(&FCOL[a]);
      if (draw) for (int k = 0; k < 12; k++) if (col >> k & 1) px(x, y + k, on);
    }
    x++;
  }
  return x - x0 - 1;
}

void put(int x, int y, const char *s) { text(x, y, s, true, true); }

void center(int x, int w, int y, const char *s, bool on) {
  text(x + (w - text(0, 0, s, true, false)) / 2, y, s, on, true);
}

void right(int x, int y, const char *s) { text(x - text(0, 0, s, true, false), y, s, true, true); }

// Крупная надпись (вдвое больше)
void big(int x, int y, const char *s) {
  while (*s) {
    int g = glyph(s);
    uint16_t a = pgm_read_word(&FPOS[g]), b = pgm_read_word(&FPOS[g + 1]);
    for (; a < b; a++, x += 2) {
      uint16_t col = pgm_read_word(&FCOL[a]);
      for (int k = 0; k < 12; k++) if (col >> k & 1) fill(x, y + k * 2, 2, 2, true);
    }
    x += 2;
  }
}

void bigRight(int x, int y, const char *s) { big(x - 2 * text(0, 0, s, true, false), y, s); }

void msg3(const char *a, const char *b, const char *c) {
  clr();
  put(0, -1, a); put(0, 10, b); put(0, 20, c);
  show();
}

void bar(const char *title, int pct) {
  char t[8];
  clr();
  put(0, -1, title);
  snprintf(t, sizeof(t), "%d%%", pct);
  text(SW - text(0, 0, t, true, false), -1, t, true, true);
  frame(0, 12, SW, 9);
  fill(2, 14, (SW - 4) * pct / 100, 5, true);
  put(0, 21, "НЕ ВЫКЛЮЧАТЬ");
  show();
}

// ---------------------------------------------------------------- режимы
enum { M_BOOT, M_MAIN, M_RELEASE, M_MENU, M_PHONE, M_GITHUB, M_MSG, M_COUNT, M_FMENU, M_FVIEW, M_FAN, M_TMENU, M_TVIEW, M_TCAL, M_TPID, M_TDEF, M_TCOOL, M_PTEST, M_RESTART, M_HALT };
uint8_t mode = M_BOOT;
uint32_t tMode = 0;                         // когда вошли в режим
uint32_t msgMs = 0;                         // сколько держать сообщение, 0 = до кнопки

void go(uint8_t m) { mode = m; tMode = millis(); }

// ---------------------------------------------------------------- пищалка
// tone ведёт таймер, программа не ждёт; в конце на ножке 0.
// Кнопки и включение 2,5 кГц, стойка ниже, 1,6 кГц: на слух понятно, что сработало
void beep() { tone(PIN_BEEP, 2500, 60); }
void beepStand() { tone(PIN_BEEP, 1625, 90); }

// ---------------------------------------------------------------- кнопки
bool stable[3], raw_[3], longSeen[3];
bool evShort[3], evLong[3];                 // события за этот проход
uint32_t tRaw[3], tDown[3];
uint16_t cnt[3];

void buttons() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < 3; i++) {
    evShort[i] = evLong[i] = false;
    bool r = digitalRead(BTN[i]) == LOW;
    if (r != raw_[i]) { raw_[i] = r; tRaw[i] = now; }
    if (r != stable[i] && now - tRaw[i] >= 25) {
      stable[i] = r;
      if (r) { tDown[i] = now; longSeen[i] = false; cnt[i]++; if (mode != M_BOOT) beep(); }
      else if (!longSeen[i]) evShort[i] = true;
    }
    if (stable[i] && !longSeen[i] && now - tDown[i] >= 1000) { longSeen[i] = true; evLong[i] = true; if (i == MID) beep(); }
  }
}

// ---------------------------------------------------------------- вентилятор
// ШИМ выдаёт железо: I2S сам по кругу гонит один и тот же буфер из памяти на GPIO3.
// 20 Мбит/с, бит 0,05 мкс, период 4096 бит = 204,8 мкс (4,9 кГц). Процессор занят только при смене ступени
const int FAN_WORDS = 128, FAN_PERIODS = 2;
uint32_t fanBuf[FAN_WORDS * FAN_PERIODS];
struct FanDma { uint32_t ctrl; uint32_t *buf; FanDma *next; } fanDma;
// Напряжение на вентиляторе по ступеням, сотые вольта, как у родной платы (P1: 3 и 8)
const uint16_t FAN_CV[11] = { 0, 635, 710, 790, 865, 940, 1020, 1095, 1170, 1250, 1325 };
// Длина импульса, биты по 0,05 мкс. Заводские значения сняты с этого фена 25.12.2026
// по тестеру при 15 В, подогнать заново: сервис -> Вентилятор
uint16_t fanTab[11] = { 0, 29, 32, 35, 38, 43, 51, 61, 76, 99, 144 };
const int FAN_MAX = 400;                    // 20 мкс
// Каждый пуск, при любой ступени: за 2 с разгон до ступени 10, потом переход на нужную.
// Так вентилятор стронется, даже если он холодный или в пыли. Разгон плавный, потому что
// параллельно стоит 470 мкФ: пустой он почти короткое замыкание. Импульс растёт от 0,05 мкс
// по квадрату времени. Нагрев разрешён только после разгона, см. fanReady
const uint32_t FAN_RAMP = 2000;
int fanNow = -1;                            // длина импульса сейчас, биты; -1 = ещё не настроен
uint32_t tFan = 0, tFanOn = 0;              // последний шаг и начало разгона

void fanFill(int bits) {
  for (int i = 0; i < FAN_WORDS * FAN_PERIODS; i++) {
    int n = bits - (i % FAN_WORDS) * 32;    // старший бит слова выходит первым
    fanBuf[i] = n >= 32 ? 0xFFFFFFFF : n > 0 ? 0xFFFFFFFF << (32 - n) : 0;
  }
}

// Настройка I2S и DMA как в ядре ESP8266, но без прерываний и без ножек BCK и WS:
// там у нас кнопка Up и GPIO15
void fanStart() {
  uint32_t len = sizeof(fanBuf);
  fanDma.ctrl = len | (len << 12) | (1UL << 30) | (1UL << 31);   // размер, длина, eof, owner
  fanDma.buf = fanBuf;
  fanDma.next = &fanDma;                    // буфер замкнут сам на себя

  ETS_SLC_INTR_DISABLE();
  SLCC0 |= SLCRXLR | SLCTXLR;
  SLCC0 &= ~(SLCRXLR | SLCTXLR);
  SLCIC = 0xFFFFFFFF;
  SLCIE = 0;
  SLCC0 &= ~(SLCMM << SLCM);
  SLCC0 |= (1 << SLCM);
  SLCRXDC |= SLCBINR | SLCBTNR;
  SLCRXDC &= ~(SLCBRXFE | SLCBRXEM | SLCBRXFM);
  SLCTXL &= ~(SLCTXLAM << SLCTXLA);
  SLCRXL &= ~(SLCRXLAM << SLCRXLA);
  uint32_t addr = (uint32_t)(uintptr_t)&fanDma;
  SLCTXL |= addr << SLCTXLA;                  // не используется, но адрес обязателен
  SLCRXL |= addr << SLCRXLA;
  SLCTXL |= SLCTXLS;
  SLCRXL |= SLCRXLS;

  I2S_CLK_ENABLE();
  I2SIC = 0x3F;
  I2SIE = 0;
  I2SC &= ~(I2SRST);
  I2SC |= I2SRST;
  I2SC &= ~(I2SRST);
  I2SFC &= ~(I2SDE | (I2STXFMM << I2STXFM) | (I2SRXFMM << I2SRXFM));
  I2SFC |= I2SDE;
  I2SCC &= ~((I2STXCMM << I2STXCM) | (I2SRXCMM << I2SRXCM));
  i2s_set_dividers(4, 2);                   // 160 МГц / 4 / 2 = 20 МГц
  I2SC |= I2STXS;
}

// Вызывать на каждом проходе loop: ведёт длину импульса к want (биты), 0 = стоп
void fanRun(int want) {
  if (want == 0 && fanNow == 0) return;
  if (want == 0) {                          // стоп сразу: ножка снова обычная и в нуле
    digitalWrite(PIN_FAN, LOW);
    pinMode(PIN_FAN, OUTPUT);
    fanFill(0);
    fanNow = 0;
    return;
  }
  if (fanNow <= 0) {                        // пуск всегда с самого короткого импульса
    static bool started = false;
    fanNow = 1;
    fanFill(fanNow);
    if (!started) { fanStart(); started = true; }
    pinMode(PIN_FAN, FUNCTION_1);           // выход данных I2S
    tFan = tFanOn = millis();
    return;
  }
  uint32_t t = millis() - tFanOn;
  int bits;
  if (t < FAN_RAMP) bits = 1 + (max((int)fanTab[10], want) - 1) * (t * t / 1000) / (FAN_RAMP * FAN_RAMP / 1000);
  else {                                    // уже крутится: прибавляем плавно, убавляем сразу
    if (want > fanNow && millis() - tFan < 10) return;
    tFan = millis();
    bits = want > fanNow + 2 ? fanNow + 2 : want;
  }
  if (bits == fanNow) return;
  fanNow = bits;
  fanFill(fanNow);
}

// Вентилятор разогнан, можно греть
bool fanReady() { return fanNow > 0 && millis() - tFanOn >= FAN_RAMP; }

// ---------------------------------------------------------------- стойка
// Геркон на GND: 0 = на стойке, 1 = в руке. Подтяжка 47 кОм на 3,3 В снаружи
bool inHand = false;

// true, когда состояние сменилось и продержалось 50 мс
bool standChanged() {
  static uint32_t t = 0;
  if ((digitalRead(PIN_STAND) == HIGH) == inHand) { t = millis(); return false; }
  if (millis() - t < 50) return false;
  inHand = !inHand;
  return true;
}

// Показать сообщение и перезапустить фен: через ms, а при ms = 0 по кнопке
void msgRestart(const char *a, const char *b, const char *c, uint32_t ms) {
  msg3(a, b, c);
  msgMs = ms;
  go(M_MSG);
}

void msgLoop() {
  if (msgMs ? millis() - tMode >= msgMs : evShort[DN] || evShort[MID] || evShort[UP]) go(M_RESTART);
}

// Перезапуск только с отпущенными кнопками: иначе ESP уйдёт в режим прошивки
void restartLoop() {
  // Ждём, пока отпустят Up и Down: с нажатыми модуль не загрузится. Setup держать можно
  if (digitalRead(BTN[DN]) == LOW || digitalRead(BTN[UP]) == LOW) tMode = millis();
  if (millis() - tMode < 300) return;
  ESP.restart();
  go(M_HALT);
}

void fail(const char *why, const char *more) {
  Serial.printf_P(PSTR("Ошибка: %s %s\n"), why, more);
  msgRestart("ОШИБКА", why, more, 0);
}

// ---------------------------------------------------------------- сохранённые сети
struct Cfg { uint32_t magic; char ssid[3][33]; char pass[3][65]; uint32_t sum; } cfg;
const uint32_t MAGIC = 0x8858A001;

uint32_t cfgSum() {
  const uint8_t *p = (const uint8_t *)&cfg;
  uint32_t s = 5381;
  for (size_t i = 0; i < offsetof(Cfg, sum); i++) s = s * 33 + p[i];
  return s;
}

void cfgLoad() {
  EEPROM.begin(512);
  EEPROM.get(0, cfg);
  if (cfg.magic != MAGIC || cfg.sum != cfgSum()) { memset(&cfg, 0, sizeof(cfg)); cfg.magic = MAGIC; }
}

bool cfgSave() { cfg.sum = cfgSum(); EEPROM.put(0, cfg); return EEPROM.commit(); }

uint8_t nets() { uint8_t n = 0; while (n < 3 && cfg.ssid[n][0]) n++; return n; }

// ---------------------------------------------------------------- проверка своей прошивки
uint8_t markPos;
bool markOk;

void markScan(const uint8_t *p, size_t n) {
  const uint8_t len = sizeof(MARK) - 1;
  for (size_t i = 0; i < n && !markOk; i++) {
    if (p[i] == pgm_read_byte(&MARK[markPos])) markPos++;
    else markPos = p[i] == pgm_read_byte(&MARK[0]) ? 1 : 0;
    if (markPos == len) markOk = true;
  }
}

uint32_t otaSpace() { return (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000; }

// ---------------------------------------------------------------- настройки (меняются с телефона)
enum { P_TMAX, P_LIMT, P_LIMF, P_COOLT, P_COOLH, P_SLEEP, P_LONG, P_KP, P_KI, P_KD, P_N };
struct PDef { uint16_t def, lo, hi; };
const PDef PDEF[P_N] = {
  { 450, 300, 450 },                        // максимум температуры
  { 300, 200, 350 },                        // с какой температуры обдув ограничен снизу
  { 5, 3, 10 },                             // и какой ступенью
  { 80, 45, 100 }, { 5, 2, 10 },             // остывание и гистерезис
  { 3, 1, 15 }, { 3, 2, 10 },               // сон и сигнал долгого остывания, минуты
  { 40, 5, 500 },                           // P: 0,01 % мощности на градус
  { 40, 0, 1000 },                          // I: 0,001 % на градус в секунду
  { 40, 0, 1000 }                           // D: 0,01 % на градус/с
};
uint16_t par[P_N];

// Память: 0 сети, 330 таблица вентилятора, 360 калибровка температуры, 384 настройки,
// 416 температура и обдув, 424 последняя ошибка. Каждый кусок со своей контрольной суммой
const int TCAL_AT = 360, PAR_AT = 384, SET_AT = 416, ERR_AT = 424;
static_assert(sizeof(Cfg) <= 320 && PAR_AT + P_N * 2 + 2 <= SET_AT, "EEPROM");

uint16_t sum16(const uint16_t *v, int n, uint16_t s) { while (n--) s = s * 31 + *v++; return s; }

void parDef() { for (int i = 0; i < P_N; i++) par[i] = PDEF[i].def; }

bool parOk(const uint16_t *v) {
  for (int i = 0; i < P_N; i++) if (v[i] < PDEF[i].lo || v[i] > PDEF[i].hi) return false;
  return true;
}

void parLoad() {
  uint16_t v[P_N + 1];
  EEPROM.get(PAR_AT, v);
  parDef();
  bool old1 = v[P_N] == sum16(v, P_N, 0x5A01), old2 = v[P_N] == sum16(v, P_N, 0x5A04);
  if ((!old1 && !old2 && v[P_N] != sum16(v, P_N, 0x5A05)) || !parOk(v)) return;
  if (old1 && v[P_COOLT] == 60) v[P_COOLT] = PDEF[P_COOLT].def;       // раньше остывали до 60
  if (old1 || old2) for (uint8_t i = P_KP; i <= P_KD; i++) v[i] = PDEF[i].def;   // новый ПИД, один раз
  memcpy(par, v, sizeof(par));
}

bool parSave() {
  uint16_t v[P_N + 1];
  memcpy(v, par, sizeof(par));
  v[P_N] = sum16(v, P_N, 0x5A05);
  EEPROM.put(PAR_AT, v);
  return EEPROM.commit();
}

// ---------------------------------------------------------------- заданные температура и обдув
int temp = 250;                             // 100..максимум
int fan = 1;                                // 1..10
int savedTemp = 0, savedFan = 0;            // что лежит во флеше
uint32_t tSet = 0;                          // последнее изменение

void setLoad() {
  uint16_t v[3];
  EEPROM.get(SET_AT, v);
  if (v[2] == sum16(v, 2, 0x5A02) && v[0] >= 100 && v[0] <= 450 && v[1] >= 1 && v[1] <= 10) {
    temp = v[0];
    fan = v[1];
  } else {                                  // запись тестовой прошивки 0.2
    uint8_t o[4];
    EEPROM.get(320, o);
    if (o[0] == 0xA5 && o[3] == (uint8_t)(o[0] ^ o[1] ^ o[2] ^ 0x3C) && o[1] >= 20 && o[1] <= 90 && o[2] >= 1 && o[2] <= 10) {
      temp = o[1] * 5;
      fan = o[2];
    }
  }
  if (temp > par[P_TMAX]) temp = par[P_TMAX];
  savedTemp = temp;
  savedFan = fan;
}

void setSave() {
  if (temp == savedTemp && fan == savedFan) return;
  uint16_t v[3] = { (uint16_t)temp, (uint16_t)fan, 0 };
  v[2] = sum16(v, 2, 0x5A02);
  EEPROM.put(SET_AT, v);
  if (EEPROM.commit()) { savedTemp = temp; savedFan = fan; }
  else tSet = millis();                     // не записалось: повторим через 2 с
}

// ---------------------------------------------------------------- термопара
// Усилитель даёт 0 В при 25 градусах и растёт почти прямо. Четыре точки калибровки:
// напряжение (0,1 мВ) и настоящая температура. Заводские: 1,65 мВ на градус
const uint16_t TCAL_DEF[8] = { 1238, 2888, 4538, 6188, 100, 200, 300, 400 };
uint16_t tcal[8];
bool tcalOwn = false;                       // своя калибровка, не заводская
int tcMv = 0;                               // 0,1 мВ
float tcT = 25;                             // градусы, быстрый замер: для ПИД и защит
float tcShow = 25;                          // среднее примерно за 1,5 с: для экрана и сигнала готовности
float tcRate = 0;                           // как быстро меняется, °C/с, сглажено
bool tcReady = false;                       // первое измерение есть
bool tcNew = false;                         // свежее измерение на этом проходе
const int TC_BREAK = 9500;                  // 0,95 В: обрыв (усилитель даёт 1,16 В)
const int TC_HOT = 9000;                    // 0,9 В: перегрев при любой калибровке
const int T_ALARM = 500;

bool tcalOk(const uint16_t *v) {            // точки растут, наклон похож на термопару
  int m = 0, t = 25;
  for (int i = 0; i < 4; i++) {
    int dm = v[i] - m, dt = v[i + 4] - t;
    if (dt < 30 || dm < dt * 8 || dm > dt * 40) return false;
    m = v[i];
    t = v[i + 4];
  }
  return true;
}

void tcalLoad() {
  uint16_t v[9];
  EEPROM.get(TCAL_AT, v);
  tcalOwn = v[8] == sum16(v, 8, 0x5A03) && tcalOk(v);
  memcpy(tcal, tcalOwn ? v : TCAL_DEF, sizeof(tcal));
}

bool tcalSave(const uint16_t *n) {          // nullptr: вернуть заводскую
  uint16_t v[9];
  memcpy(v, n ? n : TCAL_DEF, 16);
  v[8] = n ? sum16(v, 8, 0x5A03) : 0;
  if (v[8] == sum16(v, 8, 0x5A03) && !n) v[8] = 1;
  EEPROM.put(TCAL_AT, v);
  if (!EEPROM.commit()) return false;
  tcalLoad();
  return true;
}

float tcCalc(int mv) {
  int m0 = 0, t0 = 25, i = 0;
  while (i < 3 && mv > tcal[i]) { m0 = tcal[i]; t0 = tcal[i + 4]; i++; }
  return t0 + (float)(mv - m0) * (tcal[i + 4] - t0) / (tcal[i] - m0);
}

// 50 замеров через 2 мс = 100 мс, ровно пять периодов сети. При включённом Wi-Fi реже:
// частое чтение ADC мешает связи
void tcLoop() {
  static uint32_t t = 0, sum = 0;
  static uint8_t n = 0;
  bool slow = mode == M_PHONE || mode == M_GITHUB;
  uint8_t need = slow ? 10 : 50;
  tcNew = false;
  if (millis() - t < (slow ? 50u : 2u)) return;
  t = millis();
  sum += analogRead(A0);
  if (++n < need) return;
  tcMv = sum * 10000 / 1024 / n;
  tcT = tcCalc(tcMv);
  static bool first = true;
  float d = tcT - tcShow;
  tcShow = first ? tcT : tcShow + d * (fabsf(d) > 15 ? 0.5f : 0.07f);    // далеко: догоняем быстро
  static float lag = 25;
  lag = first ? tcT : lag + (tcShow - lag) * 0.03f;
  tcRate = (tcShow - lag) * 0.53f;
  first = false;
  sum = 0;
  n = 0;
  tcReady = tcNew = true;
}

// ---------------------------------------------------------------- ошибки
enum { E_NONE, E_BREAK, E_HOT, E_NOHEAT, E_STUCK, E_CLOCK };
const char *const ERR_TXT[] = { "нет", "обрыв термопары", "перегрев", "не греет", "греет сам, пробой", "сбой такта ESP" };
uint8_t err = E_NONE, lastErr = E_NONE;
bool errMute = false;
uint32_t tErr = 0;

void errSet(uint8_t e) {
  if (err == e) return;
  err = e;
  errMute = false;
  tErr = millis();
  if (lastErr != e) {
    lastErr = e;
    uint8_t v[2] = { e, (uint8_t)~e };
    EEPROM.put(ERR_AT, v);
    EEPROM.commit();
  }
}

void errLoad() {
  uint8_t v[2];
  EEPROM.get(ERR_AT, v);
  if (v[1] == (uint8_t)~v[0] && v[0] <= E_CLOCK) lastErr = v[0];
}

// ---------------------------------------------------------------- нагрев
// ПИД считает мощность 0-100 % каждые 100 мс. Мощность раздаётся целыми периодами сети
// по 20 мс, включённые распределены равномерно; в нуле переключает сама оптопара
bool heating = false;                       // нагрев разрешён логикой
int heatSet = 0;                            // к какой температуре идём
float duty = 0, pidI = 0, pidD = 0, pidT = 25;
float pidRef = 25;                          // к этой температуре ПИД идёт сейчас
const float PID_RAMP = 40;                  // цель поднимается не быстрее, °C/с: меньше перебег
float openDuty = -1;                        // тест ПИД: постоянная мощность вместо регулятора
volatile uint32_t tAlive = 0;               // когда loop проходил последний раз
uint32_t tHeatOff = 0, tWin = 0;
float tMin = 999, winT = 25;
Ticker heatGuard;

// Страховка: loop встал дольше 0,3 с, нагрев снимается отсюда. Если не поможет и это,
// сторожевой таймер ESP перезапустит модуль, а R7 удержит оптопару выключенной
void heatGuardCb() { if (millis() - tAlive > 300) digitalWrite(PIN_HEAT, LOW); }

void heatStart(int t) {
  heatSet = t;
  if (heating) return;
  heating = true;
  duty = pidI = pidD = 0;
  pidT = pidRef = winT = tcT;
  tWin = millis();
}

void heatStop() {
  digitalWrite(PIN_HEAT, LOW);
  if (heating) { tHeatOff = millis(); tMin = tcT; }
  heating = false;
  duty = 0;
}

const float PID_DOWN = 4;                   // выше цели интеграл сбрасываем во столько раз быстрее

void pidStep(float dt) {
  pidRef = pidRef + PID_RAMP * dt < heatSet ? pidRef + PID_RAMP * dt : heatSet;
  float e = pidRef - tcT;
  float d = (tcT - pidT) / dt;
  pidT = tcT;
  pidD += (d - pidD) * 0.25f;               // производная сглажена, иначе шумит
  float p = par[P_KP] * 0.01f * e - par[P_KD] * 0.01f * pidD + (pidRef - 25) * 0.058f;
  float out = p + pidI;
  // Интеграл копим рядом с целью и только если выход не упёрся в предел
  if (fabsf(e) < 60 && !(out > 100 && e > 0) && !(out < 0 && e < 0)) {
    float k = par[P_KI] * 0.001f * dt, above = tcShow - pidRef;
    // Выше цели. По среднему, чтобы шум не включал: зависли, значит, сбрасываем быстрее,
    // а если уже быстро остывает (цель убавили), интеграл не трогаем, иначе провалимся ниже
    if (e < 0 && tcRate < -0.7f) k = 0;
    else if (e < 0 && above > 1.5f && above < 20 && tcRate > -0.4f) k *= PID_DOWN;
    pidI += k * e;
  }
  if (pidI > 80) pidI = 80;
  if (pidI < -30) pidI = -30;
  out = p + pidI;
  duty = out < 0 ? 0 : out > 100 ? 100 : out;
}

// Проверки после каждого измерения
void heatChecks() {
  if (tcMv >= TC_BREAK) { errSet(E_BREAK); return; }
  if (tcT > T_ALARM || tcMv > TC_HOT) { errSet(E_HOT); return; }
  if (heating) {                            // полная мощность 15 с, а температура стоит
    if (duty < 90 || tcT >= 150 || heatSet - tcT < 30) { tWin = millis(); winT = tcT; }
    else if (millis() - tWin > 15000) {
      if (tcT - winT < 10) errSet(E_NOHEAT);
      tWin = millis();
      winT = tcT;
    }
  } else {                                  // нагрев снят, а температура растёт
    if (tcT < tMin) tMin = tcT;
    if (millis() - tHeatOff > 8000 && tcT > 120 && tcT > tMin + 40) errSet(E_STUCK);
  }
}

// Ножка нагрева. Вызывается на каждом проходе
void heatLoop() {
  static uint32_t tSlot = 0, tPid = 0;
  static float acc = 0;
  tAlive = millis();
  if (!heating || err || !fanReady() || WiFi.getMode() != WIFI_OFF) {
    digitalWrite(PIN_HEAT, LOW);
    duty = pidI = pidD = acc = 0;
    pidT = pidRef = winT = tcT;
    tWin = tPid = millis();
    return;
  }
  if (tcNew) {
    uint32_t dt = millis() - tPid;
    tPid = millis();
    if (dt > 0 && dt < 1000) pidStep(dt * 0.001f);
    if (openDuty >= 0) duty = openDuty > 100 ? 100 : openDuty;
  }
  if (millis() - tSlot < 20) return;
  tSlot = millis();
  acc += duty;
  if (acc >= 100) { acc -= 100; digitalWrite(PIN_HEAT, HIGH); }
  else digitalWrite(PIN_HEAT, LOW);
}

// ---------------------------------------------------------------- остывание
bool blow = false;                          // продувка идёт
bool longMute = false;                      // сигнал долгого остывания заглушён кнопкой
uint32_t tBlow = 0, tIdle = 0;              // начало продувки; когда всё успокоилось
float blowT = 0;                            // с какой температуры остываем

void blowStart() { if (blow) return; blow = true; longMute = false; tBlow = millis(); blowT = tcT; }

// Дует до «остывать до» минус гистерезис, снова включается выше плюс гистерезис
void coolLoop() {
  if (heating) { blow = false; return; }
  if (!tcReady) return;
  int lo = par[P_COOLT] - par[P_COOLH], hi = par[P_COOLT] + par[P_COOLH];
  if (err == E_BREAK) {                     // температуры не знаем: просто дуем 3 минуты
    if (millis() - tErr < 180000) blowStart();
    else blow = false;
    return;
  }
  if (tcT > hi) blowStart();
  else if (blow && tcT < lo) { blow = false; tIdle = millis(); }
  if (tcT > blowT) blowT = tcT;
}

bool longCool() { return blow && millis() - tBlow > par[P_LONG] * 60000UL; }

int fanMinNow() { return temp >= par[P_LIMT] || tcT >= par[P_LIMT] ? par[P_LIMF] : 1; }
int fanWork() { return fan > fanMinNow() ? fan : fanMinNow(); }

// ---------------------------------------------------------------- контроль такта
// Счётчик RTC идёт от отдельного генератора. Если отношение уплыло, слетела настройка
// тактового генератора (80 -> 52 МГц): все времена врут, нужен перезапуск
bool clockBad() {
  static uint32_t t = 0, r = 0, base = 0;
  static uint8_t n = 0;
  uint32_t now = millis();
  if (now - t < 1000) return false;
  uint32_t rn = READ_PERI_REG(0x6000071C), dt = now - t, k = (uint64_t)(rn - r) * 1000 / dt;
  bool first = t == 0 || dt > 1500;
  t = now;
  r = rn;
  if (first) return false;
  if (n < 4) { base += k / 4; n++; return false; }
  return k > base / 4 * 5 || k < base / 4 * 3;
}

// ---------------------------------------------------------------- режим «Телефон»
ESP8266WebServer server(80);
uint8_t addState = 0;                       // 0 нет, 1 подключаюсь, 2 готово, 3 пароль, 4 не вышло
uint32_t addT = 0;
bool addStart = false;
char addS[33], addP[65];
String upErr;
uint32_t upTotal = 0;
int upPct = -1;
bool upOk = false, upBusy = false;

String jsonStr(const String &s) {
  String o = "\"";
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 32) o += ' ';
    else o += c;
  }
  return o + "\"";
}

void phoneScreen() { msg3("Wi-Fi: " AP_NAME, "пароль: " AP_PASS, "адрес: 192.168.4.1"); }

void hRoot() {
  server.sendHeader(F("Content-Encoding"), F("gzip"));
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send_P(200, PSTR("text/html"), (PGM_P)PAGE, sizeof(PAGE));
}

bool ftabSave();

String csv(const uint16_t *v, int n) {
  String o = "[";
  for (int i = 0; i < n; i++) { if (i) o += ','; o += String((int)v[i]); }
  return o + "]";
}

void hInfo() {
  uint16_t lim[P_N * 3];
  for (int i = 0; i < P_N; i++) { lim[i * 3] = PDEF[i].def; lim[i * 3 + 1] = PDEF[i].lo; lim[i * 3 + 2] = PDEF[i].hi; }
  String o = F("{\"v\":\"" FW_VER "\",\"b\":\"" __DATE__ "\",\"n\":[");
  for (uint8_t i = 0; i < nets(); i++) { if (i) o += ','; o += jsonStr(cfg.ssid[i]); }
  o += "],\"p\":" + csv(par, P_N) + ",\"lim\":" + csv(lim, P_N * 3) + ",\"f\":" + csv(fanTab + 1, 10);
  o += ",\"c\":" + csv(tcal, 8) + ",\"own\":" + String((int)tcalOwn) + ",\"e\":" + jsonStr(ERR_TXT[lastErr]) + "}";
  server.send(200, F("application/json"), o);
}

void hLive() {
  char t[96];
  snprintf(t, sizeof(t), "{\"t\":%d,\"m\":%d,\"h\":%d,\"f\":%d,\"b\":[%d,%d,%d]}", (int)(tcShow + 0.5f), tcMv, inHand, blow, stable[DN], stable[MID], stable[UP]);
  server.send(200, F("application/json"), t);
}

// Разобрать ровно n чисел через запятую
bool csvIn(const String &s, uint16_t *v, int n) {
  const char *p = s.c_str();
  for (int i = 0; i < n; i++) {
    char *e;
    long x = strtol(p, &e, 10);
    if (e == p || x < 0 || x > 65535 || *e != (i + 1 < n ? ',' : 0)) return false;
    v[i] = x;
    p = e + 1;
  }
  return true;
}

// p: настройки, f: ступени вентилятора, c: калибровка температуры. Сначала проверяем всё
void hSet() {
  uint16_t p[P_N], f[10], c[8];
  bool hp = server.hasArg("p"), hf = server.hasArg("f"), hc = server.hasArg("c");
  bool ok = hp || hf || hc;
  if (hp) ok = ok && csvIn(server.arg("p"), p, P_N) && parOk(p);
  if (hf) {
    ok = ok && csvIn(server.arg("f"), f, 10);
    for (int i = 0; ok && i < 10; i++) if (f[i] < 1 || f[i] > FAN_MAX) ok = false;
  }
  if (hc) ok = ok && csvIn(server.arg("c"), c, 8) && tcalOk(c);
  if (ok && hp) {
    memcpy(par, p, sizeof(par));
    ok = parSave();
    if (temp > par[P_TMAX]) temp = par[P_TMAX];
  }
  if (ok && hf) { memcpy(fanTab + 1, f, 20); ok = ftabSave(); }
  if (ok && hc) ok = tcalSave(c);
  server.send(200, F("application/json"), ok ? F("{\"s\":1}") : F("{\"s\":0}"));
}

// ПИД не трогаем: его настраивают и сбрасывают на самом фене
void hReset() { for (int i = 0; i < P_KP; i++) par[i] = PDEF[i].def; server.send(200, F("application/json"), parSave() ? F("{\"s\":1}") : F("{\"s\":0}")); }

void hBeep() { beep(); server.send(200, F("application/json"), F("{\"s\":1}")); }

void hScan() {
  int n = WiFi.scanComplete();
  if (addState == 1) { server.send(200, F("application/json"), F("{\"r\":0}")); return; }
  if (n >= 0 && server.hasArg("new")) { WiFi.scanDelete(); n = WIFI_SCAN_FAILED; }
  if (n < 0) {
    if (n == WIFI_SCAN_FAILED) WiFi.scanNetworks(true);
    server.send(200, F("application/json"), F("{\"r\":0}"));
    return;
  }
  String o = F("{\"r\":1,\"l\":[");
  for (int i = 0; i < n && i < 25; i++) {
    if (i) o += ',';
    o += "{\"s\":" + jsonStr(WiFi.SSID(i)) + ",\"p\":" + String(WiFi.RSSI(i)) + "}";
  }
  server.send(200, F("application/json"), o + "]}");
}

void hAdd() {
  String s = server.arg("s"), p = server.arg("p");
  bool known = false;
  for (uint8_t i = 0; i < nets(); i++) if (s == cfg.ssid[i]) known = true;
  const char *e = nullptr;
  if (!s.length() || s.length() > 32 || p.length() > 64) e = "Неверное имя или пароль";
  else if (!known && nets() == 3) e = "Уже 3 сети, удалите лишнюю";
  else if (addState == 1) e = "Уже подключаюсь, подождите";
  if (e) { server.send(200, F("application/json"), "{\"e\":" + jsonStr(e) + "}"); return; }
  strlcpy(addS, s.c_str(), sizeof(addS));
  strlcpy(addP, p.c_str(), sizeof(addP));
  addState = 1;
  addStart = true;
  addT = millis();
  server.send(200, F("application/json"), F("{\"s\":1}"));
}

void hSt() { server.send(200, F("application/json"), "{\"s\":" + String(addState) + "}"); }

void hDel() {
  uint8_t i = server.arg("i").toInt(), n = nets();
  if (server.hasArg("i") && i < n) {
    for (; i + 1 < n; i++) {
      memcpy(cfg.ssid[i], cfg.ssid[i + 1], 33);
      memcpy(cfg.pass[i], cfg.pass[i + 1], 65);
    }
    memset(cfg.ssid[n - 1], 0, 33);
    memset(cfg.pass[n - 1], 0, 65);
    cfgSave();
  }
  server.send(200, F("application/json"), F("{\"s\":1}"));
}

// Приём файла. Размер страница передаёт в имени: "412345.bin"
void hUpload() {
  HTTPUpload &u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    upErr = ""; upOk = false; upBusy = true; upPct = -1; markPos = 0; markOk = false;
    upTotal = u.filename.toInt();
    if (upTotal < 100000) upErr = F("Это не прошивка фена");
    else if (upTotal > otaSpace()) upErr = F("Файл слишком большой");
    else if (!Update.begin(upTotal, U_FLASH)) upErr = Update.getErrorString();
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (upErr.length()) return;
    markScan(u.buf, u.currentSize);
    if (Update.write(u.buf, u.currentSize) != u.currentSize) { upErr = Update.getErrorString(); return; }
    int p = (uint64_t)Update.progress() * 100 / upTotal;
    if (p > 100) p = 100;
    if (p / 2 != upPct / 2 || upPct < 0) { upPct = p; bar("Загрузка", p); }
  } else if (u.status == UPLOAD_FILE_END) {
    if (!upErr.length()) {
      if (u.totalSize != upTotal) upErr = F("Файл пришёл не полностью");
      else if (!markOk) upErr = F("Это не прошивка фена");
      else if (!Update.end()) upErr = Update.getErrorString();
      else upOk = true;
    }
    upBusy = false;
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    upErr = F("Связь оборвалась");
    upBusy = false;
  }
}

void hUpdated() {
  if (upOk) {
    server.send(200, F("text/plain; charset=utf-8"), F("Готово, фен перезапускается. Если нужно, подключитесь к нему снова."));
    msgRestart("ГОТОВО", "записываю новую", "НЕ ВЫКЛЮЧАТЬ", 1000);
    return;
  }
  if (!upErr.length()) upErr = F("Файл не получен");
  server.send(500, F("text/plain; charset=utf-8"), upErr + F(". Старая версия осталась. Перезапускаю фен."));
  msgRestart("НЕ ОБНОВИЛОСЬ", upErr.c_str(), "старая осталась", 3500);
}

void phoneStart() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_AP_STA);
  if (!WiFi.softAP(AP_NAME, AP_PASS)) { fail("точка доступа", "не запустилась"); return; }
  server.on("/", HTTP_GET, hRoot);
  server.on("/info", HTTP_GET, hInfo);
  server.on("/scan", HTTP_GET, hScan);
  server.on("/st", HTTP_GET, hSt);
  server.on("/live", HTTP_GET, hLive);
  server.on("/set", HTTP_POST, hSet);
  server.on("/reset", HTTP_POST, hReset);
  server.on("/beep", HTTP_POST, hBeep);
  server.on("/add", HTTP_POST, hAdd);
  server.on("/del", HTTP_POST, hDel);
  server.on("/update", HTTP_POST, hUpdated, hUpload);
  server.onNotFound([]() { server.send(404, F("text/plain"), F("404")); });
  server.begin();
  phoneScreen();
  go(M_PHONE);
  Serial.printf_P(PSTR("Режим «Телефон», свободно памяти %u\n"), ESP.getFreeHeap());
}

void phoneLoop() {
  server.handleClient();
  if (mode != M_PHONE) return;              // обновление закончилось
  if (evLong[MID]) { msg3("ВЫХОД", "отпустите кнопку", ""); go(M_RESTART); return; }
  if (upErr.length() && !upBusy) {          // загрузка сорвалась, ответить уже некому
    msgRestart("НЕ ОБНОВИЛОСЬ", upErr.c_str(), "старая осталась", 3500);
    return;
  }
  if (addState != 1) return;

  if (addStart) {
    if (millis() - addT < 400) return;      // даём ответу уйти на телефон
    addStart = false;
    WiFi.scanDelete();
    msg3("Подключаюсь", addS, "");
    WiFi.begin(addS, addP);
    addT = millis();
    return;
  }
  wl_status_t s = WiFi.status();
  if (s == WL_CONNECTED) {
    uint8_t i = 0, n = nets();
    while (i < n && strcmp(cfg.ssid[i], addS)) i++;
    if (i < 3) {
      memcpy(cfg.ssid[i], addS, 33);
      memcpy(cfg.pass[i], addP, 65);
    }
    addState = i < 3 && cfgSave() ? 2 : 4;
  } else if (s == WL_WRONG_PASSWORD) addState = 3;
  else if (millis() - addT > 20000) addState = 4;
  if (addState != 1) { WiFi.disconnect(false); phoneScreen(); }
}

// ---------------------------------------------------------------- режим «GitHub»
enum { G_JOIN, G_WAIT, G_CHECK, G_ASK, G_OPEN, G_LOAD };
uint8_t ghStep, ghNet;
uint32_t ghT;                               // начало ожидания
WiFiClientSecure *ghCl = nullptr;
HTTPClient *ghHttp = nullptr;
char ghVer[12], ghMd5[40], line[48];
unsigned ghSize;
uint32_t ghGot, heapMin;
int ghPct;
uint8_t dl[1024];

void githubStart() {
  if (!nets()) { fail("нет сохранённых сетей", "добавьте с телефона"); return; }
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  ghNet = 0;
  ghStep = G_JOIN;
  go(M_GITHUB);
}

// Спросить version.txt. Само соединение с GitHub ведёт библиотека, оно занимает 1-3 с
void ghCheck() {
  ghCl = new WiFiClientSecure;
  ghHttp = new HTTPClient;
  ghCl->setInsecure();                      // тест: сертификат не проверяется, файл сверяем по MD5
  if (ghCl->probeMaxFragmentLength("raw.githubusercontent.com", 443, 1024)) ghCl->setBufferSizes(1024, 1024);
  ghVer[0] = ghMd5[0] = 0;
  ghSize = 0;
  ghHttp->setTimeout(15000);
  if (!ghHttp->begin(*ghCl, F(GH_URL "version.txt"))) { fail("GitHub", "адрес не принят"); return; }
  int code = ghHttp->GET();
  heapMin = ESP.getFreeHeap();
  if (code == 200) sscanf(ghHttp->getString().c_str(), "%11s %39s %u", ghVer, ghMd5, &ghSize);
  ghHttp->end();
  Serial.printf_P(PSTR("version.txt: код %d, версия %s, размер %u, память %u\n"), code, ghVer, ghSize, heapMin);
  snprintf(line, sizeof(line), "код %d, память %u", code, heapMin);
  if (code == 404) { fail("на GitHub пока", "нет прошивки"); return; }
  if (code != 200) { fail("GitHub не ответил", line); return; }
  if (strlen(ghMd5) != 32 || ghSize < 100000) { fail("version.txt", "с ошибкой"); return; }
  if (ghSize > otaSpace()) { fail("не хватает", "места"); return; }

  char a[40], b[40];
  snprintf(a, sizeof(a), "стоит %s, есть %s", FW_VER, ghVer);
  snprintf(b, sizeof(b), "память %u", heapMin);
  msg3(a, strcmp(ghVer, FW_VER) ? "Setup: обновить" : "Setup: ещё раз", b);
  ghStep = G_ASK;
}

void ghOpen() {
  if (!ghHttp->begin(*ghCl, F(GH_URL "fen.bin"))) { fail("GitHub", "адрес не принят"); return; }
  int code = ghHttp->GET();
  if (code != 200) { snprintf(line, sizeof(line), "код %d", code); fail("файл не отдали", line); return; }
  if (ghHttp->getSize() != (int)ghSize) { fail("размер файла", "не совпал"); return; }
  if (!Update.begin(ghSize, U_FLASH)) { fail("запись", Update.getErrorString().c_str()); return; }
  Update.setMD5(ghMd5);
  markPos = 0; markOk = false;
  ghGot = 0; ghPct = 0;
  ghT = millis();
  ghStep = G_LOAD;
}

// Один кусок файла за проход
void ghLoad() {
  WiFiClient *st = ghHttp->getStreamPtr();
  int n = st ? st->available() : 0;
  if (n <= 0) {
    if (!ghHttp->connected() || millis() - ghT > 15000) fail("связь оборвалась", "старая осталась");
    return;
  }
  if (n > (int)sizeof(dl)) n = sizeof(dl);
  if (n > (int)(ghSize - ghGot)) n = ghSize - ghGot;
  n = st->read(dl, n);
  if (n <= 0) return;
  ghT = millis();
  markScan(dl, n);
  if (Update.write(dl, n) != (size_t)n) { fail("запись", Update.getErrorString().c_str()); return; }
  ghGot += n;
  if (ESP.getFreeHeap() < heapMin) heapMin = ESP.getFreeHeap();
  int p = (uint64_t)ghGot * 100 / ghSize;
  if (p / 2 != ghPct / 2) { ghPct = p; bar("Загрузка", p); }
  if (ghGot < ghSize) return;

  if (!markOk) { fail("это не прошивка", "фена 8858"); return; }
  if (!Update.end()) { fail("проверка файла", Update.getErrorString().c_str()); return; }
  ghHttp->end();
  Serial.printf_P(PSTR("Загружено, минимум памяти %u\n"), heapMin);
  snprintf(line, sizeof(line), "память %u", heapMin);
  msgRestart("ГОТОВО, записываю", "НЕ ВЫКЛЮЧАТЬ", line, 2500);
}

void githubLoop() {
  switch (ghStep) {
    case G_JOIN:
      if (ghNet >= nets()) { fail("нет связи с Wi-Fi", "проверьте роутер"); return; }
      msg3("Подключаюсь", cfg.ssid[ghNet], "");
      WiFi.begin(cfg.ssid[ghNet], cfg.pass[ghNet]);
      ghT = millis();
      ghStep = G_WAIT;
      break;
    case G_WAIT:
      if (WiFi.status() == WL_CONNECTED) {
        msg3("Проверяю GitHub", cfg.ssid[ghNet], "");
        ghStep = G_CHECK;
      } else if (WiFi.status() == WL_WRONG_PASSWORD || millis() - ghT > 15000) {
        WiFi.disconnect(false);
        ghNet++;
        ghStep = G_JOIN;
      }
      break;
    case G_CHECK: ghCheck(); break;
    case G_ASK:
      if (evShort[MID]) { bar("Загрузка", 0); ghStep = G_OPEN; }
      else if (evShort[DN] || evShort[UP]) msgRestart("ОТМЕНА", "", "", 700);
      break;
    case G_OPEN: ghOpen(); break;
    case G_LOAD: ghLoad(); break;
  }
}

// ---------------------------------------------------------------- меню
const uint8_t MENU_N = 5;
void menuScreen(uint8_t sel) {              // пять пунктов, на экране три
  static const char *const it[MENU_N] = { "Телефон", "GitHub", "Вентилятор", "Температура", "Выход" };
  uint8_t top = sel > 2 ? sel - 2 : 0;
  clr();
  for (uint8_t i = 0; i < 3; i++) {
    if (top + i == sel) fill(0, i * 11, 76, 10, true);
    text(4, i * 11 - 1, it[top + i], top + i != sel, true);
  }
  put(80, -1, "СЕРВИС");
  put(98, 21, FW_VER);
  show();
}

// ---------------------------------------------------------------- настройка вентилятора
// Тестер между P1: 3 и P1: 8. Up/Down меняют импульс, Setup сохраняет и ведёт дальше,
// Setup 1 с: выйти, сделанное остаётся. Таблица лежит во флеше
const int FTAB_AT = 330;
int calLevel = 0, calBits = 0;

uint16_t ftabSum(const uint16_t *v) { uint16_t s = 0xF8A5; for (int i = 0; i < 10; i++) s = s * 31 + v[i]; return s; }

void ftabLoad() {
  uint16_t v[11];
  EEPROM.get(FTAB_AT, v);
  if (v[10] != ftabSum(v)) return;
  for (int i = 0; i < 10; i++) if (v[i] < 1 || v[i] > FAN_MAX) return;
  memcpy(fanTab + 1, v, 20);
}

bool ftabSave() {
  uint16_t v[11];
  memcpy(v, fanTab + 1, 20);
  v[10] = ftabSum(v);
  EEPROM.put(FTAB_AT, v);
  return EEPROM.commit();
}

void calScreen() {
  char t[32];
  clr();
  snprintf(t, sizeof(t), "Ступень %d из 10", calLevel);
  put(0, -1, t);
  snprintf(t, sizeof(t), "нужно %d.%02d В", FAN_CV[calLevel] / 100, FAN_CV[calLevel] % 100);
  put(0, 10, t);
  snprintf(t, sizeof(t), "импульс %d.%02d мкс", calBits / 20, calBits % 20 * 5);
  put(0, 20, t);
  show();
}

// Подменю «Вентилятор»: калибровка, просмотр, назад
uint8_t fmSel = 0, viewTop = 1;

void fmenuScreen() {
  static const char *const it[3] = { "Калибровка", "Просмотр", "Назад" };
  clr();
  for (uint8_t i = 0; i < 3; i++) {
    if (i == fmSel) fill(0, i * 11, 72, 10, true);
    text(4, i * 11 - 1, it[i], i != fmSel, true);
  }
  put(75, -1, "Вентил.");
  show();
}

void fmenuStart(uint8_t sel) { fmSel = sel; fmenuScreen(); go(M_FMENU); }

// Просмотр: по три ступени на экран, напряжение и длина импульса из памяти
void viewScreen() {
  char t[24];
  clr();
  for (uint8_t i = 0; i < 3 && viewTop + i <= 10; i++) {
    int k = viewTop + i, y = i * 10 - (i ? 0 : 1);
    snprintf(t, sizeof(t), "%d:", k);
    put(0, y, t);
    snprintf(t, sizeof(t), "%d.%02d В", FAN_CV[k] / 100, FAN_CV[k] % 100);
    put(18, y, t);
    snprintf(t, sizeof(t), "%d.%02d мкс", fanTab[k] / 20, fanTab[k] % 20 * 5);
    put(64, y, t);
  }
  show();
}

void viewStart() { viewTop = 1; viewScreen(); go(M_FVIEW); }

void viewLoop() {
  if (evShort[MID] || evLong[MID]) { fmenuStart(1); return; }
  if (evShort[DN]) viewTop = viewTop >= 8 ? 1 : viewTop > 5 ? 8 : viewTop + 3;
  else if (evShort[UP]) viewTop = viewTop <= 1 ? 8 : viewTop < 4 ? 1 : viewTop - 3;
  else return;
  viewScreen();
}

void calNext() {
  calLevel++;
  calBits = fanTab[calLevel];
  if (calLevel > 1 && calBits <= fanTab[calLevel - 1]) calBits = fanTab[calLevel - 1] + 1;
  if (calBits > FAN_MAX) calBits = FAN_MAX;
  calScreen();
}

void calStart() {
  WiFi.mode(WIFI_OFF);
  calLevel = 0;
  calNext();
  go(M_FAN);
}

void menuScreen(uint8_t sel);
extern uint8_t menuSel;

void fmenuLoop() {
  if (evShort[DN]) fmSel = (fmSel + 1) % 3;
  else if (evShort[UP]) fmSel = (fmSel + 2) % 3;
  else if (evShort[MID]) {
    if (fmSel == 0) calStart();
    else if (fmSel == 1) viewStart();
    else { menuScreen(menuSel); go(M_MENU); }
    return;
  } else return;
  fmenuScreen();
}

void calLoop() {
  static uint32_t rep = 0;
  if (evLong[MID]) { fmenuStart(0); return; }
  if (evShort[MID]) {
    fanTab[calLevel] = calBits;
    if (!ftabSave()) { fail("настройка", "не записалась"); return; }
    if (calLevel == 10) viewStart();        // готово: сразу показываем, что получилось
    else calNext();
    return;
  }
  static bool was[3];
  int d = 0;
  for (uint8_t i = 0; i < 3; i += 2) {      // DN = 0, UP = 2
    int dir = i == UP ? 1 : -1;
    if (stable[i] && !was[i]) { d = dir; rep = millis() + 500; }
    else if (stable[i] && (int32_t)(millis() - rep) >= 0) {
      d = dir * (1 + calBits / 25);         // удержание: быстрее, примерно по 4 %
      rep = millis() + 150;
    }
    was[i] = stable[i];
  }
  if (!d) return;
  calBits += d;
  if (calBits < 1) calBits = 1;
  if (calBits > FAN_MAX) calBits = FAN_MAX;
  calScreen();
}

// ---------------------------------------------------------------- калибровка температуры
// Фен в руке (или в держателе), термопара термометра у сопла. Греем на 100, 200, 300 и 400,
// ждём, пока установится, кнопками вводим показание термометра
uint8_t tmSel = 0, tcStep = 0;
bool tcAsk = false;                         // ждём ввода показания
int tcVal = 0;
uint32_t tStab = 0;
float tcAvg = 0;                            // среднее напряжение на точке
uint16_t tcPts[8];

void tmenuScreen() {
  static const char *const it[7] = { "Калибровка", "ПИД", "Тест ПИД", "Остывание", "Просмотр", "Заводская", "Назад" };
  uint8_t top = tmSel < 2 ? 0 : tmSel > 5 ? 4 : tmSel - 1;
  clr();
  for (uint8_t i = 0; i < 3; i++) {
    if (top + i == tmSel) fill(0, i * 11, 72, 10, true);
    text(4, i * 11 - 1, it[top + i], top + i != tmSel, true);
  }
  put(75, -1, "Темпер.");
  char t[12];
  snprintf(t, sizeof(t), "до %u°", par[P_COOLT]);
  put(75, 10, tmSel == 3 ? t : tcalOwn ? "своя" : "заводск.");
  show();
}

void tmenuStart(uint8_t sel) { tmSel = sel; heatStop(); tmenuScreen(); go(M_TMENU); }

void tviewScreen() {                        // две точки на строку
  char t[32];
  clr();
  for (uint8_t i = 0; i < 4; i++) {
    snprintf(t, sizeof(t), "%u° %u мВ", tcal[i + 4], (tcal[i] + 5) / 10);
    put(i % 2 * 64, i / 2 * 10, t);
  }
  put(0, 20, tcalOwn ? "своя калибровка" : "заводская калибровка");
  show();
}

void tcalScreen() {
  char t[40];
  clr();
  int goal = (tcStep + 1) * 100;
  if (!inHand) { msg3("КАЛИБРОВКА", "снимите фен", "со стойки"); return; }
  snprintf(t, sizeof(t), "Точка %d из 4: %d°", tcStep + 1, goal);
  put(0, -1, t);
  if (tcAsk) {
    snprintf(t, sizeof(t), "термометр: %d°", tcVal);
    put(0, 10, t);
    put(0, 20, "Up/Down, потом Setup");
  } else {
    snprintf(t, sizeof(t), "сейчас %d°", (int)(tcShow + 0.5f));
    put(0, 10, t);
    int left = 10 - (int)((millis() - tStab) / 1000);
    if (left < 10) { snprintf(t, sizeof(t), "ещё %d с", left); right(SW, 10, t); }
    put(0, 20, tcStep >= 2 && millis() / 2000 % 2 ? "Setup 1 с: закончить" : "Setup: взять сейчас");
  }
  show();
}

void tcalStart() {
  WiFi.mode(WIFI_OFF);
  inHand = digitalRead(PIN_STAND) == HIGH;
  tcStep = 0;
  tcAsk = false;
  tStab = millis();
  tcalScreen();
  go(M_TCAL);
}

void tcalAsk(int v) { tcAsk = true; tcVal = v; tone(PIN_BEEP, 2500, 300); tcalScreen(); }

// Снято от двух до четырёх точек: недостающие продолжаем по прямой
void tcalFinish() {
  heatStop();
  uint8_t n = tcStep;
  // Наклон, °C на 0,1 мВ: прямая по точкам вместе с холодной (0 мВ, 25 °C)
  float sx = 0, sy = 25, sxx = 0, sxy = 0;
  for (uint8_t i = 0; i < n; i++) {
    float x = tcPts[i], y = tcPts[i + 4];
    sx += x;
    sy += y;
    sxx += x * x;
    sxy += x * y;
  }
  float k = ((n + 1) * sxy - sx * sy) / ((n + 1) * sxx - sx * sx);
  for (uint8_t i = n; i < 4; i++) {
    tcPts[i] = tcPts[i - 1] + 1650;
    tcPts[i + 4] = lroundf(tcPts[n + 3] + (tcPts[i] - tcPts[n - 1]) * k);
  }
  if (!tcalOk(tcPts)) { msg3("НЕ ПОДХОДИТ", "точки не по порядку", "калибровка прежняя"); go(M_TVIEW); return; }
  if (!tcalSave(tcPts)) { fail("калибровка", "не записалась"); return; }
  tviewScreen();
  go(M_TVIEW);
}

void tcalLoop() {
  static uint32_t rep = 0, tScr = 0;
  static bool was[3];
  if (standChanged()) {
    beepStand();
    if (!inHand) { tmenuStart(0); return; } // поставили на стойку: калибровка прервана
    tStab = millis();
  }
  if (evLong[MID]) { if (tcStep >= 2) tcalFinish(); else tmenuStart(0); return; }
  if (err) { heatStop(); go(M_MAIN); return; }     // причину покажет основной экран
  if (!inHand) return;
  int goal = (tcStep + 1) * 100;
  if (tcReady) heatStart(goal);
  if (tcNew) {
    // Смотрим на среднее за ~4 с: сами качания отсчёт не сбивают
    if (fabsf(tcMv - tcAvg) > 500) tcAvg = tcMv;                    // разгон: догоняем сразу
    tcAvg += (tcMv - tcAvg) * 0.025f;
    if (!tcAsk) {
      if (!fanReady() || fabsf(tcCalc(tcAvg) - goal) > 6 || fabsf(tcT - goal) > 15) tStab = millis();
      else if (millis() - tStab > 10000) tcalAsk(goal);
    }
  }
  bool redraw = false;
  for (uint8_t i = 0; i < 3; i += 2) {      // DN = 0, UP = 2
    int dir = i == UP ? 1 : -1, d = 0;
    if (stable[i] && !was[i]) { d = dir; rep = millis() + 500; }
    else if (stable[i] && (int32_t)(millis() - rep) >= 0) { d = dir * 5; rep = millis() + 150; }
    was[i] = stable[i];
    if (d && tcAsk) {
      tcVal += d;
      if (tcVal < 40) tcVal = 40;
      if (tcVal > 550) tcVal = 550;
      redraw = true;
    }
  }
  if (evShort[MID] && !tcAsk) {             // не ждать: берём среднее за последние секунды
    if (fanReady() && tcAvg > (tcStep ? tcPts[tcStep - 1] + 300 : 300)) tcalAsk(lroundf(tcCalc(tcAvg)));
    else tone(PIN_BEEP, 1000, 60);
  } else if (evShort[MID]) {
    tcPts[tcStep] = tcAvg + 0.5f;
    tcPts[tcStep + 4] = tcVal;
    tcAsk = false;
    tStab = millis();
    if (++tcStep == 4) { tcalFinish(); return; }
    redraw = true;
  }
  if (redraw || millis() - tScr > 400) { tScr = millis(); tcalScreen(); }
}

// ---------------------------------------------------------------- настройка ПИД на ходу
// Фен в руке греет как в работе, на экране температура, мощность и перебег. Новые P, I, D
// действуют сразу, в память пишутся по долгому Setup. Рабочие температура и обдув не меняются
uint8_t pdSel = 0;                          // 0 температура, 1 обдув, 2 P, 3 I, 4 D
int pdT = 250, pdF = 5;
int8_t pdDir = 1;                           // с какой стороны идём к цели
bool pdHit = false;                         // цель уже достигнута
float pdOver = 0;                           // наибольшее отклонение после выхода на цель

int pidFanMin() { return pdT >= par[P_LIMT] || tcT >= par[P_LIMT] ? par[P_LIMF] : 1; }
int pidFan() { return pdF > pidFanMin() ? pdF : pidFanMin(); }

void pdReset() { pdDir = tcT > pdT ? -1 : 1; pdHit = false; pdOver = 0; }

// Поле экрана, выбранное подсвечено
int pidField(int x, int y, const char *s, bool sel) {
  int w = text(0, 0, s, true, false);
  if (sel) fill(x, y + 1, w + 4, 10, true);
  text(x + 2, y, s, !sel, true);
  return x + w + 4;
}

void pidScreen() {
  char t[32];
  clr();
  snprintf(t, sizeof(t), "%d°", pdT);
  pidField(0, -1, t, pdSel == 0);
  snprintf(t, sizeof(t), "сейчас %d°", (int)(tcShow + 0.5f));
  put(33, -1, t);
  snprintf(t, sizeof(t), "%d%%", (int)(duty + 0.5f));
  right(SW, -1, t);
  snprintf(t, sizeof(t), "обдув %d", pidFan());
  pidField(0, 10, t, pdSel == 1);
  if (!inHand) right(SW, 10, "снимите фен");
  else if (pdHit) {
    int o = lroundf(pdOver);
    snprintf(t, sizeof(t), o ? "перебег %+d°" : "перебег %d°", o);
    right(SW, 10, t);
  }
  snprintf(t, sizeof(t), "P %u,%02u", par[P_KP] / 100, par[P_KP] % 100);
  int x = pidField(0, 20, t, pdSel == 2);
  snprintf(t, sizeof(t), "I %u,%03u", par[P_KI] / 1000, par[P_KI] % 1000);
  x = pidField(x + 2, 20, t, pdSel == 3);
  snprintf(t, sizeof(t), "D %u,%02u", par[P_KD] / 100, par[P_KD] % 100);
  pidField(x + 2, 20, t, pdSel == 4);
  show();
}

void pidStart() {
  WiFi.mode(WIFI_OFF);
  inHand = digitalRead(PIN_STAND) == HIGH;
  pdSel = 0;
  pdT = temp;
  pdF = fan;
  pdReset();
  pidScreen();
  go(M_TPID);
}

void pidLoop() {
  static uint32_t rep = 0, tScr = 0;
  static bool was[3];
  if (err) { heatStop(); parLoad(); go(M_MAIN); return; }  // несохранённое не оставляем
  if (evLong[MID]) {
    heatStop();
    if (parSave()) tmenuStart(1);
    else fail("ПИД", "не записался");
    return;
  }
  bool redraw = false;
  if (standChanged()) { beepStand(); pdReset(); redraw = true; }
  if (inHand && tcReady) heatStart(pdT);
  else if (heating) { heatStop(); if (tcT >= par[P_COOLT] - par[P_COOLH]) blowStart(); }

  if (tcNew && heating) {
    float o = tcShow - pdT;
    if (o * pdDir >= -0.5f) pdHit = true;
    if (pdHit && fabsf(o) > fabsf(pdOver)) pdOver = o;     // наибольшее отклонение со знаком
  }

  if (evShort[MID]) { pdSel = (pdSel + 1) % 5; redraw = true; }
  bool both = stable[DN] && stable[UP];
  for (uint8_t i = 0; i < 3; i += 2) {
    int d = 0;
    bool fast = false;
    if (stable[i] && !was[i]) { d = i == UP ? 1 : -1; rep = millis() + 500; }
    else if (stable[i] && (int32_t)(millis() - rep) >= 0) { d = i == UP ? 1 : -1; fast = true; rep = millis() + 150; }
    was[i] = stable[i];
    if (!d || both) continue;
    redraw = true;
    if (pdSel == 0) {
      int old = pdT;
      if (fast) pdT = d > 0 ? pdT / 10 * 10 + 10 : (pdT + 9) / 10 * 10 - 10;
      else pdT += d * 5;
      if (pdT < 100) pdT = 100;
      if (pdT > par[P_TMAX]) pdT = par[P_TMAX];
      if (pdT != old) pdReset();
    } else if (pdSel == 1) {
      int f = pidFan() + d;
      if (f < pidFanMin()) { if (!fast) tone(PIN_BEEP, 1000, 60); }
      else pdF = f > 10 ? 10 : f;
    } else {
      uint8_t k = P_KP + pdSel - 2;
      int v = par[k] + d * (fast ? 20 : 5);
      if (v < PDEF[k].lo) v = PDEF[k].lo;
      if (v > PDEF[k].hi) v = PDEF[k].hi;
      if (par[k] != v) pdOver = 0;          // смотрим, что даст новое значение
      par[k] = v;
    }
  }
  if (redraw || millis() - tScr > 300) { tScr = millis(); pidScreen(); }
}

// ---------------------------------------------------------------- возврат заводских значений
uint8_t dfSel = 0;

void tdefScreen(const char *note) {
  static const char *const it[3] = { "Калибровку", "ПИД", "Назад" };
  clr();
  for (uint8_t i = 0; i < 3; i++) {
    if (i == dfSel) fill(0, i * 11, 72, 10, true);
    text(4, i * 11 - 1, it[i], i != dfSel, true);
  }
  put(75, -1, "Вернуть");
  put(75, 10, "заводск.");
  put(75, 20, note);
  show();
}

void tdefLoop() {
  const char *note = "";
  if (evShort[DN]) dfSel = (dfSel + 1) % 3;
  else if (evShort[UP]) dfSel = (dfSel + 2) % 3;
  else if (evShort[MID]) {
    if (dfSel == 2) { tmenuStart(5); return; }
    if (dfSel == 0) {
      if (!tcalSave(nullptr)) { fail("калибровка", "не записалась"); return; }
    } else {
      for (uint8_t i = P_KP; i <= P_KD; i++) par[i] = PDEF[i].def;
      if (!parSave()) { fail("ПИД", "не записался"); return; }
    }
    note = "готово";
  } else return;
  tdefScreen(note);
}

// ---------------------------------------------------------------- тест ПИД
// Фен сам греет до 300 на обдуве 5, минуту держит и записывает качания, потом при постоянной
// мощности добавляет 4 % и смотрит, насколько и как быстро выросла температура.
// Итог: четыре экрана для фотографии
const int PT_SET = 300, PT_N = 120, PT_STEP = 4;
uint8_t ptPh = 0, ptPage = 0;               // 0 ждём снятия, 1 разгон, 2 держим, 3 ровная мощность, 4 ступень, 5 итог
uint32_t ptT0 = 0, ptTs = 0;                // начало этапа, прошлая точка записи
int8_t ptDev[PT_N];                         // отклонение, 0,25°
uint8_t ptPow[PT_N];
int16_t ptCur[80];                          // кривая после ступени, 0,1°
int ptCnt = 0, ptCross = 0;
bool ptReach = false, ptStepOk = false;
float ptRise, ptOver, ptMin, ptMax, ptPwMin, ptPwMax, ptPwSum, ptNoise, ptPrev, ptPrev2, ptFan, ptCold, ptBase, ptK, ptTau, ptLag;
uint32_t ptNum, ptCr1, ptCr2;
int8_t ptSide;

void ptPhase(uint8_t p) { ptPh = p; ptT0 = ptTs = millis(); ptCnt = 0; }

void ptestScreen() {
  char t[48];
  clr();
  if (ptPh < 5) {
    static const char *const nm[5] = { "снимите фен", "разгон", "держу, смотрю", "ровная мощность", "добавил мощность" };
    snprintf(t, sizeof(t), "ТЕСТ ПИД %d/4", ptPh);
    put(0, -1, ptPh ? t : "ТЕСТ ПИД, 3 минуты");
    put(0, 10, nm[ptPh]);
    if (ptPh) {
      snprintf(t, sizeof(t), "%d°  %d%%", (int)(tcShow + 0.5f), (int)(duty + 0.5f));
      put(0, 20, t);
      snprintf(t, sizeof(t), "%u с", (unsigned)((millis() - ptT0) / 1000));
      right(SW, 20, t);
    } else put(0, 20, "300°, обдув 5");
  } else if (ptPage == 0) {
    snprintf(t, sizeof(t), "P%u.%02u I%u.%03u D%u.%02u", par[P_KP] / 100, par[P_KP] % 100, par[P_KI] / 1000, par[P_KI] % 1000, par[P_KD] / 100, par[P_KD] % 100);
    put(0, -1, t);
    if (ptReach) snprintf(t, sizeof(t), "разгон %d с  %+d°", (int)ptRise, (int)lroundf(ptOver));
    else snprintf(t, sizeof(t), "не дошёл: %d°", (int)tcT);
    put(0, 10, t);
    float per = ptCross > 1 ? (ptCr2 - ptCr1) * 0.002f / (ptCross - 1) : 0;
    if (ptReach) snprintf(t, sizeof(t), "%+.1f %+.1f  %.1f с", ptMin, ptMax, per);
    else t[0] = 0;
    put(0, 20, t);
    right(SW, -1, "1/4");
  } else if (ptPage == 1) {
    snprintf(t, sizeof(t), "M %d%%  %d-%d", ptNum ? (int)lroundf(ptPwSum / ptNum) : 0, (int)ptPwMin, (int)ptPwMax);
    put(0, -1, t);
    snprintf(t, sizeof(t), "шум %.2f  вент %+d°", ptNum ? sqrtf(ptNoise / ptNum) : 0.0f, (int)lroundf(ptFan));
    put(0, 10, t);
    if (ptStepOk) snprintf(t, sizeof(t), "K %.1f T %.1f L %.1f", ptK, ptTau, ptLag);
    else strcpy(t, "ступень не вышла");
    put(0, 20, t);
    right(SW, -1, "2/4");
  } else {                                  // графики за минуту, 0,5 с на точку
    for (int i = 0; i < PT_N; i += 4) px(i * 11 / 12, 16, true);
    int py = -1;
    for (int i = 0; i < ptCnt; i++) {
      int y = ptPage == 2 ? 16 - ptDev[i] / 2 : 31 - ptPow[i] * 31 / 100;    // 8° или 100 % на экран
      if (y < 0) y = 0;
      if (y > 31) y = 31;
      if (py < 0) py = y;
      for (int k = y < py ? y : py; k <= (y > py ? y : py); k++) px(i * 11 / 12, k, true);
      py = y;
    }
    fill(110, 0, 1, 32, true);
    for (int k = 0; k < 32; k += 8) px(112, k, true);
    text(112, 10, ptPage == 2 ? "t" : "M", true, true);
  }
  show();
}

void ptestStart() {
  WiFi.mode(WIFI_OFF);
  inHand = digitalRead(PIN_STAND) == HIGH;
  ptPage = 0;
  ptReach = ptStepOk = false;
  ptNum = 0;
  ptCross = ptSide = 0;
  ptOver = ptMin = ptMax = ptPwSum = ptPwMax = ptNoise = ptFan = 0;
  ptPwMin = 100;
  openDuty = -1;
  ptPhase(0);
  ptestScreen();
  go(M_PTEST);
}

void ptestDone() {
  heatStop();
  openDuty = -1;
  int keep = ptReach ? PT_N : 0;
  ptPhase(5);
  ptCnt = keep;
  tone(PIN_BEEP, 2500, 300);
  ptestScreen();
}

// По кривой после ступени: усиление, постоянная времени и задержка (точки 28 и 63 %)
void ptCalc() {
  if (ptCnt < 40) return;
  float end = 0;
  for (int i = ptCnt - 10; i < ptCnt; i++) end += ptCur[i] * 0.01f;
  float dT = end - ptBase, a = -1, b = -1;
  if (dT < 5) return;
  for (int i = 1; i < ptCnt; i++) {
    float y0 = i > 1 ? ptCur[i - 1] * 0.1f - ptBase : 0, y1 = ptCur[i] * 0.1f - ptBase;
    if (a < 0 && y1 >= dT * 0.283f) a = (i + (y1 > y0 ? (dT * 0.283f - y0) / (y1 - y0) : 1)) * 0.5f;
    if (b < 0 && y1 >= dT * 0.632f) { b = (i + (y1 > y0 ? (dT * 0.632f - y0) / (y1 - y0) : 1)) * 0.5f; break; }
  }
  if (a < 0 || b <= a) return;
  ptK = dT / PT_STEP;
  ptTau = 1.5f * (b - a);
  ptLag = b - ptTau;
  ptStepOk = true;
}

void ptestLoop() {
  static uint32_t tScr = 0;
  if (err) { heatStop(); openDuty = -1; go(M_MAIN); return; }
  if (evLong[MID] || (ptPh == 5 && evShort[MID])) { openDuty = -1; tmenuStart(2); return; }
  bool st = standChanged();
  if (st) beepStand();
  if (ptPh == 5) {
    if (evShort[DN]) ptPage = (ptPage + 1) % 4;
    else if (evShort[UP]) ptPage = (ptPage + 3) % 4;
    else return;
    ptestScreen();
    return;
  }
  if (!inHand) {
    if (st && ptPh) { openDuty = -1; tmenuStart(2); return; }      // поставили на стойку: тест прерван
    if (millis() - tScr > 400) { tScr = millis(); ptestScreen(); }
    return;
  }
  if (ptPh == 0) { ptCold = tcT; ptPhase(1); }
  if (tcReady) heatStart(PT_SET);
  uint32_t el = millis() - ptT0;
  bool tick = millis() - ptTs >= 500;
  if (tick) ptTs += 500;

  if (ptPh == 1) {
    if (!fanReady()) { ptFan = tcT - ptCold; ptTs = millis(); }     // сдвиг от вентилятора: нагрева ещё нет
    else if (!ptReach) {
      if (tcT >= PT_SET - 5) { ptReach = true; ptRise = (el - FAN_RAMP) * 0.001f; ptT0 = millis(); }
      else if (el > 120000) { ptestDone(); return; }
    } else {
      if (tcT - PT_SET > ptOver) ptOver = tcT - PT_SET;
      if (el > 40000) { ptPrev = ptPrev2 = tcT; ptMin = ptMax = tcT - PT_SET; ptPhase(2); }
    }
  } else if (ptPh == 2) {
    if (tcNew) {
      float e = tcT - PT_SET, n = tcT - 2 * ptPrev + ptPrev2;       // шум: излом между соседними замерами
      ptPrev2 = ptPrev;
      ptPrev = tcT;
      ptNoise += n * n / 6;
      ptNum++;
      ptPwSum += duty;
      if (e < ptMin) ptMin = e;
      if (e > ptMax) ptMax = e;
      if (duty < ptPwMin) ptPwMin = duty;
      if (duty > ptPwMax) ptPwMax = duty;
      int8_t s = e > 0.7f ? 1 : e < -0.7f ? -1 : ptSide;
      if (ptSide && s != ptSide) { if (!ptCross++) ptCr1 = millis(); ptCr2 = millis(); }
      ptSide = s;
    }
    if (tick && ptCnt < PT_N) {
      float d = (tcT - PT_SET) * 4;
      ptDev[ptCnt] = d > 127 ? 127 : d < -127 ? -127 : d;
      ptPow[ptCnt++] = duty;
    }
    if (ptCnt == PT_N) { ptPhase(3); openDuty = ptPwSum / ptNum; ptBase = 0; }
  } else if (ptPh == 3) {                   // 25 с ровной мощности, основа по последним 5 с
    if (tick && el > 20000 && ptCnt < 10) { ptBase += tcT * 0.1f; ptCnt++; }
    if (ptCnt == 10) { ptPhase(4); openDuty += PT_STEP; }
  } else if (ptPh == 4) {
    if (tick) ptCur[ptCnt++] = tcT * 10;
    if (ptCnt == 80 || tcT > 430) { ptCalc(); ptestDone(); return; }
  }
  if (ptPh == 3 && tcT > 400) { ptestDone(); return; }
  if (millis() - tScr > 400) { tScr = millis(); ptestScreen(); }
}

// ---------------------------------------------------------------- до какой температуры остывать
int clVal = 80, clHys = 5;
uint8_t clSel = 0;                          // 0 температура, 1 гистерезис

// Ниже 40 °C не останавливаем: в тёплой комнате ждать пришлось бы долго
int clHysMax() { int m = clVal - 40; return m < PDEF[P_COOLH].hi ? m : PDEF[P_COOLH].hi; }

void tcoolScreen() {
  char t[48];
  clr();
  snprintf(t, sizeof(t), "до %d°", clVal);
  int x = pidField(0, -1, t, clSel == 0);
  snprintf(t, sizeof(t), "гист. %d°", clHys);
  pidField(x + 4, -1, t, clSel == 1);
  snprintf(t, sizeof(t), "%d°", (int)(tcShow + 0.5f));
  right(SW, -1, t);
  snprintf(t, sizeof(t), "стоп %d, снова %d", clVal - clHys, clVal + clHys);
  put(2, 10, t);
  put(2, 20, "Setup 1 с: записать");
  show();
}

void tcoolStart() {
  clVal = par[P_COOLT];
  clHys = par[P_COOLH];
  if (clHys > clHysMax()) clHys = clHysMax();
  clSel = 0;
  tcoolScreen();
  go(M_TCOOL);
}

void tcoolLoop() {
  static uint32_t rep = 0, tScr = 0;
  static bool was[3];
  if (evLong[MID]) {
    int oldT = par[P_COOLT], oldH = par[P_COOLH];
    par[P_COOLT] = clVal;
    par[P_COOLH] = clHys;
    if ((clVal == oldT && clHys == oldH) || parSave()) tmenuStart(3);
    else { par[P_COOLT] = oldT; par[P_COOLH] = oldH; fail("остывание", "не записалось"); }
    return;
  }
  bool redraw = false;
  if (evShort[MID]) { clSel ^= 1; redraw = true; }
  for (uint8_t i = 0; i < 3; i += 2) {
    int d = 0;
    if (stable[i] && !was[i]) { d = 1; rep = millis() + 500; }
    else if (stable[i] && (int32_t)(millis() - rep) >= 0) { d = 1; rep = millis() + 200; }
    was[i] = stable[i];
    if (!d) continue;
    if (i == DN) d = -1;
    if (clSel == 0) {
      clVal += d * 5;
      if (clVal < PDEF[P_COOLT].lo) clVal = PDEF[P_COOLT].lo;
      if (clVal > PDEF[P_COOLT].hi) clVal = PDEF[P_COOLT].hi;
    } else clHys += d;
    if (clHys > clHysMax()) clHys = clHysMax();
    if (clHys < PDEF[P_COOLH].lo) clHys = PDEF[P_COOLH].lo;
    redraw = true;
  }
  if (redraw || millis() - tScr > 400) { tScr = millis(); tcoolScreen(); }
}

void tmenuLoop() {
  if (evShort[DN]) tmSel = (tmSel + 1) % 7;
  else if (evShort[UP]) tmSel = (tmSel + 6) % 7;
  else if (evShort[MID]) {
    if (tmSel == 0) { tcalStart(); return; }
    if (tmSel == 1) { pidStart(); return; }
    if (tmSel == 2) { ptestStart(); return; }
    if (tmSel == 3) { tcoolStart(); return; }
    if (tmSel == 4) { tviewScreen(); go(M_TVIEW); return; }
    if (tmSel == 5) { dfSel = 0; tdefScreen(""); go(M_TDEF); return; }
    menuScreen(menuSel);
    go(M_MENU);
    return;
  } else return;
  tmenuScreen();
}

uint8_t menuSel = 0;

void serviceStart() {
  if (((GPI >> 16) & 0xF) == 1) {           // после заливки по USB нужен ручной сброс
    msg3("После заливки по USB", "нажмите RST на плате", "и войдите снова");
    go(M_HALT);
    return;
  }
  msg3("СЕРВИС", "отпустите кнопку", "");
  go(M_RELEASE);
}

void menuLoop() {
  if (evShort[DN]) menuSel = (menuSel + 1) % MENU_N;
  else if (evShort[UP]) menuSel = (menuSel + MENU_N - 1) % MENU_N;
  else if (evShort[MID]) {
    if (menuSel == 0) phoneStart();
    else if (menuSel == 1) githubStart();
    else if (menuSel == 2) fmenuStart(0);
    else if (menuSel == 3) tmenuStart(0);
    else go(M_RESTART);
    return;
  } else return;
  menuScreen(menuSel);
}

// ---------------------------------------------------------------- основной экран
int countShown = 0;
const uint32_t SVC_AT = 64, SVC_KEY = 0x5E881CE5;
bool toService = false;                     // после перезагрузки сразу в сервис
bool on = true;                             // включён кнопкой Setup
bool waitStand = false;                     // включили в сеть, а фен не на стойке: сам не греет
bool asleep = false, swallow = false;       // экран погашен; нажатие, которым разбудили, не считаем
uint8_t edit = 0;                           // 1: меняем температуру, 2: обдув
uint32_t tEdit = 0, tDraw = 0;

// Крупная цифра 15x28 из отрезков
void segDigit(int x, char c) {
  static const uint8_t M[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
  uint8_t m = c == '-' ? 0x40 : M[c - '0'];
  if (m & 1) fill(x + 1, 2, 13, 4, true);
  if (m & 2) fill(x + 11, 3, 4, 13, true);
  if (m & 4) fill(x + 11, 16, 4, 13, true);
  if (m & 8) fill(x + 1, 26, 13, 4, true);
  if (m & 16) fill(x, 16, 4, 13, true);
  if (m & 32) fill(x, 3, 4, 13, true);
  if (m & 64) fill(x + 1, 14, 13, 4, true);
}

void bigTemp(int v, bool ok) {              // три цифры, градус и черта справа
  char t[8];
  if (ok) snprintf(t, sizeof(t), "%d", v < 0 ? 0 : v > 999 ? 999 : v);
  else strcpy(t, "---");
  int n = strlen(t);
  for (int i = 0; i < n; i++) segDigit((3 - n + i) * 18, t[i]);
  if (ok) frame(54, 2, 5, 5);
  fill(61, 0, 1, 32, true);
}

void heatBar(int x, int y, int w, int pct) { frame(x, y, w, 6); fill(x + 1, y + 1, (w - 2) * pct / 100, 4, true); }


void drawTitle(const char *s) { fill(63, 0, SW - 63, 12, true); center(63, SW - 63, 0, s, false); }

void drawMain() {
  static float shown = 25;
  char t[24];
  shown = tcShow;
  int now = shown + 0.5f;
  bool bad = tcMv >= TC_BREAK;
  clr();
  if (err) {
    bool inv = millis() / 500 & 1;
    if (inv) fill(0, 0, SW, 17, true);
    center(0, SW, 3, err == E_STUCK ? "ВЫНЬТЕ ВИЛКУ!" : "НАГРЕВ ВЫКЛ", !inv);
    center(0, SW, 19, ERR_TXT[err], true);
  } else if (edit == 2) {
    int f = fanWork();
    put(0, -1, "ОБДУВ");
    if (fan < f) put(38, -1, "мин.");
    snprintf(t, sizeof(t), "%d / 10", f);
    right(SW, -1, t);
    for (int i = 0; i < 10; i++) if (i < f) fill(i * 12, 17, 10, 14, true); else frame(i * 12, 17, 10, 14);
  } else if (edit == 1) {
    bigTemp(temp, true);
    drawTitle("ЗАДАТЬ");
    snprintf(t, sizeof(t), "сейчас %d", now);
    put(65, 17, t);
  } else if (heating) {
    bigTemp(now, true);
    snprintf(t, sizeof(t), "%d°", temp);
    fill(65, 2, 2, 7, true); fill(67, 3, 1, 5, true); fill(68, 4, 1, 3, true); px(69, 5, true);
    right(116, -1, t);
    heatBar(66, 12, 49, duty + 0.5f);
    int f = fanWork();
    for (int i = 0; i < 10; i++) { int h = i < f ? 2 + i * 7 / 9 : 1; fill(66 + i * 5, 31 - h, 4, h, true); }
  } else if (blow) {
    bigTemp(now, !bad);
    drawTitle(longCool() && (millis() / 1000 & 1) ? "ДОЛГО" : "ОСТЫВАЕТ");
    snprintf(t, sizeof(t), "до %d°", par[P_COOLT]);
    put(65, 12, t);
    int lo = par[P_COOLT] - par[P_COOLH];
    int p = blowT > lo + 1 ? (blowT - tcT) * 100 / (blowT - lo) : 100;
    heatBar(65, 25, 53, p < 0 ? 0 : p > 100 ? 100 : p);
  } else if (!on) {
    big(0, -3, "ВЫКЛ");
    put(0, 20, "Setup 1 с: включить");
    snprintf(t, sizeof(t), "%d°", now);
    right(SW, 3, t);
  } else if (inHand) {
    put(0, -1, "ФЕН НЕ НА СТОЙКЕ");
    put(0, 10, "поставьте на стойку");
    put(0, 20, "или Setup: греть");
  } else {
    big(0, -3, "ГОТОВ");
    snprintf(t, sizeof(t), "сейчас %d°", now);
    put(0, 20, t);
    fill(57, 0, 1, 32, true);
    put(59, 2, "цель");
    snprintf(t, sizeof(t), "%d°", temp);
    bigRight(SW, -6, t);
    put(59, 19, "обдув");
    snprintf(t, sizeof(t), "%d", fanWork());
    bigRight(SW, 11, t);
  }
  show();
  tDraw = millis();
}

void screenOn(bool v) { uint8_t c = v ? 0xAF : 0xAE; oledCmd(&c, 1); }

void wake() {
  tIdle = millis();
  if (!asleep) return;
  asleep = false;
  drawMain();
  screenOn(true);
}

// Засыпаем: один длинный сигнал. Короткие импульсы (12 % вместо 50 %) звучат тише
void beepSleep() { startWaveform(PIN_BEEP, 48, 352, 600000); }

void sleepNow() { asleep = true; edit = 0; screenOn(false); }

// Два писка подряд без остановки программы
uint8_t beepN2 = 0;
uint32_t tBeep2 = 0;
void beeps(uint8_t n) { beepN2 = n; tBeep2 = millis(); }
void beepsLoop() {
  if (!beepN2 || (int32_t)(millis() - tBeep2) < 0) return;
  tone(PIN_BEEP, 2500, 100);
  beepN2--;
  tBeep2 = millis() + 250;
}

// Температура набрана и держится: 3 с подряд в пределах ±5 °C и не лезет выше. Три тона вверх, один раз
// на каждый нагрев и на каждую новую заданную температуру
void readyLoop() {
  static uint32_t tIn = 0, tNote = 0;
  static uint8_t note = 0;
  static int doneSet = 0;                   // для какой температуры уже сигналили
  if (note && (int32_t)(millis() - tNote) >= 0) {
    static const uint16_t F[3] = { 1800, 2400, 3200 };
    tone(PIN_BEEP, F[3 - note], 110);
    note--;
    tNote = millis() + 130;
  }
  if (!heating || mode == M_TCAL || mode == M_PTEST) { doneSet = 0; note = 0; tIn = millis(); return; }
  if (!fanReady() || fabsf(tcShow - heatSet) > 5 || (tcRate > 0.3f && tcShow > heatSet - 2) || doneSet == heatSet) { tIn = millis(); return; }
  if (millis() - tIn < 3000) return;
  doneSet = heatSet;
  note = 3;
  tNote = millis();
}

// Кнопки основного экрана. true: что-то поменялось, перерисовать
bool uiLoop() {
  static uint16_t was[3];
  static uint32_t rep = 0;
  static uint32_t tm = 0;
  if (tm != tMode) { tm = tMode; memcpy(was, cnt, sizeof(was)); }     // нажатия из других режимов не считаем
  bool press[3], any = false;
  for (uint8_t i = 0; i < 3; i++) { press[i] = cnt[i] != was[i]; was[i] = cnt[i]; any |= press[i]; }

  if (evLong[MID]) {                        // включить или выключить фен, снять ошибку
    swallow = false;
    edit = 0;
    if (err) {
      bool gone = err == E_BREAK ? tcMv < TC_BREAK : err == E_HOT ? tcT < par[P_TMAX] : err == E_STUCK ? tcT < par[P_COOLT] : true;
      if (gone) { err = E_NONE; on = true; waitStand = inHand; tMin = tcT; tHeatOff = millis(); }
      else errMute = true;
    } else {
      on = !on;
      if (on) waitStand = false;
      setSave();
    }
    wake();
    return true;
  }
  if (any && asleep) { swallow = true; wake(); return true; }
  if (swallow) {
    if (!stable[DN] && !stable[MID] && !stable[UP]) swallow = false;
    return false;
  }
  if (any) tIdle = millis();
  if (err) { if (any) { errMute = true; beepN2 = 0; } return any; }
  if (any && longCool() && !longMute) { longMute = true; beepN2 = 0; swallow = true; return true; }
  if (!on) return false;

  if (evShort[MID]) {
    if (waitStand) waitStand = false;
    else edit = edit == 2 ? 0 : 2;
    tEdit = millis();
    return true;
  }
  int d = 0, big10 = 0;
  if (stable[DN] && stable[UP]) rep = millis() + 500;    // обе сразу: это перезагрузка
  else for (uint8_t i = 0; i < 3; i += 2) {
    int dir = i == UP ? 1 : -1;
    if (press[i]) { d = dir; rep = millis() + 500; }
    else if (stable[i] && (int32_t)(millis() - rep) >= 0) { d = dir; big10 = 1; rep = millis() + 150; }
  }
  if (d) {
    tEdit = tSet = millis();
    if (edit == 2) {
      int f = fanWork() + d, lo = fanMinNow();
      if (f < lo) { if (!big10) tone(PIN_BEEP, 1000, 60); }       // ниже нельзя, пока горячо
      else fan = f > 10 ? 10 : f;
    } else {
      edit = 1;
      if (big10) temp = d > 0 ? temp / 10 * 10 + 10 : (temp + 9) / 10 * 10 - 10;
      else temp += d * 5;
      if (temp < 100) temp = 100;
      if (temp > par[P_TMAX]) temp = par[P_TMAX];
    }
    return true;
  }
  if (!stable[DN] && !stable[UP]) {
    if (millis() - tSet > 2000) setSave();
    if (edit && millis() - tEdit > 2000) { edit = 0; return true; }
  } else tEdit = millis();
  return false;
}

void mainLoop() {
  static uint32_t tAlarm = 0;
  if ((evLong[DN] && longSeen[UP] && stable[UP]) || (evLong[UP] && longSeen[DN] && stable[DN])) {
    heatStop();
    if (tcT > par[P_COOLT] + par[P_COOLH]) blowStart();
    setSave();
    if (asleep) { asleep = false; screenOn(true); }
    countShown = 0;
    toService = false;
    go(M_COUNT);
    return;
  }
  bool draw = false;
  if (standChanged()) {
    beepStand();
    if (!inHand) waitStand = false;
    edit = 0;
    wake();
    draw = true;
  }
  draw |= uiLoop();

  bool want = on && inHand && !waitStand && !err && tcReady;
  if (want) { heatStart(temp); tIdle = millis(); }
  else if (heating) { heatStop(); if (tcT >= par[P_COOLT] - par[P_COOLH]) blowStart(); draw = true; }

  if (blow || err) { tIdle = millis(); if (asleep) { wake(); draw = false; } }
  uint32_t idle = on ? par[P_SLEEP] * 60000UL : 5000;
  if (!asleep && !want && millis() - tIdle > idle) { if (on) beepSleep(); sleepNow(); }

  if (millis() - tAlarm > 5000 && ((err && !errMute) || (longCool() && !longMute && !err))) {
    tAlarm = millis();
    beeps(err ? 3 : 2);
  }
  if (!asleep && (draw || millis() - tDraw > 300)) drawMain();
}

// Down + Up 1 с: отсчёт 5 с с писком каждую секунду и перезагрузка. Up или Down отменяет.
// Setup нажали во время отсчёта: после загрузки откроется сервисное меню. Метка лежит
// в памяти RTC, она переживает перезагрузку, но не отключение питания

void countLoop() {
  if (evShort[DN] || evShort[UP]) { drawMain(); go(M_MAIN); return; }
  if (stable[MID] && !toService) { toService = true; countShown = -1; }
  int left = 5 - (int)((millis() - tMode) / 1000);
  if (left == countShown) return;
  bool tick = countShown >= 0;
  countShown = left;
  if (left <= 0) {
    uint32_t k = toService ? SVC_KEY : 0;
    ESP.rtcUserMemoryWrite(SVC_AT, &k, 4);
    msg3("ПЕРЕЗАГРУЗКА", toService ? "потом сервис" : "", "");
    go(M_RESTART);
    return;
  }
  char t[12];
  snprintf(t, sizeof(t), "%d", left);
  clr();
  put(0, -1, "ПЕРЕЗАГРУЗКА");
  put(0, 10, toService ? "потом сервис" : "Setup: в сервис");
  put(0, 20, "Up/Down: отмена");
  big(106, 2, t);
  show();
  if (tick) beep();
}

void setup() {
  digitalWrite(PIN_HEAT, LOW);              // первым делом: нагрев выключен
  pinMode(PIN_HEAT, OUTPUT);
  fanRun(0);
  digitalWrite(PIN_BEEP, LOW);
  pinMode(PIN_BEEP, OUTPUT);
  for (uint8_t i = 0; i < 3; i++) pinMode(BTN[i], INPUT_PULLUP);
  pinMode(PIN_STAND, INPUT);
  Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);   // приём не нужен, GPIO3 занят вентилятором
  Serial.printf_P(PSTR("\n\nФен 8858, версия %s, метка %s\n"), FW_VER, String(FPSTR(MARK)).c_str());
  tone(PIN_BEEP, 2500, 200);                // фен включён
  oledInit();
  cfgLoad();
  parLoad();
  setLoad();
  ftabLoad();
  tcalLoad();
  errLoad();
  uint32_t k = 0;
  ESP.rtcUserMemoryRead(SVC_AT, &k, 4);
  toService = k == SVC_KEY;
  k = 0;
  ESP.rtcUserMemoryWrite(SVC_AT, &k, 4);
  WiFi.persistent(false);
  tAlive = millis();
  heatGuard.attach_ms(50, heatGuardCb);
  go(M_BOOT);
}

// Setup зажата при включении полсекунды: сервис, иначе работа
void bootLoop() {
  if (millis() - tMode < 60) return;
  if (toService) { toService = false; serviceStart(); }
  else if (stable[MID]) {
    if (millis() - tMode > 550) serviceStart();
  } else {
    WiFi.mode(WIFI_OFF);
    inHand = waitStand = digitalRead(PIN_STAND) == HIGH;   // не на стойке: сам греть не начнёт
    tIdle = tHeatOff = millis();
    tMin = 999;
    drawMain();
    go(M_MAIN);
  }
}

void loop() {
  buttons();
  tcLoop();
  if (tcNew) heatChecks();
  // Перегрев или пробитый симистор в сервисном меню: бросаем всё и показываем
  if ((err == E_HOT || err == E_STUCK) && mode != M_BOOT && mode != M_MAIN && mode != M_TCAL && mode != M_TPID && mode != M_PTEST && mode != M_MSG && mode != M_RESTART && mode != M_HALT) {
    waitStand = inHand;
    go(M_MAIN);
  }
  switch (mode) {
    case M_BOOT: bootLoop(); break;
    case M_MAIN: mainLoop(); break;
    case M_RELEASE: if (!stable[MID]) { menuScreen(menuSel); go(M_MENU); } break;
    case M_MENU: menuLoop(); break;
    case M_PHONE: phoneLoop(); break;
    case M_GITHUB: githubLoop(); break;
    case M_MSG: msgLoop(); break;
    case M_COUNT: countLoop(); break;
    case M_FMENU: fmenuLoop(); break;
    case M_FVIEW: viewLoop(); break;
    case M_FAN: calLoop(); break;
    case M_TMENU: tmenuLoop(); break;
    case M_TVIEW: if (evShort[MID] || evLong[MID] || evShort[DN] || evShort[UP]) tmenuStart(4); break;
    case M_TCAL: tcalLoop(); break;
    case M_TPID: pidLoop(); break;
    case M_TDEF: tdefLoop(); break;
    case M_TCOOL: tcoolLoop(); break;
    case M_PTEST: ptestLoop(); break;
    case M_RESTART: restartLoop(); break;
  }
  if (mode != M_MAIN && mode != M_TCAL && mode != M_TPID && mode != M_PTEST) heatStop();      // во всех остальных режимах не греем
  if ((mode == M_MAIN || mode == M_TCAL || mode == M_TPID || mode == M_PTEST) && clockBad()) {
    heatStop();
    errSet(E_CLOCK);
    msgRestart("СБОЙ ТАКТА", "перезапускаюсь", "", 1500);
  }
  coolLoop();
  beepsLoop();
  readyLoop();
  // Греем: своя ступень. Калибруем температуру: ступень 5. Остываем: всегда 10
  fanRun(mode == M_FAN ? calBits : heating ? fanTab[mode == M_TCAL || mode == M_PTEST ? 5 : mode == M_TPID ? pidFan() : fanWork()] : blow ? fanTab[10] : 0);
  heatLoop();
}
