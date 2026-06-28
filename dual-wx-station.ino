#include <ESP8266WiFi.h>
#include <WiFiClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal.h>
#include <time.h> 

#define BLUE_LED LED_BUILTIN 

// --- Initialize Parallel LCD Pins (Safe, Non-Boot Pins) ---
// Sequence mapping: RS, E, D4, D5, D6, D7
// Hardware pins used: D0, D5, D6, D7, D1, D2
LiquidCrystal lcd(16, 14, 12, 13, 5, 4); 

// --- Wi-Fi Configuration Placeholders ---
const char* ssid     = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

// --- APRS Tier-2 Server Settings ---
const char* aprs_server = "rotate.aprs2.net"; 
const int aprs_port     = 14580;

// --- OpenWeatherMap Base API Settings ---
const char* owm_server = "api.openweathermap.org";
const String apiKey    = "YOUR_OWM_API_KEY";

// --- Station Structural Configuration Definition ---
struct StationConfig {
  const char* callsign;    // APRS Callsign Identification Tag (e.g. CALLSIGN-13)
  const char* passcode;    // Core verification passkey for APRS-IS server authentication
  const char* aprs_lat;    // Geolocation coordinates formatted explicitly for APRS (DDMM.hhN)
  const char* aprs_lon;    // Geolocation coordinates formatted explicitly for APRS (DDDMM.hhE)
  String owm_lat;          // Decimal Latitude configuration string optimized for the OWM API
  String owm_lon;          // Decimal Longitude configuration string optimized for the OWM API
  const char* displayName; // Text string for location mapping on the ticker ribbon
  unsigned long lastUpdate;     // Tracks internal baseline epoch for runtime timers
  unsigned long nextRunOffset;  // Imposes staggered timeline delays at startup (in milliseconds)
  bool initialRunComplete;      // Flag to confirm the station completed its initialization
  
  float currentTempF;      // Internal variable holding live temperature state in Fahrenheit
  float currentHumidity;   // Internal variable holding live relative humidity percentage
  float currentRainInches; // Internal variable holding live rainfall accumulation depth (inches)
  char apiFetchTime[6];    // Text array buffer holding formatted time execution string "HH:MM"
  char apiFetchDate[6];    // Text array buffer holding formatted date execution string "DD/MM"
};

// --- Array Configuration Matrix for Deployed Station Objects ---
StationConfig stations[] = {
  {
    "STATION_1_CALL", "00000", 
    "0000.00N", "00000.00E", "0.0000", "0.0000", "Location One",      
    0, 0, false, 0.0, 0.0, 0.0, "--:--", "--/--"
  },
  {
    "STATION_2_CALL", "00000", 
    "0000.00N", "00000.00E", "0.0000", "0.0000", "Location Two",  
    0, 30000UL, false, 0.0, 0.0, 0.0, "--:--", "--/--"
  }
};

const int numStations = sizeof(stations) / sizeof(stations[0]);
const unsigned long transmitInterval = 3600000UL; // Standard 1-Hour network cycle timer

// --- LCD Display Timing Matrix ---
unsigned long lastScrollTime = 0;
const unsigned long scrollInterval = 350UL; // Dynamic refresh interval for ticker scrolling speed (ms)
int scrollPosition = 0;

unsigned long lastStationCycleTime = 0;
const unsigned long stationCycleInterval = 20000UL; // Interval timer rotating focus stations (ms)
int currentActiveStationIndex = 0;

unsigned long lastLine1ToggleTime = 0;
const unsigned long line1ToggleInterval = 3000UL; // Interval timer swapping Time/Date lines (ms)
bool showTimeNotDate = true; 

String tickerMessage = "";

void setup() {
  Serial.begin(115200);
  pinMode(BLUE_LED, OUTPUT);
  digitalWrite(BLUE_LED, HIGH); // Keeps indicator LED turned OFF initially
  
  delay(500); // Guard time allowing LCD power rails to stabilize smoothly
  
  lcd.begin(16, 2);
  lcd.clear();
  delay(10);
  
  lcd.setCursor(0, 0);
  lcd.print("WX Station Boot");
  
  Serial.println();
  Serial.print("Connecting to WiFi: ");
  lcd.setCursor(0, 1);
  lcd.print("Connecting WiFi.");
  WiFi.begin(ssid, password);
  
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected!");
  lcd.clear();
  lcd.print("WiFi Connected!");
  delay(1000);

  Serial.println("\n[System Startup] Initializing timeline schedules...");
  unsigned long bootTime = millis();
  for (int i = 0; i < numStations; i++) {
    stations[i].lastUpdate = bootTime;
  }
  
  generateTickerMessage(stations[currentActiveStationIndex]);
}

