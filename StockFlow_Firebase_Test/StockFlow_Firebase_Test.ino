/*
  =============================================================================
  STOCKFLOW - SISTEM SORTIR & TIMBANG OTOMATIS BERBASIS IOT (ESP8266 + FIREBASE)
  =============================================================================
  Board : NodeMCU ESP8266 V3 / V2 (Base Shield)
  
  DEFINISI PIN (Sesuai Skema Base Shield & sketch_nov9a):
  - RST_PIN   : D0 (GPIO 16) - Baris 1  -> Pin RST Modul RFID RC522
  - HX711_DT  : D1 (GPIO 5)  - Baris 2  -> Pin DT Load Cell HX711
  - HX711_SCK : D2 (GPIO 4)  - Baris 3  -> Pin SCK Load Cell HX711
  - SERVO_PIN : D3 (GPIO 0)  - Baris 4  -> Signal Servo SG90 (Diverter)
  - SS_PIN    : D4 (GPIO 2)  - Baris 5  -> Pin SDA / SS Modul RFID RC522
  - SPI SCK   : D5 (GPIO 14) - Baris 8  -> Otomatis SPI SCK RC522
  - SPI MISO  : D6 (GPIO 12) - Baris 9  -> Otomatis SPI MISO RC522
  - SPI MOSI  : D7 (GPIO 13) - Baris 10 -> Otomatis SPI MOSI RC522
  - MOTOR_IN1 : D8 (GPIO 15) - Baris 11 -> Pin IN1 Driver Motor MX1508
  
  FITUR LENGKAP:
  1. Koneksi WiFi & Firebase Realtime Database
  2. Pembacaan RFID RC522 (SDA=D4, RST=D0)
  3. Pembacaan Timbangan Load Cell HX711 (DT=D1, SCK=D2) dengan auto-tare & kalibrasi EEPROM
  4. Pengendalian Motor Dinamo Konveyor dari Web (STOP / RUN / PWM) via Firebase /device/control
  5. Pengendalian Servo Diverter SG90 (45° Jalur 1, 90° Standby, 135° Jalur 2)
  6. Log Transaksi Scan RFID + Beban ke /logs di Firebase
  7. Log Beban Saja (Deteksi berat tanpa RFID / Perintah Manual) ke /logs di Firebase
  8. Telemetri Real-time ke /device/status (Heartbeat, Berat Live, Status Motor, Status Sensor)
  9. Perintah Serial Monitor lengkap (Kompatibel dengan sketch_nov9a)
  =============================================================================
*/

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <WiFiManager.h> // Library: WiFiManager by tzapu (Auto Captive Portal)
#include <SPI.h>
#include <MFRC522.h>
#include <HX711.h>
#include <Servo.h>
#include <EEPROM.h>
#include <time.h>

// =====================================
// KONFIGURASI JARINGAN & FIREBASE
// =====================================
const char* WIFI_SSID     = "koshub";
const char* WIFI_PASSWORD = "kmzway87aa";

const char* FIREBASE_URL =
  "https://stockflow-iot-default-rtdb.asia-southeast1.firebasedatabase.app";

// =====================================
// DEFINISI PIN (SESUAI SKEMA BASE SHIELD)
// =====================================
#define RST_PIN     D0  // GPIO 16 - Baris ke-1 (RFID Reset)
#define HX711_DT    D1  // GPIO 5  - Baris ke-2 (Load Cell Data)
#define HX711_SCK   D2  // GPIO 4  - Baris ke-3 (Load Cell Clock)
#define SERVO_PIN   D3  // GPIO 0  - Baris ke-4 (Servo SG90 Signal)
#define SS_PIN      D4  // GPIO 2  - Baris ke-5 (RFID RC522 SDA / SS)
#define MOTOR_IN1   D8  // GPIO 15 - Baris ke-11 (Driver Motor MX1508 IN1)

// =====================================
// SUDUT SERVO DIVERTER
// =====================================
#define SERVO_STANDBY 90   // Posisi Lurus (Lengan menempel dinding, paket lolos ke ujung)
#define SERVO_JALUR1  135  // Belok Samping (Lengan menyerong ke dalam konveyor)
#define SERVO_JALUR2  90   // Lolos Lurus ke Ujung Konveyor (Lengan tetap di dinding)

// Konfigurasi sortir otomatis saat scan RFID
const bool SERVO_MOVE_ON_SCAN = true;

// =====================================
// INTERVAL WAKTU & TIMING (ms)
// =====================================
const unsigned long PUSH_INTERVAL         = 3000; // Heartbeat status + berat live ke web (mode normal)
const unsigned long PUSH_INTERVAL_SCALE   = 700;  // Streaming cepat saat mode timbangan aktif
const unsigned long CONTROL_POLL_INTERVAL = 1500; // Cek perintah motor dari Firebase
const unsigned long KNN_SYNC_INTERVAL     = 15000; // Sinkronisasi dataset KNN dinamis dari Firebase
const unsigned long READ_COOLDOWN         = 2000; // Jeda minimal antar pembacaan RFID
const unsigned long ALIGN_MS              = 350;  // Waktu geser paket dari RFID ke tengah timbangan
const unsigned long SETTLE_MS             = 400;  // Waktu timbangan stabil saat barang berhenti (redam getaran)
const unsigned long DISCHARGE_MS          = 1100; // Waktu dorong paket melewati area sortir

