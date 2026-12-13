#pragma once
#include <Arduino.h>
#include <SD.h>
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <driver/i2s_pdm.h>
#include "board_config.h"

#if ENABLE_VOICE_MODEL
#include <sophia-voice_inferencing.h>
#endif

enum class VoiceCommand {
    NONE,
    CAMERA_ON,
    CAMERA_OFF,
    RADAR_MODE,
    TAKE_PHOTO,
    RECORD_AUDIO
};

class AudioVoiceEngine {
public:
    static constexpr uint32_t SAMPLE_RATE = 16000;
    static constexpr size_t   CHUNK_SAMPLES = 512; // 32 ms por bloco DMA
#if ENABLE_VOICE_MODEL
    static constexpr size_t   VOICE_WIN_LEN = EI_CLASSIFIER_RAW_SAMPLE_COUNT;
#else
    static constexpr size_t   VOICE_WIN_LEN = 16000;
#endif
    static constexpr uint32_t WAV_CLIP_SEC    = 5;
    static constexpr size_t   WAV_MAX_SAMPLES = SAMPLE_RATE * WAV_CLIP_SEC;
    static constexpr float    VOICE_THRESHOLD = 0.70f; // Limiar de disparo (62%)

    bool begin() {
        _ringMutex = xSemaphoreCreateMutex();
        if (_ringMutex == nullptr) return false;

        i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
        chan_cfg.dma_desc_num  = 8;
        chan_cfg.dma_frame_num = CHUNK_SAMPLES;

        if (i2s_new_channel(&chan_cfg, nullptr, &_rxHandle) != ESP_OK) {
            Serial.println("[Audio] ERRO ao criar canal I2S PDM.");
            _rxHandle = nullptr;
            return false;
        }

        i2s_pdm_rx_clk_config_t  clk_cfg  = I2S_PDM_RX_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
        i2s_pdm_rx_slot_config_t slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);

        i2s_pdm_rx_gpio_config_t gpio_cfg;
        memset(&gpio_cfg, 0, sizeof(gpio_cfg));
        gpio_cfg.clk                  = static_cast<gpio_num_t>(PIN_MIC_CLK);  // GPIO42
        gpio_cfg.din                  = static_cast<gpio_num_t>(PIN_MIC_DATA); // GPIO41
        gpio_cfg.invert_flags.clk_inv = false;

        i2s_pdm_rx_config_t pdm_rx_cfg;
        memset(&pdm_rx_cfg, 0, sizeof(pdm_rx_cfg));
        pdm_rx_cfg.clk_cfg  = clk_cfg;
        pdm_rx_cfg.slot_cfg = slot_cfg;
        pdm_rx_cfg.gpio_cfg = gpio_cfg;

        if (i2s_channel_init_pdm_rx_mode(_rxHandle, &pdm_rx_cfg) != ESP_OK) {
            Serial.println("[Audio] ERRO ao configurar modo PDM RX (GPIO42/41).");
            i2s_del_channel(_rxHandle);
            _rxHandle = nullptr;
            return false;
        }

        if (i2s_channel_enable(_rxHandle) != ESP_OK) {
            Serial.println("[Audio] ERRO ao ativar canal I2S PDM.");
            i2s_del_channel(_rxHandle);
            _rxHandle = nullptr;
            return false;
        }

        _voiceRing = static_cast<int16_t *>(ps_malloc(VOICE_WIN_LEN * sizeof(int16_t)));
        _inferSnap = static_cast<int16_t *>(ps_malloc(VOICE_WIN_LEN * sizeof(int16_t)));
        _wavBuf    = static_cast<int16_t *>(ps_malloc(WAV_MAX_SAMPLES * sizeof(int16_t)));

        if (_voiceRing != nullptr) memset(_voiceRing, 0, VOICE_WIN_LEN * sizeof(int16_t));
        if (_inferSnap != nullptr) memset(_inferSnap, 0, VOICE_WIN_LEN * sizeof(int16_t));

