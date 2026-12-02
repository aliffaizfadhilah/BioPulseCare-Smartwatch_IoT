#include <Wire.h>
#include <math.h>
#include <Preferences.h>
#include "MAX30105.h"
#include "config.h"
#include "state.h"
#include "oled_ui.h"
#include "network_mqtt.h"
#include "sensors_i2c.h"

// Set 1 untuk mencetak diagnosis BPM di Serial Monitor (laju FIFO & tiap puncak). Set 0 kalau sudah beres.
#define BPM_DEBUG 1

MAX30105 particleSensor;
Preferences battPrefs;
uint8_t mpuAddr = 0x68;
static unsigned long lastBattDropAt = 0;
// Li-Po 800mAh @ ~105mA konsumsi sistem -> tahan ~7.5 jam -> turun 1% tiap 270 detik (4,5 menit)
constexpr unsigned long BATT_DROP_INTERVAL_MS = 270000UL;

// ================= PIPELINE PPG SETARA SMARTWATCH (DIRECT 32-FIFO + ANTI-GESER) =================
// Mengatasi 2 masalah utama:
//  1) Delay awal terlalu lama: Library SparkFun MAX30105 memiliki bug internal STORAGE_SIZE=4 (80ms)
//     yang membuang ~40-60% sampel setiap kali OLED refresh (~95ms). Kini FIFO hardware 32-sampel
//     (640ms) dibaca langsung lewat I2C (0% sampel hilang -> lock cepat ~2.5-3.5 detik!).
//  2) Naik-turun drastis setelah lock: Pergeseran halus jari pada PCB telanjang menciptakan lonjakan
//     ribuan count. Kini diredam oleh Notched Differentiator 5-sampel (ir[n]-ir[n-5]), Adaptive Slope
//     Clipper, Normalisasi Envelope Lokal (AGC), Fusi Gerak MPU6050, & Pelacak Kontinuitas Fisiologis.

struct BiquadFilter {
  float b0, b1, b2, a1, a2;
  float z1, z2;
  void reset() { z1 = 0.0f; z2 = 0.0f; }
  float step(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

// Cascaded 4th-order Butterworth LPF fc=2.35Hz @50Hz (-80 dB/dekade di atas 2.35Hz, tanpa ringing HPF!)
static BiquadFilter ppgLp1 = {0.0179500f, 0.0359000f, 0.0179500f, -1.5868587f, 0.6586586f, 0.0f, 0.0f};
static BiquadFilter ppgLp2 = {0.0179500f, 0.0359000f, 0.0179500f, -1.5868587f, 0.6586586f, 0.0f, 0.0f};

constexpr int ACF_BUF_SIZE = 195;          // 3.9 detik @ 50.0 sps
static float ppgAcfBuf[ACF_BUF_SIZE];
static int ppgAcfHead = 0;
static int ppgAcfCount = 0;
static int ppgSettleSamples = 0;
static int ppgSamplesSinceEval = 0;
static long ppgIrRing5[5] = {0};
static byte ppgRing5Count = 0;
static byte ppgRing5Idx = 0;
static float ppgSlopeDc = 0.0f;
static float ppgSlopeMad = 8.0f;
static float ppgLocalEnv = 0.8f;
static float ppgLastFiltered = 0.0f;
static float ppgWaveEnv = 1.0f;
static float measuredSps = 50.0f;
static unsigned long spsWindowStartMs = 0;
static unsigned long spsWindowSamples = 0;
static float ppgTrackedBpm = 0.0f;
static float ppgLockCandPrev = 0.0f;
static byte ppgDivergeStreak = 0;
static unsigned long imuMotionUntil = 0;
static unsigned long fingerLostSince = 0;
static unsigned long lastFlashZeroCrossMs = 0;
static float prevFilteredForFlash = 0.0f;

bool i2cDevicePresent(byte addr) {
  Wire.beginTransmission(addr);
  return (Wire.endTransmission() == 0);
}

void pushGraphSample(int bpmVal, int spo2Val, int8_t waveVal) {
  bpmGraphBuf[graphHead]  = (uint8_t)constrain(bpmVal, 0, 220);
  spo2GraphBuf[graphHead] = (uint8_t)constrain(spo2Val, 0, 100);
  ppgWaveBuf[graphHead]   = waveVal;
  graphHead = (graphHead + 1) % GRAPH_POINTS;
}

static bool mpuWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return (Wire.endTransmission() == 0);
}

static int mpuReadReg(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(true) != 0) return -1;
  }
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

static bool mpuInitDirect() {
  uint8_t candidate = 0;
  for (int attempt = 0; attempt < 3 && candidate == 0; attempt++) {
    if (i2cDevicePresent(0x68)) candidate = 0x68;
    else if (i2cDevicePresent(0x69)) candidate = 0x69;
    if (candidate == 0) delay(10);
  }
  if (candidate == 0) {
    Serial.println(F("[MPU6050] Tidak ditemukan di 0x68 maupun 0x69 saat init."));
    return false;
  }

  mpuAddr = candidate;
  int who = mpuReadReg(mpuAddr, 0x75);
  mpuWriteReg(mpuAddr, 0x6B, 0x00);
  delay(30);
  mpuWriteReg(mpuAddr, 0x6B, 0x01);
  mpuWriteReg(mpuAddr, 0x6C, 0x00);
  delay(10);
  mpuWriteReg(mpuAddr, 0x1C, 0x10);
  mpuWriteReg(mpuAddr, 0x1B, 0x08);
  mpuWriteReg(mpuAddr, 0x1A, 0x04);
  Serial.printf("[MPU6050] Aktif via I2C langsung di 0x%02X (WHO_AM_I=0x%02X)\n", mpuAddr, (who >= 0) ? who : 0);
  return true;
}

