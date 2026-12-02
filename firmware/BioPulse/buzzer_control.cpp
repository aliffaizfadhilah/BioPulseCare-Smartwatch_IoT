#include <Arduino.h>
#include "driver/gpio.h"
#include "config.h"
#include "state.h"
#include "buzzer_control.h"

void buzzerInit() {
#if BUZZER_PASIF
  #if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_BUZZER, BUZZER_FREQ, 8);
  #else
    ledcSetup(0, BUZZER_FREQ, 8);
    ledcAttachPin(PIN_BUZZER, 0);
  #endif
#else
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, BUZZER_ACTIVE_LOW ? HIGH : LOW);
  gpio_set_drive_capability((gpio_num_t)PIN_BUZZER, GPIO_DRIVE_CAP_3);
#endif
}

void buzzerOn() {
#if BUZZER_PASIF
  #if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteTone(PIN_BUZZER, BUZZER_FREQ);
  #else
    ledcWriteTone(0, BUZZER_FREQ);
  #endif
#else
  digitalWrite(PIN_BUZZER, BUZZER_ACTIVE_LOW ? LOW : HIGH);
#endif
}

void buzzerOff() {
#if BUZZER_PASIF
  #if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteTone(PIN_BUZZER, 0);
  #else
    ledcWriteTone(0, 0);
  #endif
#else
  digitalWrite(PIN_BUZZER, BUZZER_ACTIVE_LOW ? HIGH : LOW);
#endif
}

void beep(int ms) {
  buzzerOn();
  delay(ms);
  buzzerOff();
}

void updateBuzzer(unsigned long now) {
  if (sosActive || fallCandidate || (now < remoteBuzzerUntil)) {
    // Sirene darurat berulang untuk SOS, Jatuh, atau Panggilan Gelang dari Web
    if ((now % 400) < 300) buzzerOn(); else buzzerOff();
  } else if (softBeepStart > 0) {
    // Opsi B: Soft Beep 2x pendek ("tit-tit") saat ada indikasi anomali BPM/SpO2
    unsigned long elapsed = now - softBeepStart;
    if (elapsed < 100) {
      buzzerOn();
    } else if (elapsed < 190) {
      buzzerOff();
    } else if (elapsed < 290) {
      buzzerOn();
    } else {
      buzzerOff();
      softBeepStart = 0;
    }
  } else {
    buzzerOff();
  }
}
