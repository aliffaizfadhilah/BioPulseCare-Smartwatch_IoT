#include "state.h"

// Status modul
bool okOled = false;
bool okMax  = false;
bool okMpu  = false;

// Variabel MAX30102
byte rates[RATE_SIZE] = {0};
byte rateSpot = 0;
byte ratesFilled = 0;
long lastBeat = 0;
unsigned long fingerTouchStart = 0;
float beatsPerMinute = 0;
int beatAvg = 0;
int spo2Est = 0;
long currentIR = 0;
long currentRed = 0;
bool signalOk = false;
unsigned long beatFlashUntil = 0;
unsigned long lastMaxSampleAt = 0;

double avered = 0, aveir = 0, sumirrms = 0, sumredrms = 0;
int sampleCount = 0;
float baselineBpm = 76.0f;

// Notifikasi Anomali Vital
bool vitalAlertActive = false;
char vitalAlertTitle[24] = "";
char vitalAlertDetail[24] = "";
unsigned long vitalAnomalySince = 0;
unsigned long vitalNormalSince = 0;

// Buffer Grafik Line Real-Time OLED
uint8_t bpmGraphBuf[GRAPH_POINTS] = {0};
uint8_t spo2GraphBuf[GRAPH_POINTS] = {0};
int8_t ppgWaveBuf[GRAPH_POINTS] = {0};
int graphHead = 0;
unsigned long lastGraphPushAt = 0;

// Variabel Baterai, Suhu NTC & Jam Real-Time
int batteryPct = 100;
float batteryVoltage = 4.18f;
float batteryTempC = 32.4f;
bool batteryIsEstimated = true;
unsigned long lastBattReadAt = 0;
bool ntpConfigured = false;
bool ntpSynced = false;
unsigned long bootBaseEpochSec = 0;

// Variabel MPU6050 & Deteksi Jatuh 3 Tahap
unsigned long lastImuRead = 0;
float accMagnitude = 0, ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
float accScaleFactor = 1.0f;
bool fallCandidate = false;
unsigned long lastFreefallAt = 0;
bool impactPending = false;
unsigned long impactStartAt = 0;
float impactPeakMs2 = 0.0f;
int postImpactStillCount = 0;
int postImpactTotalCount = 0;
unsigned long adlCooldownUntil = 0;
uint8_t preImpactHighBuf[PRE_IMPACT_BUF_SIZE] = {0};
int preImpactBufIdx = 0;

// Jendela IMU untuk ML di server
float imuRing[ML_WINDOW_SAMPLES][6];
int imuRingHead = 0;
int imuRingCount = 0;
unsigned long mlSendAt = 0;
unsigned long mlLastSent = 0;

// Kontrol tombol, buzzer, & tampilan
unsigned long sosPressStart = 0;
bool sosPressedPrev = false;
bool sosHandled = false;
bool sosActive = false;
unsigned long resetPressStart = 0;
bool resetPressedPrev = false;
bool resetLongHandled = false;
unsigned long remoteBuzzerUntil = 0;
unsigned long softBeepStart = 0;
unsigned long lastVitalBeepAt = 0;
int page = 0;
int prevPage = 0;
unsigned long pageAnimStartMs = 0;
unsigned long lastOledUpdate = 0;
unsigned long lastReport = 0;
unsigned long lastRetryInit = 0;

// Wi-Fi, MQTT & Offline Buffer
WiFiClient mqttNet;
bool mqttConnected = false;
unsigned long lastWifiRetry = 0;
unsigned long lastMqttRetry = 0;
unsigned long lastTelemetrySent = 0;
unsigned long lastHeartbeatSent = 0;
unsigned long lastMqttPing = 0;
uint16_t mqttPacketId = 1;

String topicTelemetry = String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/telemetry";
String topicHeartbeat = String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/heartbeat";
String topicStatus    = String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/status";
String topicAlert     = String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/alert";
String topicCommand   = String(MQTT_TOPIC_PREFIX) + "/" + DEVICE_ID + "/command";

OfflineEvent offlineQueue[OFFLINE_QUEUE_SIZE];
int offlineQueueHead = 0;
int offlineQueueCount = 0;
