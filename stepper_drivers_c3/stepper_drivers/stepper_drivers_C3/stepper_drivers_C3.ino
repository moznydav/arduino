// =============================================================
//   MAIN SKETCH: Network Manager & Coordinator
// =============================================================
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include "Secrets.h"     // Contains WIFI_SSID, WIFI_PASS, MQTT_SERVER, etc.
#include "BlindsMotor.h" // Your motor logic class

// --- OBJECTS ---
// Pins: Step, Dir, En, LED
BlindsMotor motor(6, 5, 21, 8); 

WiFiClient espClient;
PubSubClient mqtt(espClient);
Preferences prefs;

// MOTOR POSITION CONFIG
long _minPos = 0;
long _maxPos = 360000;

// --- ESP NOW STRUCT ---
typedef struct {
  char cmd[8];
  long targetPos;
} Message;

// --- HELPERS ---
void savePosition() {
  prefs.begin("blinds", false);
  prefs.putLong("pos", motor.getPosition());
  prefs.end();
}

void publishState() {
  if (!mqtt.connected()) return;
  
  mqtt.publish(TOPIC_STATE, motor.getCurrentStateString().c_str(), true);
  
  char buf[16];
  // Map 0-_maxPos steps to 0-100%
  long pct = map(motor.getPosition(), 0, _maxPos, 0, 100);
  snprintf(buf, sizeof(buf), "%ld", pct);
  mqtt.publish(TOPIC_POS, buf, true);
}

// --- CALLBACKS ---
#if ESP_IDF_VERSION_MAJOR >= 5
void onEspNowReceive(const esp_now_recv_info* info, const uint8_t* incomingData, int len) {
#else
void onEspNowReceive(const uint8_t* mac, const uint8_t* incomingData, int len) {
#endif
  Message msg;
  memcpy(&msg, incomingData, sizeof(msg));
  String cmd = String(msg.cmd);
  cmd.trim();

  Serial.printf("📩 ESP-NOW: %s\n", cmd.c_str());

  if (cmd == "STOP") motor.stop();
  else if (cmd == "GOTO") motor.moveTo(msg.targetPos);
  
  publishState();
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  msg.trim();
  
  Serial.printf("📥 MQTT: %s\n", msg.c_str());

  if (msg.equalsIgnoreCase("OPEN") || msg.equalsIgnoreCase("UP")) motor.moveUp();
  else if (msg.equalsIgnoreCase("CLOSE") || msg.equalsIgnoreCase("DOWN")) motor.moveDown();
  else if (msg.equalsIgnoreCase("STOP")) motor.stop();
  else if (msg.startsWith("GOTO:")) {
    motor.moveTo(msg.substring(5).toInt());
  } 
  else {
    // Percentage Handling
    bool isNum = true;
    for (unsigned int i=0; i<msg.length(); i++) if (!isDigit(msg[i])) isNum=false;
    
    if (isNum && msg.length() > 0) {
      int pct = msg.toInt();
      if (pct >= 0 && pct <= 100) {
        long targetSteps = map(pct, 0, 100, 0, _maxPos);
        motor.moveTo(targetSteps);
      }
    }
  }
  
  publishState();
}

// --- SETUP ---
void setup() {
  Serial.begin(115200);
  delay(500); // Give serial time to start
  
  // 1. Motor Setup
  motor.begin();
  motor.setLimits(_minPos, _maxPos);
  
  // 2. Load Position
  prefs.begin("blinds", true);
  long savedPos = prefs.getLong("pos", 0);
  motor.setPosition(0);
  prefs.end();
  Serial.printf("♻️ Loaded Position: %ld\n", savedPos);

  // 3. Network Setup (Improved)
  Serial.println("🔌 Connecting to WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); 
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  // Wait a bit for connection (Printing MAC Address)
  Serial.print("Device MAC Address: ");
  Serial.println(WiFi.macAddress());

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("✅ WiFi Connected. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("⚠️ WiFi failed to connect immediately. Will retry in loop.");
  }
  
  // MQTT Init
  mqtt.setServer(MQTT_SERVER, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);

  // ESP-NOW Init
  if (esp_now_init() == ESP_OK) {
    esp_now_register_recv_cb(onEspNowReceive);
    Serial.println("✅ ESP-NOW Ready");
  } else {
    Serial.println("❌ ESP-NOW Failed");
  }

  Serial.println("✅ System Ready");
}

// --- MAIN LOOP ---
unsigned long lastStatusPublish = 0;
unsigned long lastSave = 0;
unsigned long lastWiFiTry = 0;
unsigned long lastMqttTry = 0;

void loop() {
  unsigned long now = millis();

  // 1. WiFi Reconnection (Non-blocking & Gentle)
  if (WiFi.status() != WL_CONNECTED) {
    if (now - lastWiFiTry > 30000) { // Check only every 30 seconds
      lastWiFiTry = now;
      Serial.println("⚠️ WiFi Lost. Attempting reconnect...");
      // Do NOT turn mode OFF/ON, just disconnect and reconnect
      WiFi.disconnect(); 
      WiFi.reconnect(); 
    }
  } else {
    // WiFi is connected, check MQTT
    if (!mqtt.connected()) {
      if (now - lastMqttTry > 5000) { // Retry every 5 seconds
        lastMqttTry = now;
        // Connect with Last Will & Testament
        if (mqtt.connect(CLIENT_ID, MQTT_USER, MQTT_PASS, TOPIC_AVAIL, 0, true, "offline")) {
          Serial.println("🔗 MQTT Connected");
          mqtt.subscribe(TOPIC_SET);
          mqtt.publish(TOPIC_AVAIL, "online", true);
          publishState();
        }
      }
    } else {
      mqtt.loop();
    }
  }

  // 2. Periodic Keep-Alive
  if (now - lastStatusPublish > 30000 && mqtt.connected()) {
    mqtt.publish(TOPIC_AVAIL, "online", true);
    lastStatusPublish = now;
  }
  
  // 3. Periodic Position Save (every 10s)
  if (now - lastSave > 10000) {
    savePosition();
    lastSave = now;
  }

  // 4. MOTOR UPDATE (Critical)
  bool moved = motor.update();
  
  // Optional: Publish position frequently while moving
  if (moved && (motor.getPosition() % 200 == 0)) {
    if (mqtt.connected()) publishState();
  }
}