// =====================================
// KALIBRASI HX711 & EEPROM
// =====================================
const float DEFAULT_SCALE_FACTOR = 420.0;
const uint32_t EEPROM_MAGIC      = 0x53464C57;

// =====================================
// OBJEK PERANGKAT
// =====================================
MFRC522 rfid(SS_PIN, RST_PIN);
HX711 scale;
Servo sorterServo;

// =====================================
// STATUS PERANGKAT & SENSOR
// =====================================
bool rfidOK        = false;
bool hx711OK       = false;
bool servoOK       = false;
bool motorRunning  = false;
int  motorSpeed    = 255;  // PWM 0 - 255

// Status Mode Timbangan & Gembok Transaksi
bool scaleMode          = false; // true = Mode Timbangan & Kalibrasi (Motor OFF, RFID catat UID)
bool sedangProsesSortir = false; // Gembok transaksi anti double-scan
unsigned long waktuSelesaiSortir = 0;

String servoState  = "standby";
int servoAngle     = SERVO_STANDBY;

float scaleFactor  = DEFAULT_SCALE_FACTOR;
float currentWeight= 0.0;
long  currentRaw   = 0;
String lastUID     = "-";

unsigned long lastPush        = 0;
unsigned long lastControlPoll = 0;
unsigned long lastKnnSync     = 0;
unsigned long lastRead        = 0;
int scanCounter               = 0;

// Variabel auto-log untuk beban tanpa RFID
unsigned long weightStableStart   = 0;
bool weightLoggedForObject        = false;

// =====================================
// MODEL EDGE AI: K-NEAREST NEIGHBORS (KNN)
// =====================================
struct KNNSample {
  float weight;      // Bobot referensi (gram)
  int label;         // 0: Jalur 1 (Ringan), 1: Jalur 2 (Sedang), 2: Anomali/Reject
};

// Data latih acuan awal (dapat disesuaikan lewat kalibrasi)
// Kelas 0: Ringan (~50 - 120g)   -> Jalur 1 (135°)
// Kelas 1: Sedang (~180 - 320g)  -> Jalur 2 (90°)
// Kelas 2: Anomali (< 20g / > 500g) -> Reject / Standby (90°)
const KNNSample DEFAULT_KNN_DATA[] = {
  {65.0, 0}, {72.5, 0}, {75.0, 0}, {78.2, 0}, {85.0, 0}, {95.0, 0},
  {220.0, 1}, {245.0, 1}, {250.0, 1}, {255.5, 1}, {270.0, 1}, {295.0, 1},
  {10.0, 2}, {15.0, 2}, {480.0, 2}, {550.0, 2}
};
const int DEFAULT_KNN_SIZE = sizeof(DEFAULT_KNN_DATA) / sizeof(DEFAULT_KNN_DATA[0]);

const int MAX_KNN_SAMPLES = 48;
KNNSample knnData[MAX_KNN_SAMPLES];
int knnSize = 0;

void resetKnnToDefault() {
  int count = min(DEFAULT_KNN_SIZE, MAX_KNN_SAMPLES);
  for (int i = 0; i < count; i++) {
    knnData[i] = DEFAULT_KNN_DATA[i];
  }
  knnSize = count;
}

bool addKnnSample(float weight, int label) {
  if (weight <= 0 || label < 0 || label > 2) return false;
  if (knnSize >= MAX_KNN_SAMPLES) return false;
  knnData[knnSize].weight = weight;
  knnData[knnSize].label  = label;
  knnSize++;
  return true;
}

void printKnnDataset() {
  Serial.println("\n>>> [KNN DATASET] Total sampel aktif: " + String(knnSize));
  for (int i = 0; i < knnSize; i++) {
    Serial.print("  [");
    Serial.print(i);
    Serial.print("] ");
    Serial.print(knnData[i].weight, 1);
    Serial.print(" g -> Kelas ");
    Serial.println(knnData[i].label);
  }
}

int predictKNN(float inputWeight, int k = 3) {
  if (inputWeight < 18.0 || inputWeight > 650.0) {
    return 2; // Otomatis anomali jika di luar rentang wajar
  }
  if (knnSize <= 0) {
    resetKnnToDefault();
  }

  int effK = min(k, knnSize);
  float distances[MAX_KNN_SAMPLES];
  int indices[MAX_KNN_SAMPLES];

  for (int i = 0; i < knnSize; i++) {
    distances[i] = fabs(inputWeight - knnData[i].weight);
    indices[i] = i;
  }

  // Cari K tetangga terdekat (sorting parsial sederhana)
  for (int i = 0; i < effK; i++) {
    for (int j = i + 1; j < knnSize; j++) {
      if (distances[j] < distances[i]) {
        float td = distances[i];
        distances[i] = distances[j];
        distances[j] = td;

        int ti = indices[i];
        indices[i] = indices[j];
        indices[j] = ti;
      }
    }
  }

  // Voting suara terbanyak dari K tetangga
  int votes[3] = {0, 0, 0};
  for (int i = 0; i < effK; i++) {
    int lbl = knnData[indices[i]].label;
    if (lbl >= 0 && lbl < 3) votes[lbl]++;
  }

  int bestClass = 2;
  int maxVotes = -1;
  for (int c = 0; c < 3; c++) {
    if (votes[c] > maxVotes) {
      maxVotes = votes[c];
      bestClass = c;
    }
  }
  return bestClass;
}

