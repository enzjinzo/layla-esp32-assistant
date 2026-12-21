/*
 * =====================================================================
 *  LAYLA - ASSISTENTE VOCALE STANDALONE SU ESP32-S3
 * =====================================================================
 *  GUIDA RAPIDA: COSA MODIFICARE E IN CHE SEZIONE
 *
 *  1) CREDENZIALI E MODELLO GEMINI  --->  SEZIONE 1
 *     - WIFI_SSID / WIFI_PASS : rete Wi-Fi (solo 2.4 GHz).
 *     - GEMINI_API_KEY        : chiave API Google Gemini.
 *     - TTS_API_KEY           : chiave API VoiceRSS (sintesi vocale).
 *     - CALENDAR_URL          : URL Web App Google Apps Script (Calendar).
 *     - GEMINI_MODEL          : nome del modello Gemini impiegato.
 *                               Se il modello diventa obsoleto o preferisci
 *                               usarne un altro, modifica SOLO questa riga
 *                               con un modello compatibile con audio in
 *                               ingresso, output JSON e generateContent.
 *                               Il valore viene inserito automaticamente
 *                               nell'URL API nella Sezione 8 (se mai
 *                               cambiasse la versione API, aggiorna "v1beta"
 *                               nell'URL nella Sezione 8).
 *
 *  2) PIN HARDWARE E SOGLIA MICROFONO  --->  SEZIONE 2
 *     - Modifica i #define (OLED, MIC, SPK, BTN_PIN, LED_PIN) se cambi
 *       i collegamenti fisici sulla scheda ESP32-S3.
 *     - Modifica VOICE_RMS_THRESHOLD se la voce non viene rilevata
 *       (abbassa) o se entra troppo rumore di fondo (alza).
 *
 *  3) DISPLAY OLED E RISPARMIO ENERGETICO  --->  SEZIONE 3
 *     - Modifica la riga U8G2 se usi un display diverso da SSD1306 128x64.
 *     - SLEEP_AFTER_MS / DISPLAY_OFF_AFTER_MS regolano sonno e spegnimento.
 *
 *  4) LINGUA, VOCE E FORMATO AUDIO (VOICERSS)  --->  SEZIONE 6
 *     - In speakText(), nell'URL VoiceRSS puoi cambiare hl (lingua),
 *       v (voce, es. Mia) e f (formato WAV).
 *
 *  5) PROMPT, CITTA' METEO, URL GEMINI E TIMEOUT  --->  SEZIONE 8
 *     - In sysPrompt (processVoiceCommand) e nel fallback di fetchWeather
 *       puoi cambiare personalita', regole e citta' meteo di default
 *       (attualmente Milano: lat 45.4642, lon 9.1900).
 *     - Qui trovi anche l'URL completo di Gemini (che usa GEMINI_MODEL)
 *       e i timeout HTTP per connessioni lente.
 *
 *  6) FUSO ORARIO E SALUTO INIZIALE  --->  SEZIONE 9 (setup)
 *     - Aggiorna configTzTime(...) se sei fuori dal fuso italiano.
 *     - Il saluto all'avvio e' neutro e dipende dall'ora; puoi
 *       personalizzarlo modificando le stringhe nella variabile "saluto".
 *
 *  REQUISITI ARDUINO IDE:
 *  - Core schede: esp32 (scheda ESP32-S3 con PSRAM abilitata, es. OPI PSRAM)
 *  - Librerie esterne: ArduinoJson (v7) e U8g2
 *  - Nota sicurezza: se aggiorni il codice su GitHub dopo i test locali,
 *    ricordati di rimettere i segnaposto nella Sezione 1 prima del caricamento.
 * =====================================================================
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <driver/i2s.h>
#include <math.h>
#include <time.h>

// Dichiarazione anticipata per il preprocessore di Arduino
struct Eyes {
  float w;
  float h;
  float lx;
  float ly;
};

// =====================================================================
// 1. CREDENZIALI E MODELLO GEMINI DA COMPILARE
// =====================================================================
const char* WIFI_SSID      = "INSERISCI_NOME_WIFI";
const char* WIFI_PASS      = "INSERISCI_PASSWORD_WIFI";
const char* GEMINI_API_KEY = "INSERISCI_LA_TUA_GEMINI_API_KEY";
const char* TTS_API_KEY    = "INSERISCI_LA_TUA_VOICERSS_API_KEY";
const char* CALENDAR_URL   = "INSERISCI_URL_GOOGLE_APPS_SCRIPT";

// Modello Gemini impiegato (cambia solo questa stringa se diventa obsoleto
// o se vuoi usare un altro modello compatibile con audio e risposta JSON)
const char* GEMINI_MODEL   = "gemini-flash-lite-latest";

// =====================================================================
// 2. PIN HARDWARE E PARAMETRI AUDIO
// =====================================================================
#define OLED_SDA 4
#define OLED_SCL 5

#define MIC_WS   6
#define MIC_SCK  7
#define MIC_SD   15

#define SPK_DIN  9
#define SPK_BCLK 10
#define SPK_LRC  11

#define BTN_PIN  12   // Bottone verso GND
#define LED_PIN  16   // LED di stato

constexpr int   SAMPLE_RATE         = 16000;
constexpr int   FRAME_STEP          = 160;     // 10 ms a 16 kHz
constexpr int   MAX_REC_SECONDS     = 8;       // tetto alto anti-troncamento (chiude prima sul silenzio)
constexpr float VOICE_RMS_THRESHOLD = 1200.0f; // ignora ventole/fruscii; la voce vicina arriva a ~21000
constexpr int   SILENCE_STOP_FRAMES = 80;      // 80 frame da 10 ms = 0.80 s di silenzio per fermarsi

// =====================================================================
// 3. OGGETTI GLOBALI E STATI ANIMAZIONE
// =====================================================================
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

enum State {
  ST_IDLE = 0,
  ST_WAKE,
  ST_LISTENING,
  ST_THINKING,
  ST_SPEAKING,
  ST_TIMER,
  ST_ALERT,
  ST_ERROR,
  ST_SLEEP
};

volatile int      gState      = ST_IDLE;
volatile uint32_t gStateSince = 0;
volatile uint32_t gTimerEnd   = 0;
volatile uint32_t gTimerTotal = 1;
volatile float    gMicLevel   = -1.0f;
char              gTimerLabel[24] = "";

// Dopo 2 minuti di inattivita' entra in riposo/sonno, dopo altri 3 spegne OLED
const uint32_t SLEEP_AFTER_MS       = 120000;
const uint32_t DISPLAY_OFF_AFTER_MS = 180000;

void setState(int s) {
  gState = s;
  gStateSince = millis();
  Serial.print("[stato] ");
  Serial.println(s);
}

// Timer e promemoria non bloccanti con nome
struct TimedAlert {
  bool active = false;
  unsigned long endMillis = 0;
  unsigned long totalMillis = 1;
  String label = "";
};

const int MAX_ALERTS = 5;
TimedAlert timers[MAX_ALERTS];
TimedAlert reminders[MAX_ALERTS];

// Buffer registrazione in PSRAM
int16_t* recBuffer = nullptr;

// Sincronizza il countdown grande OLED solo con i timer attivi
bool syncActiveTimerDisplay() {
  unsigned long nowMs = millis();
  bool found = false;
  unsigned long soonestEnd = 0;
  unsigned long soonestTotal = 1;
  String soonestLabel = "";

  for (int i = 0; i < MAX_ALERTS; i++) {
    if (timers[i].active && timers[i].endMillis > nowMs) {
      if (!found || timers[i].endMillis < soonestEnd) {
        found = true;
        soonestEnd = timers[i].endMillis;
        soonestTotal = timers[i].totalMillis;
        soonestLabel = timers[i].label;
      }
    }
  }

  if (found) {
    gTimerEnd = soonestEnd;
    gTimerTotal = (soonestTotal > 0) ? soonestTotal : 1;
    strncpy(gTimerLabel, soonestLabel.c_str(), sizeof(gTimerLabel) - 1);
    gTimerLabel[sizeof(gTimerLabel) - 1] = '\0';
  } else {
    gTimerLabel[0] = '\0';
  }
  return found;
}

void startTimer(uint32_t seconds) {
  if (seconds == 0) seconds = 1;
  gTimerTotal = seconds * 1000UL;
  gTimerEnd = millis() + gTimerTotal;
  gTimerLabel[0] = '\0';
  setState(ST_TIMER);
}

void addTimer(unsigned long seconds, const String& label) {
  if (seconds == 0) seconds = 1;
  for (int i = 0; i < MAX_ALERTS; i++) {
    if (!timers[i].active) {
      timers[i].active = true;
      timers[i].totalMillis = seconds * 1000UL;
      timers[i].endMillis = millis() + timers[i].totalMillis;
      timers[i].label = label;
      syncActiveTimerDisplay();
      return;
    }
  }
}

void addReminder(unsigned long seconds, const String& label) {
  if (seconds == 0) seconds = 1;
  for (int i = 0; i < MAX_ALERTS; i++) {
    if (!reminders[i].active) {
      reminders[i].active = true;
      reminders[i].totalMillis = seconds * 1000UL;
      reminders[i].endMillis = millis() + reminders[i].totalMillis;
      reminders[i].label = label;
      return;
    }
  }
}

String cancelTimer(const String& label) {
  String query = label;
  query.trim();
  query.toLowerCase();

  int cancelledCount = 0;
  String lastName = "";

  for (int i = 0; i < MAX_ALERTS; i++) {
    if (timers[i].active) {
      String current = timers[i].label;
      current.toLowerCase();
      bool matchAll = (query.length() == 0 || query == "tutti" || query == "all");
      if (matchAll || current.indexOf(query) != -1) {
        timers[i].active = false;
        lastName = timers[i].label;
        timers[i].label = "";
        cancelledCount++;
      }
    }
  }

  if (cancelledCount == 0) return "Non c'e nessun timer attivo da annullare.";
  if (cancelledCount == 1 && lastName.length() > 0 && query.length() > 0) {
    return "Ho annullato il timer " + lastName + ".";
  }
  return "Timer annullato.";
}

String cancelReminder(const String& label) {
  String query = label;
  query.trim();
  query.toLowerCase();

  int cancelledCount = 0;
  String lastName = "";

  for (int i = 0; i < MAX_ALERTS; i++) {
    if (reminders[i].active) {
      String current = reminders[i].label;
      current.toLowerCase();
      bool matchAll = (query.length() == 0 || query == "tutti" || query == "all");
      if (matchAll || current.indexOf(query) != -1) {
        reminders[i].active = false;
        lastName = reminders[i].label;
        reminders[i].label = "";
        cancelledCount++;
      }
    }
  }

  if (cancelledCount == 0) return "Non c'e nessun promemoria attivo da annullare.";
  if (cancelledCount == 1 && lastName.length() > 0) return "Ho annullato il promemoria " + lastName + ".";
  if (cancelledCount == 1) return "Ho annullato il promemoria.";
  return "Ho annullato tutti i promemoria attivi.";
}

// =====================================================================
// 4. MOTORE GRAFICO OLED ESPRESSIVO (SU CORE 0)
// =====================================================================
const int EX_L = 38;
const int EX_R = 90;
const int EY   = 26;

void rbox(int x, int y, int w, int h, int rmax) {
  int m = (w < h) ? w : h;
  int r = m / 2 - 1;
  if (r > rmax) r = rmax;
  if (r < 1) u8g2.drawBox(x, y, w, h);
  else       u8g2.drawRBox(x, y, w, h, r);
}

void eyeBox(int cx, int cy, int w, int h) {
  if (h < 2) h = 2;
  if (w < 6) w = 6;
  if (h <= 4) {
    u8g2.drawBox(cx - w / 2, cy - 2, w, 4);
  } else {
    rbox(cx - w / 2, cy - h / 2, w, h, 6);
  }
}

void drawStyledEye(int cx, int cy, int w, int h, int isRight, int topSlope, int smileCurve) {
  eyeBox(cx, cy, w, h);

  int x0 = cx - w / 2;
  int x1 = x0 + w - 1;
  int yTop = cy - h / 2;
  int yBot = yTop + h - 1;

  if (topSlope > 0 && h > 8) {
    for (int x = x0; x <= x1; x++) {
      float t = (w > 1) ? ((float)(x - x0) / (float)(w - 1)) : 0.0f;
      float factor = isRight ? (1.0f - t) : t;
      int cutY = yTop + (int)(factor * (float)topSlope);
      if (cutY > yTop) {
        u8g2.setDrawColor(0);
        u8g2.drawBox(x, yTop, 1, cutY - yTop);
        u8g2.setDrawColor(1);
      }
    }
  }

  if (smileCurve > 0 && h > 8) {
    for (int x = x0; x <= x1; x++) {
      float normX = (w > 1) ? (((float)(x - x0) / (float)(w - 1)) * 2.0f - 1.0f) : 0.0f;
      float arch = 1.0f - (normX * normX);
      if (arch < 0.0f) arch = 0.0f;
      int lift = (int)(arch * (float)smileCurve);
      if (lift > 0) {
        u8g2.setDrawColor(0);
        u8g2.drawBox(x, yBot - lift + 1, 1, lift);
        u8g2.setDrawColor(1);
      }
    }
  }
}

void drawEyes(Eyes e, float blink, int topSlope, int smileCurve) {
  int h = (int)(e.h * blink);
  int w = (int)e.w;
  int cxL = EX_L + (int)e.lx;
  int cxR = EX_R + (int)e.lx;
  int cy  = EY + (int)e.ly;

  drawStyledEye(cxL, cy, w, h, 0, topSlope, smileCurve);
  drawStyledEye(cxR, cy, w, h, 1, topSlope, smileCurve);
}

void drawThickX(int cx, int cy, int s) {
  for (int o = -2; o <= 2; o++) {
    u8g2.drawLine(cx - s + o, cy - s, cx + s + o, cy + s);
    u8g2.drawLine(cx - s, cy - s + o, cx + s, cy + s + o);
    u8g2.drawLine(cx - s + o, cy + s, cx + s + o, cy - s);
    u8g2.drawLine(cx - s, cy + s + o, cx + s, cy - s + o);
  }
}

void drawThickSadMouth() {
  for (int r = 9; r <= 11; r++) {
    u8g2.drawCircle(64, 62, r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  }
}

void drawBars(uint32_t now, float mic) {
  const int N = 7;
  float t = (float)now;
  for (int i = 0; i < N; i++) {
    float lv = 0.0f;
    if (mic >= 0.0f) {
      float s = sin((t / 90.0f) + ((float)i * 1.7f));
      lv = mic * (0.6f + (0.4f * fabs(s)));
    } else {
      float s = sin((t / 140.0f) + ((float)i * 1.3f));
      lv = 0.25f + (0.75f * fabs(s));
    }
    int h = 2 + (int)(lv * 10.0f);
    int x = 64 - (N * 8) / 2 + i * 8;
    u8g2.drawBox(x, 62 - h, 5, h);
  }
}

void drawDots(uint32_t now) {
  int active = (now / 260) % 3;
  for (int i = 0; i < 3; i++) {
    int x = 54 + i * 10;
    if (i == active) u8g2.drawDisc(x, 56, 3);
    else             u8g2.drawCircle(x, 56, 2);
  }
}

void drawMouth(uint32_t now) {
  float k = fabs(sin(now / 85.0f)) * (0.5f + 0.5f * sin(now / 310.0f));
  int h = 3 + (int)(k * 10.0f);
  rbox(64 - 12, 55 - h / 2, 24, h, 3);
}

void drawThickCatMouth() {
  int cx = 64;
  int cy = 54;
  for (int r = 4; r <= 6; r++) {
    u8g2.drawCircle(cx - 5, cy, r, U8G2_DRAW_LOWER_RIGHT);
    u8g2.drawCircle(cx + 5, cy, r, U8G2_DRAW_LOWER_LEFT);
  }
}

void drawThickZ(uint32_t now) {
  u8g2.setFont(u8g2_font_7x13B_tr);
  int off = (now / 550) % 4;
  u8g2.drawStr(92, 24 - off * 2, "z");
  u8g2.drawStr(101, 17 - off * 2, "z");
  u8g2.drawStr(110, 10 - off * 2, "z");
}

void drawTimer(uint32_t now, uint32_t endMs, uint32_t totalMs, const char* lbl) {
  int32_t rem = (int32_t)(endMs - now);
  if (rem < 0) rem = 0;
  int sec = (rem + 999) / 1000;
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", sec / 60, sec % 60);

  bool hasLabel = (lbl != nullptr && lbl[0] != '\0');
  if (hasLabel) {
    u8g2.setFont(u8g2_font_6x12_tr);
    int lw = u8g2.getStrWidth(lbl);
    u8g2.drawStr((128 - lw) / 2, 11, lbl);
  }

  u8g2.setFont(u8g2_font_logisoso24_tr);
  int w = u8g2.getStrWidth(buf);
  u8g2.drawStr((128 - w) / 2, hasLabel ? 42 : 40, buf);

  float frac = (totalMs > 0) ? ((float)rem / (float)totalMs) : 0.0f;
  if (frac < 0.0f) frac = 0.0f;
  if (frac > 1.0f) frac = 1.0f;
  u8g2.drawFrame(14, 51, 100, 8);
  u8g2.drawBox(14, 51, (int)(100.0f * frac), 8);
}

void displayTask(void*) {
  Eyes cur = {30.0f, 34.0f, 0.0f, 0.0f};
  Eyes target = cur;
  bool displayOff = false;
  int lastContrast = -1;
  uint32_t nextBlink = 2000;
  uint32_t blinkStart = 0;
  uint32_t nextLook = 1500;
  float idleLX = 0.0f;
  float idleLY = 0.0f;
  char localLbl[24];

  for (;;) {
    uint32_t now = millis();
    int st = gState;
    uint32_t since = gStateSince;
    uint32_t inState = (now >= since) ? (now - since) : 0;
    float mic = gMicLevel;
    uint32_t tEnd = gTimerEnd;
    uint32_t tTot = gTimerTotal;

    if (st == ST_SLEEP && inState > DISPLAY_OFF_AFTER_MS) {
      if (!displayOff) {
        u8g2.setPowerSave(1);
        displayOff = true;
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    if (displayOff) {
      u8g2.setPowerSave(0);
      displayOff = false;
    }

    int contrast = (st == ST_SLEEP) ? 16 : 200;
    if (contrast != lastContrast) {
      u8g2.setContrast(contrast);
      lastContrast = contrast;
    }

    bool canBlink = (st == ST_IDLE || st == ST_SPEAKING);
    if (canBlink && now >= nextBlink) {
      blinkStart = now;
      nextBlink = now + (uint32_t)random(2200, 5500);
    }
    float blink = 1.0f;
    if (canBlink && blinkStart > 0 && (now - blinkStart) < 160) {
      blink = 1.0f - 0.92f * sin((float)PI * (float)(now - blinkStart) / 160.0f);
    }

    if (st == ST_IDLE && now >= nextLook) {
      idleLX = (random(0, 3) == 0) ? 0.0f : (float)random(-8, 9);
      idleLY = (float)random(-3, 4);
      nextLook = now + (uint32_t)random(1500, 4500);
    }

    float searchLX = 10.0f * sin((float)now / 420.0f);
    float searchLY = -2.0f + 2.0f * sin((float)now / 760.0f);

    int topSlope = 0;
    int smileCurve = 0;

    switch (st) {
      case ST_IDLE:
        target.w = 30; target.h = 34; target.lx = idleLX; target.ly = idleLY;
        break;
      case ST_WAKE:
        target.w = 34; target.h = 40; target.lx = 0; target.ly = -2;
        break;
      case ST_LISTENING:
        target.w = 32; target.h = 28; target.lx = 0; target.ly = 0;
        topSlope = 8;
        break;
      case ST_THINKING:
        target.w = 30; target.h = 28; target.lx = searchLX; target.ly = searchLY;
        topSlope = 7;
        break;
      case ST_SPEAKING:
        target.w = 32; target.h = 30; target.lx = 0; target.ly = -2;
        smileCurve = 10;
        break;
      case ST_ALERT:
        target.w = 34; target.h = 40; target.lx = 0; target.ly = 0;
        break;
      case ST_SLEEP:
        target.w = 30; target.h = 4; target.lx = 0; target.ly = 6;
        break;
      default:
        target.w = 30; target.h = 34; target.lx = 0; target.ly = 0;
        break;
    }

    cur.w  += (target.w  - cur.w)  * 0.35f;
    cur.h  += (target.h  - cur.h)  * 0.35f;
    cur.lx += (target.lx - cur.lx) * 0.30f;
    cur.ly += (target.ly - cur.ly) * 0.30f;

    u8g2.clearBuffer();
    u8g2.setDrawColor(1);

    if (st == ST_TIMER) {
      strncpy(localLbl, gTimerLabel, sizeof(localLbl) - 1);
      localLbl[sizeof(localLbl) - 1] = '\0';
      drawTimer(now, tEnd, tTot, localLbl);
    } else if (st == ST_ERROR) {
      drawThickX(EX_L, EY, 10);
      drawThickX(EX_R, EY, 10);
      drawThickSadMouth();
    } else if (st == ST_ALERT) {
      bool inv = ((now / 220) % 2) == 0;
      if (inv) {
        u8g2.drawBox(0, 0, 128, 64);
        u8g2.setDrawColor(0);
      }
      drawEyes(cur, 1.0f, 0, 0);
      u8g2.setDrawColor(1);
    } else {
      drawEyes(cur, blink, topSlope, smileCurve);
      if      (st == ST_LISTENING) drawBars(now, mic);
      else if (st == ST_THINKING)  drawDots(now);
      else if (st == ST_SPEAKING)  drawMouth(now);
      else if (st == ST_SLEEP) {
        drawThickCatMouth();
        drawThickZ(now);
      }
    }

    u8g2.sendBuffer();
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

// =====================================================================
// 5. FEEDBACK ACUSTICO E INIZIALIZZAZIONE I2S (MICROFONO E SPEAKER)
// =====================================================================
void playTone(float freqHz, int durationMs, float amplitude = 0.20f) {
  int totalSamples = (SAMPLE_RATE * durationMs) / 1000;
  int16_t chunk[256];
  int generated = 0;
  while (generated < totalSamples) {
    int n = min(256, totalSamples - generated);
    for (int i = 0; i < n; i++) {
      float t = (float)(generated + i) / SAMPLE_RATE;
      chunk[i] = (int16_t)(sinf(2.0f * M_PI * freqHz * t) * 32767.0f * amplitude);
    }
    size_t written = 0;
    i2s_write(I2S_NUM_1, chunk, n * sizeof(int16_t), &written, portMAX_DELAY);
    generated += n;
  }
}

void playChimeWake() {
  playTone(587.33f, 85);  // D5
  playTone(880.00f, 120); // A5
}

void playChimeDone() {
  playTone(880.00f, 80);
  playTone(659.25f, 110);
}

void setupI2S() {
  // I2S_NUM_0: Microfono INMP441
  i2s_config_t mic_cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 8,
    .dma_buf_len = 256,
    .use_apll = false,
    .tx_desc_auto_clear = false,
    .fixed_mclk = 0
  };
  i2s_pin_config_t mic_pins = {
    .bck_io_num = MIC_SCK,
    .ws_io_num = MIC_WS,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = MIC_SD
  };
  i2s_driver_install(I2S_NUM_0, &mic_cfg, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &mic_pins);

  // I2S_NUM_1: Amplificatore MAX98357A
  i2s_config_t spk_cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 8,
    .dma_buf_len = 512,
    .use_apll = false,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };
  i2s_pin_config_t spk_pins = {
    .bck_io_num = SPK_BCLK,
    .ws_io_num = SPK_LRC,
    .data_out_num = SPK_DIN,
    .data_in_num = I2S_PIN_NO_CHANGE
  };
  i2s_driver_install(I2S_NUM_1, &spk_cfg, 0, NULL);
  i2s_set_pin(I2S_NUM_1, &spk_pins);
}

int readMicSamples(int16_t* dst, int count) {
  int32_t raw[160];
  int total = 0;
  while (total < count) {
    int batch = min(160, count - total);
    size_t bytesRead = 0;
    i2s_read(I2S_NUM_0, raw, batch * sizeof(int32_t), &bytesRead, portMAX_DELAY);
    int samples = bytesRead / sizeof(int32_t);
    for (int i = 0; i < samples; i++) {
      int32_t s = raw[i] >> 14;
      if (s > 32767) s = 32767;
      if (s < -32768) s = -32768;
      dst[total + i] = (int16_t)s;
    }
    total += samples;
  }
  return total;
}

// =====================================================================
// 6. SINTESI VOCALE (VOICERSS + CACHE PSRAM ISTANTANEA)
// =====================================================================
String urlEncode(const String& str) {
  String encoded = "";
  for (size_t i = 0; i < str.length(); i++) {
    char c = str.charAt(i);
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') {
      encoded += c;
    } else if (c == ' ') {
      encoded += "%20";
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", (uint8_t)c);
      encoded += buf;
    }
  }
  return encoded;
}

class PsramSink : public Stream {
public:
  uint8_t* data = nullptr;
  size_t len = 0;
  size_t cap = 0;
  static const size_t MAX_BYTES = 1536UL * 1024UL;

  ~PsramSink() { if (data) free(data); }

  bool reserveBytes(size_t n) {
    if (n > MAX_BYTES) return false;
    if (n <= cap) return true;
    size_t newCap = cap ? cap : 64 * 1024;
    while (newCap < n) newCap *= 2;
    if (newCap > MAX_BYTES) newCap = MAX_BYTES;
    uint8_t* p = (uint8_t*)ps_realloc(data, newCap);
    if (!p) return false;
    data = p;
    cap = newCap;
    return true;
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* buf, size_t size) override {
    if (!reserveBytes(len + size)) return 0;
    memcpy(data + len, buf, size);
    len += size;
    return size;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
};

// Cache in PSRAM per riproduzione a 0 ms delle frasi ricorrenti del timer
struct CachedVoice {
  String text;
  uint8_t* wavData;
  size_t wavLen;
};

const int MAX_VOICE_CACHE = 8;
CachedVoice voiceCache[MAX_VOICE_CACHE];
int voiceCacheCount = 0;

void playWavBuffer(const uint8_t* data, size_t len, bool keepAlertVisual) {
  if (!data || len <= 44) return;
  if (memcmp(data, "RIFF", 4) != 0) return;

  size_t pcmStart = 44;
  for (size_t i = 12; i + 8 <= len && i < 200; i++) {
    if (memcmp(data + i, "data", 4) == 0) { pcmStart = i + 8; break; }
  }
  size_t pcmEnd = len - ((len - pcmStart) & 1);

  if (!keepAlertVisual) setState(ST_SPEAKING);

  size_t pos = pcmStart;
  while (pos < pcmEnd) {
    size_t n = min((size_t)2048, pcmEnd - pos);
    size_t written = 0;
    i2s_write(I2S_NUM_1, data + pos, n, &written, portMAX_DELAY);
    pos += written;
  }

  int16_t silence[512] = {0};
  for (int i = 0; i < 8; i++) {
    size_t written = 0;
    i2s_write(I2S_NUM_1, silence, sizeof(silence), &written, portMAX_DELAY);
  }
}

void speakText(const String& text, bool keepAlertVisual = false, bool preloadOnly = false) {
  if (text.length() == 0) return;
  if (!preloadOnly) Serial.println("[Layla dice] " + text);

  // 1. Controlla se l'audio e' gia' in PSRAM (risposta immediata a 0 ms)
  for (int i = 0; i < voiceCacheCount; i++) {
    if (voiceCache[i].text == text) {
      if (!preloadOnly) {
        playWavBuffer(voiceCache[i].wavData, voiceCache[i].wavLen, keepAlertVisual);
      }
      return;
    }
  }

  if (strlen(TTS_API_KEY) < 10 || WiFi.status() != WL_CONNECTED) {
    if (!preloadOnly) {
      if (!keepAlertVisual) setState(ST_SPEAKING);
      delay(1200);
    }
    return;
  }

  PsramSink sink;
  bool ok = false;

  {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(6);
    HTTPClient http;
    http.useHTTP10(true);
    http.setConnectTimeout(5000);
    http.setTimeout(8000);

    String url = "https://api.voicerss.org/?key=" + String(TTS_API_KEY) +
                 "&hl=it-it&v=Mia&c=WAV&f=16khz_16bit_mono&src=" + urlEncode(text);

    Serial.println("[VoiceRSS] Connessione...");
    if (http.begin(client, url)) {
      http.addHeader("Connection", "close");
      int code = http.GET();
      int contentLen = http.getSize();
      Serial.printf("[VoiceRSS] HTTP %d | Content-Length: %d\n", code, contentLen);

      if (code == 200) {
        if (contentLen > 0) {
          sink.reserveBytes((size_t)contentLen);
        }
        WiFiClient* stream = http.getStreamPtr();
        int remaining = contentLen;
        uint8_t buf[1024];
        unsigned long dlStart = millis();

        if (stream != nullptr) {
          while ((http.connected() || stream->available() > 0) &&
                 (remaining > 0 || remaining == -1) &&
                 (millis() - dlStart < 8000)) {
            size_t avail = stream->available();
            if (avail > 0) {
              size_t toRead = min(avail, sizeof(buf));
              if (remaining > 0 && toRead > (size_t)remaining) toRead = (size_t)remaining;
              int n = stream->read(buf, toRead);
              if (n > 0) {
                if (sink.write(buf, (size_t)n) != (size_t)n) {
                  Serial.println("[VoiceRSS] Errore allocazione PSRAM");
                  break;
                }
                if (remaining > 0) remaining -= n;
                if (remaining == 0) break;
              }
            } else {
              delay(5);
            }
          }
        }

        bool timedOut = (millis() - dlStart >= 8000);
        bool complete = (remaining == 0) || (remaining == -1 && !timedOut);
        ok = (sink.len > 44 && complete);
        Serial.printf("[VoiceRSS] Scaricati %d byte in %lu ms (rem=%d, ok=%d, timeout=%d)\n",
                      (int)sink.len, millis() - dlStart, remaining, ok ? 1 : 0, timedOut ? 1 : 0);
      } else {
        Serial.printf("[VoiceRSS HTTP Errore] %d\n", code);
      }
      http.end();
    } else {
      Serial.println("[VoiceRSS] http.begin fallito");
    }
    client.stop();
  }

  if (!ok) {
    if (sink.len > 0 && (sink.len < 4 || memcmp(sink.data, "RIFF", 4) != 0)) {
      size_t n = min((size_t)120, sink.len);
      String err = "";
      for (size_t i = 0; i < n; i++) err += (char)sink.data[i];
      Serial.println("[VoiceRSS Errore] " + err);
    }
    return;
  }

  if (memcmp(sink.data, "RIFF", 4) != 0) {
    size_t n = min((size_t)120, sink.len);
    String err = "";
    for (size_t i = 0; i < n; i++) err += (char)sink.data[i];
    Serial.println("[VoiceRSS Errore] " + err);
    return;
  }

  // Salva in PSRAM le frasi brevi (fino a ~5 s) per riutilizzarle a 0 ms
  if (voiceCacheCount < MAX_VOICE_CACHE && sink.len <= 160000) {
    uint8_t* copy = (uint8_t*)ps_malloc(sink.len);
    if (copy) {
      memcpy(copy, sink.data, sink.len);
      voiceCache[voiceCacheCount].text = text;
      voiceCache[voiceCacheCount].wavData = copy;
      voiceCache[voiceCacheCount].wavLen = sink.len;
      voiceCacheCount++;
    }
  }

  if (!preloadOnly) {
    playWavBuffer(sink.data, sink.len, keepAlertVisual);
  }
}

// =====================================================================
// 7. INTEGRAZIONI: GOOGLE CALENDAR E METEO (OPEN-METEO)
// =====================================================================
String handleCalendar(const String& action, const String& title, const String& startIso, const String& endIso, const String& dateStr, bool& hadError) {
  if (strlen(CALENDAR_URL) < 20) {
    hadError = true;
    return "URL calendario non configurato.";
  }

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(12);

  HTTPClient http;
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  const char* headerKeys[] = {"Location"};
  http.collectHeaders(headerKeys, 1);
  http.setConnectTimeout(6000);
  http.setTimeout(12000);

  if (!http.begin(client, CALENDAR_URL)) {
    hadError = true;
    return "Errore connessione calendario.";
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument reqDoc;
  reqDoc["action"] = action;
  if (action == "create") {
    reqDoc["title"] = title;
    reqDoc["start"] = startIso;
    if (endIso.length() > 0) reqDoc["end"] = endIso;
  } else if (action == "list") {
    if (dateStr.length() > 0) reqDoc["date"] = dateStr;
  }

  String body;
  serializeJson(reqDoc, body);
  int code = http.POST(body);

  String resp = "";
  String redirectUrl = "";
  if (code == 200) {
    resp = http.getString();
  } else if (code == 302 || code == 301 || code == 303) {
    redirectUrl = http.header("Location");
  }
  http.end();
  client.stop();

  if (redirectUrl.length() > 0) {
    if (redirectUrl.indexOf("accounts.google.com") != -1) {
      Serial.println("[Calendar] Permessi errati: Apps Script richiede login Google!");
      hadError = true;
      return "Devi impostare l'accesso su Chiunque in Google Apps Script.";
    }

    WiFiClientSecure redirectClient;
    redirectClient.setInsecure();
    redirectClient.setTimeout(12);

    HTTPClient httpGet;
    httpGet.useHTTP10(true);
    httpGet.setConnectTimeout(6000);
    httpGet.setTimeout(12000);

    if (httpGet.begin(redirectClient, redirectUrl)) {
      code = httpGet.GET();
      if (code == 200) {
        resp = httpGet.getString();
      }
      httpGet.end();
    }
    redirectClient.stop();
  }

  String resultMsg = "";
  if (code == 200) {
    JsonDocument resDoc;
    if (!deserializeJson(resDoc, resp) && resDoc["status"] == "ok") {
      if (action == "create") {
        resultMsg = "Ho aggiunto l'evento " + title + " al calendario.";
      } else if (action == "list") {
        JsonArray evs = resDoc["events"].as<JsonArray>();
        if (evs.size() == 0) {
          resultMsg = "Non hai nessun impegno in programma per quel giorno.";
        } else {
          resultMsg = "Ecco i tuoi impegni: ";
          for (JsonObject ev : evs) {
            resultMsg += ev["title"].as<String>() + " alle " + ev["start"].as<String>() + ". ";
          }
        }
      }
    } else {
      Serial.println("[Calendar Resp] " + resp.substring(0, 200));
      hadError = true;
      resultMsg = "C'e stato un problema con Google Calendar.";
    }
  } else {
    Serial.printf("[Calendar HTTP] %d\n", code);
    hadError = true;
    resultMsg = "Non riesco a raggiungere il calendario.";
  }
  return resultMsg;
}

String fetchWeather(float lat, float lon, const String& city, bool& hadError) {
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(6);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(8000);
  String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
               "&longitude=" + String(lon, 4) + "&current=temperature_2m,weather_code&timezone=auto";
  if (!http.begin(client, url)) {
    hadError = true;
    return "Servizio meteo non disponibile.";
  }
  int code = http.GET();
  String reply = "Non riesco a leggere il meteo.";
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString())) {
      float temp = doc["current"]["temperature_2m"] | 0.0f;
      int wcode = doc["current"]["weather_code"] | 0;
      String cond = "sereno";
      if (wcode >= 1 && wcode <= 3) cond = "parzialmente nuvoloso";
      else if (wcode >= 45 && wcode <= 48) cond = "nebbioso";
      else if (wcode >= 51 && wcode <= 67) cond = "piovoso";
      else if (wcode >= 71 && wcode <= 77) cond = "nevoso";
      else if (wcode >= 80) cond = "con rovesci o temporali";
      reply = "A " + city + " il cielo e " + cond + " con " + String((int)roundf(temp)) + " gradi.";
    } else {
      hadError = true;
    }
  } else {
    hadError = true;
  }
  http.end();
  client.stop();
  return reply;
}

// =====================================================================
// 8. REGISTRAZIONE VOCALE E INVIO A GEMINI
// =====================================================================
String base64Encode(const uint8_t* data, size_t len) {
  static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    uint32_t v = (uint32_t)data[i] << 16;
    if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
    if (i + 2 < len) v |= (uint32_t)data[i + 2];
    out += tbl[(v >> 18) & 0x3F];
    out += tbl[(v >> 12) & 0x3F];
    out += (i + 1 < len) ? tbl[(v >> 6) & 0x3F] : '=';
    out += (i + 2 < len) ? tbl[v & 0x3F] : '=';
  }
  return out;
}

void writeWavHeader(uint8_t* hdr, uint32_t pcmBytes) {
  uint32_t fileSize = pcmBytes + 36;
  uint32_t byteRate = SAMPLE_RATE * 2;
  memcpy(hdr, "RIFF", 4); memcpy(hdr + 4, &fileSize, 4);
  memcpy(hdr + 8, "WAVEfmt ", 8);
  uint32_t fmtLen = 16; uint16_t audioFmt = 1, numCh = 1, blockAlign = 2, bits = 16;
  uint32_t sRate = SAMPLE_RATE;
  memcpy(hdr + 16, &fmtLen, 4); memcpy(hdr + 20, &audioFmt, 2);
  memcpy(hdr + 22, &numCh, 2); memcpy(hdr + 24, &sRate, 4);
  memcpy(hdr + 28, &byteRate, 4); memcpy(hdr + 32, &blockAlign, 2);
  memcpy(hdr + 34, &bits, 2); memcpy(hdr + 36, "data", 4);
  memcpy(hdr + 40, &pcmBytes, 4);
}

void processVoiceCommand() {
  bool hadError = false;
  gMicLevel = 0.0f;
  setState(ST_LISTENING);
  playChimeWake();
  readMicSamples(recBuffer, 2400);

  int maxSamples = SAMPLE_RATE * MAX_REC_SECONDS;
  int recorded = 0;
  int silentFrames = 0;
  int loudStreak = 0;
  int lastLoudSample = 0;
  bool speechStarted = false;
  float minRms = 99999.0f;
  float maxRms = 0.0f;
  const char* stopReason = "tempo_max";

  while (recorded < maxSamples) {
    int step = min(FRAME_STEP, maxSamples - recorded);
    readMicSamples(recBuffer + recorded, step);

    uint64_t sumSq = 0;
    for (int i = 0; i < step; i++) {
      int64_t s = recBuffer[recorded + i];
      sumSq += (uint64_t)(s * s);
    }
    float rms = sqrtf((float)sumSq / step);
    if (rms < minRms) minRms = rms;
    if (rms > maxRms) maxRms = rms;
    gMicLevel = constrain((rms - 150.0f) / 2500.0f, 0.05f, 1.0f);
    recorded += step;

    if (rms > VOICE_RMS_THRESHOLD) {
      loudStreak++;
      if (!speechStarted && loudStreak >= 2) {
        speechStarted = true;
      }
      // Servono 3 frame consecutivi (30 ms) sopra soglia: evita che un click/fruscio azzeri il silenzio
      if (speechStarted && loudStreak >= 3) {
        silentFrames = 0;
        lastLoudSample = recorded;
      } else if (speechStarted) {
        silentFrames++;
      }
    } else {
      loudStreak = 0;
      if (speechStarted) {
        silentFrames++;
        if (silentFrames >= SILENCE_STOP_FRAMES && recorded >= SAMPLE_RATE) {
          stopReason = "silenzio";
          break;
        }
      } else if (recorded >= SAMPLE_RATE * 4) {
        stopReason = "nessuna_voce";
        break;
      }
    }
  }

  Serial.printf("[Mic] %.2f s | stop=%s | speech=%d | ultimo_sopra=%.2f s | rms min=%.0f max=%.0f\n",
                (float)recorded / SAMPLE_RATE, stopReason, speechStarted ? 1 : 0,
                (float)lastLoudSample / SAMPLE_RATE, minRms, maxRms);

  gMicLevel = -1.0f;
  playChimeDone();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Wi-Fi] Non connesso, annullo richiesta Gemini.");
    setState(ST_ERROR);
    return;
  }

  setState(ST_THINKING);

  uint32_t pcmBytes = recorded * sizeof(int16_t);
  uint8_t* wavBuf = (uint8_t*)ps_malloc(44 + pcmBytes);
  if (!wavBuf) {
    setState(ST_ERROR);
    speakText("Memoria insufficiente per l'audio.");
    setState(ST_ERROR);
    return;
  }
  writeWavHeader(wavBuf, pcmBytes);
  memcpy(wavBuf + 44, recBuffer, pcmBytes);
  String audioB64 = base64Encode(wavBuf, 44 + pcmBytes);
  free(wavBuf);

  struct tm timeinfo;
  char nowStr[64] = "data e ora non sincronizzate";
  if (getLocalTime(&timeinfo, 500)) {
    strftime(nowStr, sizeof(nowStr), "%Y-%m-%d %H:%M (%A)", &timeinfo);
  }

  String sysPrompt =
    "Sei Layla, assistente vocale domestica italiana simpatica e concisa. Data e ora attuali: " + String(nowStr) + ". "
    "Ascolta l'audio dell'utente e rispondi ESCLUSIVAMENTE con un oggetto JSON valido con questi campi: "
    "{\"reply\":\"risposta vocale di 1 o massimo 2 frasi molto brevi (massimo 18 parole), diretta e senza domande finali inutili\","
    "\"action\":\"none|calendar_create|calendar_list|timer|timer_cancel|reminder|reminder_cancel|weather\","
    "\"title\":\"titolo evento\",\"label\":\"nome timer o promemoria\",\"start\":\"YYYY-MM-DDTHH:MM:SS\",\"end\":\"YYYY-MM-DDTHH:MM:SS\","
    "\"date\":\"YYYY-MM-DD\",\"seconds\":0,\"lat\":45.4642,\"lon\":9.1900,\"city\":\"Milano\"}. "
    "REGOLA FONDAMENTALE PER 'reply': rispondi sempre in massimo 2 frasi brevi e dirette in italiano parlato, senza preamboli, senza elenchi e senza aggiungere 'Come posso aiutarti?'. "
    "Se l'utente chiede un timer (es. 'timer 10 minuti' o 'timer cottura pasta 8 minuti') usa action='timer', imposta 'seconds', scrivi in 'label' l'eventuale nome (es. 'pasta', altrimenti '') e imposta 'reply' esattamente su 'Timer avviato.'. "
    "Se chiede di annullare, fermare o cancellare un timer (es. 'annulla il timer' o 'cancella timer pasta') usa action='timer_cancel' e scrivi in 'label' l'eventuale nome (altrimenti ''). "
    "Se chiede un promemoria vocale (es. 'ricordami tra 20 minuti di portare fuori la spazzatura' o 'promemoria alle 18:30 medicine') usa action='reminder', calcola i secondi mancanti rispetto all'ora attuale in 'seconds' e scrivi cosa ricordare in 'label'. NON usare Calendar per questi promemoria. "
    "Se chiede di annullare o cancellare un promemoria usa action='reminder_cancel' e scrivi in 'label' l'eventuale nome (altrimenti ''). "
    "Usa action='calendar_create' con start/end ISO SOLO se chiede esplicitamente di salvare un evento sul calendario o in agenda. "
    "Se chiede gli impegni di oggi o di un giorno usa action='calendar_list' con date='YYYY-MM-DD'. "
    "Se chiede il meteo usa action='weather' e inserisci lat, lon e city della citta richiesta (default Milano).";

  JsonDocument payload;
  payload["systemInstruction"]["parts"][0]["text"] = sysPrompt;
  payload["generationConfig"]["responseMimeType"] = "application/json";
  payload["generationConfig"]["maxOutputTokens"] = 180;

  String jsonBody;
  serializeJson(payload, jsonBody);

  if (jsonBody.endsWith("}")) {
    jsonBody.remove(jsonBody.length() - 1);
    jsonBody.reserve(jsonBody.length() + audioB64.length() + 256);
    jsonBody += ",\"contents\":[{\"parts\":[";
    jsonBody += "{\"text\":\"Esegui la richiesta contenuta in questo messaggio vocale.\"},";
    jsonBody += "{\"inlineData\":{\"mimeType\":\"audio/wav\",\"data\":\"";
    jsonBody += audioB64;
    jsonBody += "\"}}]}]}";
  }
  audioB64 = String(); // libera subito il buffer Base64 prima della chiamata TLS a Gemini

  Serial.printf("Heap interno: %d | PSRAM: %d | Lunghezza jsonBody: %d\n", ESP.getFreeHeap(), ESP.getFreePsram(), jsonBody.length());

  String geminiResp = "";
  int code = -1;

  {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(14);
    HTTPClient http;
    http.setConnectTimeout(6000);
    http.setTimeout(14000);

    // Usa la costante GEMINI_MODEL definita nella Sezione 1
    String url = "https://generativelanguage.googleapis.com/v1beta/models/" +
                 String(GEMINI_MODEL) + ":generateContent?key=" +
                 String(GEMINI_API_KEY);

    if (http.begin(client, url)) {
      http.addHeader("Content-Type", "application/json");
      code = http.POST(jsonBody);
      if (code == 200) {
        geminiResp = http.getString();
      } else {
        Serial.printf("[Gemini] HTTP %d: %s\n", code, http.getString().c_str());
      }
      http.end();
    }
    client.stop();
  }
  jsonBody = String(); // libera subito jsonBody prima del parsing JSON e di VoiceRSS

  if (code == 200) {
    JsonDocument respDoc;
    if (!deserializeJson(respDoc, geminiResp)) {
      String rawText = respDoc["candidates"][0]["content"]["parts"][0]["text"].as<String>();
      JsonDocument cmdDoc;
      if (!deserializeJson(cmdDoc, rawText)) {
        String reply  = cmdDoc["reply"] | "Fatto.";
        String action = cmdDoc["action"] | "none";

        if (action == "calendar_create") {
          String err = handleCalendar("create", cmdDoc["title"] | "Impegno", cmdDoc["start"] | "", cmdDoc["end"] | "", "", hadError);
          if (err.length() > 0) reply = err;
        } else if (action == "calendar_list") {
          reply = handleCalendar("list", "", "", "", cmdDoc["date"] | "", hadError);
        } else if (action == "timer") {
          int sec = cmdDoc["seconds"] | 0;
          String lbl = cmdDoc["label"] | (cmdDoc["title"] | "");
          if (sec > 0) {
            addTimer((unsigned long)sec, lbl);
            reply = "Timer avviato.";
          }
        } else if (action == "timer_cancel") {
          String lbl = cmdDoc["label"] | (cmdDoc["title"] | "");
          reply = cancelTimer(lbl);
        } else if (action == "reminder") {
          int sec = cmdDoc["seconds"] | 0;
          String lbl = cmdDoc["label"] | (cmdDoc["title"] | "");
          if (sec > 0) {
            addReminder((unsigned long)sec, lbl);
          }
        } else if (action == "reminder_cancel") {
          String lbl = cmdDoc["label"] | (cmdDoc["title"] | "");
          reply = cancelReminder(lbl);
        } else if (action == "weather") {
          reply = fetchWeather(cmdDoc["lat"] | 45.4642f, cmdDoc["lon"] | 9.1900f, cmdDoc["city"] | "Milano", hadError);
        }
        speakText(reply);
      } else {
        hadError = true;
      }
    } else {
      hadError = true;
    }
  } else {
    hadError = true;
    speakText("Non riesco a connettermi a Gemini.");
  }

  if (hadError) {
    setState(ST_ERROR);
  } else if (syncActiveTimerDisplay()) {
    setState(ST_TIMER);
  } else {
    setState(ST_IDLE);
  }
}

void handleSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if      (c == 'i') setState(ST_IDLE);
    else if (c == 'w') setState(ST_WAKE);
    else if (c == 'l') setState(ST_LISTENING);
    else if (c == 't') setState(ST_THINKING);
    else if (c == 's') setState(ST_SPEAKING);
    else if (c == 'a') setState(ST_ALERT);
    else if (c == 'e') setState(ST_ERROR);
    else if (c == 'z') setState(ST_SLEEP);
    else if (c == 'c') startTimer(10);
  }
}

// =====================================================================
// 9. SETUP E LOOP PRINCIPALE
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(BTN_PIN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  randomSeed(esp_random());

  Wire.begin(OLED_SDA, OLED_SCL);
  u8g2.begin();
  u8g2.setBusClock(400000);
  setState(ST_THINKING);
  xTaskCreatePinnedToCore(displayTask, "display", 8192, nullptr, 1, nullptr, 0);

  recBuffer = (int16_t*)ps_malloc(SAMPLE_RATE * MAX_REC_SECONDS * sizeof(int16_t));
  if (!recBuffer) {
    Serial.println("[ERRORE] PSRAM non rilevata! Controlla Tools -> PSRAM -> OPI PSRAM");
    setState(ST_ERROR);
    while (true) delay(1000);
  }

  setupI2S();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - wifiStart < 20000)) {
    delay(300);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[Wi-Fi] Connesso! IP: " + WiFi.localIP().toString());
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");

    // Pre-carica in PSRAM le 3 frasi del timer (con 1 retry se la prima va in timeout)
    const char* timerPhrases[] = {"Timer avviato.", "Timer annullato.", "Il timer e scaduto!"};
    for (int i = 0; i < 3; i++) {
      int before = voiceCacheCount;
      speakText(timerPhrases[i], false, true);
      if (voiceCacheCount == before) speakText(timerPhrases[i], false, true);
    }
    Serial.printf("[Audio Cache] %d frasi pronte in PSRAM\n", voiceCacheCount);

    playChimeWake();

    // Saluto neutro dinamico in base all'orario (senza lettura calendario all'avvio)
    struct tm ti;
    bool hasTime = getLocalTime(&ti, 2000);
    String saluto = "Ciao.";
    if (hasTime) {
      if (ti.tm_hour >= 5 && ti.tm_hour < 12)       saluto = "Buongiorno.";
      else if (ti.tm_hour >= 12 && ti.tm_hour < 18) saluto = "Buon pomeriggio.";
      else                                          saluto = "Buonasera.";
    }
    speakText(saluto + " Sono Layla!");
    setState(ST_IDLE);
  } else {
    Serial.println("\n[Wi-Fi] Connessione fallita!");
    setState(ST_ERROR);
  }
}

void loop() {
  uint32_t now = millis();
  handleSerial();

  // 1. Controllo scadenza TIMER (audio gia' pronto in PSRAM, zero attese)
  for (int i = 0; i < MAX_ALERTS; i++) {
    if (timers[i].active && now >= timers[i].endMillis) {
      timers[i].active = false;
      String lbl = timers[i].label;
      timers[i].label = "";

      setState(ST_ALERT);
      for (int b = 0; b < 3; b++) {
        playTone(880.0f, 180);
        delay(120);
      }
      if (lbl.length() > 0) {
        speakText("Il timer " + lbl + " e scaduto!", true);
      } else {
        speakText("Il timer e scaduto!", true);
      }
      setState(ST_ALERT);
    }
  }

  // 2. Controllo scadenza PROMEMORIA LOCALE
  for (int i = 0; i < MAX_ALERTS; i++) {
    if (reminders[i].active && now >= reminders[i].endMillis) {
      reminders[i].active = false;
      String lbl = reminders[i].label;
      reminders[i].label = "";

      setState(ST_ALERT);
      for (int b = 0; b < 2; b++) {
        playTone(660.0f, 150);
        delay(100);
        playTone(880.0f, 200);
        delay(120);
      }
      if (lbl.length() > 0) {
        speakText("Promemoria: " + lbl, true);
      } else {
        speakText("Hai un promemoria!", true);
      }
      setState(ST_ALERT);
    }
  }

  // 3. Transizioni automatiche di stato (Sleep, fine Alert, fine Error)
  int st = gState;
  uint32_t since = gStateSince;
  uint32_t inState = (now >= since) ? (now - since) : 0;

  if (st == ST_ALERT && inState > 8000) {
    setState(syncActiveTimerDisplay() ? ST_TIMER : ST_IDLE);
  } else if (st == ST_ERROR && inState > 4000) {
    setState(syncActiveTimerDisplay() ? ST_TIMER : ST_IDLE);
  } else if (st == ST_IDLE && inState > SLEEP_AFTER_MS) {
    setState(ST_SLEEP);
  }

  // 4. Gestione pulsante fisico con antirimbalzo (GPIO 12)
  static bool btnStable = false;
  static bool btnLast = false;
  static uint32_t btnDebounce = 0;
  static unsigned long lastCommandEnd = 0;

  bool btnRaw = (digitalRead(BTN_PIN) == LOW);
  if (btnRaw != btnLast) {
    btnLast = btnRaw;
    btnDebounce = now;
  }

  if ((now - btnDebounce) > 25 && btnRaw != btnStable) {
    btnStable = btnRaw;
    if (btnStable) {
      if (gState == ST_ALERT) {
        setState(syncActiveTimerDisplay() ? ST_TIMER : ST_IDLE);
      } else if (now - lastCommandEnd >= 1000) {
        setState(ST_WAKE);
      }
    } else {
      if (gState == ST_WAKE) {
        processVoiceCommand();
        lastCommandEnd = millis();
      }
    }
  }

  // 5. LED di stato
  bool ledOn = true;
  if (gState == ST_LISTENING) {
    ledOn = ((now / 150) % 2) == 0;
  } else if (gState == ST_ALERT) {
    ledOn = ((now / 220) % 2) == 0;
  }
  digitalWrite(LED_PIN, ledOn ? HIGH : LOW);

  delay(5);
}