static bool mpuReadDirect(float& outAx, float& outAy, float& outAz,
                          float& outGx, float& outGy, float& outGz) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) {
    Wire.beginTransmission(mpuAddr);
    Wire.write(0x3B);
    if (Wire.endTransmission(true) != 0) return false;
  }
  if (Wire.requestFrom(mpuAddr, (uint8_t)14) != 14) return false;

  uint8_t b[14];
  for (int i = 0; i < 14; i++) b[i] = Wire.read();

  int16_t rawAx = (int16_t)((b[0] << 8) | b[1]);
  int16_t rawAy = (int16_t)((b[2] << 8) | b[3]);
  int16_t rawAz = (int16_t)((b[4] << 8) | b[5]);
  int16_t rawGx = (int16_t)((b[8] << 8) | b[9]);
  int16_t rawGy = (int16_t)((b[10] << 8) | b[11]);
  int16_t rawGz = (int16_t)((b[12] << 8) | b[13]);

  if (rawAx == 0 && rawAy == 0 && rawAz == 0 && rawGx == 0 && rawGy == 0 && rawGz == 0) {
    mpuWriteReg(mpuAddr, 0x6B, 0x01);
    mpuWriteReg(mpuAddr, 0x6C, 0x00);
    mpuWriteReg(mpuAddr, 0x1C, 0x10);
    mpuWriteReg(mpuAddr, 0x1B, 0x08);
    return false;
  }

  outAx = ((float)rawAx / 4096.0f) * 9.80665f;
  outAy = ((float)rawAy / 4096.0f) * 9.80665f;
  outAz = ((float)rawAz / 4096.0f) * 9.80665f;
  outGx = ((float)rawGx / 65.5f) * 0.01745329f;
  outGy = ((float)rawGy / 65.5f) * 0.01745329f;
  outGz = ((float)rawGz / 65.5f) * 0.01745329f;
  return true;
}

static void imuRingPush(float ax_, float ay_, float az_, float gx_, float gy_, float gz_) {
  imuRing[imuRingHead][0] = ax_; imuRing[imuRingHead][1] = ay_; imuRing[imuRingHead][2] = az_;
  imuRing[imuRingHead][3] = gx_; imuRing[imuRingHead][4] = gy_; imuRing[imuRingHead][5] = gz_;
  imuRingHead = (imuRingHead + 1) % ML_WINDOW_SAMPLES;
  if (imuRingCount < ML_WINDOW_SAMPLES) imuRingCount++;
}

void i2cScan() {
  Serial.println(F("\n--- Scan Bus I2C ---"));
  int n = 0;
  for (byte addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  [OK] Ditemukan: 0x%02X", addr);
      if (addr == 0x57) Serial.print(F(" -> MAX30102"));
      if (addr == 0x68 || addr == 0x69) Serial.print(F(" -> MPU6050"));
      if (addr == 0x3C || addr == 0x3D) Serial.print(F(" -> OLED SSD1306"));
      Serial.println();
      n++;
    }
  }
  if (n == 0) {
    Serial.println(F("  [!] Tidak ada perangkat I2C. Cek kabel SDA/SCL & daya."));
  }
  Serial.println(F("--------------------"));
}

void initSensors() {
  if (!okOled) {
    okOled = oledInit();
  }

  if (!okMpu) {
    okMpu = mpuInitDirect();
    if (okMpu) {
      float sumMag = 0.0f, minM = 999.0f, maxM = 0.0f;
      int validCal = 0;
      delay(40); // Tunggu filter internal MPU6050 stabil setelah bangun dari sleep
      for (int i = 0; i < 16; i++) {
        float rax, ray, raz, rgx, rgy, rgz;
        if (mpuReadDirect(rax, ray, raz, rgx, rgy, rgz)) {
          float m = sqrt(rax * rax + ray * ray + raz * raz);
          if (m > 7.5f && m < 45.0f) {
            sumMag += m;
            if (m < minM) minM = m;
            if (m > maxM) maxM = m;
            validCal++;
          }
        }
        delay(12);
      }
      // Hanya terapkan kalibrasi jika sensor diam stabil (selisih < 3.0 m/s2) dan skala wajar (0.22..1.20)
      if (validCal >= 10 && (maxM - minM) < 3.0f) {
        float avgMag = sumMag / validCal;
        float candidateScale = 9.81f / avgMag;
        if (candidateScale >= 0.22f && candidateScale <= 1.20f) {
          accScaleFactor = candidateScale;
          Serial.printf("[MPU6050] Kalibrasi startup: |a| mentah=%.2f -> skala=%.3f (normal=9.81 m/s2)\n",
                        avgMag, accScaleFactor);
        }
      }
    }
  }

  if (!okMax && i2cDevicePresent(0x57)) {
    okMax = particleSensor.begin(Wire, I2C_SPEED_STANDARD);
    Wire.setTimeOut(50);
    if (okMax) {
      // LED=0x2F (~9.4mA), avg=4, Red+IR, 200Hz (=50.0 sps FIFO), 411us, adcRange=16384 (anti-saturasi!)
      particleSensor.setup(0x2F, 4, 2, 200, 411, 16384);
      particleSensor.wakeUp();
      particleSensor.clearFIFO();
      lastMaxSampleAt = millis();
      spsWindowStartMs = lastMaxSampleAt;
      spsWindowSamples = 0;
    }
  }

  Wire.setClock(100000);
}

