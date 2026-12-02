#pragma once

#include <Arduino.h>

bool i2cDevicePresent(byte addr);
void i2cScan();
void initSensors();
void updateMax30102(unsigned long now);
void updateMpu6050(unsigned long now);
void updateBatteryAndTemp(unsigned long now);
void initBatteryEstimator();
void resetBatteryFull();
void pushGraphSample(int bpmVal, int spo2Val, int8_t waveVal);
