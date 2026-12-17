#include "cloud.h"
#include "control.h"

volatile bool mqttUp = false;
uint8_t  qCount = 0;
uint32_t msgsSent = 0, msgsDropped = 0;

#if ENABLE_CLOUD
#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#include "mqtt_client.h"
#include "secrets.h"          // WIFI_SSID, WIFI_PASS, TB_HOST, TB_TOKEN, TB_CA_CERT (jangan di-commit)

static esp_mqtt_client_handle_t mqtt = nullptr;
static bool     mqttStarted = false;
static bool     wifiWasUp = false;
static uint32_t wifiUpSince = 0, lastWifiRetryMs = 0;
static char     qbuf[BUF_N][MSG_LEN];
static uint8_t  qHead = 0, qTail = 0;

static bool timeValid() { return time(nullptr) > 1700000000; }

static long long epochMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

static bool mqttPublish(const char* m) {
  if (!mqtt || !mqttUp) return false;
  int id = esp_mqtt_client_publish(mqtt, TB_TOPIC, m, 0, 1, 0);
  if (id < 0) return false;
  msgsSent++;
  return true;
}

static void enqueue(const char* m) {
  if (qCount == BUF_N) { qTail = (qTail + 1) % BUF_N; qCount--; msgsDropped++; }
  strncpy(qbuf[qHead], m, MSG_LEN - 1);
  qbuf[qHead][MSG_LEN - 1] = 0;
  qHead = (qHead + 1) % BUF_N;
  qCount++;
}

static void handleRpc(const char* topic, int topicLen, const char* data, int dataLen) {
  static const char* PREFIX = "v1/devices/me/rpc/request/";
  size_t pLen = strlen(PREFIX);
  if ((size_t)topicLen <= pLen || strncmp(topic, PREFIX, pLen) != 0) return;

  char reqId[24];
  size_t idLen = min((size_t)(topicLen - pLen), sizeof(reqId) - 1);
  memcpy(reqId, topic + pLen, idLen);
  reqId[idLen] = 0;

  char payload[256];
  size_t dLen = min((size_t)dataLen, sizeof(payload) - 1);
  memcpy(payload, data, dLen);
  payload[dLen] = 0;

  if (strstr(payload, "setDistanceDimming")) {
    if (strstr(payload, "true"))       distDimEnabled = true;
    else if (strstr(payload, "false")) distDimEnabled = false;
    else                               distDimEnabled = !distDimEnabled;
    Serial.printf("# RPC distance_dimming -> %s\n", distDimEnabled ? "ON" : "OFF");
    publishNow = true;
  }

  char respTopic[64];
  snprintf(respTopic, sizeof(respTopic), "v1/devices/me/rpc/response/%s", reqId);
  char respBody[64];
  snprintf(respBody, sizeof(respBody), "{\"distance_dimming\":%s}", distDimEnabled ? "true" : "false");
  if (mqtt && mqttUp) esp_mqtt_client_publish(mqtt, respTopic, respBody, 0, 1, 0);
}

static void mqttEvent(void* args, esp_event_base_t base, int32_t id, void* data) {
  esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
      mqttUp = true;
      Serial.println("# MQTT terhubung (TLS 8883)");
      esp_mqtt_client_subscribe(mqtt, "v1/devices/me/rpc/request/+", 1);
      break;
    case MQTT_EVENT_DISCONNECTED: mqttUp = false; Serial.println("# MQTT terputus"); break;
    case MQTT_EVENT_DATA:
      if (ev && ev->topic && ev->data) handleRpc(ev->topic, ev->topic_len, ev->data, ev->data_len);
      break;
    case MQTT_EVENT_ERROR:
      if (ev && ev->error_handle)
        Serial.printf("# MQTT error: tls=0x%x\n", (unsigned)ev->error_handle->esp_tls_last_esp_err);
      break;
    default: break;
  }
}

static void startMqtt() {
  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.uri               = "mqtts://" TB_HOST ":8883";
  cfg.broker.verification.certificate  = TB_CA_CERT;   // verifikasi CA, bukan "insecure"
  cfg.credentials.username             = TB_TOKEN;     // access token unik perangkat
  cfg.session.keepalive                = 30;
  cfg.network.reconnect_timeout_ms     = 5000;
  cfg.network.timeout_ms               = 10000;
  mqtt = esp_mqtt_client_init(&cfg);
  esp_mqtt_client_register_event(mqtt, (esp_mqtt_event_id_t)ESP_EVENT_ANY_ID, mqttEvent, nullptr);
  esp_mqtt_client_start(mqtt);
  Serial.println("# MQTT dimulai");
}

void cloudLoop(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiWasUp) {
      wifiWasUp = true;
      if (wifiUpSince == 0) wifiUpSince = now;
      Serial.print("# Wi-Fi IP ");
      Serial.println(WiFi.localIP());
    }
    if (!mqttStarted && (timeValid() || now - wifiUpSince > 20000)) {
      startMqtt();
      mqttStarted = true;
    }
  } else {
    if (wifiWasUp) {
      wifiWasUp = false;
      Serial.println("# Wi-Fi terputus, mencoba hubung ulang...");
      lastWifiRetryMs = now;
    }
    if (now - lastWifiRetryMs >= 5000) {
      lastWifiRetryMs = now;
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }
  for (uint8_t i = 0; i < 5 && qCount > 0 && mqttUp; i++) {   // kirim antrean offline
    if (!mqttPublish(qbuf[qTail])) break;
    qTail = (qTail + 1) % BUF_N;
    qCount--;
  }
}
void cloudBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(0, 0, "pool.ntp.org", "time.google.com");   // UTC untuk timestamp ThingsBoard
}

void cloudSend(const char* values) {
  char msg[MSG_LEN];
  if (timeValid()) snprintf(msg, sizeof(msg), "{\"ts\":%lld,\"values\":%s}", epochMs(), values);
  else             snprintf(msg, sizeof(msg), "%s", values);
  if (qCount == 0 && mqttPublish(msg)) return;
  if (timeValid()) enqueue(msg);            // offline: simpan dengan timestamp
  else msgsDropped++;                       // tanpa jam valid: tidak bisa diantre
}
#endif
