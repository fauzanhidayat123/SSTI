#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"

// ==========================================
// KONFIGURASI WIFI & TELEGRAM
// ==========================================
const char* ssid = "Penyu";
const char* password = "qwertyuiop";
#define BOTtoken "8972274680:AAE0GyqYVSgHUPSXTcRVbEE3jQtEk4y84a4"  // Dari @BotFather
#define CHAT_ID "6800796906"              // Dari @myidbot atau @RawDataBot
       // Dari @myidbot atau @RawDataBot

// ==========================================
// KONFIGURASI PIN
// ==========================================
#define DHTPIN 15           
#define ONE_WIRE_BUS 4      
#define HEATER_PIN 13       
#define FAN_PIN 27          
#define SAKLAR_PIN 26       

// ==========================================
// PARAMETER KONTROL INKUBATOR
// ==========================================
const float SUHU_BETINA = 31.5; 
const float SUHU_JANTAN = 28.0; 
const float AMBANG_KELEMBAPAN = 85.0; 
const float TOLERANSI = 0.5; 

float targetSuhu; 
char modeSaatIni = 'X'; 
float suhuReal = 0.0;
static float kelembapanStabil = 70.0; 

// Variabel untuk menyimpan status terakhir alat (mencegah spam notif)
bool terakhirHeater = HIGH; 
bool terakhirKipas = HIGH;  

// Timer Non-Blocking
unsigned long waktuSebelumnyaSensor = 0;
const long jedaSensor = 2000; 

unsigned long waktuSebelumnyaTelegram = 0;
const long jedaTelegram = 5000; 

unsigned long waktuSebelumnyaSaklar = 0;
const long jedaSaklar = 200; // Cek saklar tiap 200ms untuk memfilter noise/flicker listrik

// Inisialisasi Library
DHT dht(DHTPIN, DHT22);
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
LiquidCrystal_I2C lcd(0x27, 16, 2);

WiFiClientSecure client;
UniversalTelegramBot bot(BOTtoken, client);

// Fungsi Menangani Pesan Masuk dari Telegram
void handleNewMessages(int numNewMessages) {
  for (int i = 0; i < numNewMessages; i++) {
    String chat_id = String(bot.messages[i].chat_id);

    if (chat_id != CHAT_ID) {
      bot.sendMessage(chat_id, "Akses Ditolak!", "");
      continue;
    }
    
    String text = bot.messages[i].text;
    String from_name = bot.messages[i].from_name;

    if (text == "/start") {
      String welcome = "Halo *" + from_name + "*,\n";
      welcome += "Selamat datang di *Bot IoT Inkubator Penyu*.\n";
      welcome += "Sistem ini memantau kondisi boks secara real-time.\n\n";
      welcome += "Ketik perintah berikut:\n";
      welcome += "👉 /status : Mengambil data telemetri aktual alat.";
      bot.sendMessage(chat_id, welcome, "Markdown");
    }

    if (text == "/status") {
      String statusMsg = "📝 *LAPORAN DATA INKUBATOR ACTUATOR*\n";
      statusMsg += "=========================\n\n";
      statusMsg += "🌡️ Suhu Aktual : " + String(suhuReal, 1) + " °C\n";
      statusMsg += "💧 Kelembapan  : " + String((int)kelembapanStabil) + " %\n";
      statusMsg += "⚙️ Mode Sistem : " + String(modeSaatIni == 'J' ? "🔊 JANTAN" : "🔊 BETINA") + "\n";
      statusMsg += "🎯 Target Suhu : " + String(targetSuhu, 1) + " °C\n\n";
      statusMsg += "🛡️ *STATUS PERANGKAT LOGIK*\n";
      statusMsg += "▪️ Pemanas (Heater) : " + String(digitalRead(HEATER_PIN) == LOW ? "AKTIF 🔥" : "MATI ❌") + "\n";
      statusMsg += "▪️ Kipas (Fan)     : " + String(digitalRead(FAN_PIN) == LOW ? "AKTIF 🌀" : "MATI ❌") + "\n";
      
      bot.sendMessage(chat_id, statusMsg, "Markdown");
    }
  }
}

void setup() {
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); 
  Serial.begin(115200); 
  
  pinMode(HEATER_PIN, OUTPUT);
  pinMode(FAN_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, HIGH); 
  digitalWrite(FAN_PIN, HIGH); 
  pinMode(SAKLAR_PIN, INPUT_PULLUP);

  dht.begin();
  sensors.begin();
  lcd.init();
  lcd.backlight();

  // Koneksi WiFi
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi ");
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  client.setInsecure(); 

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  
  lcd.clear();
  lcd.print("WiFi Connected!");
  bot.sendMessage(CHAT_ID, "🟢 *SISTEM MONITORING INKUBATOR PENYU*\nStatus: Aktif & Terhubung ke Jaringan.", "Markdown");

  delay(1500);
  lcd.clear();
}

