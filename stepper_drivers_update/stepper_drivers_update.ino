// ======= STEP / MQTT improved sketch (drop-in replacement) =======
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <PubSubClient.h>
#include <Preferences.h>

// ====== DRIVER PINS (unchanged) ======
const int PIN_STEP = 21;
const int PIN_DIR = 19;
const int PIN_DIR_FLIPPED = 5;  // optional secondary DIR pin (if you have a second driver)
const int PIN_EN = 18;
const int PIN_FLT = 35;
const int PIN_LED = 2;

// ====== STEPPER LIMITS (unchanged) ======
long position = 0;
long targetPosition = -1;
const long minPosition = 0;
const long maxPosition = 22500;

// ====== TIMING (unchanged) ======
const unsigned int stepPulseWidthMicros = 5;
const float maxSpeed = 800.0f; 
unsigned long stepIntervalMicros = (unsigned long)(1000000.0 / maxSpeed);

unsigned long lastStepToggleTime = 0;
bool stepPinHigh = false;
String currentCmd = "STOP"; 

// ====== INACTIVITY TIMER (CHANGED - INITIALIZED HERE) ======
unsigned long lastCmdTime = 0;
const unsigned long idleTimeout = 3000; 
volatile bool isMoving = false; // Flag to track if the motor is actively stepping

// ====== MESSAGE FORMAT (esp_now) ======
typedef struct {
  char cmd[8];
  long targetPos;
} Message;

// ====== MQTT settings ======
// Edit these to match your network & broker
const char* WIFI_SSID = "Airwaynet";
const char* WIFI_PASS = "skakalpespres";

const char* MQTT_SERVER = "homeassistant.local";
const uint16_t MQTT_PORT = 1883;
const char* MQTT_USER = "mqtt-user";
const char* MQTT_PASS = "Mastrey0";

WiFiClient espClient;
PubSubClient mqtt(espClient);
Preferences prefs;

// topics
const char* baseTopic = "home/bedroom/blinds";
const char* setTopic = "home/bedroom/blinds/set";
const char* stateTopic = "home/bedroom/blinds/state"; 
const char* posTopic = "home/bedroom/blinds/position";
const char* availTopic = "home/bedroom/blinds/available";

// ===============================================================
// Utility: save / load persistent position so reboots keep last pos
void savePosition() {
  prefs.begin("blinds", false);
  prefs.putLong("pos", position);
  prefs.end();
  Serial.printf("💾 Saved pos=%ld\n", position);
}
void loadPosition() {
  prefs.begin("blinds", true);
  position = prefs.getLong("pos", 0);
  prefs.end();
  Serial.printf("♻️ Loaded pos=%ld\n", position);
}

void resetPosition() {
  position = 0;
  Serial.printf("♻️ Loaded pos=%ld\n", position);
}

// ====== STOP HANDLER (MODIFIED to set isMoving = false) ======
void applyStop() {
  if (!isMoving) {
    // Already stopped, do nothing more.
    return;
  }
  isMoving = false; // <-- Set flag to false
  currentCmd = "STOP";
  targetPosition = -1;
  if (stepPinHigh) {
    digitalWrite(PIN_STEP, LOW);
    stepPinHigh = false;
  }
  // publish immediate state (retained)
  if (mqtt.connected()) mqtt.publish(stateTopic, "STOP", true);
  // save position for persistence
  savePosition();
  Serial.println("🛑 Motor stopped");
}

void enableDriver() {
  digitalWrite(PIN_EN, LOW);
  digitalWrite(PIN_LED, HIGH);
  Serial.println("🔄 Motor driver enabled.");
}


