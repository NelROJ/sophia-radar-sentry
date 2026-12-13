#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "radar_ld2450.h"
#include "camera_ov3660.h"
#include "settings_store.h"
#include "web_ui.h"

struct TelemetrySnapshot {
    bool        radarConnected      = false;
    uint32_t    frameCount          = 0;
    RadarTarget targets[RadarLD2450::MAX_TARGETS];
    bool        alertZoneNow        = false;
    bool        alertHoldOn         = false;
    uint32_t    holdRemSec          = 0;
    float       radarScaleM         = 6.0f;
    float       alertMinDistM       = 0.75f;
    float       alertDistM          = 3.0f;
    float       frontalHalfAngleDeg = 35.0f;
    bool        autoCamEnabled      = true;
    bool        buzzerMuted         = false;
    bool        mirrorX             = false;
    bool        camPowered          = false;
    float       chipTempC           = 0.0f;
    bool        thermalWarn         = false;
    bool        thermalLockout      = false;
    uint8_t     micLevelPct         = 0;
    bool        micRecording        = false;
    uint32_t    sdCount             = 0;
    uint32_t    wavCount            = 0;
    char        voiceLabel[28]      = "Modo WAV";
};

struct WebConfigPatch {
    bool  pending   = false;
    bool  hasMin    = false;
    float minM      = 0.75f;
    bool  hasMax    = false;
    float maxM      = 3.0f;
    bool  hasFront  = false;
    float frontDeg  = 35.0f;
    bool  hasScale  = false;
    float scaleM    = 6.0f;
    bool  hasAuto   = false;
    bool  autoCam   = true;
    bool  hasMute   = false;
    bool  mute      = false;
    bool  hasMirror = false;
    bool  mirrorX   = false;
    bool  hasCamCmd = false;
    int   camCmd    = 0; // 0 = desligar camera + desarmar auto | 1 = ligar camera manual
    bool  reqPhoto  = false;
    bool  reqWav    = false;
};

class WebPortal {
public:
    void init(CameraOV3660 *camera) {
        _camera = camera;
        if (_mutex == nullptr) {
            _mutex = xSemaphoreCreateMutex();
        }
        instanceRef() = this;
    }

    bool startWiFi(const AppSettings &cfg) {
        WiFi.softAPdisconnect(true);
        WiFi.disconnect(true, true);
        WiFi.mode(WIFI_OFF);
        delay(120);
        WiFi.setSleep(false);

        _fallbackAp = false;

        if (!cfg.useApMode && cfg.wifiSsid.length() > 0) {
            WiFi.mode(WIFI_STA);
            WiFi.setTxPower(WIFI_POWER_11dBm); // Estabiliza 5V do radar
            WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());

            uint32_t startMs = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < 10000UL) {
                delay(150);
            }

            if (WiFi.status() == WL_CONNECTED) {
                _isAp       = false;
                _activeSsid = cfg.wifiSsid;
                _ipStr      = WiFi.localIP().toString();
                _wifiUp     = true;
                Serial.printf("[WiFi] STA conectado em %s | IP: %s\n",
                              _activeSsid.c_str(), _ipStr.c_str());
                startServers();
                return true;
            }