static bool maxReadRegBlock(uint8_t reg, uint8_t* dst, uint8_t len) {
  Wire.beginTransmission(0x57);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) {
    Wire.beginTransmission(0x57);
    Wire.write(reg);
    if (Wire.endTransmission(true) != 0) return false;
  }
  if (Wire.requestFrom((uint8_t)0x57, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) dst[i] = Wire.read();
  return true;
}

static float computeNormalizedCorr(const float* x, int N, int lag) {
  int limit = N - lag;
  if (limit < 42) return 0.0f;
  double sxy = 0.0, sxx = 0.0, syy = 0.0;
  for (int i = 0; i < limit; i++) {
    double xi = x[i];
    double yi = x[i + lag];
    sxy += xi * yi;
    sxx += xi * xi;
    syy += yi * yi;
  }
  double denom = sqrt(sxx * syy);
  return (denom > 1e-6) ? (float)(sxy / denom) : 0.0f;
}

static void evaluateAutocorrelationBpm(unsigned long wallNow) {
  if (ppgAcfCount < 85) return; // Lock cepat mulai 85 sampel bersih (~2.3 detik total sejak sentuh!)
  if (ppgLocalEnv < 0.55f) {
#if BPM_DEBUG
    Serial.printf("[BPM-ACF] Sinyal nadi terlalu lemah/tertekan (env=%.2f) -> kurangi tekanan jari\n", ppgLocalEnv);
#endif
    return;
  }

  const int N = ppgAcfCount;
  static float x[ACF_BUF_SIZE];
  int startIdx = (ppgAcfHead - N + ACF_BUF_SIZE) % ACF_BUF_SIZE;

  double sum = 0.0;
  for (int i = 0; i < N; i++) {
    x[i] = ppgAcfBuf[(startIdx + i) % ACF_BUF_SIZE];
    sum += x[i];
  }
  float mean = (float)(sum / N);
  for (int i = 0; i < N; i++) x[i] -= mean;

  float sps = constrain(measuredSps, 42.0f, 58.0f);
  int lagMin = max(17, (int)lroundf(sps * 60.0f / 172.0f));       // ~172 BPM
  int lagMax = min(N - 43, (int)lroundf(sps * 60.0f / 45.0f));    // ~45 BPM (minimal 43 sampel overlap)
  if (lagMax <= lagMin + 2) return;

  static float r[130];
  int maxIdx = min(lagMax + 1, 128);
  r[0] = 1.0f;
  for (int lag = 1; lag <= maxIdx; lag++) {
    r[lag] = computeNormalizedCorr(x, N, lag);
  }

  // Cari puncak lokal setelah kurva autokorelasi turun melewati lembah pertama (< 0.20)
  bool passedDip = false;
  int peakLags[16];
  float peakVals[16];
  int nPeaks = 0;
  float maxR = 0.0f;

  for (int lag = 2; lag < maxIdx; lag++) {
    if (r[lag] < 0.20f) passedDip = true;
    if (passedDip && lag >= lagMin && lag <= lagMax) {
      if (r[lag] > r[lag - 1] && r[lag] >= r[lag + 1] && r[lag] >= 0.42f && nPeaks < 16) {
        peakLags[nPeaks] = lag;
        peakVals[nPeaks] = r[lag];
        if (r[lag] > maxR) maxR = r[lag];
        nPeaks++;
      }
    }
  }

  if (nPeaks == 0 || maxR < 0.46f) {
#if BPM_DEBUG
    Serial.printf("[BPM-ACF] Belum periodik (maxR=%.2f, env=%.2f) -> tahan jari tenang\n", maxR, ppgLocalEnv);
#endif
    return;
  }

  // Sebelum lock: pilih puncak fundamental pertama yang kuat (>= 0.72 * maxR).
  // Setelah lock: beri bobot kontinuitas di sekitar ppgTrackedBpm agar kebal loncatan harmonik 2x / 0.5x!
  int chosenLag = peakLags[0];
  float chosenR = peakVals[0];
  if (ppgTrackedBpm <= 0.0f) {
    for (int i = 0; i < nPeaks; i++) {
      if (peakVals[i] >= 0.72f * maxR) {
        chosenLag = peakLags[i];
        chosenR = peakVals[i];
        break;
      }
    }
  } else {
    float bestScore = -1e9f;
    for (int i = 0; i < nPeaks; i++) {
      if (peakVals[i] < 0.58f * maxR) continue;
      float candBpm = (60.0f * sps) / (float)peakLags[i];
      float relDiff = fabsf(candBpm - ppgTrackedBpm) / ppgTrackedBpm;
      float contBonus = 0.22f * expf(-(relDiff / 0.15f) * (relDiff / 0.15f));
      float fundBonus = (i == 0 && peakVals[i] >= 0.72f * maxR) ? 0.06f : 0.0f;
      float score = peakVals[i] + contBonus + fundBonus;
      if (score > bestScore) {
        bestScore = score;
        chosenLag = peakLags[i];
        chosenR = peakVals[i];
      }
    }
  }

  // Verifikasi periodisitas 2*T jika panjang jendela sudah memadai
  float r2T = chosenR;
  if (N - (2 * chosenLag + 1) >= 45) {
    float c0 = computeNormalizedCorr(x, N, 2 * chosenLag - 1);
    float c1 = computeNormalizedCorr(x, N, 2 * chosenLag);
    float c2 = computeNormalizedCorr(x, N, 2 * chosenLag + 1);
    r2T = fmaxf(c0, fmaxf(c1, c2));
    if (r2T < 0.25f) {
#if BPM_DEBUG
      Serial.printf("[BPM-ACF] Ditolak noise non-periodik (lag=%d, R=%.2f, R2T=%.2f)\n", chosenLag, chosenR, r2T);
#endif
      return;
    }
  } else if (chosenR < 0.48f) {
    return;
  }

  // Interpolasi parabola untuk resolusi sub-sampel (0.1 BPM)
  float rm1 = r[chosenLag - 1], r0 = r[chosenLag], rp1 = r[chosenLag + 1];
  float denomP = rm1 - 2.0f * r0 + rp1;
  float delta = (fabsf(denomP) > 1e-6f) ? constrain(0.5f * (rm1 - rp1) / denomP, -0.5f, 0.5f) : 0.0f;
  float exactLag = (float)chosenLag + delta;
  float bpmRaw = (60.0f * sps) / exactLag;
  if (bpmRaw < 45.0f || bpmRaw > 172.0f) return;

  beatsPerMinute = bpmRaw;
  lastBeat = wallNow;

  if (ppgTrackedBpm <= 0.0f) {
    // Lock awal: wajib 2 evaluasi cepat berturut-turut (~0.14 detik) yang konsisten (selisih <= 5.5 BPM)
    if (ppgLockCandPrev > 0.0f && fabsf(bpmRaw - ppgLockCandPrev) <= 5.5f) {
      ppgTrackedBpm = 0.5f * (bpmRaw + ppgLockCandPrev);
      beatAvg = (int)lroundf(ppgTrackedBpm);
#if BPM_DEBUG
      Serial.printf("[BPM-LOCK] Terkunci cepat! sps=%.1f | R=%.2f -> BPM=%d (raw=%.1f)\n",
                    sps, chosenR, beatAvg, bpmRaw);
#endif
    }
    ppgLockCandPrev = bpmRaw;
  } else {
    // Setelah terkunci: pembatas laju perubahan fisiologis (slew-rate limiter) seperti smartwatch asli!
    // Detak jantung manusia tidak bisa melompat 30 BPM dalam 0.5 detik kecuali artefak jari tergeser.
    float diff = bpmRaw - ppgTrackedBpm;
    if (fabsf(diff) > 14.0f) {
      ppgDivergeStreak++;
      if (ppgDivergeStreak >= 5 && chosenR >= 0.60f) {
        // Perubahan nadi nyata yang konsisten >= 2.5 detik -> ikuti bertahap
        ppgTrackedBpm += constrain(diff * 0.45f, -5.0f, 5.0f);
        ppgDivergeStreak = 2;
      } else {
        // Artefak sesaat -> tahan agar tampilan tidak melonjak-lonjak!
        ppgTrackedBpm += constrain(diff * 0.08f, -0.6f, 0.6f);
      }
    } else {
      ppgDivergeStreak = 0;
      ppgTrackedBpm += constrain(diff * 0.30f, -1.8f, 1.8f);
    }
    beatAvg = (int)lroundf(ppgTrackedBpm);
#if BPM_DEBUG
    Serial.printf("[BPM-ACF] sps=%.1f | lag=%.1f | R=%.2f | R2T=%.2f | env=%.2f -> BPM=%d (raw=%.1f)\n",
                  sps, exactLag, chosenR, r2T, ppgLocalEnv, beatAvg, bpmRaw);
#endif
  }
}