void loop() {
  unsigned long waktuSekarang = millis();

  // --- KONTROL SELEKSI MODE (DENGAN FILTER NOISE DEBOUNCE) ---
  if (waktuSekarang - waktuSebelumnyaSaklar >= jedaSaklar) {
    waktuSebelumnyaSaklar = waktuSekarang; // Update timer internal saklar

    bool bacaSaklar = digitalRead(SAKLAR_PIN);
    char modeTerdeteksi = (bacaSaklar == LOW) ? 'B' : 'J';

    // Jika perubahan status lolos dari filter penangkal noise
    if (modeTerdeteksi != modeSaatIni) {
      char modeSebelumnya = modeSaatIni; 
      modeSaatIni = modeTerdeteksi;
      targetSuhu = (modeSaatIni == 'B') ? SUHU_BETINA : SUHU_JANTAN;
      
      // Update LCD baris bawah
      lcd.setCursor(0, 1);
      lcd.print(modeSaatIni == 'J' ? "M:JANTAN " : "M:BETINA ");
      lcd.print(digitalRead(HEATER_PIN) == LOW ? "H:ON " : "H:OFF");
      lcd.print(digitalRead(FAN_PIN) == LOW ? " F:ON" : " F:OFF");
      
      Serial.print("🔄 Mode dipastikan stabil beralih ke: ");
      Serial.println(modeSaatIni == 'J' ? "JANTAN" : "BETINA");

      // Kirim Notifikasi Telegram ke HP
      if (modeSebelumnya != 'X') {
        String notifMode = "🚨 *NOTIFIKASI SAKLAR MODE*\n";
        notifMode += "⚙️ Mode sistem berhasil diubah ke: *" + String(modeSaatIni == 'J' ? "JANTAN 🔊" : "BETINA 🔊") + "*\n";
        notifMode += "🎯 Target suhu disesuaikan ke: *" + String(targetSuhu, 1) + " °C*";
        bot.sendMessage(CHAT_ID, notifMode, "Markdown");
      }
    }
  }

  // --- TASK 1: BACA SENSOR & KONTROL RELAY (Setiap 2 Detik) ---
  if (waktuSekarang - waktuSebelumnyaSensor >= jedaSensor) {
    waktuSebelumnyaSensor = waktuSekarang; 

    sensors.requestTemperatures(); 
    suhuReal = sensors.getTempCByIndex(0);
    float humAsli = dht.readHumidity(); 

    if (suhuReal == -127.00) suhuReal = 0; 

    if (!isnan(humAsli) && humAsli > 0.0 && humAsli <= 100.0) {
      kelembapanStabil = humAsli; 
    }

    // Kontrol Heater
    if (suhuReal < (targetSuhu - TOLERANSI)) {
      digitalWrite(HEATER_PIN, LOW);  
    } else if (suhuReal > targetSuhu) {
      digitalWrite(HEATER_PIN, HIGH); 
    }

    // Kontrol Kipas
    if (suhuReal > (targetSuhu + TOLERANSI) || kelembapanStabil > AMBANG_KELEMBAPAN) {
      digitalWrite(FAN_PIN, LOW);   
    } else if (suhuReal <= targetSuhu) {
      digitalWrite(FAN_PIN, HIGH);  
    }

    // --- LOGIKA PUSH NOTIFICATION OTOMATIS ACTUATOR ---
    bool statusHeaterSekarang = digitalRead(HEATER_PIN);
    bool statusKipasSekarang = digitalRead(FAN_PIN);

    if (statusHeaterSekarang != terakhirHeater) {
      String notifHeater = "🚨 *NOTIFIKASI OTOMATIS INKUBATOR*\n";
      notifHeater += "🔥 Pemanas (Heater) beralih ke status: *" + String(statusHeaterSekarang == LOW ? "NYALA (ON)" : "MATI (OFF)") + "*\n";
      notifHeater += "🌡️ Suhu Terbaca: " + String(suhuReal, 1) + " °C";
      bot.sendMessage(CHAT_ID, notifHeater, "Markdown");
      terakhirHeater = statusHeaterSekarang; 
    }

    if (statusKipasSekarang != terakhirKipas) {
      String notifKipas = "🚨 *NOTIFIKASI OTOMATIS INKUBATOR*\n";
      notifKipas += "🌀 Kipas (Fan) beralih ke status: *" + String(statusKipasSekarang == LOW ? "NYALA (ON)" : "MATI (OFF)") + "*\n";
      notifKipas += "🌡️ Suhu: " + String(suhuReal, 1) + " °C | 💧 Kelembapan: " + String((int)kelembapanStabil) + "%";
      bot.sendMessage(CHAT_ID, notifKipas, "Markdown");
      terakhirKipas = statusKipasSekarang; 
    }

    // Refresh Nilai Atas LCD
    lcd.setCursor(0, 0);
    lcd.print("T:"); lcd.print(suhuReal, 1); lcd.print("C H:"); 
    lcd.print((int)kelembapanStabil); lcd.print("%   "); 
    
    // Refresh Nilai Bawah LCD
    lcd.setCursor(0, 1);
    lcd.print(modeSaatIni == 'J' ? "M:JANTAN " : "M:BETINA ");
    lcd.print(digitalRead(HEATER_PIN) == LOW ? "H:ON " : "H:OFF");
    lcd.print(digitalRead(FAN_PIN) == LOW ? " F:ON" : " F:OFF");
  }

  // --- TASK 2: CEK PESAN TELEGRAM (Setiap 5 Detik) ---
  if (waktuSekarang - waktuSebelumnyaTelegram >= jedaTelegram) {
    waktuSebelumnyaTelegram = waktuSekarang;
    int numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    while(numNewMessages) {
      handleNewMessages(numNewMessages);
      numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    }
  }
}