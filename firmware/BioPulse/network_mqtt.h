#pragma once

#include <WiFi.h>

const char* wifiStatusStr(wl_status_t st);
void startWifiC3();
void publishOrQueueAlert(const char* alertType, const char* urgency, const char* desc);
void publishTelemetry(unsigned long now);
void updateNetworkMqtt(unsigned long now);
