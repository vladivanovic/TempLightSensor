#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <WiFi.h> // Replaced WiFiS3 with ESP32 WiFi library
#include "arduino_secrets.h" // Wifi Credentials
#include <DHT.h>
#include <ArduinoHttpClient.h>
#include "time.h" // Built-in library for time

// --- WiFi Credentials ---
char ssid[] = SECRET_SSID;
char pass[] = SECRET_PASS;

// --- Pin Definitions for XIAO ESP32-C3 ---
#define MOISTURE_PIN A0      // GPIO 2
#define PHOTORESISTOR_PIN A1 // GPIO 3
#define DHTPIN 4             // D2 on XIAO is GPIO 4
#define DHTTYPE DHT22
#define SLEEP_TIME_MIN 15 // Set sleep interval here

// --- Sensor & Splunk Config ---
DHT dht(DHTPIN, DHTTYPE);
WiFiClient wifi;
char splunkServerAddress[] = "192.168.128.224";
int splunkPort = 8088;
char splunkPath[] = "/services/collector/event";
char splunk_key[] = SPLUNK_KEY;
HttpClient http(wifi, splunkServerAddress, splunkPort);

// --- Time Configuration ---
const char* ntpServer = "jp.pool.ntp.org";
const long  gmtOffset_sec = 32400; // Replace with your timezone offset in seconds
const int   daylightOffset_sec = 0; // 3600 if you have DST, 0 if not

// --- Thresholds ---
// Note: ESP32 has 12-bit ADC (0-4095). 
// Uno R4 (10-bit) 420 is roughly equivalent to 1680 on ESP32.
#define THRESHOLD 1680 

void setup() {
  Serial.begin(115200); // ESP32 standard baud rate
  dht.begin();
  Wire.begin();
  // --- MAINTENANCE MODE BLOCK ---
  // If D3 is connected to GND with a jumper wire, stay awake!
  pinMode(5, INPUT_PULLUP); 
  if (digitalRead(5) == LOW) {
    Serial.println("\n*** MAINTENANCE MODE ACTIVE ***");
    Serial.println("Jumper detected on D3. Staying awake for USB Upload...");
    while (true) {
      delay(1000);
    }
  }
  // Attempt to connect to WiFi
  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);
  WiFi.begin(ssid, pass);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }
  Serial.println("\nWiFi Connected!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
  // SAFETY NET: Wait 20 seconds before doing anything. This gives you time to upload new code if needed!
  for (int i = 10; i > 0; i--) {
    Serial.printf("Starting in %d seconds...\n", i);
    delay(1000);
  }
  // --- Sync Time from Internet ---
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  printLocalTime(); // Now it prints the time to Serial!
  // now go grab all the data
  float temp, hum;
  int moist, lightval;
  checkMoisture(moist);
  checkTemp(temp, hum);
  checkLight(lightval);
  // 1. Get the time from the internal RTC
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain time");
  }
  // 2. Format the time into a readable string (e.g., "2026-03-02 14:30:05")
  char timeString[25];
  strftime(timeString, sizeof(timeString), "%Y-%m-%d %H:%M:%S", &timeinfo);
  // Prepare JSON for Splunk
  char all_data[512];
  snprintf(all_data, sizeof(all_data),
         "{\"event\":{\"timestamp\":\"%s\",\"temperature\":%.1f,\"humidity\":%.1f,\"soil_moisture\":%d,\"light_value\":%d},\"sourcetype\":\"arduino:autowater\",\"host\":\"XIAO_ESP32C3\",\"index\":\"autowater\"}",
         timeString, temp, hum, moist, lightval);
  Serial.println(all_data);
  splunkConnect(all_data);
  Serial.println("Going to sleep for 15 minutes...");
  esp_sleep_enable_timer_wakeup(SLEEP_TIME_MIN * 60 * 1000000ULL);
  esp_deep_sleep_start();
}

void loop() {
}

void checkTemp(float &temperature, float &humidity) {
  float h = dht.readHumidity();
  float t = dht.readTemperature();
  if (isnan(h) || isnan(t)) {
    Serial.println(F("Failed to read from DHT sensor!"));
    return;
  }
  temperature = t;
  humidity = h;
}

void checkMoisture(int &moisture) {
  // ESP32 ADC is 12-bit (0-4095)
  moisture = analogRead(MOISTURE_PIN);
  Serial.print("Moisture Level: ");
  Serial.println(moisture);
}

void checkLight(int &lightValue) {
  lightValue = analogRead(PHOTORESISTOR_PIN);
  Serial.print("Light Intensity: ");
  Serial.println(lightValue);
  if (lightValue < 2000) { // Adjusted threshold for 12-bit
    Serial.println("It's a little dark.");
  }
}

void printLocalTime() {
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain time");
    return;
  }
  // This prints the time in a human-readable format
  Serial.println(&timeinfo, "Current Time: %A, %B %d %Y %H:%M:%S");
}

void splunkConnect(char* requestBody) {
  Serial.println("\n--- Splunk Connection Attempt ---");
  http.beginRequest();
  http.post(splunkPath);
  http.sendHeader("Content-Type", "application/json");
  http.sendHeader("Content-Length", strlen(requestBody));
  http.sendHeader("Authorization", (String("Splunk ") + splunk_key));
  http.endRequest();
  http.print(requestBody);
  int httpResponseCode = http.responseStatusCode();
  String responseBody = http.responseBody();
  if (httpResponseCode > 0) {
    Serial.printf("HTTP Response: %d\n", httpResponseCode);
  } else {
    Serial.printf("HTTP POST failed: %d\n", httpResponseCode);
  }
}