# Layla — Assistente Vocale su ESP32-S3

Assistente vocale standalone costruito su **ESP32-S3** con intelligenza artificiale, sintesi vocale, gestione di timer e promemoria locali, meteo, integrazione con **Google Calendar** e interfaccia espressiva su display OLED.

> **Portfolio del progetto:** [INSERISCI_LINK_GOOGLE_SITES]  
> **Video demo:** [INSERISCI_LINK_VIDEO_OPZIONALE]

## Come funziona

```text
Voce → INMP441 (I2S) → ESP32-S3 (filtro silenzio) → Gemini API
                                                         │
      ┌───────────────────┬──────────────────────┬───────┴────────────────┐
      ▼                   ▼                      ▼                        ▼
Risposta vocale     Timer / Promemoria     Google Calendar              Meteo
(VoiceRSS→PSRAM)    (fino a 5 + cache)   (Google Apps Script)        (Open-Meteo)
      │                   │                      │                        │
      └───────────────────┴──────────────────────┴───────┬────────────────┘
                                                         ▼
                                            MAX98357A (I2S) + Altoparlante
                                            + Animazioni su OLED (Core 0)
```

Il firmware gestisce il rendering grafico del display su **Core 0** e audio/rete su **Core 1**, lavorando interamente in **RAM/PSRAM** senza scritture continue sulla memoria flash: è sicuro da spegnere staccando l'alimentazione (timer e promemoria attivi si azzerano al riavvio).

## Hardware necessario

| Componente | Ruolo | Note |
| :--- | :--- | :--- |
| **ESP32-S3** (con PSRAM) | Microcontrollore principale e Wi-Fi | Richiesta PSRAM (es. **OPI PSRAM**) per buffer audio e cache |
| **INMP441** | Microfono digitale I2S | Acquisizione audio a 16 kHz |
| **MAX98357A** | Amplificatore digitale I2S | Uscita audio verso altoparlante |
| **Altoparlante** | Riproduzione vocale | **4 Ω 3 W** |
| **Display OLED I2C** | Interfaccia espressiva | **SSD1306 0,96" 128×64** (bus I2C a 400 kHz) |
| **Pulsante** | Attivazione / stop allarme | Configurato `INPUT_PULLUP` verso `GND` |
| **LED di stato** | Feedback visivo hardware | Con resistenza in serie da **220 Ω** |
| **Alimentatore USB 5 V / 2 A** | Alimentazione stabile | Consigliato per picchi Wi-Fi + audio |

## Collegamenti (Pinout)

| Modulo | Pin Modulo | Pin ESP32-S3 |
| :--- | :--- | :--- |
| **Display OLED (I2C)** | SDA | GPIO 4 |
| **Display OLED (I2C)** | SCL | GPIO 5 |
| **INMP441 (I2S RX)** | WS (LRCLK) | GPIO 6 |
| **INMP441 (I2S RX)** | SCK (BCLK) | GPIO 7 |
| **INMP441 (I2S RX)** | SD (DOUT) | GPIO 15 |
| **MAX98357A (I2S TX)** | DIN | GPIO 9 |
| **MAX98357A (I2S TX)** | BCLK | GPIO 10 |
| **MAX98357A (I2S TX)** | LRC | GPIO 11 |
| **Pulsante** | Un capo (altro capo a `GND`) | GPIO 12 |
| **LED di stato** | Anodo (via resistenza da 220 Ω) | GPIO 16 |

Collega inoltre `VCC` (`3.3V` o `5V` secondo le specifiche di ciascun modulo) e `GND` in comune.

## Guida alla creazione