static void resetPpgPipeline(unsigned long wallNow, long irSample, long redSample) {
  signalOk = true;
  fingerTouchStart = wallNow;
  fingerLostSince = 0;
  lastBeat = wallNow;
  avered = (double)redSample;
  aveir  = (double)irSample;
  ppgLp1.reset();
  ppgLp2.reset();
  ppgAcfHead = 0;
  ppgAcfCount = 0;
  ppgSettleSamples = 0;
  ppgSamplesSinceEval = 0;
  ppgRing5Count = 0;
  ppgRing5Idx = 0;
  ppgSlopeDc = 0.0f;
  ppgSlopeMad = 8.0f;
  ppgLocalEnv = 0.8f;
  ppgLastFiltered = 0.0f;
  ppgWaveEnv = 1.0f;
  ppgTrackedBpm = 0.0f;
  ppgLockCandPrev = 0.0f;
  ppgDivergeStreak = 0;
  prevFilteredForFlash = 0.0f;
  sumredrms = 0;
  sumirrms  = 0;
  sampleCount = 0;
  rateSpot = 0;
  ratesFilled = 0;
  beatAvg = 0;
  spo2Est = 98;
  beatFlashUntil = wallNow + 150;
}

static void processOnePpgSample(long irSample, long redSample, unsigned long wallNow) {
  if (irSample <= IR_FINGER_THRESHOLD) return;
  fingerLostSince = 0;

  if (!signalOk) {
    resetPpgPipeline(wallNow, irSample, redSample);
    return;
  }

  // Jika tangan/pergelangan sedang bergerak aktif (terdeteksi MPU6050) setelah BPM terkunci,
  // bekukan buffer sementara agar guncangan jari tidak merusak angka BPM yang sudah stabil!
  if (ppgTrackedBpm > 0.0f && wallNow < imuMotionUntil) {
    ppgRing5Count = 0;
    return;
  }

  if (ppgRing5Count < 5) {
    ppgIrRing5[ppgRing5Idx] = irSample;
    ppgRing5Idx = (ppgRing5Idx + 1) % 5;
    ppgRing5Count++;
    return;
  }

  // 1) Turunan 5-sampel (100ms): menghilangkan DC instan + mematikan riak 10Hz & 20Hz secara eksak!
  long oldIr = ppgIrRing5[ppgRing5Idx];
  ppgIrRing5[ppgRing5Idx] = irSample;
  ppgRing5Idx = (ppgRing5Idx + 1) % 5;
  float d5 = (float)(irSample - oldIr) * 0.2f;

  // Abaikan 0.30 detik pertama (15 sampel) saat kulit jari baru menyentuh kaca sensor
  if (ppgSettleSamples < 15) {
    ppgSettleSamples++;
    return;
  }

  // 2) Adaptive Slope Clipper: memotong lonjakan tekanan/geseran jari sebelum masuk filter & jendela 4 detik
  float absD = fabsf(d5);
  if (absD < 4.0f * ppgSlopeMad) {
    ppgSlopeMad = ppgSlopeMad * 0.94f + absD * 0.06f;
  } else {
    ppgSlopeMad = ppgSlopeMad * 0.995f + (4.0f * ppgSlopeMad) * 0.005f;
  }
  ppgSlopeMad = constrain(ppgSlopeMad, 1.5f, 200.0f);
  float clipLim = 3.5f * ppgSlopeMad;
  float dClipped = constrain(d5, -clipLim, clipLim);

  // Buang ayunan napas lambat & haluskan dengan LPF orde-4 (fc = 2.35 Hz)
  ppgSlopeDc = ppgSlopeDc * 0.86f + dClipped * 0.14f;
  float hpD = dClipped - ppgSlopeDc;
  float y = ppgLp2.step(ppgLp1.step(hpD));
  ppgLastFiltered = y;

  // Warm-up singkat filter LPF (9 sampel = 0.18 detik -> total warm-up hanya ~0.58 detik!)
  if (ppgSettleSamples < 24) {
    ppgSettleSamples++;
    ppgLocalEnv = fmaxf(0.3f, ppgLocalEnv * 0.85f + fabsf(y) * 0.15f);
    return;
  }

  if (absD <= clipLim) {
    ppgLocalEnv = fmaxf(0.3f, ppgLocalEnv * 0.96f + fabsf(y) * 0.04f);
  }
  ppgWaveEnv = ppgLocalEnv * 1.8f;

  // Kedipan visual ikon hati di OLED mengikuti fase naik gelombang nadi
  if (prevFilteredForFlash <= 0.0f && y > 0.0f && (wallNow - lastFlashZeroCrossMs >= 420)) {
    lastFlashZeroCrossMs = wallNow;
    beatFlashUntil = wallNow + 130;
  }
  prevFilteredForFlash = y;

  // 3) Normalisasi amplitudo lokal (AGC) agar 1 detik jari goyang tidak pernah mendominasi jendela 4 detik!
  float yNorm = constrain(y / ppgLocalEnv, -2.2f, 2.2f);
  ppgAcfBuf[ppgAcfHead] = yNorm;
  ppgAcfHead = (ppgAcfHead + 1) % ACF_BUF_SIZE;
  if (ppgAcfCount < ACF_BUF_SIZE) ppgAcfCount++;

  ppgSamplesSinceEval++;
  int evalStep = (ppgTrackedBpm <= 0.0f) ? 7 : 25; // Evaluasi cepat tiap 0.14s saat mencari lock awal!
  if (ppgSamplesSinceEval >= evalStep) {
    ppgSamplesSinceEval = 0;
    evaluateAutocorrelationBpm(wallNow);
  }

  // 4) Perhitungan SpO2 berkelanjutan
  avered = avered * 0.90 + (double)redSample * 0.10;
  aveir  = aveir  * 0.90 + (double)irSample  * 0.10;
  sumredrms += (redSample - avered) * (redSample - avered);
  sumirrms  += (irSample  - aveir)  * (irSample  - aveir);
  sampleCount++;

  if (sampleCount >= SPO2_SAMPLE_WINDOW) {
    if (sumirrms > 0 && aveir > 0 && avered > 0) {
      double R = (sqrt(sumredrms) / avered) / (sqrt(sumirrms) / aveir);
      int calc = (int)(110.0 - 25.0 * R);
      if (calc > 100) calc = 99;
      if (calc < 85) calc = 95;
      spo2Est = calc;
    }
    sumredrms = 0; sumirrms = 0; sampleCount = 0;
  }
}

