#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <time.h>

// Device ID
#define DEVICE_ID "wak_sys_1"

// WiFi Credentials
#define WIFI_SSID "YOUR_WIFI"
#define WIFI_PASSWORD "YOUR_PASSWORD"

// Firebase Credentials
#define API_KEY "YOUR_API_KEY"
#define DATABASE_URL "YOUR_DATABASE"
#define USER_EMAIL "YOUR_EMAIL"
#define USER_PASSWORD "YOUR_PASSWORD"

// OLED Display
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SH1106G display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// Firebase
FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// Pins
#define FLOW_SENSOR_PIN 27
#define RELAY_PIN 14
#define SWITCH_PIN 26
#define MODE_BUTTON_PIN 25
#define LED_PIN 33  // Green LED

// Variables
volatile int pulseCount = 0;
unsigned long lastTime = 0;
float flowRate = 0.0;
float volume = 0.0;
float frozenVolume = 0.0;
unsigned long startTime = 0;
int frozenElapsedTime = 0;

bool valveOpen = false;
bool lastSwitchState = LOW;

String controlMode = "basic";
String lastMode = "basic";
int targetTime = 0;
float targetVolume = 0.0;
bool firebaseValveStatus = false;

unsigned long lastFirebaseSend = 0;
unsigned long lastFirebaseRead = 0;

// Mode button debounce
bool lastModeButtonState = HIGH;
unsigned long lastModeButtonTime = 0;

// ISR
void IRAM_ATTR pulseCounter() {
  pulseCount++;
}

void setup() {
  Serial.begin(115200);
  Serial.println("[System] Initializing...");

  pinMode(FLOW_SENSOR_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_PIN), pulseCounter, FALLING);

  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  pinMode(SWITCH_PIN, INPUT_PULLUP);
  pinMode(MODE_BUTTON_PIN, INPUT_PULLUP);

  pinMode(LED_PIN, OUTPUT);       //  LED pin
  digitalWrite(LED_PIN, LOW);     //  Start OFF

  display.begin(0x3C, true);
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);
  display.setCursor(0, 0);
  display.println("Smart Irrigation");
  display.display();
  delay(2000);

  Serial.print("[WiFi] Connecting");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("Connecting Wi-Fi...");
  display.display();

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println(" connected!");

  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("Wi-Fi connected!");
  display.display();

  config.api_key = API_KEY;
  auth.user.email = USER_EMAIL;
  auth.user.password = USER_PASSWORD;
  config.database_url = DATABASE_URL;

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  Serial.println("[Firebase] Initialized.");

  configTime(19800, 0, "pool.ntp.org", "time.nist.gov");
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    Serial.println("[Time] Failed to obtain time");
  } else {
    Serial.println("[Time] Time initialized");
  }
}

void openValve() {
  digitalWrite(RELAY_PIN, HIGH);
  digitalWrite(LED_PIN, HIGH);  //  Turn on LED
  startTime = millis();
  volume = 0;
  pulseCount = 0;
  flowRate = 0;
  valveOpen = true;
  frozenElapsedTime = 0;
  frozenVolume = 0.0;
  Serial.println("[Valve] OPENED");
  Serial.println("[LED] Green LED ON (Valve Open)");
}

void closeValve() {
  digitalWrite(RELAY_PIN, LOW);
  digitalWrite(LED_PIN, LOW);  //  Turn off LED
  valveOpen = false;
  frozenElapsedTime = (millis() - startTime) / 1000;
  frozenVolume = volume;
  Serial.println("[Valve] CLOSED");
  Serial.println("[LED] Green LED OFF (Valve Closed)");
}

void toggleControlMode() {
  if (controlMode == "basic") controlMode = "time";
  else if (controlMode == "time") controlMode = "volume";
  else controlMode = "basic";

  Serial.print("[Mode Button] Changed to: ");
  Serial.println(controlMode);

  closeValve();
  flowRate = 0;
  volume = 0;
  frozenVolume = 0;
  pulseCount = 0;
  startTime = millis();
  frozenElapsedTime = 0;
  lastMode = controlMode;

  String base = "/" + String(DEVICE_ID) + "_control";
  Firebase.RTDB.setString(&fbdo, base + "/controlMode", controlMode);
  Firebase.RTDB.setBool(&fbdo, base + "/valveStatus", false);
}

void updateOLED() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);

  display.setCursor(0, 0);
  display.print("Mode: ");
  display.print(controlMode);

  display.setCursor(0, 10);
  display.print("Flow: ");
  display.print(flowRate);
  display.print(" L/min");

  display.setCursor(0, 20);
  display.print("Used: ");
  display.print(valveOpen ? volume : frozenVolume, 2);
  display.print(" L");

  int elapsedSeconds = valveOpen ? (millis() - startTime) / 1000 : frozenElapsedTime;
  int h = elapsedSeconds / 3600;
  int m = (elapsedSeconds % 3600) / 60;
  int s = elapsedSeconds % 60;
  char elapsedStr[9];
  sprintf(elapsedStr, "%02d:%02d:%02d", h, m, s);

  if (controlMode == "time") {
    int th = targetTime / 3600;
    int tm = (targetTime % 3600) / 60;
    int ts = targetTime % 60;
    char targetStr[9];
    sprintf(targetStr, "%02d:%02d:%02d", th, tm, ts);
    display.setCursor(0, 30);
    display.print("Target: ");
    display.print(targetStr);
    display.setCursor(0, 40);
    display.print("Elapsed: ");
    display.print(elapsedStr);
  } else if (controlMode == "volume") {
    display.setCursor(0, 30);
    display.print("Target: ");
    display.print(targetVolume, 2);
    display.print(" L");
    display.setCursor(0, 40);
    display.print("Current: ");
    display.print(valveOpen ? volume : frozenVolume, 2);
    display.print(" L");
  } else {
    display.setCursor(0, 30);
    display.print("Elapsed: ");
    display.print(elapsedStr);
  }

  display.setCursor(0, 50);
  display.print("Valve: ");
  display.print(valveOpen ? "ON" : "OFF");

  display.display();
}

