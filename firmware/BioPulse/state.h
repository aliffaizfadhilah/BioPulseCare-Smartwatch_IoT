#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include "config.h"

// Status deteksi modul I2C
extern bool okOled;
extern bool okMax;
extern bool okMpu;

// Variabel MAX30102
extern byte rates[RATE_SIZE];
extern byte rateSpot;
extern byte ratesFilled;
extern long lastBeat;
extern unsigned long fingerTouchStart;
extern float beatsPerMinute;
extern int beatAvg;
extern int spo2Est;
extern long currentIR;
extern long currentRed;
extern bool signalOk;
extern unsigned long beatFlashUntil;
extern unsigned long lastMaxSampleAt;

extern double avered;
extern double aveir;
extern double sumirrms;
extern double sumredrms;
extern int sampleCount;
extern float baselineBpm;

// Notifikasi Anomali Vital (BPM / SpO2) di OLED
extern bool vitalAlertActive;
extern char vitalAlertTitle[24];
extern char vitalAlertDetail[24];
extern unsigned long vitalAnomalySince;
extern unsigned long vitalNormalSince;

// Buffer Grafik Line Real-Time OLED (BPM, SpO2, & Gelombang PPG)
extern uint8_t bpmGraphBuf[GRAPH_POINTS];
extern uint8_t spo2GraphBuf[GRAPH_POINTS];
extern int8_t ppgWaveBuf[GRAPH_POINTS];
extern int graphHead;
extern unsigned long lastGraphPushAt;

// Variabel Baterai, Suhu NTC & Jam Real-Time
extern int batteryPct;
extern float batteryVoltage;
extern float batteryTempC;
extern bool batteryIsEstimated;
extern unsigned long lastBattReadAt;
extern bool ntpConfigured;
extern bool ntpSynced;
extern unsigned long bootBaseEpochSec;

// Variabel MPU6050 & Deteksi Jatuh 3 Tahap
extern unsigned long lastImuRead;
extern float accMagnitude, ax, ay, az, gx, gy, gz;
extern float accScaleFactor;
extern bool fallCandidate;
extern unsigned long lastFreefallAt;
extern bool impactPending;
extern unsigned long impactStartAt;
extern float impactPeakMs2;
extern int postImpactStillCount;
extern int postImpactTotalCount;
extern unsigned long adlCooldownUntil;
extern uint8_t preImpactHighBuf[PRE_IMPACT_BUF_SIZE];
extern int preImpactBufIdx;

// Jendela IMU untuk ML di server
extern float imuRing[ML_WINDOW_SAMPLES][6];
extern int imuRingHead;
extern int imuRingCount;
extern unsigned long mlSendAt;
extern unsigned long mlLastSent;

// Kontrol tombol, buzzer, & transisi tampilan
extern unsigned long sosPressStart;
extern bool sosPressedPrev;
extern bool sosHandled;
extern bool sosActive;
extern unsigned long resetPressStart;
extern bool resetPressedPrev;
extern bool resetLongHandled;
extern unsigned long remoteBuzzerUntil;
extern unsigned long softBeepStart;
extern unsigned long lastVitalBeepAt;
extern int page;
extern int prevPage;
extern unsigned long pageAnimStartMs;
extern unsigned long lastOledUpdate;
extern unsigned long lastReport;
extern unsigned long lastRetryInit;

// Wi-Fi, MQTT & Offline Buffer
extern WiFiClient mqttNet;
extern bool mqttConnected;
extern unsigned long lastWifiRetry;
extern unsigned long lastMqttRetry;
extern unsigned long lastTelemetrySent;
extern unsigned long lastHeartbeatSent;
extern unsigned long lastMqttPing;
extern uint16_t mqttPacketId;

extern String topicTelemetry;
extern String topicHeartbeat;
extern String topicStatus;
extern String topicAlert;
extern String topicCommand;

struct OfflineEvent {
  bool valid;
  char alertType[32];
  char urgency[24];
  char description[160];
  unsigned long eventMillis;
};

extern OfflineEvent offlineQueue[OFFLINE_QUEUE_SIZE];
extern int offlineQueueHead;
extern int offlineQueueCount;