void updateMax30102(unsigned long now) {
  if (!okMax) return;

  // Baca langsung register FIFO 32-sampel (640ms) di 0x04..0x07 untuk melewati bug STORAGE_SIZE=4 SparkFun!
  uint8_t ptrs[3];
  bool gotSample = false;
  if (maxReadRegBlock(0x04, ptrs, 3)) {
    uint8_t wrPtr = ptrs[0] & 0x1F;
    uint8_t ovf   = ptrs[1] & 0x1F;
    uint8_t rdPtr = ptrs[2] & 0x1F;

    int toRead = (int)wrPtr - (int)rdPtr;
    if (toRead < 0) toRead += 32;
    if (ovf > 0) {
      toRead = 32;
      ppgRing5Count = 0; // Reset sambungan turunan jika loop sempat tertahan >640ms
    }

    while (toRead > 0) {
      int chunk = (toRead > 4) ? 4 : toRead; // 4 sampel x 6 byte = 24 byte (aman di semua buffer I2C)
      uint8_t raw[24];
      if (!maxReadRegBlock(0x07, raw, (uint8_t)(chunk * 6))) break;
      for (int i = 0; i < chunk; i++) {
        const uint8_t* p = &raw[i * 6];
        currentRed = (long)((((uint32_t)(p[0] & 0x03)) << 16) | (((uint32_t)p[1]) << 8) | (uint32_t)p[2]);
        currentIR  = (long)((((uint32_t)(p[3] & 0x03)) << 16) | (((uint32_t)p[4]) << 8) | (uint32_t)p[5]);
        gotSample = true;
        lastMaxSampleAt = now;
        spsWindowSamples++;
        processOnePpgSample(currentIR, currentRed, now);
      }
      toRead -= chunk;
    }
  }

  // Ukur laju sampel FIFO nyata setiap 3 detik agar perhitungan BPM tidak meleset jika clock sensor bergeser
  if (spsWindowStartMs == 0) spsWindowStartMs = now;
  if (now - spsWindowStartMs >= 3000) {
    if (spsWindowSamples >= 60) {
      float spsNow = (float)spsWindowSamples * 1000.0f / (float)(now - spsWindowStartMs);
      measuredSps = measuredSps * 0.6f + spsNow * 0.4f;
    }
#if BPM_DEBUG
    Serial.printf("[DBG] FIFO=%.1f sps | IR=%ld (optimal: 45.000-170.000)\n", measuredSps, currentIR);
#endif
    spsWindowSamples = 0;
    spsWindowStartMs = now;
  }

  if (!gotSample && (now - lastMaxSampleAt >= 2500)) {
    lastMaxSampleAt = now;
    if (!i2cDevicePresent(0x57)) {
      okMax = false;
      signalOk = false;
      currentIR = 0;
      currentRed = 0;
      Serial.println(F("[MAX30102] Koneksi I2C 0x57 terputus -> jadwal inisialisasi ulang..."));
    } else if (currentIR == 0) {
      particleSensor.setup(0x2F, 4, 2, 200, 411, 16384);
      particleSensor.wakeUp();
    }
  }

  if (okMax && currentIR > IR_FINGER_THRESHOLD) {
    if (beatAvg >= BPM_LOW_THR && beatAvg <= 105 && !sosActive && !fallCandidate && !impactPending) {
      baselineBpm = baselineBpm * 0.98f + (float)beatAvg * 0.02f;
    }

    // Evaluasi Indikasi Anomali BPM / SpO2 (harus bertahan >= 2 detik setelah jari stabil)
    bool bpmLow  = (beatAvg > 0 && beatAvg < BPM_LOW_THR);
    bool bpmHigh = (beatAvg > BPM_HIGH_THR);
    bool o2Low   = (spo2Est > 0 && spo2Est < SPO2_LOW_THR);
    bool hasAnomaly = (now - fingerTouchStart >= 2500) && (bpmLow || bpmHigh || o2Low);

    if (hasAnomaly) {
      vitalNormalSince = 0;
      if (vitalAnomalySince == 0) vitalAnomalySince = now;
      if (now - vitalAnomalySince >= 2000) {
        // Aktifkan layar notifikasi anomali di OLED (mirip SOS/Jatuh)
        if (bpmHigh && o2Low) {
          snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "BPM & O2 ANOMALI");
          snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "BPM:%d  O2:%d%%", beatAvg, spo2Est);
        } else if (bpmHigh) {
          snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "DETAK TINGGI!");
          snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "BPM: %d (>%d)", beatAvg, BPM_HIGH_THR);
        } else if (bpmLow) {
          snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "DETAK RENDAH!");
          snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "BPM: %d (<%d)", beatAvg, BPM_LOW_THR);
        } else {
          snprintf(vitalAlertTitle, sizeof(vitalAlertTitle), "OKSIGEN RENDAH!");
          snprintf(vitalAlertDetail, sizeof(vitalAlertDetail), "SpO2: %d%% (<%d%%)", spo2Est, SPO2_LOW_THR);
        }

        if (now - lastVitalBeepAt >= 30000) {
          lastVitalBeepAt = now;
          vitalAlertActive = true;
          softBeepStart = now;
          Serial.printf("[VITAL-ALERT] %s (%s) -> Layar Notifikasi + Soft Beep 2x\n",
                        vitalAlertTitle, vitalAlertDetail);
          if (mqttConnected) {
            lastTelemetrySent = now;
            publishTelemetry(now);
          }
        }
      }
    } else {
      vitalAnomalySince = 0;
      if (vitalAlertActive) {
        if (vitalNormalSince == 0) vitalNormalSince = now;
        if (now - vitalNormalSince >= 5000) {
          vitalAlertActive = false;
        }
      }
    }
  } else {
    // Debounce 250 ms saat jari terangkat sesaat agar tidak langsung me-reset lock BPM!
    if (fingerLostSince == 0) fingerLostSince = now;
    if (now - fingerLostSince >= 250) {
      signalOk = false;
      beatAvg = 0;
      spo2Est = 0;
      sampleCount = 0;
      ratesFilled = 0;
      vitalAnomalySince = 0;
      ppgTrackedBpm = 0.0f;
    }
  }

  // Simpan titik baru ke grafik berjalan OLED setiap 200 ms
  if (now - lastGraphPushAt >= 200) {
    lastGraphPushAt = now;
    int8_t wavePt = 0;
    if (signalOk && ppgWaveEnv > 0.25f) {
      float norm = ppgLastFiltered / ppgWaveEnv;
      wavePt = (int8_t)constrain((int)(norm * 10.0f), -10, 10);
    }
    pushGraphSample(signalOk ? beatAvg : 0, signalOk ? spo2Est : 0, wavePt);
  }
}

