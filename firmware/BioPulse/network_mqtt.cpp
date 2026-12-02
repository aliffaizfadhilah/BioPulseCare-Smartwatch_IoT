#include <Arduino.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include "config.h"
#include "state.h"
#include "network_mqtt.h"

const char* wifiStatusStr(wl_status_t st) {
  switch (st) {
    case WL_IDLE_STATUS:     return "IDLE";
    case WL_NO_SSID_AVAIL:   return "SSID_TIDAK_DITEMUKAN (Cek nama/2.4GHz)";
    case WL_SCAN_COMPLETED:  return "SCAN_SELESAI";
    case WL_CONNECTED:       return "TERHUBUNG";
    case WL_CONNECT_FAILED:  return "GAGAL_SANDI/AUTH";
    case WL_CONNECTION_LOST: return "KONEKSI_PUTUS";
    case WL_DISCONNECTED:    return "MENGHUBUNGKAN...";
    default:                 return "UNKNOWN";
  }
}

void startWifiC3() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.setTxPower(WIFI_POWER_8_5dBm); // Fix antena keramik ESP32-C3 SuperMini
  if (strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "NAMA_WIFI_ANDA") != 0) {
    Serial.printf("[WIFI] Menghubungkan ke SSID '%s' (TX Power: 8.5dBm C3-SuperMini Fix)...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
  } else {
    Serial.println(F("[WIFI] Isi WIFI_SSID & WIFI_PASSWORD untuk terhubung ke MQTT."));
  }
}

static void mqttWriteRemainingLength(uint8_t* buf, int& idx, int length) {
  do {
    uint8_t encoded = length % 128;
    length /= 128;
    if (length > 0) encoded |= 128;
    buf[idx++] = encoded;
  } while (length > 0);
}

static void mqttWriteString(uint8_t* buf, int& idx, const char* str) {
  uint16_t len = (uint16_t)strlen(str);
  buf[idx++] = (uint8_t)(len >> 8);
  buf[idx++] = (uint8_t)(len & 0xFF);
  memcpy(&buf[idx], str, len);
  idx += len;
}

static bool mqttPublish(const char* topic, const char* payload, bool retain = false) {
  if (!mqttConnected || !mqttNet.connected()) {
    mqttConnected = false;
    return false;
  }
  uint16_t topicLen = (uint16_t)strlen(topic);
  uint16_t payloadLen = (uint16_t)strlen(payload);
  int remLen = 2 + topicLen + payloadLen;

  static uint8_t pkt[2800];
  if (remLen + 5 > (int)sizeof(pkt)) return false;

  int idx = 0;
  pkt[idx++] = retain ? 0x31 : 0x30;
  mqttWriteRemainingLength(pkt, idx, remLen);
  mqttWriteString(pkt, idx, topic);
  memcpy(&pkt[idx], payload, payloadLen);
  idx += payloadLen;

  return (mqttNet.write(pkt, idx) == (size_t)idx);
}

static bool mqttSubscribe(const char* topic) {
  if (!mqttConnected || !mqttNet.connected()) return false;
  uint16_t topicLen = (uint16_t)strlen(topic);
  int remLen = 2 + 2 + topicLen + 1;

  uint8_t pkt[160];
  int idx = 0;
  pkt[idx++] = 0x82;
  mqttWriteRemainingLength(pkt, idx, remLen);
  pkt[idx++] = (uint8_t)(mqttPacketId >> 8);
  pkt[idx++] = (uint8_t)(mqttPacketId & 0xFF);
  mqttPacketId = (mqttPacketId % 65535) + 1;
  mqttWriteString(pkt, idx, topic);
  pkt[idx++] = 0x00;

  return (mqttNet.write(pkt, idx) == (size_t)idx);
}