// =====================================
// UTILITAS WAKTU & FORMAT
// =====================================

String getTimestamp() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "time_not_synced";

  struct tm t;
  gmtime_r(&now, &t);
  char buf[30];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &t);
  return String(buf);
}

String readUID() {
  String uid = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(rfid.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

// =====================================
// KONTROL MOTOR KONVEYOR
// =====================================

void setMotor(bool run, int speed = 255) {
  motorRunning = run;
  motorSpeed = constrain(speed, 0, 255);

  if (motorRunning && motorSpeed > 0) {
    if (motorSpeed >= 250) {
      digitalWrite(MOTOR_IN1, HIGH);
    } else {
      analogWrite(MOTOR_IN1, motorSpeed);
    }
    Serial.print(">>> [MOTOR] Konveyor JALAN (PWM: ");
    Serial.print(motorSpeed);
    Serial.println(")");
  } else {
    motorRunning = false;
    digitalWrite(MOTOR_IN1, LOW);
    Serial.println(">>> [MOTOR] Konveyor BERHENTI (STOP)");
  }
}

// =====================================
// KONTROL SERVO DIVERTER
// =====================================

void moveServo(int angle, const char* state) {
  servoState = state;
  servoAngle = angle;
  sorterServo.write(angle);
  delay(400);
}

void servoToStandby() {
  moveServo(SERVO_STANDBY, "standby");
}

// =====================================
// FIREBASE REST API
// =====================================

bool sendFirebase(const String& path, const char* method, const String& json) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Firebase] WiFi terputus, data gagal dikirim.");
    return false;
  }

  BearSSL::WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(5000);

  String url = String(FIREBASE_URL) + path + ".json";

  if (!http.begin(client, url)) {
    Serial.println("[Firebase] Gagal memulai koneksi HTTP!");
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  int code = http.sendRequest(method, json);

  bool ok = (code >= 200 && code < 300);
  if (!ok) {
    Serial.print("[Firebase Error] ");
    Serial.print(method);
    Serial.print(" ");
    Serial.print(path);
    Serial.print(" -> ");
    Serial.println(code);
  }

  http.end();
  return ok;
}

// Mengirimkan heartbeat dan status perangkat ke /device/status
void sendDeviceStatus() {
  bool wifiOk = (WiFi.status() == WL_CONNECTED);

  String json = "{";
  json += "\"online\":true,";
  json += "\"scaleMode\":";    json += scaleMode ? "true," : "false,";
  json += "\"rfidOk\":";       json += rfidOK  ? "true," : "false,";
  json += "\"hx711Ok\":";      json += hx711OK ? "true," : "false,";
  json += "\"servoOk\":";      json += servoOK ? "true," : "false,";
  json += "\"servoState\":\""; json += servoState; json += "\",";
  json += "\"servoAngle\":";   json += String(servoAngle); json += ",";
  json += "\"motorRunning\":"; json += motorRunning ? "true," : "false,";
  json += "\"motorSpeed\":";   json += String(motorSpeed); json += ",";
  json += "\"wifiOk\":";       json += wifiOk ? "true," : "false,";
  json += "\"wifiRssi\":";     json += String(wifiOk ? WiFi.RSSI() : 0); json += ",";
  json += "\"weightGram\":";   json += String(currentWeight, 1); json += ",";
  json += "\"weightRaw\":";    json += String(currentRaw); json += ",";
  json += "\"lastUID\":\"";    json += lastUID; json += "\",";
  json += "\"lastScannedUID\":\""; json += lastUID; json += "\",";
  json += "\"uptimeSec\":";    json += String(millis() / 1000); json += ",";
  json += "\"freeHeap\":";     json += String(ESP.getFreeHeap()); json += ",";
  json += "\"lastSeen\":\"";   json += getTimestamp(); json += "\",";
  json += "\"lastSeenMs\":{\".sv\":\"timestamp\"}";
  json += "}";

  sendFirebase("/device/status", "PATCH", json);
}

// Mengirim log riwayat transaksi atau penimbangan ke /logs
void sendLogRecord(const String& uid, float grams, long raw, int jalur, const String& status, const String& produk) {
  String json = "{";
  json += "\"UID\":\"";        json += uid; json += "\",";
  json += "\"Bobot\":";        json += String(grams, 1); json += ",";
  json += "\"weightRaw\":";    json += String(raw); json += ",";
  json += "\"servoAngle\":";   json += String(jalur); json += ",";
  json += "\"Status\":\"";     json += status; json += "\",";
  json += "\"Produk\":\"";     json += produk; json += "\",";
  json += "\"Timestamp\":\"";  json += getTimestamp(); json += "\",";
  json += "\"tsServer\":{\".sv\":\"timestamp\"}";
  json += "}";

  bool ok = sendFirebase("/logs", "POST", json);
  if (ok) {
    Serial.println(">>> [LOG TERKIRIM KE FIREBASE] UID: " + uid + " | Berat: " + String(grams, 1) + " g | Status: " + status);
  }
}

