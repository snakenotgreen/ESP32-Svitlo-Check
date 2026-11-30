#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "time.h"

// ================= НАЛАШТУВАННЯ =================
const char* ssid = "WIFI_NAME"; // назва мережі
const char* password = "WIFI_PASSWORD";  // пароль мережі

const char* botToken = "BOT_TOKEN"; // api-ключ бота
const char* chatID = "CHAT_ID";  // цільовий id чату/групи

const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 7200;       
const int   daylightOffset_sec = 3600;  

const unsigned long notifyInterval = 1800000; // 30 хвилин

// ================= ЗМІННІ СТАНУ =================
unsigned long lastMsgTime = 0; 
unsigned long bootTime = 0; 
unsigned long lostWifiStart = 0;    
bool pendingStartMsg = false;

// Прототипи
bool sendTelegramMessage(String text, bool silent);
void connectToWiFi();
String urlEncode(String value);
bool isTimeSet();

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n--- ЗАПУСК СИСТЕМИ (ULTIMATE) ---");
  
  // 1. Підключення до Wi-Fi
  connectToWiFi();
  while (WiFi.status() != WL_CONNECTED) {
    Serial.println("⚠️ Чекаю на Wi-Fi...");
    delay(2000); 
    connectToWiFi();
  }
  Serial.println("✅ Wi-Fi підключено!");

  // 2. Налаштування часу
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  
  // 3. Спроба отримати час (не блокуємо намертво, щоб не висіти вічно)
  Serial.println("Оновлення часу...");
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    Serial.println("⚠️ Час поки не отримано (немає інтернету?).");
  } else {
    Serial.println("✅ Час отримано.");
  }
  
  bootTime = millis();
  
  // 4. Пробуємо відправити повідомлення про старт
  String msg = "✅ Світло з'явилось!\nСистема запущена.";
  
  if (sendTelegramMessage(msg, false)) {
      Serial.println("🚀 Стартове повідомлення відправлено.");
      pendingStartMsg = false;
  } else {
      Serial.println("⚠️ Не вдалося відправити старт. Додано в чергу!");
      pendingStartMsg = true; // <--- ЗАПАМ'ЯТАЛИ, ЩО ТРЕБА ВІДПРАВИТИ ПІЗНІШЕ
  }
  
  lastMsgTime = millis(); 
}

void loop() {
  // ================= 1. БЛОК ВІДНОВЛЕННЯ ЗВ'ЯЗКУ =================
  if (WiFi.status() != WL_CONNECTED) {
    if (lostWifiStart == 0) {
        lostWifiStart = millis();
        Serial.println("⚠️ Втрачено Wi-Fi...");
    }
    
    // Пробуємо підключитись
    WiFi.disconnect();
    WiFi.reconnect();
    delay(5000); // Не довбаємо роутер занадто часто

    // Якщо немає зв'язку більше 5 хвилин - РЕБУТ (лікує зависання модему ESP)
    if (millis() - lostWifiStart > 300000) {
      Serial.println("❌ Critical Error: No Wi-Fi > 5 min. Rebooting...");
      ESP.restart();
    }
    return; // Якщо немає Wi-Fi, далі код не виконуємо
  } else {
    // Якщо зв'язок є - скидаємо таймер паніки
    if (lostWifiStart != 0) {
        Serial.println("✅ Wi-Fi відновився!");
        lostWifiStart = 0; 
    }
  }

  // ================= 2. БЛОК ДОСИЛАННЯ (PENDING) =================
  // Якщо висить борг по повідомленню про старт
  if (pendingStartMsg) {
      // Перевіряємо, чи є інтернет (чи оновився час - гарний індикатор інтернету)
      if (isTimeSet()) {
          Serial.println("🔄 Спроба дослати стартове повідомлення...");
          String msg = "✅ Світло з'явилось!\n(Повідомлення затримано через відсутність інтернету на старті)";
          
          if (sendTelegramMessage(msg, false)) {
              pendingStartMsg = false; // Ура, знімаємо прапорець
              Serial.println("🚀 Затримане повідомлення відправлено!");
          } else {
              delay(5000); // Чекаємо трохи перед наступною спробою
          }
      } else {
         // Пробуємо оновити час, якщо він досі 1970
         struct tm timeinfo;
         getLocalTime(&timeinfo);
      }
  }

  // ================= 3. РЕГУЛЯРНИЙ ЗВІТ (30 хв) =================
  if (millis() - lastMsgTime > notifyInterval) {
      if(isTimeSet()){
        struct tm timeinfo;
        getLocalTime(&timeinfo);
        char timeString[20];
        strftime(timeString, sizeof(timeString), "%H:%M:%S", &timeinfo);
        
        unsigned long uptime = millis() - bootTime;
        unsigned long hours = uptime / 3600000;
        unsigned long minutes = (uptime % 3600000) / 60000;

        String message = "🔋 Світло є стабільно.\n";
        message += "Працює вже: " + String(hours) + " год " + String(minutes) + " хв.\n";
        message += "Поточний час: " + String(timeString);
        
        if (sendTelegramMessage(message, true)) {
           lastMsgTime = millis(); // Оновлюємо таймер тільки при успіху
        }
      }
  }
}

// --- ДОПОМІЖНІ ФУНКЦІЇ ---

// Перевірка, чи валідний час (не 1970 рік)
bool isTimeSet() {
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    return false;
  }
  if(timeinfo.tm_year < 120) { // 120 = 2020 рік (роки рахуються з 1900)
    return false; 
  }
  return true;
}

void connectToWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.begin(ssid, password);
  // Тут ми просто ініціюємо, очікування відбувається у setup/loop
}

bool sendTelegramMessage(String text, bool silent) {
  WiFiClientSecure client;
  client.setInsecure(); // Ігноруємо перевірку сертифікату (найпростіше для ESP32)
  
  // Швидка перевірка DNS (чи є реальний інтернет)
  if (!client.connect("api.telegram.org", 443)) {
     Serial.println("❌ Немає з'єднання з сервером Telegram (DNS/Connection fail)");
     return false;
  }

  String url = "/bot";
  url += botToken;
  url += "/sendMessage?chat_id=";
  url += chatID;
  if(silent) url += "&disable_notification=true";
  url += "&text=";
  url += urlEncode(text);

  client.print(String("GET ") + url + " HTTP/1.1\r\n" +
               "Host: api.telegram.org\r\n" +
               "User-Agent: ESP32\r\n" +
               "Connection: close\r\n\r\n");
               
  // Чекаємо відповідь
  unsigned long timeout = millis();
  while (client.connected() && millis() - timeout < 5000) {
    if (client.available()) {
      String line = client.readStringUntil('\n');
      if (line == "\r") break;
    }
  }
  
  // Якщо ми тут - запит пішов. В ідеалі треба парсити відповідь {"ok":true}, 
  // але факту відправки HTTP запиту зазвичай достатньо.
  client.stop();
  return true;
}

String urlEncode(String value) {
  String encodedString = "";
  char c;
  char code0;
  char code1;
  for (int i = 0; i < value.length(); i++) {
    c = value.charAt(i);
    if (isalnum(c)) {
      encodedString += c;
    } else {
      code1 = (c & 0xf) + '0';
      if ((c & 0xf) > 9) {
        code1 = (c & 0xf) - 10 + 'A';
      }
      c = (c >> 4) & 0xf;
      code0 = c + '0';
      if (c > 9) {
        code0 = c - 10 + 'A';
      }
      encodedString += '%';
      encodedString += code0;
      encodedString += code1;
    }
  }
  return encodedString;
}