static void enqueueOfflineEvent(const char* alertType, const char* urgency, const char* desc) {
  int slot = (offlineQueueHead + offlineQueueCount) % OFFLINE_QUEUE_SIZE;
  if (offlineQueueCount == OFFLINE_QUEUE_SIZE) {
    offlineQueueHead = (offlineQueueHead + 1) % OFFLINE_QUEUE_SIZE;
  } else {
    offlineQueueCount++;
  }
  offlineQueue[slot].valid = true;
  strncpy(offlineQueue[slot].alertType, alertType, sizeof(offlineQueue[slot].alertType) - 1);
  strncpy(offlineQueue[slot].urgency, urgency, sizeof(offlineQueue[slot].urgency) - 1);
  strncpy(offlineQueue[slot].description, desc, sizeof(offlineQueue[slot].description) - 1);
  offlineQueue[slot].eventMillis = millis();
  Serial.printf("[OFFLINE-BUFFER] Event '%s' disimpan ke antrean lokal (%d/%d)\n",
                alertType, offlineQueueCount, OFFLINE_QUEUE_SIZE);
}

void publishOrQueueAlert(const char* alertType, const char* urgency, const char* desc) {
  char payload[380];
  snprintf(payload, sizeof(payload),
           "{\"device_id\":\"%s\",\"alert_type\":\"%s\",\"urgency\":\"%s\","
           "\"description\":\"%s\",\"bpm\":%d,\"spo2\":%d,\"accel_mag\":%.2f,\"uptime_ms\":%lu}",
           DEVICE_ID, alertType, urgency, desc, beatAvg, spo2Est, accMagnitude, millis());

  if (mqttConnected && mqttPublish(topicAlert.c_str(), payload, false)) {
    Serial.printf("[MQTT] Alert terkirim: %s\n", alertType);
  } else {
    enqueueOfflineEvent(alertType, urgency, desc);
  }
}

static void flushOfflineEvents() {
  while (offlineQueueCount > 0 && mqttConnected) {
    OfflineEvent& ev = offlineQueue[offlineQueueHead];
    if (ev.valid) {
      char payload[400];
      snprintf(payload, sizeof(payload),
               "{\"device_id\":\"%s\",\"alert_type\":\"%s\",\"urgency\":\"%s\","
               "\"description\":\"[Rekaman Offline] %s\",\"offline_queued\":true,\"uptime_ms\":%lu}",
               DEVICE_ID, ev.alertType, ev.urgency, ev.description, ev.eventMillis);
      if (!mqttPublish(topicAlert.c_str(), payload, false)) break;
      Serial.printf("[OFFLINE-FLUSH] Event '%s' berhasil dikirim ulang ke server.\n", ev.alertType);
      ev.valid = false;
    }
    offlineQueueHead = (offlineQueueHead + 1) % OFFLINE_QUEUE_SIZE;
    offlineQueueCount--;
  }
}