// Cek perintah dari web (misal: tombol Hentikan Motor di web)
void checkFirebaseControl() {
  if (WiFi.status() != WL_CONNECTED) return;

  BearSSL::WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(3500);

  // Periksa path /device/status/control.json (diizinkan oleh Firebase Rules /device/status)
  String url = String(FIREBASE_URL) + "/device/status/control.json";

  if (!http.begin(client, url)) return;

  int code = http.GET();
  if (code >= 200 && code < 300) {
    String payload = http.getString();
    http.end();

    // 1. Cek parameter "scaleMode": true / false (Mode Timbangan & Kalibrasi)
    int smIdx = payload.indexOf("\"scaleMode\":");
    if (smIdx != -1) {
      String sub = payload.substring(smIdx + 12);
      sub.trim();
      bool shouldScale = (sub.startsWith("true") || sub.startsWith("1"));
      if (shouldScale != scaleMode) {
        scaleMode = shouldScale;
        Serial.print(">>> [KONTROL WEB] Mode Timbangan: ");
        Serial.println(scaleMode ? "AKTIF (Motor dikunci mati)" : "NONAKTIF (Mode Konveyor Normal)");
        if (scaleMode) {
          setMotor(false, 0); // Kunci mati motor saat mode timbangan
        } else {
          // Saat keluar dari mode timbangan/pendaftaran, langsung tarik dataset KNN terbaru
          syncKnnDatasetFromFirebase();
        }
        sendDeviceStatus();
      }
    }

    // 2. Cek parameter "motor": true / false
    int mIdx = payload.indexOf("\"motor\":");
    if (mIdx != -1) {
      String sub = payload.substring(mIdx + 8);
      sub.trim();
      bool shouldRun = (sub.startsWith("true") || sub.startsWith("1"));
      if (scaleMode) {
        // Jika mode timbangan aktif, motor dipaksa tetap mati
        if (motorRunning) setMotor(false, 0);
      } else if (shouldRun != motorRunning) {
        Serial.print(">>> [KONTROL WEB] Motor diubah: ");
        Serial.println(shouldRun ? "JALAN" : "BERHENTI");
        setMotor(shouldRun, motorSpeed);
        sendDeviceStatus();
      }
    }

    // 3. Cek parameter "speed": int (0 - 255)
    int sIdx = payload.indexOf("\"speed\":");
    if (sIdx != -1) {
      int spd = payload.substring(sIdx + 8).toInt();
      if (spd > 0 && spd <= 255 && spd != motorSpeed) {
        motorSpeed = spd;
        if (motorRunning && !scaleMode) {
          analogWrite(MOTOR_IN1, motorSpeed);
        }
      }
    }

    // 4. Cek perintah khusus Tare (Nol-kan timbangan)
    if (payload.indexOf("\"tare\":true") != -1) {
      scale.tare(10);
      Serial.println(">>> [KONTROL WEB] Perintah Tare dijalankan.");
      sendFirebase("/device/status/control", "PATCH", "{\"tare\":false}");
      sendDeviceStatus();
    }
    return;
  }
  http.end();
}

