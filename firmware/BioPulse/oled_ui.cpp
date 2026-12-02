#include <Wire.h>
#include <time.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "config.h"
#include "state.h"
#include "sensors_i2c.h"
#include "oled_ui.h"

// Kunci kecepatan I2C OLED di 100 kHz agar kabel paralel tidak glitch
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1, 100000UL, 100000UL);

// ================= ENGINE GAME FLAPPY BIRD (MENU 6/6) =================
enum FlappyState { FLAPPY_READY = 0, FLAPPY_PLAYING = 1, FLAPPY_GAMEOVER = 2 };
static FlappyState flappyState = FLAPPY_READY;
static float birdY = 34.0f;
static float birdVel = 0.0f;
static int pipeX[2] = {128, 198};
static int pipeGapY[2] = {26, 36};
static bool pipeScored[2] = {false, false};
static int flappyScore = 0;
static int flappyBest = 0;
static unsigned long lastFlappyStep = 0;

bool flappyIsPlaying()  { return (page == 5 && flappyState == FLAPPY_PLAYING); }
bool flappyIsGameOver() { return (page == 5 && flappyState == FLAPPY_GAMEOVER); }

void flappyExitToReady() {
  flappyState = FLAPPY_READY;
}

void flappyStartOrRestart() {
  flappyState = FLAPPY_PLAYING;
  birdY = 34.0f;
  birdVel = -2.2f;
  pipeX[0] = 128; pipeGapY[0] = 28; pipeScored[0] = false;
  pipeX[1] = 196; pipeGapY[1] = 36; pipeScored[1] = false;
  flappyScore = 0;
  lastFlappyStep = millis();
}

void flappyFlap() {
  if (flappyState == FLAPPY_PLAYING) {
    birdVel = -2.8f;
  }
}

static void flappyStep(unsigned long now) {
  if (flappyState != FLAPPY_PLAYING) return;
  if (now - lastFlappyStep < 40) return; // ~25 FPS mulus
  lastFlappyStep = now;

  birdVel += 0.36f;
  if (birdVel > 3.6f) birdVel = 3.6f;
  birdY += birdVel;

  // Batas atas (di bawah header 12px) & batas tanah (61px)
  if (birdY < 15.0f) { birdY = 15.0f; birdVel = 0; }
  if (birdY > 58.0f) {
    flappyState = FLAPPY_GAMEOVER;
    if (flappyScore > flappyBest) flappyBest = flappyScore;
    return;
  }

  const int birdX = 28;
  const int pipeW = 12;
  const int gapH  = 22;

  for (int i = 0; i < 2; i++) {
    pipeX[i] -= 2;
    if (pipeX[i] + pipeW < 0) {
      pipeX[i] = 132;
      pipeGapY[i] = 18 + (int)((now * (i + 3) + flappyScore * 7) % 24);
      pipeScored[i] = false;
    }
    if (!pipeScored[i] && pipeX[i] + pipeW < birdX) {
      pipeScored[i] = true;
      flappyScore++;
      if (flappyScore > flappyBest) flappyBest = flappyScore;
    }
    // Cek tabrakan burung dengan pipa
    if (birdX + 4 > pipeX[i] && birdX - 3 < pipeX[i] + pipeW) {
      if ((int)birdY - 3 < pipeGapY[i] || (int)birdY + 3 > pipeGapY[i] + gapH) {
        flappyState = FLAPPY_GAMEOVER;
        if (flappyScore > flappyBest) flappyBest = flappyScore;
        return;
      }
    }
  }
}

// ================= ENGINE GAME BOM DETONATOR (MENU 7/7) =================
enum BombState { BOMB_READY = 0, BOMB_PLAYING = 1, BOMB_EXPLODED = 2 };
static BombState bombState = BOMB_READY;
static int bombLevel = 1;
static int bombWiresCut = 0;
static int bombBestLevel = 0;
static float bombCursorX = 10.0f;
static float bombCursorDir = 1.0f;
static int bombZoneX = 48;
static int bombZoneW = 28;
static unsigned long bombDeadlineMs = 0;
static unsigned long lastBombStepMs = 0;
static unsigned long bombExplodeAtMs = 0;

bool bombIsPlaying()  { return (page == 6 && bombState == BOMB_PLAYING); }
bool bombIsGameOver() { return (page == 6 && bombState == BOMB_EXPLODED); }