// ====== ESP-NOW RECEIVE CALLBACK (MODIFIED to set isMoving = true) ======
#if ESP_IDF_VERSION_MAJOR >= 5
void onReceive(const esp_now_recv_info* info, const uint8_t* incomingData, int len) {
#else
void onReceive(const uint8_t* mac, const uint8_t* incomingData, int len) {
#endif
  Message msg;
  memcpy(&msg, incomingData, sizeof(msg));
  String rx = String(msg.cmd);
  rx.trim();
  currentCmd = rx;

  if (currentCmd == "GOTO") {
    targetPosition = constrain(msg.targetPos, minPosition, maxPosition);
    Serial.printf("🎯 Received GOTO (esp_now): %ld\n", targetPosition);
  } else {
    targetPosition = -1;
  }
  
  // --- SET isMoving TO TRUE HERE ---
  if (currentCmd != "STOP") {
      isMoving = true;
  }

  Serial.printf("📩 Received cmd (esp_now): %s\n", currentCmd.c_str());

  lastCmdTime = millis();
  enableDriver(); // enable driver

  if (mqtt.connected()) {
    mqtt.publish(stateTopic, currentCmd.c_str(), true);
    char buf[16];
    long pct = map(position, minPosition, maxPosition, 0, 100);
    snprintf(buf, sizeof(buf), "%ld", pct);
    mqtt.publish(posTopic, buf, true);
  }
}

// ====== MQTT handling (callback) (MODIFIED with target check and isMoving logic) ======
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  msg.trim();

  Serial.print("📥 MQTT recv: ");
  Serial.print(topic);
  Serial.print(" -> ");
  Serial.println(msg);
  
  // Flag to track if a move command was issued
  bool shouldMove = false;

  // handle UP/DOWN/STOP
  if (msg.equalsIgnoreCase("OPEN") || msg.equalsIgnoreCase("UP")) {
    currentCmd = "UP";
    targetPosition = -1;
    shouldMove = true;
  } else if (msg.equalsIgnoreCase("CLOSE") || msg.equalsIgnoreCase("DOWN")) {
    currentCmd = "DOWN";
    targetPosition = -1;
    shouldMove = true;
  } else if (msg.equalsIgnoreCase("STOP")) {
    applyStop();
    return; // STOP command handled and processed
  }
  // handle absolute GOTO
  else if (msg.startsWith("GOTO:")) {
    long val = msg.substring(5).toInt();
    targetPosition = constrain(val, minPosition, maxPosition);
    currentCmd = "GOTO";
    Serial.printf("🎯 MQTT GOTO (steps): %ld\n", targetPosition);
    shouldMove = true;
  }
  // handle percentage 0-100
  else {
    bool isNum = true;
    for (unsigned int i = 0; i < msg.length(); i++) {
      if (!isDigit(msg[i])) {
        isNum = false;
        break;
      }
    }
    if (isNum) {
      long pct = msg.toInt();
      pct = constrain(pct, 0L, 100L);
      long steps = map(pct, 0, 100, minPosition, maxPosition);
      targetPosition = steps;
      currentCmd = "GOTO";
      Serial.printf("🎯 MQTT GOTO (pct->steps): pct=%ld -> steps=%ld\n", pct, steps);
      shouldMove = true;
    } else {
      Serial.println("⚠️ Unknown MQTT payload");
      return;
    }
  }

  // --- FIX: IGNORE GOTO COMMANDS IF ALREADY AT TARGET ---
  // If it's a GOTO command AND the target is equal to the current position, ignore it.
  if (currentCmd == "GOTO" && targetPosition == position) {
    Serial.printf("ℹ️ GOTO ignored: Already at target position %ld\n", position);
    // Note: We don't call applyStop() here because the motor isn't running.
    // We just return, preventing the re-enabling of the driver and state publish.
    return; 
  }
  // --- END FIX ---
  
  // Only set isMoving if a valid, non-stop move command was processed
  if (shouldMove) {
    isMoving = true;
  }

  enableDriver();

  // publish current state & target
  if (mqtt.connected()) {
    mqtt.publish(stateTopic, currentCmd.c_str(), true);
    char buf[16];
    long pct = map(position, minPosition, maxPosition, 0, 100);
    snprintf(buf, sizeof(buf), "%ld", pct);
    mqtt.publish(posTopic, buf, true);
  }
}


// ====== connectWiFi (unchanged) ======
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("🔌 Connecting WiFi ");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
    Serial.print(".");
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi connected");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n❌ WiFi connect failed (will retry later)");
  }
}

