#pragma once
#include <Arduino.h>
#include "esp_camera.h"
#include "board_config.h"

class CameraOV3660 {
public:
    bool begin() {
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
        config.frame_size   = FRAMESIZE_QVGA; // 320x240: encaixe exato no TFT e fluido no Wi-Fi
        config.jpeg_quality = 14;             // Equilibrio entre nitidez e FPS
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
                // Ajuste padrao recomendado para o sensor OV3660
                s->set_vflip(s, 1);
                s->set_brightness(s, 1);
                s->set_saturation(s, -1);
                _vflip = true;
                _brightness = 1;
            } else {
                _vflip = (s->status.vflip != 0);
                _brightness = s->status.brightness;
            }
            _hmirror = (s->status.hmirror != 0);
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

    camera_fb_t *capture() {
        if (!_ready) return nullptr;
        return esp_camera_fb_get();
    }

    void release(camera_fb_t *fb) {
        if (fb) esp_camera_fb_return(fb);
    }

    bool toggleVFlip() {
        sensor_t *s = esp_camera_sensor_get();
        if (!s) return _vflip;
        _vflip = !_vflip;
        s->set_vflip(s, _vflip ? 1 : 0);
        return _vflip;
    }

    bool toggleHMirror() {
        sensor_t *s = esp_camera_sensor_get();
        if (!s) return _hmirror;
        _hmirror = !_hmirror;
        s->set_hmirror(s, _hmirror ? 1 : 0);
        return _hmirror;
    }

    int cycleBrightness() {
        sensor_t *s = esp_camera_sensor_get();
        if (!s) return _brightness;
        _brightness++;
        if (_brightness > 2) _brightness = -2;
        s->set_brightness(s, _brightness);
        return _brightness;
    }

    bool isVFlip() const   { return _vflip; }
    bool isHMirror() const { return _hmirror; }
    int  brightness() const { return _brightness; }

private:
    bool      _ready      = false;
    esp_err_t _lastError  = ESP_FAIL;
    uint16_t  _pid        = 0;
    bool      _vflip      = false;
    bool      _hmirror    = false;
    int       _brightness = 0;
};