            Serial.println("[WiFi] Falha em STA. Ativando Modo AP de contingencia...");
            _fallbackAp = true;
            WiFi.disconnect(true, true);
            delay(100);
        }

        WiFi.mode(WIFI_AP);
        WiFi.setTxPower(WIFI_POWER_11dBm); // Estabiliza 5V do radar em modo AP
        WiFi.softAP(AP_MODE_SSID, AP_MODE_PASSWORD);
        delay(150);

        _isAp       = true;
        _activeSsid = String(AP_MODE_SSID);
        _ipStr      = WiFi.softAPIP().toString();
        _wifiUp     = true;
        Serial.printf("[WiFi] Modo AP ativo: %s (senha: %s) | IP: %s\n",
                      AP_MODE_SSID, AP_MODE_PASSWORD, _ipStr.c_str());
        startServers();
        return !_fallbackAp;
    }

    void updateSnapshot(const TelemetrySnapshot &snap) {
        if (_mutex == nullptr) return;
        if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
            _snap = snap;
            xSemaphoreGive(_mutex);
        }
    }

    bool consumePendingConfig(WebConfigPatch &outPatch) {
        if (_mutex == nullptr) return false;
        bool has = false;
        if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
            if (_patch.pending) {
                outPatch = _patch;
                _patch   = WebConfigPatch();
                has      = true;
            }
            xSemaphoreGive(_mutex);
        }
        return has;
    }

    int streamClients() {
        int c = 0;
        if (_mutex != nullptr && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
            c = _streamClients;
            xSemaphoreGive(_mutex);
        }
        return c;
    }

    bool   isWifiUp() const     { return _wifiUp; }
    bool   isApMode() const     { return _isAp; }
    bool   isFallbackAp() const { return _fallbackAp; }
    String ipAddress() const    { return _ipStr; }
    String activeSsid() const   { return _activeSsid; }

