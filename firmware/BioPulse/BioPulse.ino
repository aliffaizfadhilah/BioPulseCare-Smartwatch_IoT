/*
  =============================================================================
  BioPulse Care - Firmware Modular ESP32-C3 SuperMini (MQTT IoT)
  =============================================================================
  Struktur Folder Sketch Arduino (firmware/BioPulse/):
   - BioPulse.ino       : Koordinator utama (setup, loop, tombol, Serial Monitor)
   - config.h           : Pengaturan Wi-Fi, MQTT, pinout GPIO, dan ambang batas
   - state.h / .cpp     : Variabel status global yang dipakai bersama antar modul
   - sensors_i2c.h/.cpp : Bus I2C, MAX30102 (BPM/SpO2), MPU6050 & Deteksi Jatuh
   - oled_ui.h / .cpp   : Tampilan layar OLED SSD1306 (3 halaman + layar alarm)
   - buzzer_control.h/.cpp : Buzzer darurat (sirene) & Soft Beep 2x anomali vital
   - network_mqtt.h/.cpp   : Wi-Fi C3 SuperMini, MQTT v3.1.1 + LWT & antrean offline
  =============================================================================
*/

#include <Wire.h>
#include "config.h"
#include "state.h"
#include "buzzer_control.h"
#include "sensors_i2c.h"
#include "oled_ui.h"
#include "network_mqtt.h"

void printHelpMenu() {
  Serial.println(F("\n=== PERINTAH SERIAL MONITOR (Baud 115200) ==="));
  Serial.println(F("  b : Uji bunyi buzzer"));
  Serial.println(F("  i : Scan I2C & inisialisasi ulang sensor"));
  Serial.println(F("  s : Simulasi alarm SOS (Kirim Alert MQTT)"));
  Serial.println(F("  j : Simulasi deteksi JATUH (Kirim Alert MQTT)"));
  Serial.println(F("  v : Simulasi anomali VITAL (BPM tinggi 132 & SpO2 rendah 89%)"));
  Serial.println(F("  l : Simulasi anomali VITAL (BPM rendah 44 & SpO2 91%)"));
  Serial.println(F("  r : Reset / matikan alarm"));
  Serial.println(F("  p : Ganti halaman OLED (dengan transisi smooth)"));
  Serial.println(F("  f : Mulai / Lompat Game Flappy Bird"));
  Serial.println(F("  d : Mulai / Potong Kabel Game Bom Detonator"));
  Serial.println(F("  c : Reset estimasi baterai ke 100% (setelah cas penuh)"));
  Serial.println(F("  m : Cek status Wi-Fi, MQTT & antrean offline"));
  Serial.println(F("  w : Scan daftar Wi-Fi di sekitar & sambung ulang"));
  Serial.println(F("=============================================\n"));
}

