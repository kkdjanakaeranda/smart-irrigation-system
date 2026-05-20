#include <WiFi.h>
#include <DHT.h>
#include <Firebase_ESP_Client.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <NTPClient.h>
#include <WiFiUdp.h>

// ========== Wi-Fi Credentials ==========
#define WIFI_SSID "YOUR_WIFI"
#define WIFI_PASSWORD "YOUR_PASSWORD"

// ========== Firebase Config ==========
#define API_KEY "YOUR_API_KEY"
#define DATABASE_URL "YOUR_DATABASE"
#define USER_EMAIL "YOUR_EMAIL"
#define USER_PASSWORD "YOUR_PASSWORD"

// ========== Sensor & Actuator Pins ==========
#define DHTPIN 4
#define DHTTYPE DHT22
#define TRIG_PIN 16
#define ECHO_PIN 17
#define FLOW_SENSOR_PIN 27
#define VALVE_PIN 26
#define BUTTON_PIN 25
#define VALVE_LED_PIN 33

// ========== OLED Display ==========
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SH1106G display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// ========== NTP Client ==========
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 19800, 60000);  // +5:30 Sri Lanka Time

// ========== Firebase Setup ==========
FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ========== DHT Sensor ==========
DHT dht(DHTPIN, DHTTYPE);

// ========== Flow Sensor ==========
volatile int pulseCount = 0;
float flowRate = 0;
float totalLitres = 0;
unsigned long lastFlowCalc = 0;

// ========== Valve and Button ==========
bool valveState = false;
bool lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 50;

// ========== Timer ==========
unsigned long lastFirebaseSync = 0;
unsigned long lastWiFiCheck = 0;

// ===== Ultrasonic Water Level =====
long readDistanceCM() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long duration = pulseIn(ECHO_PIN, HIGH);
  return duration * 0.034 / 2;
}

int getWaterLevelPercentage() {
  int distance = readDistanceCM();
  return constrain(map(distance, 30, 4, 0, 100), 0, 100);
}

// ===== Flow Rate Calculation =====
void IRAM_ATTR pulseCounter() {
  pulseCount++;
}

void calculateFlow() {
  if (millis() - lastFlowCalc > 1000) {   // run once per second
    noInterrupts();
    int count = pulseCount;
    pulseCount = 0;
    interrupts();

    flowRate = count / 7.5;              
    totalLitres += (flowRate / 60.0);  
    lastFlowCalc = millis();
  }
}

// ===== OLED Display =====
void drawWaterLevelBar(int level) {
  int barHeight = map(level, 0, 100, 0, 50);
  display.fillRect(110, 64 - barHeight, 10, barHeight, SH110X_WHITE);
  display.drawRect(110, 14, 10, 50, SH110X_WHITE);
}

void updateDisplay(float temp, float hum, int level) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);
  display.printf("Temp : %.1f C\n", temp);
  display.printf("Hum  : %.1f %%\n", hum);
  display.printf("Level: %d %%\n", level);
  display.printf("Flow : %.2f L/m\n", flowRate);
  display.printf("Total: %.2f L\n", totalLitres);
  display.print("Valve: ");
  display.println(valveState ? "ON" : "OFF");
  drawWaterLevelBar(level);
  display.display();
}

// ===== Firebase Functions =====
void sendDataToFirebase(float temp, float hum, int level) {
  timeClient.update();
  time_t now = timeClient.getEpochTime();
  struct tm *timeinfo = localtime(&now);

  char dateStr[12], timeStr[9];
  strftime(dateStr, sizeof(dateStr), "%Y-%m-%d", timeinfo);
  strftime(timeStr, sizeof(timeStr), "%H:%M:%S", timeinfo);

  FirebaseJson json;
  json.set("temp", temp);
  json.set("humidity", hum);
  json.set("waterLevel", level);
  json.set("flowRate", flowRate);
  json.set("totalLitres", totalLitres);
  json.set("valveState", valveState);
  json.set("date", dateStr);
  json.set("time", timeStr);

  if (Firebase.ready()) {
    if (Firebase.RTDB.setJSON(&fbdo, "/dam_sys", &json)) {
      Serial.println("Data uploaded to Firebase.");
    } else {
      Serial.print("Firebase upload failed: ");
      Serial.println(fbdo.errorReason());
    }
  }
}

void syncValveFromFirebase() {
  if (Firebase.ready() && Firebase.RTDB.getBool(&fbdo, "/dam_sys_control/valveState")) {
    bool remoteState = fbdo.boolData();
    if (remoteState != valveState) {
      valveState = remoteState;
      digitalWrite(VALVE_PIN, !valveState);          // Inverted logic
      digitalWrite(VALVE_LED_PIN, valveState);       // Normal logic for LED
      Serial.println("Valve synced from Firebase.");
    }
  }
}

// ===== Setup =====
void setup() {
  Serial.begin(115200);
  Serial.println("System starting...");

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(FLOW_SENSOR_PIN, INPUT_PULLUP);
  pinMode(VALVE_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(VALVE_LED_PIN, OUTPUT);

  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_PIN), pulseCounter, FALLING);
  dht.begin();

  if (!display.begin(0x3C, true)) {
    Serial.println("OLED display not found.");
    while (1);
  }

  display.clearDisplay();
  display.setCursor(0, 0);
  display.setTextColor(SH110X_WHITE);
  display.setTextSize(1);
  display.println("Connecting WiFi...");
  display.display();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("🔌 Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected!");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  timeClient.begin();
  while (!timeClient.update()) timeClient.forceUpdate();

  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  auth.user.email = USER_EMAIL;
  auth.user.password = USER_PASSWORD;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  fbdo.setBSSLBufferSize(4096, 1024);
  Serial.println("Firebase initialized.");

  lastFlowCalc = millis();
}

// ===== Main Loop =====
void loop() {
  calculateFlow();

  float temp = dht.readTemperature();
  float hum = dht.readHumidity();
  int level = getWaterLevelPercentage();

  if (isnan(temp) || isnan(hum)) {
    Serial.println(" Failed to read DHT. Skipping values.");
    temp = 0;
    hum = 0;
  }

  Serial.printf("🌡 Temp: %.1f°C, 💧 Hum: %.1f%%, 📶 Level: %d%%\n", temp, hum, level);
  Serial.printf("🚿 Flow: %.2f L/min, 📊 Total: %.2f L, 🔘 Valve: %s\n",
                flowRate, totalLitres, valveState ? "ON" : "OFF");
  Serial.printf("Heap: %lu  RSSI: %d dBm\n\n", ESP.getFreeHeap(), WiFi.RSSI());

  bool buttonState = digitalRead(BUTTON_PIN);
  if (buttonState == LOW && lastButtonState == HIGH && millis() - lastDebounceTime > debounceDelay) {
    lastDebounceTime = millis();
    valveState = !valveState;
    digitalWrite(VALVE_PIN, !valveState);          // Inverted logic for relay
    digitalWrite(VALVE_LED_PIN, valveState);       // Normal LED logic

    if (Firebase.RTDB.setBool(&fbdo, "/dam_sys_control/valveState", valveState)) {
      Serial.println(" Manual valve toggle sent to Firebase.");
    } else {
      Serial.println(" Failed to send manual valve update.");
    }
  }
  lastButtonState = buttonState;

  if (millis() - lastFirebaseSync > 3000) {
    sendDataToFirebase(temp, hum, level);
    syncValveFromFirebase();
    lastFirebaseSync = millis();
  }

  updateDisplay(temp, hum, level);
}