private:
    static WebPortal *&instanceRef() {
        static WebPortal *inst = nullptr;
        return inst;
    }

    CameraOV3660      *_camera       = nullptr;
    SemaphoreHandle_t  _mutex        = nullptr;
    httpd_handle_t     _mainServer   = nullptr;
    httpd_handle_t     _streamServer = nullptr;

    TelemetrySnapshot  _snap;
    WebConfigPatch     _patch;

    bool   _wifiUp        = false;
    bool   _isAp          = true;
    bool   _fallbackAp    = false;
    String _activeSsid    = "";
    String _ipStr         = "0.0.0.0";
    int    _streamClients = 0;

    void adjustStreamClients(int delta) {
        if (_mutex != nullptr && xSemaphoreTake(_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            _streamClients += delta;
            if (_streamClients < 0) _streamClients = 0;
            xSemaphoreGive(_mutex);
        }
    }

    static void registerGetRoute(httpd_handle_t srv, const char *path, esp_err_t (*fn)(httpd_req_t *)) {
        httpd_uri_t route;
        memset(&route, 0, sizeof(route));
        route.uri     = path;
        route.method  = HTTP_GET;
        route.handler = fn;
        httpd_register_uri_handler(srv, &route);
    }

    void startServers() {
        if (_mainServer == nullptr) {
            httpd_config_t cfg    = HTTPD_DEFAULT_CONFIG();
            cfg.server_port       = 80;
            cfg.ctrl_port         = 32768;
            cfg.stack_size        = 8192;
            cfg.max_uri_handlers  = 6;
            cfg.lru_purge_enable  = true;
            cfg.recv_wait_timeout = 5;
            cfg.send_wait_timeout = 5;

            if (httpd_start(&_mainServer, &cfg) == ESP_OK) {
                registerGetRoute(_mainServer, "/", handleRoot);
                registerGetRoute(_mainServer, "/api/radar", handleApiRadar);
                registerGetRoute(_mainServer, "/api/config", handleApiConfig);
                Serial.println("[HTTP] Servidor principal iniciado (porta 80).");
            }
        }

        if (_streamServer == nullptr) {
            httpd_config_t scfg    = HTTPD_DEFAULT_CONFIG();
            scfg.server_port       = 81;
            scfg.ctrl_port         = 32769;
            scfg.stack_size        = 8192;
            scfg.max_uri_handlers  = 2;
            scfg.lru_purge_enable  = true;
            scfg.recv_wait_timeout = 5;
            scfg.send_wait_timeout = 5;

            if (httpd_start(&_streamServer, &scfg) == ESP_OK) {
                registerGetRoute(_streamServer, "/stream", handleStream);
                Serial.println("[HTTP] Servidor de streaming MJPEG iniciado (porta 81).");
            }
        }
    }

    static esp_err_t handleRoot(httpd_req_t *req) {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
    }

    static esp_err_t handleApiRadar(httpd_req_t *req) {
        WebPortal *self = instanceRef();
        if (self == nullptr || self->_mutex == nullptr) return ESP_FAIL;

        TelemetrySnapshot snap;
        if (xSemaphoreTake(self->_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            snap = self->_snap;
            xSemaphoreGive(self->_mutex);
        }

        char json[1280];
        size_t pos = 0;

        int n = snprintf(
            json, sizeof(json),
            "{\"connected\":%s,\"pkt\":%lu,\"scaleM\":%.1f,\"minM\":%.2f,\"maxM\":%.1f,"
            "\"frontDeg\":%.0f,\"autoCam\":%s,\"mute\":%s,\"mirrorX\":%s,\"alertNow\":%s,"
            "\"holdRem\":%lu,\"camPowered\":%s,\"tempC\":%.1f,\"thermalWarn\":%s,"
            "\"thermalLock\":%s,\"micPct\":%u,\"micRec\":%s,\"sdCount\":%lu,"
            "\"wavCount\":%lu,\"voiceLabel\":\"%s\",\"targets\":[",
            snap.radarConnected ? "true" : "false",
            static_cast<unsigned long>(snap.frameCount),
            static_cast<double>(snap.radarScaleM),
            static_cast<double>(snap.alertMinDistM),
            static_cast<double>(snap.alertDistM),
            static_cast<double>(snap.frontalHalfAngleDeg),
            snap.autoCamEnabled ? "true" : "false",
            snap.buzzerMuted ? "true" : "false",
            snap.mirrorX ? "true" : "false",
            snap.alertZoneNow ? "true" : "false",
            static_cast<unsigned long>(snap.holdRemSec),
            snap.camPowered ? "true" : "false",
            static_cast<double>(snap.chipTempC),
            snap.thermalWarn ? "true" : "false",
            snap.thermalLockout ? "true" : "false",
            static_cast<unsigned>(snap.micLevelPct),
            snap.micRecording ? "true" : "false",
            static_cast<unsigned long>(snap.sdCount),
            static_cast<unsigned long>(snap.wavCount),
            snap.voiceLabel);

        if (n > 0 && static_cast<size_t>(n) < sizeof(json)) {
            pos = static_cast<size_t>(n);
        }

        for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
            if (pos + 4 >= sizeof(json)) break;
            const RadarTarget &t = snap.targets[i];
            bool ignored = t.active && (t.dist_m <= snap.alertMinDistM);
            bool frontal = t.active && (fabsf(t.angle_deg) <= snap.frontalHalfAngleDeg);
            bool inZone  = t.active && !ignored && frontal && (t.dist_m <= snap.alertDistM);

            n = snprintf(
                json + pos, sizeof(json) - pos,
                "%s{\"active\":%s,\"x\":%d,\"y\":%d,\"dist\":%.2f,\"ang\":%.1f,"
                "\"spd\":%.2f,\"inZone\":%s,\"ignored\":%s}",
                (i > 0) ? "," : "",
                t.active ? "true" : "false",
                static_cast<int>(t.x_mm),
                static_cast<int>(t.y_mm),
                static_cast<double>(t.dist_m),
                static_cast<double>(t.angle_deg),
                static_cast<double>(t.speed_cms) / 100.0,
                inZone ? "true" : "false",
                ignored ? "true" : "false");

            if (n > 0 && (pos + static_cast<size_t>(n)) < sizeof(json)) {
                pos += static_cast<size_t>(n);
            }
        }

        if (pos + 3 < sizeof(json)) {
            snprintf(json + pos, sizeof(json) - pos, "]}");
        }

        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    }

    static esp_err_t handleApiConfig(httpd_req_t *req) {
        WebPortal *self = instanceRef();
        if (self == nullptr || self->_mutex == nullptr) return ESP_FAIL;

        char query[180];
        memset(query, 0, sizeof(query));

        if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
            char val[24];
            if (xSemaphoreTake(self->_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                WebConfigPatch &p = self->_patch;
                if (httpd_query_key_value(query, "min", val, sizeof(val)) == ESP_OK) {
                    p.hasMin = true; p.minM = static_cast<float>(atof(val)); p.pending = true;
                }
                if (httpd_query_key_value(query, "max", val, sizeof(val)) == ESP_OK) {
                    p.hasMax = true; p.maxM = static_cast<float>(atof(val)); p.pending = true;
                }
                if (httpd_query_key_value(query, "front", val, sizeof(val)) == ESP_OK) {
                    p.hasFront = true; p.frontDeg = static_cast<float>(atof(val)); p.pending = true;
                }
                if (httpd_query_key_value(query, "scale", val, sizeof(val)) == ESP_OK) {
                    p.hasScale = true; p.scaleM = static_cast<float>(atof(val)); p.pending = true;
                }
                if (httpd_query_key_value(query, "auto", val, sizeof(val)) == ESP_OK) {
                    p.hasAuto = true; p.autoCam = (atoi(val) != 0); p.pending = true;
                }
                if (httpd_query_key_value(query, "mute", val, sizeof(val)) == ESP_OK) {
                    p.hasMute = true; p.mute = (atoi(val) != 0); p.pending = true;
                }
                if (httpd_query_key_value(query, "mirror", val, sizeof(val)) == ESP_OK) {
                    p.hasMirror = true; p.mirrorX = (atoi(val) != 0); p.pending = true;
                }
                if (httpd_query_key_value(query, "cam", val, sizeof(val)) == ESP_OK) {
                    p.hasCamCmd = true; p.camCmd = atoi(val); p.pending = true;
                }
                if (httpd_query_key_value(query, "photo", val, sizeof(val)) == ESP_OK) {
                    p.reqPhoto = true; p.pending = true;
                }
                if (httpd_query_key_value(query, "wav", val, sizeof(val)) == ESP_OK) {
                    p.reqWav = true; p.pending = true;
                }
                xSemaphoreGive(self->_mutex);
            }
        }

        httpd_resp_set_type(req, "application/json");
        return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    }

    static esp_err_t handleStream(httpd_req_t *req) {
        WebPortal *self = instanceRef();
        if (self == nullptr || self->_camera == nullptr || !self->_camera->isPowered()) {
            httpd_resp_set_status(req, "503 Service Unavailable");
            httpd_resp_send(req, "Camera em standby frio", HTTPD_RESP_USE_STRLEN);
            return ESP_OK;
        }

        constexpr size_t MAX_JPG = 65536;
        uint8_t *jpgBuf = static_cast<uint8_t *>(ps_malloc(MAX_JPG));
        if (jpgBuf == nullptr) jpgBuf = static_cast<uint8_t *>(malloc(MAX_JPG));
        if (jpgBuf == nullptr) {
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }

        static const char *STREAM_CT    = "multipart/x-mixed-replace;boundary=123456789000000000000987654321";
        static const char *STREAM_BOUND = "\r\n--123456789000000000000987654321\r\n";
        static const char *STREAM_PART  = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

        httpd_resp_set_type(req, STREAM_CT);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

        self->adjustStreamClients(1);
        esp_err_t res = ESP_OK;
        char partHdr[64];

        while (self->_camera->isPowered()) {
            size_t jpgLen = 0;
            if (self->_camera->captureJpegCopy(jpgBuf, MAX_JPG, jpgLen) && jpgLen > 0) {
                res = httpd_resp_send_chunk(req, STREAM_BOUND, strlen(STREAM_BOUND));
                if (res == ESP_OK) {
                    int hlen = snprintf(partHdr, sizeof(partHdr), STREAM_PART,
                                        static_cast<unsigned>(jpgLen));
                    res = httpd_resp_send_chunk(req, partHdr, hlen);
                }
                if (res == ESP_OK) {
                    res = httpd_resp_send_chunk(req, reinterpret_cast<const char *>(jpgBuf), jpgLen);
                }
                if (res != ESP_OK) break;
            }
            vTaskDelay(pdMS_TO_TICKS(70));
        }

        self->adjustStreamClients(-1);
        free(jpgBuf);
        return res;
    }
};