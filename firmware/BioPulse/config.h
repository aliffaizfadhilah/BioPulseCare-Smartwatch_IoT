#pragma once

// =============================================================================
// BioPulse Care - Konfigurasi Pusat Firmware ESP32-C3 SuperMini
// =============================================================================
// WIRING PIN ESP32-C3 SUPERMINI (SESUAI DOKUMEN FULL WIRING 2 PCB):
//  - SCL (OLED, MPU6050, MAX30102) : GPIO 3
//  - SDA (OLED, MPU6050, MAX30102) : GPIO 4
//  - Tombol Power / Reset / Menu   : GPIO 5  <-> GND
//  - Buzzer WH-MPD (pin I/O)       : GPIO 6
//  - Tombol SOS                    : GPIO 7  <-> GND
//  - NTC 10k + R 10k (ADC Suhu)    : GPIO 1
//  - Pembagi Tegangan Baterai (Ops): GPIO 0
//  - Input Daya (Sakelar/TP4056)   : Pin 5V
//  - Rel Suplai Modul (8 titik)    : Pin 3V3
//  - Rel Ground (11 titik)         : Pin GND
// Hindari GPIO 2, 8, 9 (strapping/LED/BOOT) dan 20, 21 (UART0).
// Arduino IDE: Board "ESP32C3 Dev Module", USB CDC On Boot = Enabled.
// =============================================================================

// ================= KONFIGURASI JARINGAN & MQTT =================
#define WIFI_SSID                 "Alip"
#define WIFI_PASSWORD             "alippais"

#define DEVICE_ID                 "bp-device-001"
#define MQTT_BROKER_HOST          "broker.emqx.io"
#define MQTT_BROKER_PORT          1883
#define MQTT_TOPIC_PREFIX         "biopulse"

// Interval komunikasi (milidetik)
constexpr unsigned long TELEMETRY_INTERVAL_MS  = 5000;   // Telemetry setiap 5 detik
constexpr unsigned long HEARTBEAT_INTERVAL_MS  = 10000;  // Heartbeat setiap 10 detik
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 10000;  // Coba sambung Wi-Fi tiap 10 detik
constexpr unsigned long MQTT_RETRY_INTERVAL_MS = 5000;   // Coba sambung MQTT tiap 5 detik
constexpr unsigned long MQTT_PING_INTERVAL_MS  = 20000;  // Keep-alive MQTT tiap 20 detik

// ================= PIN ESP32-C3 SUPERMINI =================
#define I2C_SCL           3    // Bus I2C SCL Paralel (OLED, MPU6050, MAX30102)
#define I2C_SDA           4    // Bus I2C SDA Paralel (OLED, MPU6050, MAX30102)
#define PIN_BTN_RESET     5    // Tombol Menu/Reset/Flap (Kaki 1 ke GPIO 5, Kaki 2 ke GND)
#define PIN_BTN_RESET_GND -1   // -1 = pakai rel GND asli
#define PIN_BUZZER        6    // Pin I/O Buzzer WH-MPD 3-pin
#define PIN_BTN_SOS       7    // Tombol SOS (Kaki 1 ke GPIO 7, Kaki 2 ke GND)
#define PIN_BTN_SOS_GND   -1   // -1 = pakai rel GND asli
#define PIN_NTC_ADC       1    // Titik tengah NTC 10k & Resistor 10k (ADC suhu baterai)
#define PIN_BATT_ADC      0    // (Opsional) Titik tengah pembagi tegangan 2x 100k baterai

// ================= PENGATURAN BUZZER =================
#define BUZZER_PASIF      0    // 0 = buzzer aktif, 1 = buzzer pasif
#define BUZZER_FREQ       2700
#define BUZZER_ACTIVE_LOW 1    // 1 = bunyi saat LOW, 0 = bunyi saat HIGH

// ================= OLED DISPLAY & 7 MENU LANSIA =================
#define SCREEN_WIDTH      128
#define SCREEN_HEIGHT     64
// 0=JAM, 1=JANTUNG & O2, 2=GRAFIK LIVE, 3=DAYA & SUHU, 4=GERAK & ALAT, 5=FLAPPY BIRD, 6=BOM DETONATOR
constexpr int PAGE_COUNT   = 7;
constexpr int GRAPH_POINTS = 58; // 58 titik x 2px = 116px (pas di dalam bingkai 120px)

// ================= AMBANG INDIKASI VITAL (NON-MEDIS) =================
constexpr int BPM_LOW_THR  = 50;   // < 50 BPM = Indikasi Rendah
constexpr int BPM_HIGH_THR = 115;  // > 115 BPM = Indikasi Tinggi
constexpr int SPO2_LOW_THR = 94;   // < 94% = Indikasi Oksigen Rendah

// ================= PARAMETER SENSOR MAX30102 =================
// adcRange=16384 + LED=0x2F menjaga sinyal jari di zona linier (50.000-150.000) tanpa saturasi 262.143
constexpr long IR_FINGER_THRESHOLD = 25000;
constexpr unsigned char RATE_SIZE  = 5;
constexpr int SPO2_SAMPLE_WINDOW   = 25;

// ================= PARAMETER MPU6050 & DETEKSI JATUH 3 TAHAP =================
constexpr unsigned long IMU_INTERVAL_MS = 50;    // 20 Hz
constexpr float FALL_IMPACT_THRESHOLD   = 20.0f; // m/s^2 (lansia 50-80 tahun)
constexpr float FALL_FREEFALL_MS2       = 6.5f;  // Tahap 1: fase melayang
constexpr float FALL_STILL_BAND_MS2     = 2.2f;  // Tahap 3: simpangan saat diam pasca-benturan
constexpr int PRE_IMPACT_BUF_SIZE       = 40;    // Riwayat 2.0 detik (@20 Hz)

// ================= JENDELA IMU UNTUK ML DI SERVER =================
#define ML_WINDOW_SAMPLES   60
#define ML_TRIGGER_MS2      13.0f
#define ML_POST_EVENT_MS    1500
#define ML_SEND_COOLDOWN_MS 4000

// ================= ANTREAN EVENT OFFLINE =================
constexpr int OFFLINE_QUEUE_SIZE = 10;
