#pragma once
#include <Arduino.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "esp_camera.h"
#include "board_config.h"

class CameraOV3660 {
public:
    void initMutex() {
        if (_mutex == nullptr) {
            _mutex = xSemaphoreCreateMutex();
        }
    }

    // Liga e inicializa fisicamente o sensor OV3660 sob demanda
    bool powerOn() {
        initMutex();
        if (_mutex == nullptr || xSemaphoreTake(_mutex, pdMS_TO_TICKS(400)) != pdTRUE) {
            return false;
        }

        if (_powered) {
            xSemaphoreGive(_mutex);
            return true;
        }

        // Pequeno intervalo apos desligamento recente para estabilidade do barramento
        uint32_t sinceOff = millis() - _lastPowerOffMs;
        if (_lastPowerOffMs > 0 && sinceOff < 350) {
            delay(350 - sinceOff);
        }

        camera_config_t config = {};
        config.ledc_channel = LEDC_CHANNEL_1;
        config.ledc_timer   = LEDC_TIMER_1;

        config.pin_d0       = CAM_PIN_Y2;
        config.pin_d1       = CAM_PIN_Y3;
        config.pin_d2       = CAM_PIN_Y4;
        config.pin_d3       = CAM_PIN_Y5;
        config.pin_d4       = CAM_PIN_Y6;
        config.pin_d5       = CAM_PIN_Y7;
        config.pin_d6       = CAM_PIN_Y8;
        config.pin_d7       = CAM_PIN_Y9;
        config.pin_xclk     = CAM_PIN_XCLK;
        config.pin_pclk     = CAM_PIN_PCLK;
        config.pin_vsync    = CAM_PIN_VSYNC;
        config.pin_href     = CAM_PIN_HREF;
        config.pin_sccb_sda = CAM_PIN_SIOD;
        config.pin_sccb_scl = CAM_PIN_SIOC;
        config.pin_pwdn     = CAM_PIN_PWDN;
        config.pin_reset    = CAM_PIN_RESET;

        config.xclk_freq_hz = 20000000;
        config.pixel_format = PIXFORMAT_JPEG;
        config.frame_size   = FRAMESIZE_QVGA; // 320x240: ideal para TFT + Wi-Fi
        config.jpeg_quality = 14;
        config.fb_count     = psramFound() ? 2 : 1;
        config.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
        config.grab_mode    = CAMERA_GRAB_LATEST;

        esp_err_t err = esp_camera_init(&config);
        if (err != ESP_OK) {
            _lastError = err;
            _powered   = false;
            xSemaphoreGive(_mutex);
            Serial.printf("[Camera] ERRO ao ligar: 0x%X\n", err);
            return false;
        }

        sensor_t *s = esp_camera_sensor_get();
        if (s != nullptr) {
            _pid = s->id.PID;
            s->set_vflip(s, _vflip ? 1 : 0);
            s->set_hmirror(s, _hmirror ? 1 : 0);
            s->set_brightness(s, _brightness);
            if (_pid == OV3660_PID) {
                s->set_saturation(s, -1);
            }
        }

        // Descarta o primeiro quadro para estabilizar exposicao automatica
        camera_fb_t *warm = esp_camera_fb_get();
        if (warm != nullptr) {
            esp_camera_fb_return(warm);
        }

        _powered   = true;
        _everReady = true;
        _lastError = ESP_OK;
        xSemaphoreGive(_mutex);
        Serial.printf("[Camera] %s LIGADA (PSRAM livre: %u KB)\n",
                      sensorName(), ESP.getFreePsram() / 1024);
        return true;
    }

    // Desliga fisicamente a camera: standby do sensor + para XCLK + libera buffers
    void powerOff() {
        initMutex();
        if (_mutex == nullptr || xSemaphoreTake(_mutex, pdMS_TO_TICKS(400)) != pdTRUE) {
            return;
        }

        if (!_powered) {
            xSemaphoreGive(_mutex);
            return;
        }

        sensor_t *s = esp_camera_sensor_get();
        if (s != nullptr && (_pid == OV3660_PID || _pid == OV5640_PID)) {
            // Bit 6 do registrador 0x3008 coloca OV3660 e OV5640 em software standby
            s->set_reg(s, 0x3008, 0x40, 0x40);
            delay(20);
        }

        esp_camera_deinit();
        pinMode(CAM_PIN_XCLK, OUTPUT);
        digitalWrite(CAM_PIN_XCLK, LOW);

        _powered        = false;
        _lastPowerOffMs = millis();
        xSemaphoreGive(_mutex);
        Serial.printf("[Camera] DESLIGADA (standby frio | PSRAM livre: %u KB)\n",
                      ESP.getFreePsram() / 1024);
    }

    bool isPowered() const      { return _powered; }
    bool isReady() const        { return _powered; }
    bool everReady() const      { return _everReady; }
    esp_err_t lastError() const { return _lastError; }

    const char *sensorName() const {
        if (!_powered) return "STANDBY";
        switch (_pid) {
            case OV3660_PID: return "OV3660";
            case OV2640_PID: return "OV2640";
            case OV5640_PID: return "OV5640";
            default:         return "CAM OK";
        }
    }

    // Captura segura para uso simultaneo entre TFT e Streaming HTTP
    bool captureJpegCopy(uint8_t *dst, size_t maxLen, size_t &outLen) {
        outLen = 0;
        if (!_powered || _mutex == nullptr || dst == nullptr) return false;
        if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) != pdTRUE) return false;

        bool ok = false;
        if (_powered) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (fb != nullptr) {
                if (fb->len > 0 && fb->len <= maxLen) {
                    memcpy(dst, fb->buf, fb->len);
                    outLen = fb->len;
                    ok = true;
                }
                esp_camera_fb_return(fb);
            }
        }
        xSemaphoreGive(_mutex);
        return ok;
    }

    bool toggleVFlip() {
        _vflip = !_vflip;
        if (_powered && _mutex != nullptr && xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            sensor_t *s = esp_camera_sensor_get();
            if (s != nullptr) s->set_vflip(s, _vflip ? 1 : 0);
            xSemaphoreGive(_mutex);
        }
        return _vflip;
    }

    bool toggleHMirror() {
        _hmirror = !_hmirror;
        if (_powered && _mutex != nullptr && xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            sensor_t *s = esp_camera_sensor_get();
            if (s != nullptr) s->set_hmirror(s, _hmirror ? 1 : 0);
            xSemaphoreGive(_mutex);
        }
        return _hmirror;
    }

    int cycleBrightness() {
        _brightness++;
        if (_brightness > 2) _brightness = -2;
        if (_powered && _mutex != nullptr && xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            sensor_t *s = esp_camera_sensor_get();
            if (s != nullptr) s->set_brightness(s, _brightness);
            xSemaphoreGive(_mutex);
        }
        return _brightness;
    }

    bool isVFlip() const    { return _vflip; }
    bool isHMirror() const  { return _hmirror; }
    int  brightness() const { return _brightness; }

private:
    SemaphoreHandle_t _mutex          = nullptr;
    bool              _powered        = false;
    bool              _everReady      = false;
    esp_err_t         _lastError      = ESP_OK;
    uint16_t          _pid            = 0;
    uint32_t          _lastPowerOffMs = 0;
    bool              _vflip          = false; // 0 = orientacao correta na sua montagem
    bool              _hmirror        = false;
    int               _brightness     = 1;
};