        _ready = (_voiceRing != nullptr && _inferSnap != nullptr);
        if (_ready) {
            // Captura continua no Core 0 evita cortes durante desenho do TFT/OLED no Core 1
            xTaskCreatePinnedToCore(
                captureTaskEntry, "audio_pdm", 4096, this, 2, &_captureTask, 0);
        }

#if ENABLE_VOICE_MODEL
        Serial.printf("[Audio] Microfone PDM 16kHz (Core 0) %s | Edge Impulse: %u amostras (%d Hz)\n",
                      _ready ? "OK" : "ERRO PSRAM",
                      static_cast<unsigned>(EI_CLASSIFIER_RAW_SAMPLE_COUNT),
                      static_cast<int>(EI_CLASSIFIER_FREQUENCY));
#else
        Serial.printf("[Audio] Microfone PDM 16kHz (Core 0) %s | Modo Ambiente (.WAV)\n",
                      _ready ? "OK" : "ERRO PSRAM");
#endif
        return _ready;
    }

    // Chamado no loop() (Core 1): salva .WAV pronto no SD e roda inferencia de voz
    VoiceCommand update(bool sdReady) {
        if (!_ready) return VoiceCommand::NONE;

        if (_wavReadyToFlush) {
            _wavReadyToFlush = false;
            if (sdReady) {
                flushWavToSd();
            }
        }

#if ENABLE_VOICE_MODEL
        uint32_t now = millis();
        if (_voiceEnabled && !_recordingWav && _ringFilled &&
            _levelPct >= 5 && (now - _lastInferMs >= 550) && (now - _lastCmdMs >= 1800)) {
            _lastInferMs = now;
            VoiceCommand cmd = runEdgeImpulse();
            if (cmd != VoiceCommand::NONE) {
                _lastCmdMs = now;
                return cmd;
            }
        }
#endif
        return VoiceCommand::NONE;
    }

    bool startWavRecording(bool sdReady) {
        if (!_ready || !sdReady || _wavBuf == nullptr || _recordingWav || _wavReadyToFlush) {
            return false;
        }
        _wavPos       = 0;
        _recordingWav = true;
        Serial.println("[Audio] Iniciando gravacao ambiente (.WAV 5s)...");
        return true;
    }

    bool consumeLastSavedWav(String &outPath, uint32_t &outBytes) {
        if (!_wavJustSaved) return false;
        _wavJustSaved = false;
        outPath       = _lastWavFile;
        outBytes      = _lastWavBytes;
        return true;
    }

    void setVoiceEnabled(bool en) { _voiceEnabled = en; }
    bool isVoiceEnabled() const   { return _voiceEnabled; }
    bool isReady() const          { return _ready; }
    bool isRecording() const      { return _recordingWav; }
    uint8_t levelPct() const      { return _levelPct; }
    uint32_t wavCount() const     { return _wavCount; }
    String lastWavFile() const    { return _lastWavFile; }
    String lastVoiceLabel() const { return _lastVoiceLabel; }