// ====== connectMQTT with LWT and resubscribe (unchanged) ======
unsigned long lastMqttConnectAttempt = 0;
unsigned long mqttReconnectDelay = 2000; 
void connectMQTT() {
  if (mqtt.connected()) return;
  if (millis() - lastMqttConnectAttempt < mqttReconnectDelay) return;
  lastMqttConnectAttempt = millis();
  Serial.print("🔗 Connecting MQTT...");

  // set Last Will & Testament (LWT)
  const char* willTopic = availTopic;
  const char* willMessage = "offline";

  // PubSubClient connect variant supporting LWT when using username/password:
  bool ok;
  if (strlen(MQTT_USER) > 0) {
    ok = mqtt.connect("esp_blinds_client", MQTT_USER, MQTT_PASS, willTopic, 0, true, willMessage);
  } else {
    ok = mqtt.connect("esp_blinds_client", willTopic, 0, true, willMessage);
  }

  if (ok) {
    Serial.println(" connected");
    mqtt.subscribe(setTopic);
    mqtt.publish(availTopic, "online", true);
    // publish initial state & position (retained)
    mqtt.publish(stateTopic, currentCmd.c_str(), true);
    char buf[16];
    long pct = map(position, minPosition, maxPosition, 0, 100);
    snprintf(buf, sizeof(buf), "%ld", pct);
    mqtt.publish(posTopic, buf, true);
    // reset reconnect delay
    mqttReconnectDelay = 2000;
  } else {
    Serial.print(" failed, rc=");
    Serial.println(mqtt.state());
    // exponential backoff up to 1 minute
    mqttReconnectDelay = min<unsigned long>(mqttReconnectDelay * 2, 60000UL);
  }
}

// ====== SETUP (unchanged) ======
void setup() {
  Serial.begin(115200);
  delay(100);

  // pins
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(PIN_DIR_FLIPPED, OUTPUT);
  pinMode(PIN_EN, OUTPUT);

  // force safe states
  digitalWrite(PIN_STEP, LOW);
  digitalWrite(PIN_DIR, LOW);
  digitalWrite(PIN_DIR_FLIPPED, LOW);
  digitalWrite(PIN_EN, HIGH);  // driver disabled

  // load persisted position
  loadPosition();

  // WiFi + MQTT init
  connectWiFi();
  mqtt.setServer(MQTT_SERVER, MQTT_PORT);
  mqtt.setCallback(mqttCallback);

  // ESP-NOW init
  WiFi.mode(WIFI_STA);
  if (esp_now_init() != ESP_OK) {
    Serial.println("❌ Error initializing ESP-NOW");
  } else {
    esp_now_register_recv_cb(onReceive);
  }

  lastCmdTime = millis();
  Serial.println("✅ Stepper controller ready (no startup twitch).");
  Serial.print("MAC: ");
  Serial.println(WiFi.macAddress());

  Serial.print("Connected. Channel: ");
  Serial.println(WiFi.channel());

  digitalWrite(PIN_LED, HIGH);
}