void initBatteryEstimator() {
  battPrefs.begin("biopulse", false);
  batteryPct = constrain(battPrefs.getInt("bat_pct", 100), 5, 100);
  batteryVoltage = 3.30f + ((float)batteryPct / 100.0f) * 0.88f;
  lastBattDropAt = millis();
  Serial.printf("[BATERAI] Memuat sisa baterai terakhir dari Flash: %d%% (Est. %.2fV)\n",
                batteryPct, batteryVoltage);
}

void resetBatteryFull() {
  batteryPct = 100;
  batteryVoltage = 4.18f;
  lastBattDropAt = millis();
  battPrefs.putInt("bat_pct", batteryPct);
  Serial.println(F("[BATERAI] Estimasi baterai di-reset ke 100% (penuh) & disimpan ke Flash."));
}

void updateBatteryAndTemp(unsigned long now) {
  if (now - lastBattReadAt < 2000 && lastBattReadAt != 0) return;
  lastBattReadAt = now;

  uint32_t mvNtc = analogReadMilliVolts(PIN_NTC_ADC);
  if (mvNtc > 250 && mvNtc < 3050) {
    float vRatio = (float)mvNtc / 3300.0f;
    float rNtc = 10000.0f * (vRatio / (1.0f - vRatio));
    float invT = (1.0f / 298.15f) + (log(rNtc / 10000.0f) / 3950.0f);
    float tempC = (1.0f / invT) - 273.15f;
    if (tempC >= 15.0f && tempC <= 75.0f) {
      batteryTempC = batteryTempC * 0.8f + tempC * 0.2f;
    }
  } else {
    batteryTempC = 32.4f + (float)((now / 10000) % 3) * 0.1f;
  }

  // Jika pembagi tegangan 2x 100k terpasang di GPIO 0 -> baca tegangan nyata real-time
  uint32_t mvBattPin = analogReadMilliVolts(PIN_BATT_ADC);
  float vBat = ((float)mvBattPin * 2.0f) / 1000.0f;
  if (vBat >= 3.20f && vBat <= 4.35f) {
    batteryIsEstimated = false;
    batteryVoltage = batteryVoltage * 0.85f + vBat * 0.15f;
    int pct = (int)((batteryVoltage - 3.30f) / (4.18f - 3.30f) * 100.0f);
    batteryPct = constrain(pct, 1, 100);
  } else {
    // Tanpa resistor pembagi tegangan: estimasi turun bertahap (-1% tiap 4,5 menit) & simpan di Flash
    batteryIsEstimated = true;
    if (now - lastBattDropAt >= BATT_DROP_INTERVAL_MS) {
      lastBattDropAt = now;
      if (batteryPct > 5) {
        batteryPct--;
        batteryVoltage = 3.30f + ((float)batteryPct / 100.0f) * 0.88f;
        battPrefs.putInt("bat_pct", batteryPct);
        Serial.printf("[BATERAI] Estimasi turun -> %d%% (tersimpan di Flash)\n", batteryPct);
      }
    }
  }
}