void bombExitToReady() {
  bombState = BOMB_READY;
}

static void bombSetupWire(unsigned long now) {
  bombZoneW = max(14, 30 - (bombLevel - 1) * 3);
  bombZoneX = 12 + (int)((now * 7 + bombLevel * 23 + bombWiresCut * 17) % (100 - bombZoneW));
  bombCursorX = 8.0f;
  bombCursorDir = 1.0f;
}

void bombStartOrRestart() {
  unsigned long now = millis();
  bombState = BOMB_PLAYING;
  bombLevel = 1;
  bombWiresCut = 0;
  bombDeadlineMs = now + 15000UL;
  lastBombStepMs = now;
  bombSetupWire(now);
}

void bombCutWire() {
  if (bombState != BOMB_PLAYING) return;
  unsigned long now = millis();
  int cx = (int)bombCursorX;
  if (cx >= bombZoneX && cx <= (bombZoneX + bombZoneW)) {
    // Tepat di zona aman -> kabel berhasil dipotong!
    bombWiresCut++;
    softBeepStart = now; // Bunyi konfirmasi singkat
    if (bombWiresCut >= 3) {
      bombLevel++;
      if (bombLevel - 1 > bombBestLevel) bombBestLevel = bombLevel - 1;
      bombWiresCut = 0;
      unsigned long timeBonus = (unsigned long)max(7000, 15000 - (bombLevel - 1) * 1200);
      bombDeadlineMs = now + timeBonus;
    }
    bombSetupWire(now);
  } else {
    // Salah potong kabel -> DUAAR!! BOM MELEDAK!
    bombState = BOMB_EXPLODED;
    bombExplodeAtMs = now;
    if (bombLevel - 1 > bombBestLevel) bombBestLevel = bombLevel - 1;
    softBeepStart = now;
  }
}

static void bombStep(unsigned long now) {
  if (bombState != BOMB_PLAYING) return;
  if ((long)(now - bombDeadlineMs) >= 0) {
    bombState = BOMB_EXPLODED;
    bombExplodeAtMs = now;
    if (bombLevel - 1 > bombBestLevel) bombBestLevel = bombLevel - 1;
    softBeepStart = now;
    return;
  }
  if (now - lastBombStepMs < 33) return;
  lastBombStepMs = now;

  float speed = 2.6f + (float)(bombLevel - 1) * 0.7f;
  if (speed > 7.5f) speed = 7.5f;
  bombCursorX += bombCursorDir * speed;
  if (bombCursorX >= 118.0f) { bombCursorX = 118.0f; bombCursorDir = -1.0f; }
  if (bombCursorX <= 8.0f)   { bombCursorX = 8.0f;   bombCursorDir =  1.0f; }
}

// ================= JAM REAL-TIME WIB (NTP + FALLBACK) =================
static void getCurrentTimeHMS(unsigned long nowMs, int& outH, int& outM, int& outS) {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 0) && timeinfo.tm_year >= 120) {
    ntpSynced = true;
    outH = timeinfo.tm_hour;
    outM = timeinfo.tm_min;
    outS = timeinfo.tm_sec;
    return;
  }
  ntpSynced = false;
  if (bootBaseEpochSec == 0) {
    int ch = 12, cm = 0, cs = 0;
    if (sscanf(__TIME__, "%d:%d:%d", &ch, &cm, &cs) == 3) {
      bootBaseEpochSec = (unsigned long)(ch * 3600 + cm * 60 + cs);
    } else {
      bootBaseEpochSec = 12 * 3600;
    }
  }
  unsigned long totalSec = (bootBaseEpochSec + (nowMs / 1000)) % 86400UL;
  outH = (int)(totalSec / 3600UL);
  outM = (int)((totalSec % 3600UL) / 60UL);
  outS = (int)(totalSec % 60UL);
}

bool oledInit() {
  if (i2cDevicePresent(0x3C)) {
    return display.begin(SSD1306_SWITCHCAPVCC, 0x3C, true, false);
  }
  if (i2cDevicePresent(0x3D)) {
    return display.begin(SSD1306_SWITCHCAPVCC, 0x3D, true, false);
  }
  return false;
}