void handleSerialCommands(unsigned long now) {
  if (Serial.available() <= 0) return;
  char cmd = Serial.read();

  if (cmd == 'b' || cmd == 'B') {
    Serial.println(F("[TES] Uji Buzzer"));
    beep(250);
  } else if (cmd == 'i' || cmd == 'I') {
    i2cScan();
    okOled = false; okMax = false; okMpu = false;
    initSensors();
    Serial.printf("Re-Init -> OLED:%s MAX:%s MPU:%s\n",
                  okOled ? "OK" : "GAGAL", okMax ? "OK" : "GAGAL", okMpu ? "OK" : "GAGAL");
  } else if (cmd == 's' || cmd == 'S') {
    sosActive = true;
    Serial.println(F("[EVENT] Alarm SOS aktif via Serial."));
    publishOrQueueAlert("SOS_MANUAL", "Perhatian",
                        "Indikasi tombol darurat SOS diaktifkan (Serial/Manual)");
  } else if (cmd == 'j' || cmd == 'J') {
    fallCandidate = true;
    Serial.println(F("[EVENT] Deteksi JATUH aktif via Serial."));
    publishOrQueueAlert("FALL_CANDIDATE", "Perhatian",
                        "Dugaan jatuh / hentakan terdeteksi (Rule-Based MPU6050)");
  } else if (cmd == 'v' || cmd == 'V') {
    beatAvg = 132;
    spo2Est = 89;
    signalOk = true;
    vitalAlertActive = true;
    snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "BPM & O2 ANOMALI");
    snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "BPM:132  O2:89%%");
    softBeepStart = now;
    Serial.println(F("[TES-VITAL] Simulasi BPM Tinggi (132) & SpO2 Rendah (89%) + Layar Notifikasi + Soft Beep 2x"));
    publishTelemetry(now);
  } else if (cmd == 'l' || cmd == 'L') {
    beatAvg = 44;
    spo2Est = 91;
    signalOk = true;
    vitalAlertActive = true;
    snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "DETAK RENDAH!");
    snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "BPM:44   O2:91%%");
    softBeepStart = now;
    Serial.println(F("[TES-VITAL] Simulasi BPM Rendah (44) & SpO2 Rendah (91%) + Layar Notifikasi + Soft Beep 2x"));
    publishTelemetry(now);
  } else if (cmd == 'r' || cmd == 'R') {
    sosActive = false;
    fallCandidate = false;
    vitalAlertActive = false;
    remoteBuzzerUntil = 0;
    softBeepStart = 0;
    Serial.println(F("[EVENT] Alarm & Notifikasi Vital di-reset via Serial."));
    publishOrQueueAlert("ALARM_RESET", "Normal",
                        "Alarm di-reset oleh pengguna/caregiver");
  } else if (cmd == 'p' || cmd == 'P') {
    flappyExitToReady();
    bombExitToReady();
    oledStartPageTransition(page, (page + 1) % PAGE_COUNT, now);
    Serial.printf("[DISPLAY] Menu %d/%d\n", page + 1, PAGE_COUNT);
  } else if (cmd == 'f' || cmd == 'F' || cmd == ' ') {
    if (page != 5) oledStartPageTransition(page, 5, now);
    if (flappyIsPlaying()) flappyFlap();
    else flappyStartOrRestart();
  } else if (cmd == 'd' || cmd == 'D') {
    if (page != 6) oledStartPageTransition(page, 6, now);
    if (bombIsPlaying()) bombCutWire();
    else bombStartOrRestart();
  } else if (cmd == 'c' || cmd == 'C') {
    resetBatteryFull();
  } else if (cmd == 'm' || cmd == 'M') {
    Serial.printf("[JARINGAN] WiFi:%s (%s, RSSI:%d) | MQTT:%s | Antrean Offline:%d\n",
                  (WiFi.status() == WL_CONNECTED) ? "TERHUBUNG" : "OFFLINE",
                  wifiStatusStr(WiFi.status()),
                  (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0,
                  mqttConnected ? "ONLINE" : "OFFLINE",
                  offlineQueueCount);
  } else if (cmd == 'w' || cmd == 'W') {
    Serial.println(F("\n[WIFI-SCAN] Memindai jaringan Wi-Fi 2.4GHz di sekitar..."));
    int n = WiFi.scanNetworks();
    if (n <= 0) {
      Serial.println(F("  [!] Tidak ada Wi-Fi 2.4GHz ditemukan! Pastikan Hotspot disetel ke 2.4 GHz."));
    } else {
      for (int i = 0; i < n; i++) {
        Serial.printf("  %d. %s (RSSI: %d dBm)%s\n",
                      i + 1, WiFi.SSID(i).c_str(), WiFi.RSSI(i),
                      (WiFi.SSID(i) == WIFI_SSID) ? " <-- COCOK DENGAN WIFI_SSID!" : "");
      }
    }
    WiFi.scanDelete();
    startWifiC3();
  }
}

void handleButtons(unsigned long now) {
  // Tombol SOS (GPIO 7 - Instan saat diklik)
  bool pressed = (digitalRead(PIN_BTN_SOS) == LOW);
  if (pressed && !sosPressedPrev && (now - sosPressStart >= 200)) {
    sosPressStart = now;
    if (!sosActive) {
      sosActive = true;
      Serial.println(F("\n[TOMBOL] Tombol SOS (GPIO 7) DIKLIK -> ALARM SOS AKTIF!"));
      publishOrQueueAlert("SOS_MANUAL", "Perhatian",
                          "Indikasi tombol darurat SOS ditekan pada perangkat");
    } else {
      Serial.println(F("\n[TOMBOL] Tombol SOS (GPIO 7) diklik (SOS sudah aktif). Tekan Tombol Reset (GPIO 5) untuk mematikan."));
    }
  }
  sosPressedPrev = pressed;

  // Tombol Reset / Menu / Mini-Game (GPIO 5)
  bool resetPressed = (digitalRead(PIN_BTN_RESET) == LOW);
  if (resetPressed && !resetPressedPrev) {
    resetPressStart = now;
    resetLongHandled = false;
    // Saat sedang main Flappy Bird atau Bom Detonator -> klik langsung beraksi tanpa delay!
    if (flappyIsPlaying()) {
      flappyFlap();
      resetLongHandled = true;
    } else if (bombIsPlaying()) {
      bombCutWire();
      resetLongHandled = true;
    }
  }

  // Deteksi tahan sebentar (>= 450 ms) khusus di Menu Game (5=Flappy Bird, 6=Bom Detonator)
  if (resetPressed && !resetLongHandled && (page == 5 || page == 6) && (now - resetPressStart >= 450)) {
    resetLongHandled = true;
    if (page == 5) {
      if (flappyIsGameOver()) {
        flappyExitToReady();
        oledStartPageTransition(5, 6, now);
      } else if (!flappyIsPlaying()) {
        flappyStartOrRestart();
        Serial.println(F("[GAME] Flappy Bird dimulai! Klik tombol MENU (GPIO 5) untuk lompat."));
      }
    } else if (page == 6) {
      if (bombIsGameOver()) {
        bombExitToReady();
        oledStartPageTransition(6, 0, now);
      } else if (!bombIsPlaying()) {
        bombStartOrRestart();
        Serial.println(F("[GAME] Bom Detonator dimulai! Klik tombol MENU (GPIO 5) saat kursor di kotak."));
      }
    }
  }

  // Aksi saat tombol dilepas (klik singkat)
  if (!resetPressed && resetPressedPrev && !resetLongHandled && (now - resetPressStart >= 35)) {
    if (sosActive || fallCandidate || remoteBuzzerUntil > now || softBeepStart > 0) {
      sosActive = false;
      fallCandidate = false;
      vitalAlertActive = false;
      remoteBuzzerUntil = 0;
      softBeepStart = 0;
      Serial.println(F("\n[TOMBOL] Tombol Reset (GPIO 5) DIKLIK -> ALARM DIMATIKAN!"));
      publishOrQueueAlert("ALARM_RESET", "Normal",
                          "Alarm di-reset melalui tombol fisik pada gelang");
    } else if (vitalAlertActive) {
      vitalAlertActive = false;
      Serial.println(F("\n[TOMBOL] Notifikasi Anomali Vital ditutup."));
    } else if (flappyIsGameOver()) {
      flappyStartOrRestart();
    } else if (bombIsGameOver()) {
      bombStartOrRestart();
    } else {
      oledStartPageTransition(page, (page + 1) % PAGE_COUNT, now);
      Serial.printf("\n[TOMBOL] Ganti Menu OLED -> %d/%d\n", page + 1, PAGE_COUNT);
    }
  }
  resetPressedPrev = resetPressed;
}