static bool connectMqttWithLWT() {
  if (WiFi.status() != WL_CONNECTED) return false;
  mqttNet.stop();

  Serial.printf("[MQTT] Menghubungkan ke %s:%d...\n", MQTT_BROKER_HOST, MQTT_BROKER_PORT);
  if (!mqttNet.connect(MQTT_BROKER_HOST, MQTT_BROKER_PORT, 1200)) {
    Serial.println(F("[MQTT] Gagal koneksi TCP ke broker (cek koneksi internet Wi-Fi/Hotspot)."));
    return false;
  }
  mqttNet.setNoDelay(true);

  String clientId = String("bp-esp32-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  const char* willTopic = topicStatus.c_str();
  char willMsg[128];
  snprintf(willMsg, sizeof(willMsg),
           "{\"device_id\":\"%s\",\"status\":\"offline\",\"reason\":\"lwt\"}", DEVICE_ID);

  uint8_t pkt[380];
  int idx = 0;
  pkt[idx++] = 0x10;
  int remLen = 10 + (2 + clientId.length()) + (2 + strlen(willTopic)) + (2 + strlen(willMsg));
  mqttWriteRemainingLength(pkt, idx, remLen);
  mqttWriteString(pkt, idx, "MQTT");
  pkt[idx++] = 0x04;
  pkt[idx++] = 0x26;
  pkt[idx++] = 0x00;
  pkt[idx++] = 60;
  mqttWriteString(pkt, idx, clientId.c_str());
  mqttWriteString(pkt, idx, willTopic);
  mqttWriteString(pkt, idx, willMsg);

  if (mqttNet.write(pkt, idx) != (size_t)idx) {
    Serial.println(F("[MQTT] Gagal mengirim paket CONNECT."));
    mqttNet.stop();
    return false;
  }

  unsigned long waitStart = millis();
  while (mqttNet.available() < 4 && (millis() - waitStart) < 800) delay(5);
  if (mqttNet.available() < 4) {
    Serial.println(F("[MQTT] Timeout menunggu balasan CONNACK dari broker."));
    mqttNet.stop();
    return false;
  }
  uint8_t connack[4];
  mqttNet.read(connack, 4);
  if (connack[0] != 0x20 || connack[3] != 0x00) {
    Serial.printf("[MQTT] Ditolak broker (kode: %d).\n", connack[3]);
    mqttNet.stop();
    return false;
  }

  mqttConnected = true;
  lastMqttPing = millis();

  // Sinkronisasi Jam Real-Time WIB (UTC+7) via NTP ketika internet terhubung
  configTime(7 * 3600, 0, "pool.ntp.org", "time.nist.gov", "id.pool.ntp.org");

  char onlinePayload[140];
  snprintf(onlinePayload, sizeof(onlinePayload),
           "{\"device_id\":\"%s\",\"status\":\"online\",\"reason\":\"mqtt_connect\",\"uptime_ms\":%lu}",
           DEVICE_ID, millis());
  mqttPublish(topicStatus.c_str(), onlinePayload, true);
  mqttSubscribe(topicCommand.c_str());
  flushOfflineEvents();

  Serial.println(F("[MQTT] BERHASIL TERHUBUNG ke broker EMQX! Layar OLED -> IOT"));
  return true;
}

static void handleIncomingMqttCommand(const String& jsonStr) {
  Serial.printf("[MQTT-CMD] Pesan diterima: %s\n", jsonStr.c_str());
  if (jsonStr.indexOf("\"buzzer\"") >= 0) {
    remoteBuzzerUntil = millis() + 3000;
    Serial.println(F("[AKSI] Buzzer jarak jauh diaktifkan selama 3 detik."));
  } else if (jsonStr.indexOf("\"voice_ping\"") >= 0) {
    remoteBuzzerUntil = millis() + 1200;
    Serial.println(F("[AKSI] Panggilan suara/nada perhatian dari keluarga diterima."));
  } else if (jsonStr.indexOf("\"reset_alarm\"") >= 0) {
    sosActive = false;
    fallCandidate = false;
    remoteBuzzerUntil = 0;
    Serial.println(F("[AKSI] Alarm di-reset dari Web Dashboard."));
  } else if (jsonStr.indexOf("\"test_sos\"") >= 0) {
    sosActive = true;
    publishOrQueueAlert("SYSTEM_TEST_SOS", "Uji Sistem",
                        "Simulasi uji darurat SOS diaktifkan dari Web Dashboard");
  } else if (jsonStr.indexOf("\"sync_time\"") >= 0) {
    int pos = jsonStr.indexOf("\"epoch\":");
    if (pos >= 0) {
      long epochSec = jsonStr.substring(pos + 8).toInt();
      if (epochSec > 1700000000L) {
        setenv("TZ", "WIB-7", 1);
        tzset();
        struct timeval tv;
        tv.tv_sec = (time_t)epochSec;
        tv.tv_usec = 0;
        settimeofday(&tv, nullptr);
        ntpSynced = true;
        Serial.printf("[WAKTU] Jam real-time WIB tersinkron dari Server Backend (epoch=%ld)!\n", epochSec);
      }
    }
  }
}

static void pollMqttIncoming(unsigned long now) {
  if (!mqttConnected) return;
  if (!mqttNet.connected()) {
    mqttConnected = false;
    Serial.println(F("[MQTT] Koneksi terputus. Mode keselamatan lokal tetap aktif."));
    return;
  }

  if (now - lastMqttPing >= MQTT_PING_INTERVAL_MS) {
    lastMqttPing = now;
    const uint8_t pingPkt[2] = {0xC0, 0x00};
    mqttNet.write(pingPkt, 2);
  }

  while (mqttNet.available() > 0) {
    uint8_t header = mqttNet.read();
    uint8_t pktType = header & 0xF0;

    int multiplier = 1;
    int remLen = 0;
    unsigned long t0 = millis();
    while (millis() - t0 < 40) {
      if (!mqttNet.available()) continue;
      uint8_t enc = mqttNet.read();
      remLen += (enc & 127) * multiplier;
      if ((enc & 128) == 0) break;
      multiplier *= 128;
    }

    uint8_t buf[384];
    int toRead = min(remLen, (int)sizeof(buf) - 1);
    int readCount = 0;
    t0 = millis();
    while (readCount < toRead && (millis() - t0) < 60) {
      if (mqttNet.available()) buf[readCount++] = mqttNet.read();
    }
    for (int i = toRead; i < remLen && mqttNet.available(); i++) mqttNet.read();

    if (pktType == 0x30 && readCount >= 2) {
      uint16_t tLen = ((uint16_t)buf[0] << 8) | buf[1];
      int payloadStart = 2 + tLen;
      if (payloadStart < readCount) {
        buf[readCount] = '\0';
        handleIncomingMqttCommand(String((char*)&buf[payloadStart]));
      }
    }
  }
}

void publishTelemetry(unsigned long now) {
  char payload[420];
  snprintf(payload, sizeof(payload),
           "{\"device_id\":\"%s\",\"uptime_ms\":%lu,\"bpm\":%d,\"spo2\":%d,"
           "\"finger_detected\":%s,\"ir_value\":%ld,"
           "\"accel_x\":%.2f,\"accel_y\":%.2f,\"accel_z\":%.2f,\"accel_mag\":%.2f,"
           "\"gyro_x\":%.2f,\"gyro_y\":%.2f,\"gyro_z\":%.2f,"
           "\"sos_active\":%s,\"fall_candidate\":%s,"
           "\"battery_pct\":%d,\"battery_temp_c\":%.1f,"
           "\"oled_ok\":%s,\"max_ok\":%s,\"mpu_ok\":%s,\"rssi\":%d}",
           DEVICE_ID, now, beatAvg, spo2Est,
           signalOk ? "true" : "false", currentIR,
           ax, ay, az, accMagnitude,
           gx, gy, gz,
           sosActive ? "true" : "false",
           fallCandidate ? "true" : "false",
           batteryPct, batteryTempC,
           okOled ? "true" : "false",
           okMax ? "true" : "false",
           okMpu ? "true" : "false",
           (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100);
  mqttPublish(topicTelemetry.c_str(), payload, false);
}

static bool publishImuWindow() {
  if (!mqttConnected || imuRingCount < ML_WINDOW_SAMPLES) return false;
  static char payload[2700];
  int n = snprintf(payload, sizeof(payload),
                   "{\"device_id\":\"%s\",\"fs\":20,\"n\":%d,\"scale\":100,\"a\":[",
                   DEVICE_ID, ML_WINDOW_SAMPLES);
  for (int k = 0; k < 2; k++) {
    if (k == 1) n += snprintf(payload + n, sizeof(payload) - n, "],\"g\":[");
    for (int i = 0; i < ML_WINDOW_SAMPLES; i++) {
      int idx = (imuRingHead + i) % ML_WINDOW_SAMPLES;
      for (int c = 0; c < 3; c++) {
        int v = (int)lroundf(imuRing[idx][k * 3 + c] * 100.0f);
        n += snprintf(payload + n, sizeof(payload) - n, "%s%d",
                      (i == 0 && c == 0) ? "" : ",", v);
      }
    }
  }
  n += snprintf(payload + n, sizeof(payload) - n, "]}");
  if (n >= (int)sizeof(payload) - 1) return false;
  bool ok = mqttPublish((String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/imu_window").c_str(), payload, false);
  if (ok) Serial.printf("[ML] Jendela IMU %d sampel dikirim (%d byte)\n", ML_WINDOW_SAMPLES, n);
  return ok;
}

static void publishHeartbeat(unsigned long now) {
  char payload[240];
  snprintf(payload, sizeof(payload),
           "{\"device_id\":\"%s\",\"status\":\"online\",\"uptime_ms\":%lu,\"rssi\":%d,"
           "\"free_heap\":%u,\"sensors\":{\"oled\":%s,\"max30102\":%s,\"mpu6050\":%s}}",
           DEVICE_ID, now,
           (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100,
           ESP.getFreeHeap(),
           okOled ? "true" : "false",
           okMax ? "true" : "false",
           okMpu ? "true" : "false");
  mqttPublish(topicHeartbeat.c_str(), payload, false);
}

void updateNetworkMqtt(unsigned long now) {
  if (WiFi.status() != WL_CONNECTED) {
    mqttConnected = false;
    ntpConfigured = false;
    if (now - lastWifiRetry >= 20000) {
      lastWifiRetry = now;
      if (strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "NAMA_WIFI_ANDA") != 0) {
        Serial.printf("[WIFI] Mencoba sambung ke SSID '%s' (Status=%d: %s)...\n",
                      WIFI_SSID, (int)WiFi.status(), wifiStatusStr(WiFi.status()));
        WiFi.setTxPower(WIFI_POWER_8_5dBm);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        WiFi.setTxPower(WIFI_POWER_8_5dBm);
      } else {
        Serial.println(F("[WIFI] PERINGATAN: WIFI_SSID masih 'NAMA_WIFI_ANDA'!"));
      }
    }
    return;
  }

  // Segera sinkronkan Jam Real-Time WIB (UTC+7) begitu Wi-Fi tersambung (tidak menunggu MQTT!)
  if (!ntpConfigured) {
    ntpConfigured = true;
    setenv("TZ", "WIB-7", 1);
    tzset();
    configTime(7 * 3600, 0, "time.google.com", "pool.ntp.org", "id.pool.ntp.org");
    Serial.println(F("[NTP] Sinkronisasi jam real-time WIB dimulai..."));
  }

  if (!mqttConnected) {
    // Tunda percobaan sambung ulang MQTT jika pengguna sedang mengunci nadi awal di 5 detik pertama
    bool busyLockingBpm = signalOk && (beatAvg == 0) && (now - fingerTouchStart < 5000);
    static uint8_t mqttFailStreak = 0;
    unsigned long retryWait = (mqttFailStreak >= 2) ? 15000UL : MQTT_RETRY_INTERVAL_MS;
    if (!busyLockingBpm && (now - lastMqttRetry >= retryWait)) {
      lastMqttRetry = now;
      if (connectMqttWithLWT()) mqttFailStreak = 0;
      else if (mqttFailStreak < 10) mqttFailStreak++;
    }
    return;
  }

  pollMqttIncoming(now);

  if (now - lastTelemetrySent >= TELEMETRY_INTERVAL_MS) {
    lastTelemetrySent = now;
    publishTelemetry(now);
  }

  if (now - lastHeartbeatSent >= HEARTBEAT_INTERVAL_MS) {
    lastHeartbeatSent = now;
    publishHeartbeat(now);
  }

  if (mlSendAt != 0 && (long)(now - mlSendAt) >= 0) {
    mlSendAt = 0;
    mlLastSent = now;
    publishImuWindow();
  }
}
