// ================== BUTTON CONTROLLER (ESP-NOW SENDER) ==================
// Reads three buttons and sends a command (CW, CCW, STOP, GOTO) to receiver ESP32.

#include <WiFi.h>
#include <esp_now.h>

// ====== BUTTON PINS ======
const int PIN_BTN_CW  = 2;   // CW button (to GND, use INPUT_PULLUP)
const int PIN_BTN_CCW = 4;   // CCW button (to GND)
const int PIN_BTN_POS = 21;  // GOTO toggle button (to GND)

// ====== RECEIVER MAC ADDRESSES ======
uint8_t macList[][6] = {
  {0x40, 0x4C, 0xCA, 0x3C, 0x59, 0x00},
  {0x80, 0xF1, 0xB2, 0x50, 0x2C, 0x70},
};
int numDevices;

// ====== MESSAGE FORMAT ======
typedef struct {
  char cmd[8];       // "CW", "CCW", "STOP", "GOTO"
  long targetPos;    // only valid if cmd == "GOTO"
} Message;

Message msg;

// ====== BUTTON STATE TRACKING ======
bool lastBtnUp;
bool lastBtnDown;
bool lastBtnPos;
bool posToggle = false;

unsigned long lastDebounceTimeCW  = 0;
unsigned long lastDebounceTimeCCW = 0;
unsigned long lastDebounceTimePos = 0;
const unsigned long debounceDelay = 50; // ms

// ====== ESP-NOW CALLBACK ======
#if ESP_IDF_VERSION_MAJOR >= 5
void onSent(const wifi_tx_info_t *info, esp_now_send_status_t status)
#else
void onSent(const uint8_t *mac_addr, esp_now_send_status_t status)
#endif
{
  if (status == ESP_NOW_SEND_SUCCESS)
    Serial.println("✅ Message sent successfully");
  else
    Serial.println("❌ Send failed");
}

// ====== ESP-NOW SEND HELPERS ======
void sendMessage(Message &msg, const uint8_t receiverMac[6]) {
  esp_err_t result = esp_now_send(receiverMac, (uint8_t *)&msg, sizeof(msg));
  if (result != ESP_OK)
    Serial.println("❌ Error sending message");
  else
    Serial.printf("Message sent: %s (%ld)\n", msg.cmd, msg.targetPos);
}

void sendToAll(Message &msg) {
  for (int i = 0; i < numDevices; i++) sendMessage(msg, macList[i]);
}

// ====== PEER SETUP ======
void addAllPeers() {
  for (int i = 0; i < numDevices; i++) {
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, macList[i], 6); // <- 6 bytes for MAC
    peerInfo.channel = WiFi.channel();          // <- match the AP/receiver channel
    peerInfo.encrypt = false;
    if (esp_now_add_peer(&peerInfo) == ESP_OK)
      Serial.printf("✅ Peer %d added successfully\n", i);
    else
      Serial.printf("❌ Failed to add peer %d\n", i);
  }
}

// ====== SETUP ======
void setup() {
  Serial.begin(115200);
  delay(200); // ensure serial ready

  // --- Initialize buttons ---
  pinMode(PIN_BTN_CW,  INPUT_PULLUP);
  pinMode(PIN_BTN_CCW, INPUT_PULLUP);
  pinMode(PIN_BTN_POS, INPUT_PULLUP);

  // Initialize button state to current readings (to avoid false triggers)
  lastBtnUp  = digitalRead(PIN_BTN_CW);
  lastBtnDown = digitalRead(PIN_BTN_CCW);
  lastBtnPos = digitalRead(PIN_BTN_POS);

  // --- Connect to Wi-Fi to sync channels ---
  WiFi.mode(WIFI_STA);
  WiFi.begin("Airwaynet", "skakalpespres");  // <-- use your AP credentials
  Serial.print("🔌 Connecting to Wi-Fi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
    Serial.print(".");
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ Wi-Fi connected");
    Serial.print("Sender channel: ");
    Serial.println(WiFi.channel()); // use this channel for ESP-NOW peers
  } else {
    Serial.println("\n❌ Wi-Fi connect failed, ESP-NOW may not work");
  }

  // --- Initialize ESP-NOW ---
  if (esp_now_init() != ESP_OK) {
    Serial.println("❌ Error initializing ESP-NOW");
    return;
  }
  esp_now_register_send_cb(onSent);

  // --- Add peers ---
  numDevices = sizeof(macList) / sizeof(macList[0]);
  addAllPeers();  // make sure addAllPeers() uses memcpy(..., 6) and peerInfo.channel = WiFi.channel();

  Serial.println("✅ Button controller ready.");
}

// ====== MAIN LOOP ======
void loop() {
  unsigned long now = millis();

  bool btnCW  = digitalRead(PIN_BTN_CW);
  bool btnCCW = digitalRead(PIN_BTN_CCW);
  bool btnPos = digitalRead(PIN_BTN_POS);

  // ==== CW ====
  if (btnCW != lastBtnUp && (now - lastDebounceTimeCW) > debounceDelay) {
    lastDebounceTimeCW = now;
    lastBtnUp = btnCW;

    if (btnCW == HIGH) { // pressed
      strcpy(msg.cmd, "UP");
      msg.targetPos = 0;
      sendToAll(msg);
    } else if (btnCW == LOW) { // released
      strcpy(msg.cmd, "STOP");
      msg.targetPos = 0;
      sendToAll(msg);
    }
  }

  // ==== CCW ====
  if (btnCCW != lastBtnDown && (now - lastDebounceTimeCCW) > debounceDelay) {
    lastDebounceTimeCCW = now;
    lastBtnDown = btnCCW;

    if (btnCCW == HIGH) { // pressed
      strcpy(msg.cmd, "DOWN");
      msg.targetPos = 0;
      sendToAll(msg);
    } else if (btnCCW == LOW) { // released
      strcpy(msg.cmd, "STOP");
      msg.targetPos = 0;
      sendToAll(msg);
    }
  }

  // ==== GOTO toggle ====
  if (btnPos != lastBtnPos && (now - lastDebounceTimePos) > debounceDelay) {
    lastDebounceTimePos = now;
    lastBtnPos = btnPos;

    if (btnPos == HIGH) { // pressed
      posToggle = !posToggle;
      strcpy(msg.cmd, "GOTO");
      msg.targetPos = posToggle ? 22500 : 0;
      sendToAll(msg);
    }
  }
}