void printSerialReport(unsigned long now) {
  if (now - lastReport < 1000) return;
  lastReport = now;
  Serial.println(F("------------------------------"));
  Serial.printf("MAX30102 [%s] | IR=%ld Jari:%s BPM=%d SpO2=%d%%\n",
                okMax ? "OK" : "GAGAL", currentIR, signalOk ? "YA" : "TIDAK", beatAvg, spo2Est);
  Serial.printf("MPU6050  [%s] | |a|=%.2f  Acc(%.2f,%.2f,%.2f)\n",
                okMpu ? "OK" : "GAGAL", accMagnitude, ax, ay, az);
  Serial.printf("Baterai  [%d%%] | Tegangan=%.2fV Suhu=%.1fC\n",
                batteryPct, batteryVoltage, batteryTempC);
  Serial.printf("Status        | OLED=%s WiFi=%s MQTT=%s SOS=%s Jatuh=%s Menu=%d/%d\n",
                okOled ? "OK" : "GAGAL",
                (WiFi.status() == WL_CONNECTED) ? "OK" : "BELUM",
                mqttConnected ? "ONLINE" : "OFFLINE",
                sosActive ? "AKTIF" : "-",
                fallCandidate ? "YA" : "-",
                page + 1, PAGE_COUNT);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println(F("\n=== BioPulse Care: ESP32-C3 SuperMini + MQTT IoT (Modular) ==="));

  Wire.begin(I2C_SDA, I2C_SCL, 100000);
  Wire.setTimeOut(50);
  i2cScan();

  if (PIN_BTN_SOS_GND >= 0) { pinMode(PIN_BTN_SOS_GND, OUTPUT); digitalWrite(PIN_BTN_SOS_GND, LOW); }
  if (PIN_BTN_RESET_GND >= 0) { pinMode(PIN_BTN_RESET_GND, OUTPUT); digitalWrite(PIN_BTN_RESET_GND, LOW); }

  pinMode(PIN_BTN_SOS, INPUT_PULLUP);
  pinMode(PIN_BTN_RESET, INPUT_PULLUP);

  buzzerInit();
  initBatteryEstimator();
  initSensors();

  Serial.printf("Status Modul -> OLED: %s | MAX30102: %s | MPU6050: %s\n",
                okOled ? "OK" : "GAGAL",
                okMax  ? "OK" : "GAGAL",
                okMpu  ? "OK" : "GAGAL");

  oledShowSplash();

  startWifiC3();
  lastWifiRetry = millis();

  Serial.println(F("Buzzer   : bunyi 2x"));
  beep(200); delay(150); beep(200);
  printHelpMenu();
}

void loop() {
  unsigned long now = millis();

  handleSerialCommands(now);

  if ((!okOled || !okMax || !okMpu) && (now - lastRetryInit >= 5000)) {
    lastRetryInit = now;
    initSensors();
  }

  updateMax30102(now);
  updateMpu6050(now);
  updateBatteryAndTemp(now);
  handleButtons(now);
  updateBuzzer(now);
  updateOledDisplay(now);
  updateNetworkMqtt(now);
  printSerialReport(now);
}
