// 물고기 먹이통 — ideaspark ESP32 (0.96" 노랑/파랑 OLED)
// 어항 위에서 BOOT 버튼을 누르면 ESP-NOW로 "FISHFOOD"를 보내서 어항에 먹이가 떨어진다.
// 공유기나 맥 없이 보드끼리 직접 통신한다. 전원은 USB(보조배터리도 됨).
//
// 화면 위쪽 노란 띠에는 제목, 아래 파란 영역에는 물고기와 안내를 띄운다.
// 되돌리기: 방구석테크랩/보드백업/아이디어스파크/되돌리기_안내.md

#include <Wire.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <esp_now.h>

#define BOOT_BTN 0

// 아이디어스파크 보드마다 화면 연결 핀이 달라서, 켤 때 차례로 찾아본다 (SDA, SCL)
static const int PIN_CANDIDATES[][2] = {{21, 22}, {5, 4}, {4, 15}, {4, 5}};
U8G2 *oled = nullptr;

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const char MSG[] = "FISHFOOD";

static bool findOled(int &sda, int &scl) {
  for (auto &p : PIN_CANDIDATES) {
    Wire.begin(p[0], p[1]);
    Wire.beginTransmission(0x3C);
    bool ok = Wire.endTransmission() == 0;
    Wire.end();
    if (ok) { sda = p[0]; scl = p[1]; return true; }
  }
  return false;
}

static void drawIdle(int frame) {
  oled->clearBuffer();
  // 노란 띠 (위 16줄)
  oled->setFont(u8g2_font_helvB12_tr);
  const char *title = "FISH FOOD";
  oled->drawStr((128 - oled->getStrWidth(title)) / 2, 13, title);
  // 파란 영역
  oled->setFont(u8g2_font_6x12_tr);
  int sway = (frame / 6) % 2;
  oled->drawStr(18 + sway, 32, "><(((o>");
  oled->drawStr(74, 32, "FLAKES");
  oled->setFont(u8g2_font_unifont_t_korean2);
  oled->drawUTF8(4, 58, "버튼 누르면 먹이!");
  oled->sendBuffer();
}

static void drawPouring(int step) {
  oled->clearBuffer();
  oled->setFont(u8g2_font_helvB12_tr);
  const char *title = "FISH FOOD";
  oled->drawStr((128 - oled->getStrWidth(title)) / 2, 13, title);
  // 떨어지는 먹이 알갱이
  for (int i = 0; i < 7; i++) {
    int x = 20 + i * 14 + ((i * 7 + step * 3) % 5);
    int y = 18 + ((step * 4 + i * 9) % 28);
    oled->drawDisc(x, y, 1 + (i % 2));
  }
  oled->setFont(u8g2_font_unifont_t_korean2);
  oled->drawUTF8(20, 62, step < 12 ? "먹이 주는 중..." : "냠냠 맛있게!");
  oled->sendBuffer();
}

static bool sendFood() {
  esp_err_t r = esp_now_send(BROADCAST, (const uint8_t *)MSG, 8);
  Serial.println(r == ESP_OK ? "[먹이통] 보냄" : "[먹이통] 보내기 실패");
  return r == ESP_OK;
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN, INPUT_PULLUP);

  int sda = -1, scl = -1;
  if (findOled(sda, scl)) {
    oled = new U8G2_SSD1306_128X64_NONAME_F_HW_I2C(U8G2_R0, U8X8_PIN_NONE, scl, sda);
    oled->begin();
    oled->enableUTF8Print();
    Serial.printf("화면 찾음: SDA %d, SCL %d\n", sda, scl);
  } else {
    Serial.println("화면을 못 찾았어요 (그래도 버튼으로 먹이는 보낼 수 있어요)");
  }

  WiFi.mode(WIFI_STA);
  if (esp_now_init() == ESP_OK) {
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BROADCAST, 6);
    peer.channel = 0;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.println("먹이통 준비 끝. BOOT 버튼을 누르면 어항에 먹이를 보내요.");
  } else {
    Serial.println("ESP-NOW 시작 실패");
  }
}

void loop() {
  static int frame = 0;
  static bool prev = true;
  static uint32_t lastPress = 0;
  static int pourStep = -1;

  bool btn = digitalRead(BOOT_BTN);
  bool pressed = (!btn && prev && millis() - lastPress > 600);
  prev = btn;
  if (Serial.available() && Serial.read() == 'f') pressed = true;  // 맥에서 시험할 때

  if (pressed && pourStep < 0) {
    lastPress = millis();
    sendFood();
    pourStep = 0;
  }

  if (oled) {
    if (pourStep >= 0) {
      drawPouring(pourStep);
      if (++pourStep > 20) pourStep = -1;
    } else {
      drawIdle(frame);
    }
  } else if (pourStep >= 0 && ++pourStep > 20) {
    pourStep = -1;
  }
  frame++;
  delay(60);
}