### 1. Servizi e chiavi API
- **Google Gemini:** crea una API key su [Google AI Studio](https://aistudio.google.com/) per chiamare un modello compatibile con audio in ingresso, risposta JSON e `generateContent` (impostato in `GEMINI_MODEL`).
- **VoiceRSS:** crea una API key gratuita su [VoiceRSS](https://www.voicerss.org/) per la sintesi vocale in italiano (`hl=it-it`, formato `WAV 16 kHz 16 bit mono`).
- **Google Calendar:** crea un progetto su [Google Apps Script](https://script.google.com/) collegato al tuo [Google Calendar](https://calendar.google.com/) e pubblicalo come Web App (accesso impostato su *Chiunque*) per gestire le azioni JSON `create` e `list`, annotando l'URL finale solo in locale dentro `Layla.ino`.
- **Meteo (Open-Meteo):** servizio [Open-Meteo](https://open-meteo.com/), non richiede alcuna chiave API (default impostato su Milano; modificabile nella Sezione 8 di `Layla.ino`).

### 2. Configurazione Arduino IDE
1. **Installa il core ESP32:** dal **Gestore Schede** installa il pacchetto **esp32**.
2. **Seleziona la scheda ESP32-S3** *(passaggio obbligatorio prima di compilare)*: vai in **Strumenti → Scheda → esp32** e scegli il modello della tua scheda (di solito **`ESP32S3 Dev Module`**, oppure la voce specifica stampata sulla scheda). In alternativa puoi cliccare il menu a tendina in alto e scegliere **Seleziona altra scheda e porta...**.
   - *Nota:* se premi **Verifica** senza aver selezionato la scheda compare `Compilation error: FQBN mancante (Fully Qualified Board Name)`: non è un errore del codice, basta scegliere la scheda.
3. **Abilita la PSRAM:** apri **Strumenti → PSRAM** e imposta **`OPI PSRAM`** (la modalità prevista dal firmware; se la tua scheda monta un tipo diverso di PSRAM, seleziona quello indicato nelle sue specifiche).
4. **Installa le librerie esterne:** dal **Gestore Librerie** installa solo queste **2 librerie**:
   - **ArduinoJson** (v7, usato con `JsonDocument`)
   - **U8g2** (`U8g2lib.h`)

Tutte le altre librerie (`WiFi`, `WiFiClientSecure`, `HTTPClient`, `Wire`, `driver/i2s.h`, `math.h`, `time.h`) sono incluse nel core ESP32 o nella libreria standard.

### 3. Configurazione credenziali e modello AI in `Layla.ino`
1. Inserisci `Layla.ino` in una cartella chiamata **`Layla`** e aprilo con Arduino IDE.
2. Nella **Sezione 1** (commentata in cima al file) sostituisci i segnaposto con i tuoi dati reali:
   - `WIFI_SSID` (solo rete **2.4 GHz**) e `WIFI_PASS`
   - `GEMINI_API_KEY`
   - `TTS_API_KEY`
   - `CALENDAR_URL`
3. Se in futuro il modello predefinito diventasse obsoleto o preferissi usarne un altro, aggiorna la costante **`GEMINI_MODEL`** sempre nella **Sezione 1** (controllando l'eventuale versione API `v1beta` nella Sezione 8 se necessario).

### 4. Verifica, caricamento e test iniziale
1. **Compilazione di prova (opzionale, senza cavo USB):** premi **Verifica** (icona del segno di spunta). La prima compilazione può richiedere da qualche decina di secondi a un paio di minuti; al termine vedrai nella scheda **Output** le percentuali di memoria occupata.
2. **Selezione porta e upload:** collega l'ESP32-S3 via USB, apri **Strumenti → Porta** e seleziona la porta seriale comparsa (`COM...` su Windows o `/dev/cu.usb...` su macOS), quindi avvia il **Caricamento**. **Non scollegare la scheda** finché l'upload non risulta completato.
3. **Controllo sul Serial Monitor:** aprilo a **`115200` baud**; dovresti vedere connessione Wi-Fi, IP assegnato, numero di frasi pre-caricate in cache PSRAM, saluto neutro sincronizzato via NTP (`CET-1CEST`) e stato `[stato] 0` (riposo).
4. **Primo comando vocale:** premi e rilascia il pulsante su `GPIO 12` per parlare (premendolo durante un allarme, lo zittisci).

### 5. Comandi seriali rapidi di test (115200 baud)
Inviando un singolo carattere dal Serial Monitor puoi testare le animazioni OLED senza parlare:
`i` (idle), `w` (wake), `l` (listening), `t` (thinking), `s` (speaking), `a` (alert), `e` (error), `z` (sleep), `c` (timer dimostrativo da 10 s).

## Parametri audio e comportamento

| Parametro | Valore | Significato |
| :--- | :--- | :--- |
| `SAMPLE_RATE` | `16000` Hz | Campionamento audio I2S |
| `FRAME_STEP` | `160` campioni | Analisi energia ogni 10 ms |
| `MAX_REC_SECONDS` | `8` s | Durata massima registrazione (chiude prima su silenzio) |
| `VOICE_RMS_THRESHOLD` | `1200.0f` | Soglia per filtrare rumori di fondo e ventole |
| `SILENCE_STOP_FRAMES` | `80` frame | `0.80 s` di silenzio continuo per fermare l'ascolto |
| `SLEEP_AFTER_MS` | `120000` ms | Entra in `ST_SLEEP` (contrasto ridotto) dopo 2 minuti |
| `DISPLAY_OFF_AFTER_MS` | `180000` ms | Spegne il display OLED dopo altri 3 minuti |

## Sfide tecniche affrontate e soluzioni

- **Eliminazione del blocco infinito in attesa ("thinking loop"):** quando Gemini restituiva errori (`HTTP 503`, `-1`, `-11`) o la rete rallentava, il download audio poteva restare bloccato lasciando il display fermo su `ST_THINKING`. L'adozione di **`HTTP/1.0`** e di **timeout espliciti** (VoiceRSS: connessione `5 s` / download `8 s`; Gemini: `6 s` / `14 s`; Google Calendar: `6 s` / `12 s` per `POST` e `GET` redirect; Open-Meteo: `5 s` / `8 s`) garantisce il rientro pulito allo stato di errore (`ST_ERROR`, 4 s) e poi al normale funzionamento.
- **Calibrazione della soglia microfonica:** alzare `VOICE_RMS_THRESHOLD` a `1200.0f` (richiedendo 3 frame consecutivi sopra soglia per resettare il silenzio) permette di chiudere le registrazioni al termine della frase invece di saturare gli `8 s`, riducendo drasticamente il peso del JSON inviato a Gemini.
- **Cache audio in PSRAM e avvio rapido:** all'accensione vengono pre-caricate in PSRAM le 3 frasi ricorrenti del timer (`MAX_VOICE_CACHE = 8`, fino a `160 KB` ciascuna) per riproduzione istantanea, mentre la lettura automatica del calendario all'avvio è stata rimossa a favore di un saluto orario via NTP.

## Sicurezza e limiti noti
- **Attenzione alle credenziali:** ricordati di non caricare mai online copie di `Layla.ino` con chiavi API, password Wi-Fi o URL privati reali nella Sezione 1.
- **TLS in prototipo:** le chiamate HTTPS utilizzano `client.setInsecure()` per semplicità su microcontrollore; in un ambiente di produzione andrebbe sostituita con la verifica esplicita dei certificati CA.
- **Rete e alimentazione:** richiesta una rete Wi-Fi **2.4 GHz**. Timer e promemoria attivi vivono solo in RAM e si azzerano allo spegnimento.

## Link utili

| Servizio | Link ufficiale | A cosa serve |
| :--- | :--- | :--- |
| **Google AI Studio** | [aistudio.google.com](https://aistudio.google.com/) | Creare e gestire la `GEMINI_API_KEY` |
| **VoiceRSS** | [voicerss.org](https://www.voicerss.org/) | Registrarsi e ottenere la `TTS_API_KEY` per la sintesi vocale |
| **Google Apps Script** | [script.google.com](https://script.google.com/) | Creare la Web App ponte per leggere e aggiungere eventi |
| **Google Calendar** | [calendar.google.com](https://calendar.google.com/) | Gestire gli eventi del proprio calendario personale |
| **Open-Meteo** | [open-meteo.com](https://open-meteo.com/) | Documentazione dell'API meteo gratuita (senza chiave) |

> **Nota sulla privacy:** non pubblicare mai su GitHub il link personale della tua Web App di Google Apps Script (`https://script.google.com/macros/s/.../exec`) né link di condivisione privati del tuo calendario.

## Nota sull'uso dell'IA
La stesura di parte del codice C++ è stata supportata da strumenti di IA generativa. La progettazione del sistema, la scelta e il cablaggio dell'hardware, l'integrazione delle API, l'analisi dei log sul Serial Monitor, il debug, la calibrazione microfonica e le scelte architetturali sono stati eseguiti e verificati direttamente da me.
