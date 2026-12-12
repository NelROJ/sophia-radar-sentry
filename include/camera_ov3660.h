#pragma once
#include <Arduino.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "esp_camera.h"
#include "board_config.h"

class CameraOV3660 {
public:
    bool begin() {
        if (!_mutex) {
            _mutex = xSemaphoreCreateMutex();
        }

        camera_config_t config = {};

        // Usa TIMER_1 / CHANNEL_1 para nao conflitar com tone() do buzzer (TIMER_0)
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
        config.frame_size   = FRAMESIZE_QVGA; // 320x240: ideal para TFT + Wi-Fi simultaneos
        config.jpeg_quality = 14;
        config.fb_count     = psramFound() ? 2 : 1;
        config.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
        config.grab_mode    = CAMERA_GRAB_LATEST;

        esp_err_t err = esp_camera_init(&config);
        if (err != ESP_OK) {
            _lastError = err;
            _ready = false;
            return false;
        }

        sensor_t *s = esp_camera_sensor_get();
        if (s) {
            _pid = s->id.PID;
            if (_pid == OV3660_PID) {
                s->set_vflip(s, 0);      // 0 = corrige imagem de ponta cabeca
                s->set_hmirror(s, 0);    // mude para 1 se esquerda/direita ficar espelhada
                s->set_brightness(s, 1);
                s->set_saturation(s, -1);
                _vflip      = false;
                _hmirror    = false;
                _brightness = 1;
            } else {
                _vflip      = (s->status.vflip != 0);
                _hmirror    = (s->status.hmirror != 0);
                _brightness = s->status.brightness;
            }
        }

        _ready = true;
        _lastError = ESP_OK;
        return true;
    }

    bool isReady() const { return _ready; }
    esp_err_t lastError() const { return _lastError; }

    const char *sensorName() const {
        if (!_ready) return "OFF";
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
        if (!_ready || !_mutex || !dst) return false;
        if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(250)) != pdTRUE) return false;

        bool ok = false;
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) {
            if (fb->len > 0 && fb->len <= maxLen) {
                memcpy(dst, fb->buf, fb->len);
                outLen = fb->len;
                ok = true;
            }
            esp_camera_fb_return(fb);
        }
        xSemaphoreGive(_mutex);
        return ok;
    }

    bool toggleVFlip() {
        if (!_mutex || xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) != pdTRUE) return _vflip;
        sensor_t *s = esp_camera_sensor_get();
        if (s) {
            _vflip = !_vflip;
            s->set_vflip(s, _vflip ? 1 : 0);
        }
        xSemaphoreGive(_mutex);
        return _vflip;
    }

    bool toggleHMirror() {
        if (!_mutex || xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) != pdTRUE) return _hmirror;
        sensor_t *s = esp_camera_sensor_get();
        if (s) {
            _hmirror = !_hmirror;
            s->set_hmirror(s, _hmirror ? 1 : 0);
        }
        xSemaphoreGive(_mutex);
        return _hmirror;
    }

    int cycleBrightness() {
        if (!_mutex || xSemaphoreTake(_mutex, pdMS_TO_TICKS(200)) != pdTRUE) return _brightness;
        sensor_t *s = esp_camera_sensor_get();
        if (s) {
            _brightness++;
            if (_brightness > 2) _brightness = -2;
            s->set_brightness(s, _brightness);
        }
        xSemaphoreGive(_mutex);
        return _brightness;
    }

    bool isVFlip() const    { return _vflip; }
    bool isHMirror() const  { return _hmirror; }
    int  brightness() const { return _brightness; }

private:
    SemaphoreHandle_t _mutex      = nullptr;
    bool              _ready      = false;
    esp_err_t         _lastError  = ESP_FAIL;
    uint16_t          _pid        = 0;
    bool              _vflip      = false;
    bool              _hmirror    = false;
    int               _brightness = 0;
};