void readFirebase() {
  if (!Firebase.ready()) return;

  String base = "/" + String(DEVICE_ID) + "_control";

  if (Firebase.RTDB.getString(&fbdo, base + "/controlMode"))
    controlMode = fbdo.stringData();

  Firebase.RTDB.getInt(&fbdo, base + "/targetTime");
  targetTime = fbdo.intData();

  Firebase.RTDB.getFloat(&fbdo, base + "/targetVolume");
  targetVolume = fbdo.floatData();

  if (Firebase.RTDB.getBool(&fbdo, base + "/valveStatus")) {
    firebaseValveStatus = fbdo.boolData();
    if (firebaseValveStatus && !valveOpen)
      openValve();
    else if (!firebaseValveStatus && valveOpen)
      closeValve();
  }

  if (controlMode != lastMode) {
    Serial.print("[Control] Mode changed (FB): ");
    Serial.print(lastMode);
    Serial.print(" → ");
    Serial.println(controlMode);

    closeValve();
    flowRate = 0;
    volume = 0;
    frozenVolume = 0;
    pulseCount = 0;
    startTime = millis();
    frozenElapsedTime = 0;

    lastMode = controlMode;
  }
}

void sendLiveDataToFirebase(bool switchState) {
  if (!Firebase.ready()) return;
  if (millis() - lastFirebaseSend > 5000) {
    String base = "/" + String(DEVICE_ID);

    Firebase.RTDB.setFloat(&fbdo, base + "/liveFlowRate", flowRate);
    Firebase.RTDB.setFloat(&fbdo, base + "/liveVolume", volume);
    Firebase.RTDB.setBool(&fbdo, base + "/valveStatus", valveOpen);
    Firebase.RTDB.setBool(&fbdo, base + "/switchState", switchState);
    Firebase.RTDB.setString(&fbdo, base + "/liveControlMode", controlMode);
    Firebase.RTDB.setInt(&fbdo, base + "/liveTargetTime", targetTime);
    Firebase.RTDB.setFloat(&fbdo, base + "/liveTargetVolume", targetVolume);
    Firebase.RTDB.setInt(&fbdo, base + "/liveElapsedTime", valveOpen ? (millis() - startTime) / 1000 : frozenElapsedTime);
    Firebase.RTDB.setInt(&fbdo, base + "/lastUpdate", time(nullptr));
    Firebase.RTDB.setString(&fbdo, base + "/deviceID", DEVICE_ID);

    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      char timeStr[9];   // HH:MM:SS
      char dateStr[11];  // YYYY-MM-DD

      strftime(timeStr, sizeof(timeStr), "%H:%M:%S", &timeinfo);
      strftime(dateStr, sizeof(dateStr), "%Y-%m-%d", &timeinfo);

      Firebase.RTDB.setString(&fbdo, base + "/currentTime", timeStr);
      Firebase.RTDB.setString(&fbdo, base + "/currentDate", dateStr);
    }

    lastFirebaseSend = millis();
    Serial.println("[Firebase] Live data sent.");
    Serial.printf("Heap: %lu  RSSI: %d dBm\n", ESP.getFreeHeap(), WiFi.RSSI());
  }
}

void loop() {
  bool modeButtonState = digitalRead(MODE_BUTTON_PIN);
  if (modeButtonState == LOW && lastModeButtonState == HIGH && millis() - lastModeButtonTime > 300) {
    toggleControlMode();
    lastModeButtonTime = millis();
  }
  lastModeButtonState = modeButtonState;

  bool switchState = digitalRead(SWITCH_PIN) == LOW;
  if (switchState && !lastSwitchState) {
    if (valveOpen) closeValve();
    else openValve();
    String ctrlPath = "/" + String(DEVICE_ID) + "_control/valveStatus";
    Firebase.RTDB.setBool(&fbdo, ctrlPath, valveOpen);
  }
  lastSwitchState = switchState;

  sendLiveDataToFirebase(switchState);
  if (millis() - lastFirebaseRead > 5000) {
    readFirebase();
    lastFirebaseRead = millis();
  }

  if (valveOpen && millis() - lastTime > 1000) {
    noInterrupts();
    int count = pulseCount;
    pulseCount = 0;
    interrupts();

    flowRate = count / 7.5;
    volume += (flowRate / 60.0);
    lastTime = millis();

    Serial.print("[Flow] FlowRate: ");
    Serial.print(flowRate);
    Serial.print(" L/min, Volume: ");
    Serial.print(volume);
    Serial.println(" L");
  } else if (!valveOpen) {
    flowRate = 0.0;
  }

  if (valveOpen) {
    if (controlMode == "time" && (millis() - startTime) / 1000 >= targetTime) {
      Serial.println("[Auto] Target time reached.");
      closeValve();
      Firebase.RTDB.setBool(&fbdo, "/" + String(DEVICE_ID) + "_control/valveStatus", false);
    } else if (controlMode == "volume" && volume >= targetVolume) {
      Serial.println("[Auto] Target volume reached.");
      closeValve();
      Firebase.RTDB.setBool(&fbdo, "/" + String(DEVICE_ID) + "_control/valveStatus", false);
    }
  }

  updateOLED();
}