void loop() {
  unsigned long currentMillis = millis();

  // --- APRS TRANSMISSION SCHEDULER BLOCK ---
  for (int i = 0; i < numStations; i++) {
    if (!stations[i].initialRunComplete) {
      if (currentMillis - stations[i].lastUpdate >= stations[i].nextRunOffset) {
        stations[i].lastUpdate = currentMillis;
        stations[i].initialRunComplete = true;
        Serial.printf("\n[Startup Dispatch] Running first-time setup for %s\n", stations[i].callsign);
        doWeatherCycle(stations[i]);
        if(i == currentActiveStationIndex) generateTickerMessage(stations[i]);
      }
    } 
    else {
      if (currentMillis - stations[i].lastUpdate >= transmitInterval) {
        stations[i].lastUpdate = currentMillis;
        Serial.printf("\n[Timer Event] Executing hourly update loop for %s\n", stations[i].callsign);
        doWeatherCycle(stations[i]);
        if(i == currentActiveStationIndex) generateTickerMessage(stations[i]);
      }
    }
  }

  // --- FOCUS STATION ROTATION TIMER ---
  if (currentMillis - lastStationCycleTime >= stationCycleInterval) {
    lastStationCycleTime = currentMillis;
    currentActiveStationIndex = (currentActiveStationIndex + 1) % numStations;
    
    scrollPosition = 0;
    generateTickerMessage(stations[currentActiveStationIndex]);
    showTimeNotDate = true; 
    updateLine1(stations[currentActiveStationIndex]);
  }

  // --- LINE 1 DATETIME TOGGLE TIMER ---
  if (currentMillis - lastLine1ToggleTime >= line1ToggleInterval) {
    lastLine1ToggleTime = currentMillis;
    showTimeNotDate = !showTimeNotDate; 
    updateLine1(stations[currentActiveStationIndex]);
  }

  // --- SMOOTH RUNNING TICKER RIBBON (Line 2) ---
  if (currentMillis - lastScrollTime >= scrollInterval) {
    lastScrollTime = currentMillis;
    
    lcd.setCursor(0, 1);
    String dynamicSlice = tickerMessage.substring(scrollPosition, scrollPosition + 16);
    
    while(dynamicSlice.length() < 16) {
      dynamicSlice += " ";
    }
    
    lcd.print(dynamicSlice);
    scrollPosition++;
    
    if (scrollPosition > tickerMessage.length() - 16) {
      scrollPosition = 0;
    }
  }
}

void updateLine1(StationConfig &config) {
  lcd.setCursor(0, 0);
  lcd.print("                "); // Clears line 1 completely to remove character remnants
  lcd.setCursor(0, 0);
  
  char line1Buf[17];
  if (showTimeNotDate) {
    snprintf(line1Buf, sizeof(line1Buf), "%-10s %5s", config.callsign, config.apiFetchTime);
  } else {
    snprintf(line1Buf, sizeof(line1Buf), "%-10s %5s", config.callsign, config.apiFetchDate);
  }
  lcd.print(line1Buf);
}

void generateTickerMessage(StationConfig &config) {
  float tempC = (config.currentTempF - 32.0) * 5.0 / 9.0; // Converts internal measurement metric to Celsius
  
  tickerMessage = "Loc: " + String(config.displayName) + 
                  " -Temp: " + String(tempC, 1) + "C" +
                  " -Hum: " + String(config.currentHumidity, 0) + "%" +
                  " -Rain: " + String(config.currentRainInches, 2) + "in *** ";
}

