#ifndef SECRETS_H
#define SECRETS_H

#include <Arduino.h>

// --- WIFI CREDENTIALS ---
const char* WIFI_SSID = "Airwaynet";
const char* WIFI_PASS = "skakalpespres";

// --- MQTT CREDENTIALS ---
const char* MQTT_SERVER = "homeassistant.local";
const uint16_t MQTT_PORT = 1883;
const char* MQTT_USER = "mqtt-user";
const char* MQTT_PASS = "Mastrey0";

// --- TOPICS ---
const char* TOPIC_BASE  = "home/bedroom/blinds_1";
const char* TOPIC_SET   = "home/bedroom/blinds_1/set";
const char* TOPIC_STATE = "home/bedroom/blinds_1/state";
const char* TOPIC_POS   = "home/bedroom/blinds_1/position";
const char* TOPIC_AVAIL = "home/bedroom/blinds_1/available";
const char* CLIENT_ID   = "esp_blinds_client_1";

#endif