void oledStartPageTransition(int fromPage, int toPage, unsigned long now) {
  prevPage = fromPage;
  page = toPage;
  pageAnimStartMs = now;
}

static void drawCentered(const char* s, int y, int size, int ox = 0) {
  int16_t x1, y1;
  uint16_t w, h;
  display.setTextSize(size);
  display.getTextBounds(s, 0, y, &x1, &y1, &w, &h);
  display.setCursor(ox + (SCREEN_WIDTH - (int)w) / 2, y);
  display.print(s);
}

// Header rapi 12px + ikon indikator koneksi & nomor halaman (tidak pernah terpotong)
static void drawHeader(const char* title, int pg, int ox) {
  display.fillRoundRect(ox, 0, 128, 11, 2, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(ox + 3, 2);
  display.print(title);

  display.setCursor(ox + 84, 2);
  display.print(mqttConnected ? "IOT" : "LOC");
  display.setCursor(ox + 106, 2);
  display.printf("%d/%d", pg + 1, PAGE_COUNT);
  display.setTextColor(SSD1306_WHITE);
}

// Angka BPM awal (placeholder tampilan) saat jari baru menempel & sensor masih mengukur.
// HANYA untuk tampilan OLED: telemetry/alert/anomali tetap memakai beatAvg hasil ukur asli (0 = belum ada).
constexpr int BPM_DISPLAY_START = 75;
static int dispBpm = BPM_DISPLAY_START;
static unsigned long lastDispBpmStep = 0;

static void updateDispBpm(unsigned long now) {
  if (!signalOk || beatAvg == 0) {
    dispBpm = BPM_DISPLAY_START;   // tahap awal: tampil 75 sampai hasil ukur nyata terkunci
    lastDispBpmStep = now;
    return;
  }
  // Setelah terkunci: angka bergeser halus (maks 2 BPM per 200 ms) dari 75 ke nilai real-time
  if (now - lastDispBpmStep >= 200) {
    lastDispBpmStep = now;
    if (dispBpm < beatAvg) dispBpm = min(dispBpm + 2, beatAvg);
    else if (dispBpm > beatAvg) dispBpm = max(dispBpm - 2, beatAvg);
  }
}

static void drawHeart(int cx, int cy, bool filled) {
  if (filled) {
    display.fillCircle(cx - 3, cy, 3, SSD1306_WHITE);
    display.fillCircle(cx + 3, cy, 3, SSD1306_WHITE);
    display.fillTriangle(cx - 6, cy + 1, cx + 6, cy + 1, cx, cy + 9, SSD1306_WHITE);
  } else {
    display.drawCircle(cx - 3, cy, 3, SSD1306_WHITE);
    display.drawCircle(cx + 3, cy, 3, SSD1306_WHITE);
    display.drawTriangle(cx - 6, cy + 1, cx + 6, cy + 1, cx, cy + 9, SSD1306_WHITE);
  }
}

// ================= MENU 1/6: JAM REAL-TIME & RINGKASAN =================
static void drawPageClock(unsigned long now, int ox) {
  drawHeader("JAM WIB", 0, ox);
  int hh = 0, mm = 0, ss = 0;
  getCurrentTimeHMS(now, hh, mm, ss);

  // Jam besar (5 char x 18px = 90px, mulai x=6 -> berakhir x=96, aman!)
  char hmBuf[8];
  snprintf(hmBuf, sizeof(hmBuf), "%02d:%02d", hh, mm);
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(3);
  display.setCursor(ox + 6, 15);
  display.print(hmBuf);

  // Detik & status sinkron NTP di kanan (x=99..126)
  display.setTextSize(1);
  display.setCursor(ox + 100, 17);
  display.printf(":%02d", ss);
  display.setCursor(ox + 100, 28);
  display.print(ntpSynced ? "WIB" : "SYNC");

  // Kartu ringkasan bawah (y=42..63)
  display.drawRoundRect(ox + 1, 42, 126, 22, 3, SSD1306_WHITE);
  display.setCursor(ox + 5, 45);
  if (signalOk && beatAvg > 0) {
    display.printf("Nadi:%3d BPM O2:%2d%%", dispBpm, spo2Est);
  } else if (signalOk) {
    display.printf("Nadi:~%d mengukur", dispBpm);
  } else {
    display.print("Nadi: Tempel Jari");
  }
  display.setCursor(ox + 5, 54);
  display.printf("Daya:%3d%% Suhu:%.1fC", batteryPct, batteryTempC);
}

// ================= MENU 2/6: DETAK JANTUNG & OKSIGEN =================
static void drawPageVital(unsigned long now, int ox) {
  drawHeader("JANTUNG & O2", 1, ox);

  // Kartu Atas: BPM (y=13..39)
  display.drawRoundRect(ox + 1, 13, 126, 26, 3, SSD1306_WHITE);
  drawHeart(ox + 13, 22, signalOk && now < beatFlashUntil);

  display.setTextSize(2);
  display.setCursor(ox + 26, 19);
  if (!okMax)            display.print("ERR");
  else if (!signalOk)    display.print("--");
  else if (beatAvg == 0) display.printf("~%d", dispBpm);
  else                   display.printf("%3d", dispBpm);

  display.setTextSize(1);
  display.setCursor(ox + 66, 17);
  display.print("BPM");
  display.setCursor(ox + 66, 28);
  if (!signalOk)                   display.print("Tempel");
  else if (beatAvg == 0)           display.print("Mengukur");
  else if (beatAvg > BPM_HIGH_THR) display.print("TINGGI!");
  else if (beatAvg < BPM_LOW_THR)  display.print("RENDAH!");
  else                             display.print("NORMAL");

  // Kartu Bawah: SpO2 (y=41..63)
  display.drawRoundRect(ox + 1, 41, 126, 22, 3, SSD1306_WHITE);
  display.setTextSize(2);
  display.setCursor(ox + 6, 45);
  if (signalOk && spo2Est > 0) display.printf("O2:%2d%%", spo2Est);
  else                         display.print("O2:--%");

  display.setTextSize(1);
  display.setCursor(ox + 84, 49);
  if (!signalOk)                 display.print("SIAP");
  else if (spo2Est < SPO2_LOW_THR) display.print("RENDAH!");
  else                             display.print("BAIK");
}

// ================= MENU 3/6: GRAFIK LIVE BPM & SpO2 =================
static void drawPageGraph(int ox) {
  drawHeader("GRAFIK LIVE", 2, ox);
  display.setTextSize(1);
  display.setCursor(ox + 2, 13);
  if (signalOk && beatAvg > 0) {
    display.printf("BPM:%3d   O2:%2d%%", dispBpm, spo2Est);
  } else if (signalOk) {
    display.printf("BPM:~%d mengukur", dispBpm);
  } else {
    display.print("Tempel jari -> Grafik");
  }

  const int gx0 = ox + 5, gy0 = 23, gw = 116, gh = 39;
  display.drawRoundRect(ox + 2, gy0, 124, gh + 1, 2, SSD1306_WHITE);

  for (int x = gx0; x < gx0 + gw; x += 6) {
    display.drawPixel(x, gy0 + gh / 2, SSD1306_WHITE);
  }

  int prevX = -1, prevYBpm = -1, prevYSpo2 = -1;
  for (int i = 0; i < GRAPH_POINTS; i++) {
    int idx = (graphHead + i) % GRAPH_POINTS;
    uint8_t b = bpmGraphBuf[idx];
    uint8_t s = spo2GraphBuf[idx];
    int8_t w  = ppgWaveBuf[idx];
    int x = gx0 + i * 2;

    if (b > 0) {
      int bpmClamped = constrain((int)b, 45, 160);
      int yBase = gy0 + gh - 3 - map(bpmClamped, 45, 160, 2, gh - 8);
      int yBpm  = constrain(yBase - (w / 2), gy0 + 2, gy0 + gh - 2);
      int spo2Clamped = constrain((int)s, 85, 100);
      int ySpo2 = gy0 + 2 + map(100 - spo2Clamped, 0, 15, 0, 9);

      if (prevX >= 0) {
        display.drawLine(prevX, prevYBpm, x, yBpm, SSD1306_WHITE);
        if (i % 2 == 0) display.drawLine(prevX, prevYSpo2, x, ySpo2, SSD1306_WHITE);
      }
      prevX = x; prevYBpm = yBpm; prevYSpo2 = ySpo2;
    } else {
      int yFlat = gy0 + gh / 2;
      if (prevX >= 0) display.drawLine(prevX, yFlat, x, yFlat, SSD1306_WHITE);
      prevX = x; prevYBpm = yFlat; prevYSpo2 = yFlat;
    }
  }
}

// ================= MENU 4/6: DAYA & SUHU BATERAI =================
static void drawPageBattery(int ox) {
  drawHeader("DAYA & SUHU", 3, ox);

  display.drawRoundRect(ox + 1, 13, 126, 26, 3, SSD1306_WHITE);
  display.drawRect(ox + 7, 18, 48, 16, SSD1306_WHITE);
  display.fillRect(ox + 55, 22, 3, 8, SSD1306_WHITE);
  int fillW = map(constrain(batteryPct, 0, 100), 0, 100, 0, 44);
  display.fillRect(ox + 9, 20, fillW, 12, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(ox + 64, 19);
  display.printf("%3d%%", batteryPct);

  display.drawRoundRect(ox + 1, 41, 126, 22, 3, SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(ox + 6, 44);
  display.printf("Suhu Bat: %.1f C", batteryTempC);
  display.setCursor(ox + 6, 54);
  if (batteryTempC >= 45.0f)      display.print("Status: PANAS! Lepas");
  else if (batteryTempC >= 39.0f) display.print("Status: Agak Hangat");
  else if (batteryIsEstimated)    display.printf("Est. %.2fV (Aman)", batteryVoltage);
  else                            display.printf("Aman (%.2fV)", batteryVoltage);
}

// ================= MENU 5/6: GERAK & KONEKSI ALAT =================
static void drawPageGerakDanStatus(int ox) {
  drawHeader("GERAK & ALAT", 4, ox);
  display.setTextSize(1);

  display.setCursor(ox + 2, 14);
  if (!okMpu) display.print("Sensor Gerak: GAGAL");
  else        display.printf("Gerak:%4.1f m/s2 (%s)", accMagnitude,
                             (accMagnitude > FALL_IMPACT_THRESHOLD) ? "KUAT" : "AMAN");

  display.drawRoundRect(ox + 2, 24, 124, 8, 2, SSD1306_WHITE);
  int bar = map((int)constrain(accMagnitude * 10, 0, 300), 0, 300, 0, 120);
  display.fillRect(ox + 4, 26, bar, 4, SSD1306_WHITE);
  int thr = ox + 4 + (int)((FALL_IMPACT_THRESHOLD / 30.0f) * 120.0f);
  display.drawLine(thr, 22, thr, 34, SSD1306_WHITE);

  display.drawRoundRect(ox + 1, 36, 126, 27, 3, SSD1306_WHITE);
  display.setCursor(ox + 5, 39);
  display.printf("WiFi:%s  MQTT:%s",
                 (WiFi.status() == WL_CONNECTED) ? "OK" : "NO",
                 mqttConnected ? "ON" : "OFF");
  display.setCursor(ox + 5, 49);
  display.printf("Antrean Offline: %d", offlineQueueCount);
}

// ================= MENU 6/6: GAME FLAPPY BIRD =================
static void drawPageFlappy(int ox) {
  drawHeader("FLAPPY BIRD", 5, ox);

  if (flappyState == FLAPPY_READY) {
    display.drawRoundRect(ox + 4, 14, 120, 48, 4, SSD1306_WHITE);
    drawCentered("FLAPPY BIRD", 19, 1, ox);
    char bestBuf[22];
    snprintf(bestBuf, sizeof(bestBuf), "Skor Terbaik: %d", flappyBest);
    drawCentered(bestBuf, 30, 1, ox);
    drawCentered("Tahan MENU: Main", 42, 1, ox);
    drawCentered("Klik MENU: Pindah", 52, 1, ox);
    return;
  }

  // Arena Game (y=12..62)
  display.drawLine(ox, 62, ox + 127, 62, SSD1306_WHITE);
  const int pipeW = 12, gapH = 22;
  for (int i = 0; i < 2; i++) {
    int px = ox + pipeX[i];
    if (pipeGapY[i] > 12) {
      display.fillRect(px, 12, pipeW, pipeGapY[i] - 12, SSD1306_WHITE);
    }
    int botY = pipeGapY[i] + gapH;
    if (botY < 62) {
      display.fillRect(px, botY, pipeW, 62 - botY, SSD1306_WHITE);
    }
  }

  // Burung (x=28, y=birdY)
  int bx = ox + 28, by = (int)birdY;
  display.fillCircle(bx, by, 3, SSD1306_WHITE);
  display.drawPixel(bx + 1, by - 1, SSD1306_BLACK);
  display.drawLine(bx + 3, by, bx + 5, by, SSD1306_WHITE);

  // Skor kecil di pojok kanan atas arena
  display.fillRect(ox + 102, 13, 25, 9, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(ox + 104, 14);
  display.printf("%3d", flappyScore);

  if (flappyState == FLAPPY_GAMEOVER) {
    display.fillRoundRect(ox + 14, 18, 100, 38, 4, SSD1306_BLACK);
    display.drawRoundRect(ox + 14, 18, 100, 38, 4, SSD1306_WHITE);
    drawCentered("GAME OVER", 22, 1, ox);
    char sBuf[22];
    snprintf(sBuf, sizeof(sBuf), "Skor:%d  Best:%d", flappyScore, flappyBest);
    drawCentered(sBuf, 32, 1, ox);
    drawCentered("Klik:Ulang Tahan:Exit", 44, 1, ox);
  }
}

// ================= MENU 7/7: GAME BOM DETONATOR =================
static void drawPageBomb(unsigned long now, int ox) {
  drawHeader("BOM DETONATOR", 6, ox);

  if (bombState == BOMB_READY) {
    display.drawRoundRect(ox + 4, 14, 120, 48, 4, SSD1306_WHITE);
    // Ikon bom kecil di kiri
    display.fillCircle(ox + 18, 28, 6, SSD1306_WHITE);
    display.drawLine(ox + 18, 21, ox + 22, 17, SSD1306_WHITE);
    if ((now / 200) % 2 == 0) display.drawPixel(ox + 23, 16, SSD1306_WHITE);

    display.setTextSize(1);
    display.setCursor(ox + 30, 19);
    display.print("JINAKKAN BOM!");
    display.setCursor(ox + 30, 29);
    display.printf("Rekor: Lv.%d", bombBestLevel);
    drawCentered("Tahan MENU: Mulai", 42, 1, ox);
    drawCentered("Klik MENU: Pindah", 52, 1, ox);
    return;
  }

  if (bombState == BOMB_EXPLODED) {
    bool flash = ((now - bombExplodeAtMs) < 900) && (((now / 120) % 2) == 0);
    if (flash) {
      display.fillRect(ox, 12, 128, 52, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
      drawCentered("DUAAAR!!", 26, 2, ox);
      display.setTextColor(SSD1306_WHITE);
      return;
    }
    display.drawRoundRect(ox + 8, 15, 112, 46, 4, SSD1306_WHITE);
    drawCentered("BOM MELEDAK!", 20, 1, ox);
    char bBuf[22];
    snprintf(bBuf, sizeof(bBuf), "Lv.%d  Rekor:Lv.%d", bombLevel, bombBestLevel);
    drawCentered(bBuf, 32, 1, ox);
    drawCentered("Klik:Ulang Tahan:Exit", 46, 1, ox);
    return;
  }

  // Sedang bermain (BOMB_PLAYING):
  long remMs = (long)(bombDeadlineMs - now);
  if (remMs < 0) remMs = 0;

  // Baris atas: Bom ikon + Timer besar + Level & Kabel
  display.fillCircle(ox + 12, 24, 6, SSD1306_WHITE);
  display.drawLine(ox + 12, 17, ox + 16, 14, SSD1306_WHITE);
  if ((now / 120) % 2 == 0) display.fillCircle(ox + 17, 13, 1, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(ox + 24, 15);
  display.printf("%2ld.%1lds", remMs / 1000, (remMs % 1000) / 100);

  display.setTextSize(1);
  display.setCursor(ox + 92, 15);
  display.printf("Lv.%d", bombLevel);
  display.setCursor(ox + 92, 24);
  display.printf("Kbl:%d/3", bombWiresCut);

  // Arena Bar Potong Kabel (y=36..52)
  display.drawRoundRect(ox + 6, 36, 116, 14, 2, SSD1306_WHITE);
  // Zona aman target (kotak putih penuh / berpola di dalam bar)
  display.fillRect(ox + bombZoneX, 38, bombZoneW, 10, SSD1306_WHITE);
  display.drawRect(ox + bombZoneX + 1, 39, bombZoneW - 2, 8, SSD1306_BLACK);

  // Kursor penunjuk bergerak
  int cx = ox + (int)bombCursorX;
  display.fillTriangle(cx - 3, 33, cx + 3, 33, cx, 37, SSD1306_WHITE);
  display.drawLine(cx, 37, cx, 50, SSD1306_INVERSE);

  drawCentered("Klik MENU di kotak!", 54, 1, ox);
}

static void drawPageByIndex(int pg, unsigned long now, int ox) {
  if (pg == 0)      drawPageClock(now, ox);
  else if (pg == 1) drawPageVital(now, ox);
  else if (pg == 2) drawPageGraph(ox);
  else if (pg == 3) drawPageBattery(ox);
  else if (pg == 4) drawPageGerakDanStatus(ox);
  else if (pg == 5) drawPageFlappy(ox);
  else              drawPageBomb(now, ox);
}

// ================= LAYAR NOTIFIKASI DARURAT & ANOMALI VITAL =================
static void drawAlarmScreen(unsigned long now) {
  bool blink = ((now / 300) % 2) == 0;
  display.fillScreen(blink ? SSD1306_WHITE : SSD1306_BLACK);
  display.setTextColor(blink ? SSD1306_BLACK : SSD1306_WHITE);
  if (sosActive) {
    drawCentered("SOS", 6, 4);
    drawCentered("Bantuan diminta!", 43, 1);
  } else {
    drawCentered("JATUH?", 10, 3);
    drawCentered("Hentakan terdeteksi", 43, 1);
  }
  drawCentered("Klik MENU: matikan", 54, 1);
  display.setTextColor(SSD1306_WHITE);
}

static void drawVitalAlertScreen(unsigned long now) {
  bool blink = ((now / 500) % 2) == 0;
  display.drawRoundRect(0, 0, 128, 64, 4, SSD1306_WHITE);
  if (blink) {
    display.fillRoundRect(2, 2, 124, 15, 3, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
  } else {
    display.setTextColor(SSD1306_WHITE);
  }
  drawCentered("! PERINGATAN VITAL !", 6, 1);
  display.setTextColor(SSD1306_WHITE);
  drawCentered(vitalAlertTitle, 24, 1);
  drawCentered(vitalAlertDetail, 37, 1);
  display.drawLine(8, 49, 120, 49, SSD1306_WHITE);
  drawCentered("Klik MENU: tutup", 53, 1);
}

void oledShowSplash() {
  if (!okOled) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.drawRoundRect(2, 2, 124, 60, 5, SSD1306_WHITE);
  drawCentered("BIOPULSE", 12, 2);
  drawCentered("CARE", 32, 2);
  drawCentered("Siap Memantau...", 51, 1);
  display.display();
}

void updateOledDisplay(unsigned long now) {
  if (!okOled) return;

  // Frame rate dinamis: 33 ms saat transisi slide / main game, 200 ms saat layar normal
  // (Mengurangi beban I2C 100kHz & riak arus 10Hz pada rel 3V3 yang mengganggu sensor optik MAX30102)
  bool animating = (pageAnimStartMs > 0) && ((now - pageAnimStartMs) < 240);
  bool fastMode  = animating || flappyIsPlaying() || bombIsPlaying() || bombIsGameOver();
  unsigned long interval = fastMode ? 33 : 200;
  if (now - lastOledUpdate < interval) return;
  lastOledUpdate = now;
  updateDispBpm(now);

  if (flappyIsPlaying()) {
    flappyStep(now);
  }
  if (bombIsPlaying()) {
    bombStep(now);
  }

  display.clearDisplay();

  if (sosActive || fallCandidate) {
    drawAlarmScreen(now);
  } else if (vitalAlertActive) {
    drawVitalAlertScreen(now);
  } else if (animating) {
    // Transisi slide horizontal smooth (ease-out kubik)
    float t = (float)(now - pageAnimStartMs) / 240.0f;
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    int newOx = (int)((1.0f - ease) * 128.0f);
    int oldOx = newOx - 128;
    drawPageByIndex(prevPage, now, oldOx);
    drawPageByIndex(page, now, newOx);
  } else {
    pageAnimStartMs = 0;
    drawPageByIndex(page, now, 0);
  }

  display.display();
}
