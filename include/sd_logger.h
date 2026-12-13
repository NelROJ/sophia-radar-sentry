#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <Wire.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "board_config.h"

class SdLogger {
public:
    bool begin() {
        // Garante os dois Chip Selects desativados antes de iniciar o barramento SPI
        pinMode(PIN_TFT_CS, OUTPUT);
        digitalWrite(PIN_TFT_CS, HIGH);
        pinMode(PIN_SD_CS, OUTPUT);
        digitalWrite(PIN_SD_CS, HIGH);

        SPI.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, PIN_SD_CS);

        // 8 MHz oferece excelente estabilidade com jumpers na bancada
        if (!SD.begin(PIN_SD_CS, SPI, 8000000)) {
            _ready = false;
            Serial.println("[SD] Cartao nao detectado no slot da placa Sense.");
            return false;
        }

        if (SD.cardType() == CARD_NONE) {
            _ready = false;
            Serial.println("[SD] Nenhum cartao inserido.");
            return false;
        }

        _cardMb = static_cast<uint32_t>(SD.cardSize() / (1024ULL * 1024ULL));

        if (!SD.exists("/sentry")) {
            SD.mkdir("/sentry");
        }

        scanExistingFiles();
        ensureCsvHeader();

        _ready = true;
        Serial.printf("[SD] Pronto! Capacidade: %lu MB | Fotos: %lu | Proximo: IMG_%04lu.JPG\n",
                      static_cast<unsigned long>(_cardMb),
                      static_cast<unsigned long>(_savedCount),
                      static_cast<unsigned long>(_nextIdx));
        return true;
    }

    bool isReady() const        { return _ready; }
    uint32_t savedCount() const { return _savedCount; }
    uint32_t cardSizeMb() const { return _cardMb; }
    String lastFile() const     { return _lastFile; }

    bool saveSnapshot(const uint8_t *jpgBuf, size_t jpgLen,
                      const char *reason, float distM, float angleDeg) {
        if (!_ready || jpgBuf == nullptr || jpgLen == 0) return false;

        char path[40];
        snprintf(path, sizeof(path), "/sentry/IMG_%04lu.JPG",
                 static_cast<unsigned long>(_nextIdx));

        File f = SD.open(path, FILE_WRITE);
        if (!f) {
            Serial.println("[SD] ERRO ao criar arquivo JPEG.");
            return false;
        }

        size_t written = f.write(jpgBuf, jpgLen);
        f.close();

        if (written != jpgLen) {
            Serial.printf("[SD] ERRO: gravou %u de %u bytes.\n",
                          static_cast<unsigned>(written),
                          static_cast<unsigned>(jpgLen));
            return false;
        }

        _lastFile = String(path);
        _nextIdx++;
        _savedCount++;

        appendEventCsv(reason, distM, angleDeg, path, jpgLen);
        Serial.printf("[SD] Salvo %s (%u bytes | %s | %.2fm)\n",
                      path, static_cast<unsigned>(jpgLen), reason,
                      static_cast<double>(distM));
        return true;
    }

    // Registra eventos de sistema (ex.: OVERHEAT, AUDIO, VOZ) no mesmo events.csv
    bool logEvent(const char *reason, float distM, float angleDeg,
                  const char *detail, size_t bytes = 0) {
        if (!_ready) return false;
        appendEventCsv(reason, distM, angleDeg, detail ? detail : "-", bytes);
        return true;
    }

private:
    bool     _ready      = false;
    uint32_t _cardMb     = 0;
    uint32_t _nextIdx    = 1;
    uint32_t _savedCount = 0;
    String   _lastFile   = "";

    static uint8_t bcdToDec(uint8_t val) {
        return static_cast<uint8_t>((val / 16) * 10 + (val % 16));
    }

    static String currentTimestamp() {
        char ts[32];

        // 1. Tenta horario sincronizado via NTP (Wi-Fi STA com internet)
        time_t now = time(nullptr);
        if (now > 1700000000L) {
            struct tm tmInfo;
            localtime_r(&now, &tmInfo);
            snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d",
                     tmInfo.tm_year + 1900, tmInfo.tm_mon + 1, tmInfo.tm_mday,
                     tmInfo.tm_hour, tmInfo.tm_min, tmInfo.tm_sec);
            return String(ts);
        }

#if USE_EXPANSION_BASE
        // 2. Tenta o RTC PCF8563 da Expansion Board Base (se houver pilha moeda)
        Wire.beginTransmission(ADDR_RTC);
        Wire.write(0x02);
        if (Wire.endTransmission(false) == 0 && Wire.requestFrom(ADDR_RTC, (uint8_t)7) == 7) {
            uint8_t r[7];
            for (int i = 0; i < 7; i++) r[i] = Wire.read();
            bool vl = (r[0] & 0x80) != 0;
            int sec = bcdToDec(r[0] & 0x7F);
            int min = bcdToDec(r[1] & 0x7F);
            int hr  = bcdToDec(r[2] & 0x3F);
            int day = bcdToDec(r[3] & 0x3F);
            int mon = bcdToDec(r[5] & 0x1F);
            int yr  = 2000 + bcdToDec(r[6]);
            if (!vl && yr >= 2024 && yr <= 2099 && mon >= 1 && mon <= 12 && day >= 1 && day <= 31) {
                snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d",
                         yr, mon, day, hr, min, sec);
                return String(ts);
            }
        }
#endif

        // 3. Fallback offline sem bateria no RTC: segundos desde o boot
        snprintf(ts, sizeof(ts), "UP+%lus", static_cast<unsigned long>(millis() / 1000UL));
        return String(ts);
    }

    void scanExistingFiles() {
        _nextIdx    = 1;
        _savedCount = 0;

        File dir = SD.open("/sentry");
        if (!dir || !dir.isDirectory()) return;

        File entry = dir.openNextFile();
        while (entry) {
            if (!entry.isDirectory()) {
                const char *full = entry.name();
                const char *base = strrchr(full, '/');
                base = base ? (base + 1) : full;

                unsigned long num = 0;
                if (sscanf(base, "IMG_%lu.JPG", &num) == 1 ||
                    sscanf(base, "IMG_%lu.jpg", &num) == 1) {
                    if (num >= _nextIdx) _nextIdx = num + 1;
                    _savedCount++;
                }
            }
            entry.close();
            entry = dir.openNextFile();
        }
        dir.close();
    }

    void ensureCsvHeader() {
        if (!SD.exists("/sentry/events.csv")) {
            File f = SD.open("/sentry/events.csv", FILE_WRITE);
            if (f) {
                f.println("timestamp,motivo,distancia_m,angulo_deg,arquivo_ou_detalhe,bytes");
                f.close();
            }
        }
    }

    void appendEventCsv(const char *reason, float distM, float angleDeg,
                        const char *detail, size_t bytes) {
        File f = SD.open("/sentry/events.csv", FILE_APPEND);
        if (!f) return;

        String ts = currentTimestamp();
        char line[160];
        snprintf(line, sizeof(line), "%s,%s,%.2f,%.1f,%s,%u",
                 ts.c_str(),
                 reason ? reason : "EVENTO",
                 static_cast<double>(distM),
                 static_cast<double>(angleDeg),
                 detail ? detail : "-",
                 static_cast<unsigned>(bytes));
        f.println(line);
        f.close();
    }
};