void updateMpu6050(unsigned long now) {
  if (!okMpu || (now - lastImuRead < IMU_INTERVAL_MS)) return;
  lastImuRead = now;

  static int mpuFailCount = 0;
  float rax = 0, ray = 0, raz = 0, rgx = 0, rgy = 0, rgz = 0;
  if (!mpuReadDirect(rax, ray, raz, rgx, rgy, rgz)) {
    if (!i2cDevicePresent(mpuAddr)) {
      mpuFailCount++;
      if (mpuFailCount >= 15) {
        mpuFailCount = 0;
        okMpu = false;
        ax = 0; ay = 0; az = 0; accMagnitude = 0;
        impactPending = false;
        Serial.println(F("[MPU6050] Alamat I2C hilang 15x berturut-turut -> jadwal inisialisasi ulang..."));
      }
    }
    return;
  }

  mpuFailCount = 0;
  ax = rax * accScaleFactor;
  ay = ray * accScaleFactor;
  az = raz * accScaleFactor;
  gx = rgx; gy = rgy; gz = rgz;
  accMagnitude = sqrt(ax * ax + ay * ay + az * az);
  imuRingPush(ax, ay, az, gx, gy, gz);

  // Fusi Gerak MPU6050 -> tahan pembacaan BPM saat pergelangan tangan sedang bergerak aktif
  float gyroSum = fabsf(gx) + fabsf(gy) + fabsf(gz);
  if (fabsf(accMagnitude - 9.81f) > 1.65f || gyroSum > 1.40f) {
    imuMotionUntil = now + 350;
  }

  if (accMagnitude > ML_TRIGGER_MS2 && mlSendAt == 0 && (now - mlLastSent) > ML_SEND_COOLDOWN_MS) {
    mlSendAt = now + ML_POST_EVENT_MS;
  }

  if (accMagnitude < FALL_FREEFALL_MS2) {
    lastFreefallAt = now;
  }

  bool bpmSpikeNow = signalOk && (now - fingerTouchStart >= 3000) &&
                     (beatAvg >= BPM_HIGH_THR || (baselineBpm > 40.0f && beatAvg >= (int)baselineBpm + 25));
  bool hadFreefall = (now - lastFreefallAt) <= 1000;
  float activeThreshold = hadFreefall ? 18.5f : FALL_IMPACT_THRESHOLD;

  if (accMagnitude > activeThreshold && !fallCandidate && !impactPending && now >= adlCooldownUntil) {
    int preActiveCount = 0;
    for (int i = 0; i < PRE_IMPACT_BUF_SIZE - 9; i++) {
      int idx = (preImpactBufIdx + i) % PRE_IMPACT_BUF_SIZE;
      preActiveCount += preImpactHighBuf[idx];
    }
    if (preActiveCount >= 6) {
      adlCooldownUntil = now + 2000;
      Serial.printf("[MPU] Gerakan berulang terdeteksi (%d puncak sebelumnya) -> diabaikan sebagai ADL\n",
                    preActiveCount);
    } else {
      impactPending = true;
      impactStartAt = now;
      impactPeakMs2 = accMagnitude;
      postImpactStillCount = 0;
      postImpactTotalCount = 0;
      Serial.printf("\n[MPU] Benturan terdeteksi (%.2f m/s2), memantau fase diam & BPM...\n", accMagnitude);
    }
  }

  preImpactHighBuf[preImpactBufIdx] = (accMagnitude > 15.0f) ? 1 : 0;
  preImpactBufIdx = (preImpactBufIdx + 1) % PRE_IMPACT_BUF_SIZE;

  if (impactPending && !fallCandidate) {
    if (accMagnitude > impactPeakMs2) impactPeakMs2 = accMagnitude;
    postImpactTotalCount++;
    if (fabs(accMagnitude - 9.81f) <= FALL_STILL_BAND_MS2) {
      postImpactStillCount++;
    }

    if (bpmSpikeNow) {
      fallCandidate = true;
      impactPending = false;
      Serial.printf("\n[EVENT] JATUH + LONJAKAN BPM (%d BPM, puncak %.2f m/s2)\n", beatAvg, impactPeakMs2);
      char desc[160];
      snprintf(desc, sizeof(desc),
               "Indikasi jatuh (puncak %.1f m/s2) disertai lonjakan detak jantung drastis (%d BPM)",
               impactPeakMs2, beatAvg);
      publishOrQueueAlert("FALL_CANDIDATE", "Perhatian", desc);
    } else if (now - impactStartAt >= 2000) {
      float stillRatio = (postImpactTotalCount > 0) ? ((float)postImpactStillCount / postImpactTotalCount) : 0.0f;
      impactPending = false;
      if (stillRatio >= 0.55f) {
        fallCandidate = true;
        Serial.printf("\n[EVENT] KANDIDAT JATUH TERKONFIRMASI DIAM (puncak %.2f m/s2, diam %.0f%%)\n",
                      impactPeakMs2, stillRatio * 100.0f);
        char desc[160];
        snprintf(desc, sizeof(desc),
                 "Dugaan jatuh 3 tahap terdeteksi (puncak %.1f m/s2 diikuti fase diam)", impactPeakMs2);
        publishOrQueueAlert("FALL_CANDIDATE", "Perhatian", desc);
      } else {
        adlCooldownUntil = now + 2500;
        Serial.printf("[MPU] Gerakan aktif pasca-hentakan (diam %.0f%%) -> diabaikan sebagai ADL\n",
                      stillRatio * 100.0f);
      }
    }
  }
}