void doWeatherCycle(StationConfig &config) {
  float tempF = 0.0, humidity = 0.0, pressureMbar = 0.0, windSpeedMph = 0.0, rainInchesLastHour = 0.0;
  int windDeg = 0;
  long long epochTime = 0;
  long timezoneOffset = 0;

  if (fetchWeatherData(config.owm_lat, config.owm_lon, tempF, humidity, pressureMbar, windSpeedMph, windDeg, rainInchesLastHour, epochTime, timezoneOffset)) {
    
    config.currentTempF = tempF;
    config.currentHumidity = humidity;
    config.currentRainInches = rainInchesLastHour;

    // Normalizes UTC epoch timestamp directly against local target station offsets
    time_t localEpoch = (time_t)(epochTime + timezoneOffset);
    struct tm *timeInfo = gmtime(&localEpoch); 
    
    snprintf(config.apiFetchTime, sizeof(config.apiFetchTime), "%02d:%02d", timeInfo->tm_hour, timeInfo->tm_min);
    snprintf(config.apiFetchDate, sizeof(config.apiFetchDate), "%02d/%02d", timeInfo->tm_mday, timeInfo->tm_mon + 1);

    char windDirStr[4], windSpeedStr[4], tempStr[4], humStr[3], baroStr[6], rainStr[4];
    
    sprintf(windDirStr, "%03d", windDeg);
    sprintf(windSpeedStr, "%03d", (int)round(windSpeedMph));
    
    if(tempF < 0) {
      sprintf(tempStr, "-%02d", (int)abs(round(tempF)));
    } else {
      sprintf(tempStr, "%03d", (int)round(tempF));
    }

    int h = (int)round(humidity);
    if (h >= 100) sprintf(humStr, "00");
    else sprintf(humStr, "%02d", h);

    sprintf(baroStr, "%05d", (int)round(pressureMbar * 10));

    int rainHundredths = (int)round(rainInchesLastHour * 100.0);
    if (rainHundredths > 999) rainHundredths = 999; 
    sprintf(rainStr, "%03d", rainHundredths);

    // Forms raw compliance string mapping parameters precisely to standard APRS formatting specs
    String dataPayload = String(config.aprs_lat) + "/" + config.aprs_lon + "_" 
                       + windDirStr + "/" + windSpeedStr 
                       + "g...t" + tempStr 
                       + "r" + rainStr + "p000P000h" + humStr 
                       + "b" + baroStr + " https://github.com/anandsm08/wx-station\r\n";

    transmitPacket(config.callsign, config.passcode, dataPayload);
    updateLine1(config);
  }
}

bool fetchWeatherData(String lat, String lon, float &tempF, float &humidity, float &pressureMbar, float &windSpeedMph, int &windDeg, float &rainInchesLastHour, long long &epochTime, long &timezoneOffset) {
  WiFiClient client;
  if (!client.connect(owm_server, 80)) {
    Serial.println("OWM API Connection Failed.");
    return false;
  }

  String url = "/data/2.5/weather?lat=" + lat + "&lon=" + lon + "&units=imperial&appid=" + apiKey;
  client.print(String("GET ") + url + " HTTP/1.1\r\nHost: " + owm_server + "\r\nConnection: close\r\n\r\n");

  while (client.connected() && !client.available()) delay(1);
  if (!client.find("\r\n\r\n")) return false;

  DynamicJsonDocument doc(2048);
  if (deserializeJson(doc, client)) return false;

  tempF = doc["main"]["temp"];
  humidity = doc["main"]["humidity"];
  pressureMbar = doc["main"]["pressure"];
  windSpeedMph = doc["wind"]["speed"];
  windDeg = doc["wind"]["deg"];
  
  epochTime = doc["dt"];
  timezoneOffset = doc["timezone"]; 
  
  // Conditionally process precipitation only when live rain attributes are included
  if (!doc["rain"].isNull() && !doc["rain"]["1h"].isNull()) {
    float rainMm = doc["rain"]["1h"];
    rainInchesLastHour = rainMm / 25.4; 
  } else {
    rainInchesLastHour = 0.0;
  }
  
  return true;
}

void transmitPacket(const char* callsign, const char* passcode, String payload) {
  WiFiClient client;
  if (!client.connect(aprs_server, aprs_port)) {
    Serial.printf("APRS-IS connection failed for %s\n", callsign);
    return;
  }
  
  while(client.available()) { client.readStringUntil('\n'); }

  String loginString = "user " + String(callsign) + " pass " + String(passcode) + " vers ESP8266_StaggeredWX 2.1\r\n";
  client.print(loginString);
  delay(200);

  String aprsPacket = String(callsign) + ">APRS,TCPIP*:!" + payload;
  client.print(aprsPacket);
  Serial.print("Sent: " + aprsPacket);
  
  delay(500);
  client.stop();
  Serial.printf("Socket closed for: %s\n\n", callsign);
  blinkSuccessLED();
}

void blinkSuccessLED() {
  unsigned long startTime = millis();
  while (millis() - startTime < 1000) {
    digitalWrite(BLUE_LED, LOW); delay(100);
    digitalWrite(BLUE_LED, HIGH); delay(100);
  }
}