// Tarik dataset KNN terbaru yang didaftarkan dari Dashboard Web (/knn_dataset.json)
bool syncKnnDatasetFromFirebase() {
  if (WiFi.status() != WL_CONNECTED) return false;

  BearSSL::WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(4000);

  String url = String(FIREBASE_URL) + "/knn_dataset.json";
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  if (code < 200 || code >= 300) {
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  // Mulai dari 16 sampel acuan awal agar kelas dasar selalu terjaga
  resetKnnToDefault();

  if (payload == "null" || payload.length() < 5) {
    return true;
  }

  int added = 0;
  int pos = payload.indexOf('{', 1); // Lewati '{' terluar
  while (pos != -1 && knnSize < MAX_KNN_SAMPLES) {
    int endPos = payload.indexOf('}', pos);
    if (endPos == -1) break;

    String chunk = payload.substring(pos, endPos + 1);
    int wIdx = chunk.indexOf("\"weight\":");
    int jIdx = chunk.indexOf("\"jalur\":");

    if (wIdx != -1 && jIdx != -1) {
      float w = chunk.substring(wIdx + 9).toFloat();
      int j   = chunk.substring(jIdx + 8).toInt();
      if (addKnnSample(w, j)) {
        added++;
      }
    }

    pos = payload.indexOf('{', endPos + 1);
  }

  Serial.println(">>> [KNN SYNC] Sinkronisasi Firebase selesai. Sampel baru: " + String(added) + " | Total aktif: " + String(knnSize));
  return true;
}

// =====================================
// PEMBACAAN SENSOR (HX711 & RFID)
// =====================================

bool checkRFID() {
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  if (v == 0x00 || v == 0xFF) {
    rfid.PCD_Init();
    delay(10);
    v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  }
  return (v != 0x00 && v != 0xFF);
}

bool readScale(long &raw, float &grams, byte samples = 3) {
  if (!scale.wait_ready_timeout(250)) {
    hx711OK = false;
    return false;
  }

  hx711OK = true;
  raw = scale.read_average(samples);
  grams = (raw - scale.get_offset()) / scale.get_scale();

  if (fabs(grams) < 0.5) grams = 0.0;
  return true;
}

void updateSensors() {
  rfidOK = checkRFID();

  long raw;
  float g;
  if (readScale(raw, g, 3)) {
    currentRaw = raw;
    currentWeight = g;
  }
}

// =====================================
// EEPROM & KALIBRASI
// =====================================

void loadScaleFactor() {
  EEPROM.begin(16);
  uint32_t magic = 0;
  EEPROM.get(0, magic);

  if (magic == EEPROM_MAGIC) {
    EEPROM.get(4, scaleFactor);
  }

  if (isnan(scaleFactor) || fabs(scaleFactor) < 0.0001) {
    scaleFactor = DEFAULT_SCALE_FACTOR;
  }
}

void saveScaleFactor() {
  EEPROM.put(0, EEPROM_MAGIC);
  EEPROM.put(4, scaleFactor);
  EEPROM.commit();
}

// =====================================
// SERIAL COMMAND HANDLER
// =====================================

void handleSerial() {
  if (!Serial.available()) return;

  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd.length() == 0) return;

  char first = cmd.charAt(0);

  switch (first) {
    case '1':
      setMotor(true, 255);
      sendFirebase("/device/status/control", "PATCH", "{\"motor\":true,\"speed\":255}");
      sendDeviceStatus();
      break;

    case '2':
      setMotor(true, 160);
      sendFirebase("/device/status/control", "PATCH", "{\"motor\":true,\"speed\":160}");
      sendDeviceStatus();
      break;

    case '0':
      setMotor(false, 0);
      sendFirebase("/device/status/control", "PATCH", "{\"motor\":false,\"speed\":0}");
      sendDeviceStatus();
      break;

    case '3':
      moveServo(SERVO_JALUR1, "jalur1");
      Serial.println(">>> [SERVO] Menyerong ke Dalam (135° Jalur 1 - Belok Samping)");
      break;

    case '4':
      servoToStandby();
      Serial.println(">>> [SERVO] Menempel Dinding (90° Standby / Jalur 2 - Lolos Lurus)");
      break;

    case '5':
      moveServo(SERVO_JALUR1, "jalur1");
      Serial.println(">>> [SERVO] Menyerong ke Dalam (135° Jalur 1 - Belok Samping)");
      break;

    case 't':
    case 'T':
      if (scale.wait_ready_timeout(500)) {
        scale.tare(10);
        Serial.println(">>> [HX711] Timbangan di-reset ke 0.0 gram (Tare Selesai).");
        sendDeviceStatus();
      } else {
        Serial.println(">>> [HX711] Modul timbangan tidak siap!");
      }
      break;

    case 's':
    case 'S':
      Serial.print(">>> [HX711] Scale Factor saat ini: ");
      Serial.println(scaleFactor, 4);
      break;

    case 'w':
    case 'W':
      // Perintah manual untuk mencatat log beban saja
      Serial.println(">>> [MANUAL LOG] Mengirim Log Beban Saja ke Firebase...");
      sendLogRecord("BEBAN-MANUAL", currentWeight, currentRaw, SERVO_STANDBY, "Beban Saja", "Penimbangan Manual");
      sendDeviceStatus();
      break;

    case 'c':
    case 'C': {
      float known = cmd.substring(1).toFloat();
      if (known <= 0) {
        Serial.println(">>> [KALIBRASI] Format: c200 (contoh: beban 200 gram di atas timbangan)");
        return;
      }
      if (!scale.wait_ready_timeout(500)) {
        Serial.println(">>> [HX711] Modul timbangan tidak siap!");
        return;
      }
      long raw = scale.read_average(15);
      scaleFactor = (float)(raw - scale.get_offset()) / known;
      scale.set_scale(scaleFactor);
      saveScaleFactor();
      Serial.print(">>> [KALIBRASI BERHASIL] Scale factor baru: ");
      Serial.println(scaleFactor, 4);
      sendDeviceStatus();
      break;
    }

    case 'm':
    case 'M':
      scaleMode = !scaleMode;
      if (scaleMode) {
        setMotor(false, 0); // Kunci mati motor saat mode timbangan aktif
      }
      Serial.print(">>> [MODE] Mode Timbangan saat ini: ");
      Serial.println(scaleMode ? "AKTIF (Motor STOP & Siap Pendaftaran)" : "NONAKTIF (Mode Konveyor Normal)");
      sendDeviceStatus();
      break;

    case 'k':
    case 'K': {
      String arg = cmd.substring(1);
      arg.trim();
      if (arg == "?") {
        printKnnDataset();
      } else if (arg == "r" || arg == "R") {
        resetKnnToDefault();
        Serial.println(">>> [KNN] Dataset di-reset ke acuan awal (" + String(knnSize) + " sampel).");
      } else if (arg == "s" || arg == "S") {
        syncKnnDatasetFromFirebase();
      } else {
        int comma = arg.indexOf(',');
        if (comma == -1) {
          Serial.println(">>> [KNN] Format: k<gram>,<kelas 0/1/2> (contoh: k82.5,0) | k? (lihat) | ks (sync Firebase) | kr (reset)");
          return;
        }
        float w = arg.substring(0, comma).toFloat();
        int lbl = arg.substring(comma + 1).toInt();
        if (addKnnSample(w, lbl)) {
          Serial.println(">>> [KNN] Sampel baru ditambahkan: " + String(w, 1) + " g -> Kelas " + String(lbl) + " (Total: " + String(knnSize) + ")");
        } else {
          Serial.println(">>> [KNN] Gagal menambah sampel (cek bobot > 0, kelas 0-2, atau kapasitas penuh).");
        }
      }
      break;
    }

    case 'x':
    case 'X':
      Serial.println("\n>>> [WIFI RESET] Mereset pengaturan WiFi tersimpan...");
      {
        WiFiManager wm;
        wm.resetSettings();
      }
      Serial.println(">>> Pengaturan WiFi berhasil dihapus!");
      Serial.println(">>> Me-restart ESP8266 ke mode Hotspot: StockFlow-Setup...");
      delay(1000);
      ESP.restart();
      break;

    default:
      Serial.println("---------------------------------------------");
      Serial.println("DAFTAR PERINTAH SERIAL MONITOR:");
      Serial.println(" [1] Dinamo Konveyor JALAN (Kecepatan Penuh 255)");
      Serial.println(" [2] Dinamo Konveyor JALAN PELAN (PWM 160)");
      Serial.println(" [0] Dinamo Konveyor BERHENTI (STOP)");
      Serial.println(" [3] Servo Menyerong ke Dalam (135° Belok Samping)");
      Serial.println(" [4] Servo Menempel Dinding (90° Standby / Lolos Lurus)");
      Serial.println(" [5] Servo Menyerong ke Dalam (135° Belok Samping)");
      Serial.println(" [m] Toggle Mode Timbangan / Mode Konveyor");
      Serial.println(" [w] Catat Log Beban Saja ke Firebase");
      Serial.println(" [t] Tare / Reset Timbangan ke 0.0 gram");
      Serial.println(" [c<gram>] Kalibrasi (contoh: c200)");
      Serial.println(" [s] Tampilkan Scale Factor saat ini");
      Serial.println(" [k<gram>,<kelas>] Tambah sampel KNN (contoh: k82.5,0 | k? | ks | kr)");
      Serial.println(" [x] Reset WiFi tersimpan (Buka Hotspot Setup HP)");
      Serial.println("---------------------------------------------");
      break;
  }
}