private:
    i2s_chan_handle_t _rxHandle    = nullptr;
    TaskHandle_t      _captureTask = nullptr;
    SemaphoreHandle_t _ringMutex   = nullptr;

    bool              _ready           = false;
    bool              _voiceEnabled    = true;
    volatile bool     _ringFilled      = false;
    volatile bool     _recordingWav    = false;
    volatile bool     _wavReadyToFlush = false;
    bool              _wavJustSaved    = false;

    int16_t          *_voiceRing       = nullptr;
    int16_t          *_inferSnap       = nullptr;
    size_t            _ringHead        = 0;
    size_t            _totalCaptured   = 0;
    float             _dcOffset        = 0.0f;

    int16_t          *_wavBuf          = nullptr;
    size_t            _wavPos          = 0;
    volatile uint8_t  _levelPct        = 0;
    uint32_t          _wavCount        = 0;
    uint32_t          _nextWavIdx      = 1;
    uint32_t          _lastWavBytes    = 0;
    uint32_t          _lastInferMs     = 0;
    uint32_t          _lastCmdMs       = 0;
    String            _lastWavFile     = "";
    String            _lastVoiceLabel  = ENABLE_VOICE_MODEL ? "Ouvindo..." : "Modo WAV";

    static void captureTaskEntry(void *arg) {
        static_cast<AudioVoiceEngine *>(arg)->captureLoop();
    }

    void captureLoop() {
        int16_t chunk[CHUNK_SAMPLES];
        while (true) {
            size_t bytesRead = 0;
            esp_err_t err = i2s_channel_read(_rxHandle, chunk, sizeof(chunk), &bytesRead, 100);
            if ((err != ESP_OK && err != ESP_ERR_TIMEOUT) || bytesRead == 0) {
                vTaskDelay(pdMS_TO_TICKS(5));
                continue;
            }

            size_t count = bytesRead / sizeof(int16_t);
            double sumSq = 0.0;

            for (size_t i = 0; i < count; i++) {
                // Remove nivel DC do microfone PDM e aplica ganho 4x com limitador
                float raw = static_cast<float>(chunk[i]);
                _dcOffset = (_dcOffset * 0.995f) + (raw * 0.005f);
                float centered = (raw - _dcOffset) * 4.0f;
                if (centered > 32767.0f) centered = 32767.0f;
                if (centered < -32768.0f) centered = -32768.0f;

                int16_t sample = static_cast<int16_t>(centered);
                chunk[i] = sample;
                sumSq += static_cast<double>(sample) * static_cast<double>(sample);
            }

            if (xSemaphoreTake(_ringMutex, pdMS_TO_TICKS(15)) == pdTRUE) {
                for (size_t i = 0; i < count; i++) {
                    _voiceRing[_ringHead] = chunk[i];
                    _ringHead = (_ringHead + 1) % VOICE_WIN_LEN;
                }
                xSemaphoreGive(_ringMutex);
            }

            _totalCaptured += count;
            if (!_ringFilled && _totalCaptured >= VOICE_WIN_LEN) {
                _ringFilled = true;
            }

            if (_recordingWav && _wavBuf != nullptr) {
                for (size_t i = 0; i < count && _wavPos < WAV_MAX_SAMPLES; i++) {
                    _wavBuf[_wavPos++] = chunk[i];
                }
                if (_wavPos >= WAV_MAX_SAMPLES) {
                    _recordingWav    = false;
                    _wavReadyToFlush = true;
                }
            }

            float rms = sqrtf(static_cast<float>(sumSq / static_cast<double>(count)));
            float pct = (rms / 4500.0f) * 100.0f;
            if (pct > 100.0f) pct = 100.0f;
            _levelPct = static_cast<uint8_t>(pct * 0.45f + _levelPct * 0.55f);
        }
    }

    static void writeWavHeader(File &f, uint32_t dataBytes) {
        uint8_t hdr[44];
        uint32_t fileSize = dataBytes + 36;
        uint32_t byteRate = SAMPLE_RATE * 2;

        memcpy(hdr + 0, "RIFF", 4);
        memcpy(hdr + 4, &fileSize, 4);
        memcpy(hdr + 8, "WAVEfmt ", 8);
        uint32_t sub1 = 16;
        uint16_t fmt  = 1;
        uint16_t ch   = 1;
        uint32_t sr   = SAMPLE_RATE;
        uint16_t blk  = 2;
        uint16_t bps  = 16;
        memcpy(hdr + 16, &sub1, 4);
        memcpy(hdr + 20, &fmt, 2);
        memcpy(hdr + 22, &ch, 2);
        memcpy(hdr + 24, &sr, 4);
        memcpy(hdr + 28, &byteRate, 4);
        memcpy(hdr + 32, &blk, 2);
        memcpy(hdr + 34, &bps, 2);
        memcpy(hdr + 36, "data", 4);
        memcpy(hdr + 40, &dataBytes, 4);
        f.write(hdr, sizeof(hdr));
    }

    void flushWavToSd() {
        if (!SD.exists("/sentry")) SD.mkdir("/sentry");

        char path[40];
        while (true) {
            snprintf(path, sizeof(path), "/sentry/AUD_%04lu.WAV",
                     static_cast<unsigned long>(_nextWavIdx));
            if (!SD.exists(path)) break;
            _nextWavIdx++;
        }

        File f = SD.open(path, FILE_WRITE);
        if (!f) {
            Serial.println("[Audio] ERRO ao criar arquivo .WAV no SD.");
            return;
        }

        uint32_t dataBytes = static_cast<uint32_t>(_wavPos * sizeof(int16_t));
        writeWavHeader(f, dataBytes);
        f.write(reinterpret_cast<const uint8_t *>(_wavBuf), dataBytes);
        f.close();

        _lastWavFile  = String(path);
        _lastWavBytes = dataBytes + 44;
        _wavJustSaved = true;
        _nextWavIdx++;
        _wavCount++;
        Serial.printf("[Audio] Gravado %s (%lu bytes)\n",
                      path, static_cast<unsigned long>(_lastWavBytes));
    }

