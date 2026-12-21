# layla-esp32-assistant
Assistente vocale standalone su ESP32-S3 con Gemini Flash-Lite, VoiceRSS, timer, funzioni promemoria, Google Calendar e feedback da display OLED.
## Hardware necessario

| Componente | Ruolo | Note |
| :--- | :--- | :--- |
| **ESP32-S3** (con PSRAM) | Microcontrollore principale e Wi-Fi | Consigliato con almeno 8 MB PSRAM per audio e cache |
| **INMP441** | Microfono digitale I2S | Acquisizione audio vocale |
| **MAX98357A** | Amplificatore digitale I2S | Pilotaggio altoparlante |
| **Altoparlante** | Uscita audio | Consigliato da 4 Ω 3 W |
| **Display OLED I2C** | Feedback visivo / espressioni | SSD1306 gestito con libreria U8g2 (risoluzione 128×64, dimensioni 0,96')|
| **Pulsante** | Attivazione / controllo | Collegato verso GND |
| **LED di stato** | Indicazione stato hardware | Con resistenza in serie appropriata (220 Ω)|
| **Alimentatore USB 5 V / 2 A** | Alimentazione stabile | Consigliato per evitare cali durante Wi-Fi + audio |

## Collegamenti (Pinout)

| Modulo | Pin Modulo | Pin ESP32-S3 |
| :--- | :--- | :--- |
| **Display OLED (I2C)** | SDA | GPIO 4 |
| **Display OLED (I2C)** | SCL | GPIO 5 |
| **INMP441 (Microfono I2S)** | WS (LRCLK) | GPIO 6 |
| **INMP441 (Microfono I2S)** | SCK (BCLK) | GPIO 7 |
| **INMP441 (Microfono I2S)** | SD (DOUT) | GPIO 15 |
| **MAX98357A (Amplificatore I2S)** | DIN | GPIO 9 |
| **MAX98357A (Amplificatore I2S)** | BCLK | GPIO 10 |
| **MAX98357A (Amplificatore I2S)** | LRC | GPIO 11 |
| **Pulsante** | Un capo (altro capo a GND) | GPIO 12 |
| **LED di stato** | Anodo (via resistenza) | GPIO 16 |

Collega inoltre `VCC` (`3.3V` o `5V` secondo le specifiche del singolo modulo) e `GND` in comune.

## Librerie richieste (Arduino IDE)

Oltre al pacchetto schede **esp32** (con supporto a `driver/i2s.h`), installa dal **Gestore Librerie** solo queste **2 librerie esterne**:
- **ArduinoJson** (`<ArduinoJson.h>`)
- **U8g2** (`<U8g2lib.h>`)

Tutte le altre (`Arduino.h`, `WiFi.h`, `WiFiClientSecure.h`, `HTTPClient.h`, `Wire.h`, `driver/i2s.h`, `math.h`, `time.h`) sono già incluse nel core ESP32 o nella libreria standard.

## Parametri audio principali

| Parametro | Valore | Significato |
| :--- | :--- | :--- |
| `SAMPLE_RATE` | `16000` Hz | Frequenza di campionamento audio |
| `FRAME_STEP` | `160` campioni | Finestra di analisi da 10 ms |
| `MAX_REC_SECONDS` | `8` s | Durata massima di una registrazione (si chiude prima sul silenzio) |
| `VOICE_RMS_THRESHOLD` | `1200.0f` | Soglia per cancellare rumori di sottofondo |
| `SILENCE_STOP_FRAMES` | `80` frame | `0.80 s` di silenzio continuo per terminare la registrazione |