// =====================================
// KONEKSI WIFI & NTP WAKTU
// =====================================

void connectWiFi() {
  WiFiManager wm;
  // Waktu tunggu portal konfigurasi (3 menit). Jika tidak ada interaksi HP, ESP akan restart untuk mencoba lagi.
  wm.setConfigPortalTimeout(180);

  Serial.println("\n=============================================");
  Serial.println("[WiFi] Memeriksa koneksi WiFi...");
  Serial.println("[WiFi] Jika WiFi baru/belum terhubung, hubungkan HP ke Hotspot:");
  Serial.println("       >>> Nama SSID : StockFlow-Setup");
  Serial.println("       >>> Password  : (Tanpa Password / Langsung Masuk)");
  Serial.println("       >>> Buka browser ke IP : 192.168.4.1 (atau pop-up otomatis)");
  Serial.println("=============================================");

  // autoConnect akan otomatis menghubungkan ke WiFi yang tersimpan sebelumnya di memori flash ESP.
  // Jika WiFi tidak ditemukan atau baru pertama kali, ESP akan membuka hotspot "StockFlow-Setup".
  bool connected = wm.autoConnect("StockFlow-Setup");

  if (!connected) {
    Serial.println("\n[WiFi] Waktu setup habis atau gagal terhubung. Me-restart ESP...");
    delay(2000);
    ESP.restart();
    return;
  }

  Serial.println("\n[WiFi] TERHUBUNG KE INTERNET!");
  Serial.print("[WiFi] SSID Aktif : ");
  Serial.println(WiFi.SSID());
  Serial.print("[WiFi] IP Address : ");
  Serial.println(WiFi.localIP());

  // Indikator Fisik: Ayunan sapaan servo SG90 menandakan perangkat resmi online!
  if (servoOK) {
    sorterServo.write(115);
    delay(250);
    sorterServo.write(SERVO_STANDBY);
  }

  // Sinkronisasi Waktu NTP
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  Serial.print("[NTP] Sinkronisasi waktu...");
  for (int i = 0; i < 15 && time(nullptr) < 1700000000; i++) {
    delay(350);
    Serial.print(".");
  }
  Serial.println(" Selesai.");
}

// =====================================
// SETUP SISTEM
// =====================================