#if ENABLE_VOICE_MODEL
    static AudioVoiceEngine *&activeRef() {
        static AudioVoiceEngine *inst = nullptr;
        return inst;
    }

    static bool eqNoCase(const char *a, const char *b) {
        if (a == nullptr || b == nullptr) return false;
        while (*a && *b) {
            if (tolower(static_cast<unsigned char>(*a)) !=
                tolower(static_cast<unsigned char>(*b))) {
                return false;
            }
            a++;
            b++;
        }
        return (*a == '\0' && *b == '\0');
    }

    static VoiceCommand mapLabelToCommand(const char *lbl) {
        if (eqNoCase(lbl, "desligar")) return VoiceCommand::CAMERA_OFF;
        if (eqNoCase(lbl, "camera") || eqNoCase(lbl, "câmera")) return VoiceCommand::CAMERA_ON;
        if (eqNoCase(lbl, "radar")) return VoiceCommand::RADAR_MODE;
        if (eqNoCase(lbl, "foto")) return VoiceCommand::TAKE_PHOTO;
        if (eqNoCase(lbl, "audio") || eqNoCase(lbl, "áudio")) return VoiceCommand::RECORD_AUDIO;
        return VoiceCommand::NONE;
    }

    static int getSignalData(size_t offset, size_t length, float *outPtr) {
        AudioVoiceEngine *self = activeRef();
        if (self == nullptr || self->_inferSnap == nullptr) return -1;
        for (size_t i = 0; i < length; i++) {
            size_t idx = offset + i;
            outPtr[i] = (idx < VOICE_WIN_LEN) ? static_cast<float>(self->_inferSnap[idx]) : 0.0f;
        }
        return 0;
    }

    VoiceCommand runEdgeImpulse() {
        // Copia janela continua de 1s sem disputar escrita com o Core 0
        if (xSemaphoreTake(_ringMutex, pdMS_TO_TICKS(30)) != pdTRUE) {
            return VoiceCommand::NONE;
        }
        size_t head  = _ringHead;
        size_t first = VOICE_WIN_LEN - head;
        memcpy(_inferSnap, _voiceRing + head, first * sizeof(int16_t));
        if (head > 0) {
            memcpy(_inferSnap + first, _voiceRing, head * sizeof(int16_t));
        }
        xSemaphoreGive(_ringMutex);

        activeRef() = this;
        signal_t signal;
        signal.total_length = EI_CLASSIFIER_RAW_SAMPLE_COUNT;
        signal.get_data     = &getSignalData;

        ei_impulse_result_t result = {0};
        EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);
        if (err != EI_IMPULSE_OK) {
            Serial.printf("[Voz] Erro run_classifier: %d\n", static_cast<int>(err));
            return VoiceCommand::NONE;
        }

        const char *bestLabel = nullptr;
        float bestVal = 0.0f;

        Serial.printf("[Voz] Mic:%u%% | ", static_cast<unsigned>(_levelPct));
        for (size_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
            const char *lbl = result.classification[i].label;
            float val       = result.classification[i].value;
            Serial.printf("%s:%.0f%% ", lbl, static_cast<double>(val * 100.0f));
            if (val > bestVal) {
                bestVal   = val;
                bestLabel = lbl;
            }
        }
        Serial.println();

        if (bestLabel == nullptr || bestVal < VOICE_THRESHOLD) {
            return VoiceCommand::NONE;
        }

        VoiceCommand cmd = mapLabelToCommand(bestLabel);
        if (cmd == VoiceCommand::NONE) {
            return VoiceCommand::NONE; // Ignora classes ruido / desconhecido
        }

        _lastVoiceLabel = String(bestLabel) + " (" + String(static_cast<int>(bestVal * 100)) + "%)";
        Serial.printf("[Voz] >>> COMANDO EXECUTADO: %s (%.0f%%)\n",
                      bestLabel, static_cast<double>(bestVal * 100.0f));
        return cmd;
    }
#endif
};