// ====== MAIN LOOP (MODIFIED for is_moving and improved step logic) ======
unsigned long lastStatusPublish = 0;
unsigned long lastPersistentSave = 0;
void loop() {
  unsigned long nowMicros = micros();
  unsigned long nowMillis = millis();

  // WiFi reconnect attempts
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastWiFiTry = 0;
    if (nowMillis - lastWiFiTry > 5000) {
      lastWiFiTry = nowMillis;
      connectWiFi();
    }
  } else {
    // ensure MQTT connected
    if (!mqtt.connected()) {
      connectMQTT();
    } else {
      mqtt.loop();
    }
  }

  // periodic retained availability + position publish
  if (mqtt.connected() && nowMillis - lastStatusPublish > 30000) {
    mqtt.publish(availTopic, "online", true);
    char buf[16];
    long pct = map(position, minPosition, maxPosition, 0, 100);
    snprintf(buf, sizeof(buf), "%ld", pct);
    mqtt.publish(posTopic, buf, true);
    lastStatusPublish = nowMillis;
  }

  // persist position every 10s if changed
  if (nowMillis - lastPersistentSave > 10000) {
    savePosition();
    lastPersistentSave = nowMillis;
  }

  // disable driver when idle
  if (currentCmd == "STOP" && (nowMillis - lastCmdTime > idleTimeout)) {
    if (digitalRead(PIN_EN) == LOW) {
      digitalWrite(PIN_EN, HIGH);
      digitalWrite(PIN_LED, LOW);
      Serial.println("💤 Motor driver disabled (idle after STOP).");
    }
    delay(100);
    return;
  }

  // ensure driver is enabled when active
  if (currentCmd != "STOP" && digitalRead(PIN_EN) == HIGH) {
    enableDriver();
  }

  // STOP
  if (currentCmd == "STOP") {
    digitalWrite(PIN_STEP, LOW);
    stepPinHigh = false;
    delay(5);
    return;
  }

  // GOTO -> decide direction
  if (currentCmd == "GOTO") {
    if (targetPosition > position) {
      digitalWrite(PIN_DIR, LOW);
      digitalWrite(PIN_DIR_FLIPPED, HIGH);
      currentCmd = "UP"; // Switch to UP to continue movement logic
    } else if (targetPosition < position) {
      digitalWrite(PIN_DIR, HIGH);
      digitalWrite(PIN_DIR_FLIPPED, LOW); // Corrected
      currentCmd = "DOWN"; // Switch to DOWN to continue movement logic
    } else {
      applyStop();
      return;
    }
  }

  // Direction pins for UP/DOWN
  if (currentCmd == "UP") {
    digitalWrite(PIN_DIR, LOW);
    digitalWrite(PIN_DIR_FLIPPED, HIGH);
  } else if (currentCmd == "DOWN") {
    digitalWrite(PIN_DIR, HIGH);
    digitalWrite(PIN_DIR_FLIPPED, LOW); // Corrected
  }
  
  // Step generation
  int dirPinState = digitalRead(PIN_DIR);
  long nextPos = (dirPinState == LOW) ? (position + 1) : (position - 1);

  // --- MODIFIED LOGIC TO PREVENT CONTINUOUS STOP PUBLISH ---
  if (nextPos < minPosition || nextPos > maxPosition) {
    Serial.printf("🚫 Limit reached. pos=%ld next=%ld\n", position, nextPos);
    
    if (isMoving) { // Only execute the stop sequence if we were actually moving
      // We stop the motor by calling applyStop() which sets isMoving=false
      applyStop();
      // We also force the final position and state publish now that we are stopped
      if (mqtt.connected()) {
        char buf[16];
        long pct = map(position, minPosition, maxPosition, 0, 100);
        snprintf(buf, sizeof(buf), "%ld", pct);
        mqtt.publish(posTopic, buf, true);
        // applyStop() already published "STOP", no need to double publish
      }
      return;
    }
    // If not moving, just return and do nothing, avoiding the continuous STOP print/publish
    return;
  }

  if (!stepPinHigh) {
    if ((nowMicros - lastStepToggleTime) >= (stepIntervalMicros - stepPulseWidthMicros)) {
      digitalWrite(PIN_STEP, HIGH);
      stepPinHigh = true;
      lastStepToggleTime = nowMicros;

      position += (dirPinState == LOW) ? 1 : -1;
      if ((position % 200) == 0) {
        Serial.printf("Pos: %ld\n", position);
        if (mqtt.connected()) {
          char buf[16];
          long pct = map(position, minPosition, maxPosition, 0, 100);
          snprintf(buf, sizeof(buf), "%ld", pct);
          mqtt.publish(posTopic, buf, true);
        }
      }

      if (targetPosition >= 0) {
        if ((dirPinState == LOW && position >= targetPosition) || (dirPinState == HIGH && position <= targetPosition)) {
          applyStop();
        }
      }
    }
  } else {
    if ((nowMicros - lastStepToggleTime) >= stepPulseWidthMicros) {
      digitalWrite(PIN_STEP, LOW);
      stepPinHigh = false;
    }
  }

  delay(0);  // yield
}