void setup() {
  // 1. Kunci mati motor konveyor sejak detik pertama (keamanan hardware)
  pinMode(MOTOR_IN1, OUTPUT);
  digitalWrite(MOTOR_IN1, LOW);

  Serial.begin(115200);
  delay(500);

  Serial.println("\n=============================================");
  Serial.println("   STOCKFLOW - ESP8266 + FIREBASE TEST (v3)  ");
  Serial.println("=============================================");

  // 2. Inisialisasi Servo SG90 di pin D3
  sorterServo.attach(SERVO_PIN, 500, 2400);
  sorterServo.write(SERVO_STANDBY);
  servoOK = sorterServo.attached();
  Serial.print("[CEK] Servo SG90 (Pin D3): ");
  Serial.println(servoOK ? "TERHUBUNG (Standby 90°)" : "GAGAL");

  // 3. Inisialisasi SPI & RFID RC522 (SDA=D4, RST=D0)
  SPI.begin();
  rfid.PCD_Init();
  delay(50);
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  if (v == 0x00 || v == 0xFF) {
    rfidOK = false;
    Serial.println("[CEK] Modul RFID RC522: GAGAL TERBACA! Cek koneksi pin D0, D4, D5, D6, D7.");
  } else {
    rfidOK = true;
    Serial.print("[CEK] Modul RFID RC522: TERHUBUNG! (Firmware Version: 0x");
    Serial.print(v, HEX);
    Serial.println(")");
  }

  // 4. Inisialisasi Load Cell HX711 (DT=D1, SCK=D2)
  loadScaleFactor();
  scale.begin(HX711_DT, HX711_SCK);
  scale.set_scale(scaleFactor);
  delay(200);

  Serial.print("[CEK] Modul Load Cell HX711: ");
  if (scale.wait_ready_timeout(1000)) {
    hx711OK = true;
    scale.tare(10);
    Serial.println("TERHUBUNG & TARE (0.0 g) BERHASIL!");
  } else {
    hx711OK = false;
    Serial.println("GAGAL! Cek kabel D1 (DT) dan D2 (SCK).");
  }

  // 5. Hubungkan ke WiFi dan kirim status awal ke Firebase
  resetKnnToDefault();
  connectWiFi();
  updateSensors();

  if (WiFi.status() == WL_CONNECTED) {
    // Sinkronkan status kontrol motor & dataset KNN dinamis dari Firebase
    checkFirebaseControl();
    syncKnnDatasetFromFirebase();
    sendDeviceStatus();
  }

  Serial.println("---------------------------------------------");
  Serial.println("SISTEM SIAP! Tempelkan kartu RFID atau taruh beban.");
  Serial.println("Gunakan perintah '0' untuk STOP, '1' untuk RUN motor.");
  Serial.println("---------------------------------------------\n");
}

// =====================================
// LOOP UTAMA
// =====================================

void loop() {
  // A. Penanganan Reconnect WiFi Otomatis
  static unsigned long lastReconnect = 0;
  if (WiFi.status() != WL_CONNECTED && millis() - lastReconnect > 15000) {
    lastReconnect = millis();
    Serial.println("[WiFi] Koneksi terputus, mencoba menyambung kembali...");
    WiFi.reconnect();
  }

  // B. Proses Perintah dari Serial Monitor
  handleSerial();

  // C. Cek Perintah Kontrol dari Web (Firebase /device/control)
  if (millis() - lastControlPoll >= CONTROL_POLL_INTERVAL) {
    lastControlPoll = millis();
    checkFirebaseControl();
  }

  // C2. Sinkronkan dataset KNN dinamis dari Firebase secara berkala
  if (millis() - lastKnnSync >= KNN_SYNC_INTERVAL) {
    lastKnnSync = millis();
    syncKnnDatasetFromFirebase();
  }

  // D. Kirim Heartbeat & Berat Live ke /device/status
  unsigned long currentPushInterval = scaleMode ? PUSH_INTERVAL_SCALE : PUSH_INTERVAL;
  if (millis() - lastPush >= currentPushInterval) {
    lastPush = millis();
    updateSensors();

    Serial.print("[MONITOR] Berat: ");
    Serial.print(currentWeight, 1);
    Serial.print(" g | Mode: ");
    Serial.print(scaleMode ? "TIMBANGAN" : "KONVEYOR");
    Serial.print(" | Motor: ");
    Serial.print(motorRunning ? "JALAN" : "STOP");
    Serial.print(" | RFID: ");
    Serial.print(rfidOK ? "OK" : "X");
    Serial.print(" | HX711: ");
    Serial.print(hx711OK ? "OK" : "X");
    Serial.print(" | Servo: ");
    Serial.println(servoState);

    sendDeviceStatus();
  }

  // E. Deteksi Kartu / Tag RFID
  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    String uid = readUID();
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();

    if (scaleMode) {
      // -------------------------------------------------------------
      // MODE TIMBANGAN & PENDAFTARAN AKTIF:
      // Hanya catat UID kartu agar terbaca di dashboard web tanpa memicu sortir
      // -------------------------------------------------------------
      lastUID = uid;
      rfidOK = true;
      Serial.println("\n>>> [MODE TIMBANGAN] Tag RFID Terdeteksi: " + uid);
      Serial.println(">>> Mengirimkan UID ke Firebase untuk proses pendaftaran...");
      sendFirebase("/device/status", "PATCH", "{\"lastUID\":\"" + uid + "\",\"lastScannedUID\":\"" + uid + "\"}");
      delay(300);
    } else {
      // -------------------------------------------------------------
      // MODE KONVEYOR NORMAL:
      // Periksa gembok transaksi untuk mencegah double-scan
      // -------------------------------------------------------------
      bool sistemSiap = (!sedangProsesSortir) && (millis() - waktuSelesaiSortir > 1200);
      if (sistemSiap) {
        sedangProsesSortir = true;
        lastUID = uid;
        rfidOK = true;

        Serial.println("\n=============================================");
        Serial.println(">>> [RFID DETECTED] UID: " + uid);
        Serial.println(">>> Menyelaraskan posisi paket ke tengah timbangan (2 cm)...");

        // 1. Jeda sekejap saat motor jalan agar badan paket duduk pas di atas timbangan
        delay(ALIGN_MS);

        // 2. Hentikan motor sejenak agar penimbangan presisi tanpa getaran dinamo
        digitalWrite(MOTOR_IN1, LOW);
        delay(SETTLE_MS);

        long raw = 0;
        float grams = 0;
        if (readScale(raw, grams, 5)) {
          currentRaw = raw;
          currentWeight = grams;
          Serial.print(">>> [HX711] Berat Terukur: ");
          Serial.print(grams, 1);
          Serial.println(" gram");
        } else {
          Serial.println(">>> [HX711] Sensor timbangan tidak merespons!");
        }

        // 3. INFERENSI EDGE AI (MODEL KNN)
        int hasilKelas = predictKNN(grams, 3);
        String statusStr = "Valid - Jalur 1 (Belok Samping)";
        int targetAngle = SERVO_STANDBY;

        if (hasilKelas == 0) {
          statusStr = "Valid - Jalur 1 (Belok Samping)";
          targetAngle = SERVO_JALUR1; // 135° (Paket Ringan belok ke wadah samping)
        } else if (hasilKelas == 1) {
          statusStr = "Valid - Jalur 2 (Lolos Lurus)";
          targetAngle = SERVO_JALUR2; // 90° (Paket Sedang lolos lurus ke wadah ujung)
        } else {
          statusStr = "Reject / Anomali (Motor Stop)";
          targetAngle = SERVO_STANDBY; // 90° (Anomali / cacat bobot)
        }

        // 4. Gerakkan servo pemilah HANYA jika target sudut berbeda dengan posisi saat ini (Latching Diverter)
        if (SERVO_MOVE_ON_SCAN && servoOK) {
          if (servoAngle != targetAngle) {
            Serial.print(">>> [SERVO] Mengubah posisi bilah diverter ke: ");
            Serial.print(targetAngle);
            Serial.println("°");
            moveServo(targetAngle, (targetAngle == SERVO_STANDBY) ? "standby" : "sorting");
          } else {
            Serial.print(">>> [SERVO] Posisi diverter sudah sesuai (");
            Serial.print(servoAngle);
            Serial.println("°), mempertahankan posisi (Latching).");
          }
        }
        scanCounter++;

        // 5. Kirim log transaksi lengkap ke Firebase
        sendLogRecord(uid, grams, raw, targetAngle, statusStr, "Sortir KNN Edge");

        // 6. Penanganan aktuator berdasarkan hasil klasifikasi
        if (hasilKelas == 2) {
          // ANOMALI / REJECT:
          // Motor konveyor dikunci mati seketika (Emergency QC Stop) agar paket tidak lolos ke mana-mana
          setMotor(false, 0);
          sendFirebase("/device/status/control", "PATCH", "{\"motor\":false,\"command\":\"stop\"}");
          Serial.println(">>> [QC STOP] Anomali terdeteksi! Motor dihentikan untuk inspeksi manual.");
          if (servoAngle != SERVO_STANDBY) {
            servoToStandby();
          }
        } else {
          // PAKET VALID (Jalur 1 atau Jalur 2):
          // Jalankan kembali motor untuk meloloskan paket ke wadah tujuan
          if (motorSpeed >= 250) {
            digitalWrite(MOTOR_IN1, HIGH);
          } else {
            analogWrite(MOTOR_IN1, motorSpeed);
          }
          delay(DISCHARGE_MS); // Waktu barang terdorong melewati area sortir

          // ============================================================
          // PENTING (LOGIKA LATCHING SERVO):
          // Servo SENGAJA TIDAK dikembalikan ke standby di sini!
          // Bilah diverter dibiarkan tetap di posisinya (135° atau 90°)
          // agar paket meluncur tuntas sampai jatuh ke wadah samping
          // tanpa tersangkut atau tersenggol bilah servo yang menutup terlalu cepat.
          // Posisi servo akan dipertahankan sampai ada paket berikutnya yang
          // memerlukan jalur/sudut berbeda.
          // ============================================================
        }

        // 8. Buka gembok transaksi
        sedangProsesSortir = false;
        waktuSelesaiSortir = millis();
        sendDeviceStatus();
        lastPush = millis();
        Serial.println("=============================================\n");
      }
    }
  }

  // F. Fitur "Log Buat Beban Saja" Secara Otomatis (Hanya aktif saat Mode Konveyor)
  if (!scaleMode) {
    if (currentWeight > 10.0) {
      if (weightStableStart == 0) {
        weightStableStart = millis();
      } else if (millis() - weightStableStart > 2500 && !weightLoggedForObject) {
        weightLoggedForObject = true;
        Serial.println("\n>>> [AUTO LOG BEBAN] Benda terdeteksi di timbangan tanpa scan RFID: " + String(currentWeight, 1) + " g");
        sendLogRecord("BEBAN-ONLY", currentWeight, currentRaw, SERVO_STANDBY, "Beban Saja", "Penimbangan Otomatis");
        sendDeviceStatus();
        lastPush = millis();
      }
    } else if (currentWeight < 5.0) {
      // Reset status saat timbangan kosong kembali
      weightStableStart = 0;
      weightLoggedForObject = false;
    }
  }

  delay(20);
}
