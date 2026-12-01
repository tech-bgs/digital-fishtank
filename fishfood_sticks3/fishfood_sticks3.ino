// 물고기 먹이통 — M5StickS3
// 어항 위에서 스틱을 탁 털면(또는 앞면 버튼) ESP-NOW로 "FISHFOOD"를 보내서 어항에 먹이가 쏟아진다.
// 거리 조건 없이 털면 무조건 먹이. 공유기·맥 없이 보드끼리 직접 통신.
// 화면은 레퍼런스 먹이 카드처럼 흰 바탕 라벨만 보여준다.

#include <M5Unified.h>
#include <WiFi.h>
#include <esp_now.h>

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// 털기 감지: 순간 가속도(g)가 SHAKE_G를 넘거나, 손목을 휙 꺾는 회전 속도(도/초)가 FLICK_DPS를 넘으면 "털었다"
// 너무 예민하면 값을 올리고, 둔하면 내린다. 털 때마다 시리얼에 실제 값이 찍힌다
// 2026-11-29 실제로 털어 본 기록: 털 때 1.4~2.0g, 손목 꺾을 때 200도/초 안팎 → 그보다 살짝 낮게
#define SHAKE_G 1.3f
#define FLICK_DPS 150.0f
#define COOLDOWN_MS 400
#define SEND_COPIES 3  // 무선은 가끔 유실되므로 같은 신호를 3번 보냄 (어항은 첫 번째만 받음)
uint8_t seq = 0;
uint32_t sentCount = 0;
// 방향이 확 바뀌는 것도 털기로 봄: 직전 자세(천천히 따라가는 평균)와 이만큼(g) 달라지면 털기
#define TURN_G 0.6f

static void drawLabel(int dx, int dy) {
  auto &d = M5.Display;
  int w = d.width(), h = d.height();
  d.startWrite();
  d.fillScreen(TFT_WHITE);
  d.setTextColor(TFT_BLACK, TFT_WHITE);
  d.setTextDatum(middle_center);
  // 바깥 테두리
  d.drawRoundRect(4 + dx, 4 + dy, w - 8, h - 8, 10, TFT_BLACK);
  // FISH / FOOD
  d.setFont(&fonts::FreeSansBold18pt7b);
  d.drawString("FISH", w / 2 + dx, h * 0.20f + dy);
  d.drawString("FOOD", w / 2 + dx, h * 0.36f + dy);
  // 가운데 물고기 그림 (선으로)
  int cx = w / 2 + dx, cy = (int)(h * 0.56f) + dy;
  d.drawRoundRect(cx - 46, cy - 16, 92, 32, 16, TFT_BLACK);
  d.drawEllipse(cx + 4, cy, 18, 8, TFT_BLACK);
  d.drawLine(cx - 14, cy, cx - 26, cy - 8, TFT_BLACK);
  d.drawLine(cx - 26, cy - 8, cx - 26, cy + 8, TFT_BLACK);
  d.drawLine(cx - 26, cy + 8, cx - 14, cy, TFT_BLACK);
  for (int i = 0; i < 3; i++) d.drawArc(cx + 4 + i * 6, cy, 6, 5, 120, 240, TFT_BLACK);
  d.fillCircle(cx + 15, cy - 2, 2, TFT_BLACK);
  // FLAKES
  d.setFont(&fonts::FreeSans9pt7b);
  d.drawString("FLAKES", w / 2 + dx, h * 0.80f + dy);
  // 오른쪽 아래 구석: 지금까지 먹이를 보낸 횟수 (털 때마다 올라가는지 확인용)
  extern uint32_t sentCount;
  d.setFont(&fonts::Font0);
  d.setTextDatum(bottom_right);
  d.drawString(String(sentCount), w - 10, h - 9);
  d.endWrite();
}

static void sendFood(float strength) {
  uint8_t msg[10];
  memcpy(msg, "FISHFOOD", 8);
  msg[8] = (uint8_t)fminf(255, strength * 40);  // 세게 털수록 큰 값 (나중에 먹이 양에 쓸 수 있음)
  msg[9] = ++seq;                               // 같은 털기인지 어항이 알아보는 번호
  sentCount++;
  int ok = 0;
  for (int i = 0; i < SEND_COPIES; i++) {
    if (esp_now_send(BROADCAST, msg, sizeof(msg)) == ESP_OK) ok++;
    delay(20);
  }
  Serial.printf("[먹이통] 보냄 %d/%d (번호 %d)\n", ok, SEND_COPIES, seq);
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // 맥이 기록을 안 읽어도 기다리지 않고 버림 (기다리면 멈춤)
  M5.Display.setRotation(0);  // 세로 카드
  M5.Display.setBrightness(160);
  drawLabel(0, 0);

  WiFi.mode(WIFI_STA);
  if (esp_now_init() == ESP_OK) {
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BROADCAST, 6);
    peer.channel = 0;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.println("먹이통 준비 끝. 어항 위에서 탁 털거나 앞 버튼을 누르세요.");
  } else {
    Serial.println("ESP-NOW 시작 실패");
  }
}

void loop() {
  static uint32_t lastSend = 0;
  M5.update();

  float ax = 0, ay = 0, az = 0, g = 0, gx = 0, gy = 0, gz = 0, rot = 0;
  bool okA = M5.Imu.getAccel(&ax, &ay, &az), okG = M5.Imu.getGyro(&gx, &gy, &gz);
  if (okA) g = sqrtf(ax * ax + ay * ay + az * az);
  if (okG) rot = sqrtf(gx * gx + gy * gy + gz * gz);

  // 센서 읽기가 계속 실패하거나 값이 0으로 굳으면 센서를 다시 켬
  static int badReads = 0;
  if (!okA || g < 0.05f) badReads++; else badReads = 0;
  if (badReads > 50) { Serial.println("[센서] 값이 안 들어와서 다시 켬"); M5.Imu.begin(); badReads = 0; }

  // 자세 변화: 천천히 따라가는 평균 자세와 지금 자세의 차이
  static float bx = 0, by = 0, bz = 1;
  static bool baseReady = false;
  float turn = 0;
  if (okA && !baseReady && g > 0.5f) { bx = ax; by = ay; bz = az; baseReady = true; }  // 켜질 때 자세를 기준으로
  if (okA && baseReady) {
    turn = sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
    bx += (ax - bx) * 0.08f; by += (ay - by) * 0.08f; bz += (az - bz) * 0.08f;
  }

  bool shake = g > SHAKE_G || rot > FLICK_DPS || turn > TURN_G;
  static uint32_t lastLog = 0, lastHeartbeat = 0;
  static float peakG = 0, peakRot = 0, peakTurn = 0;
  peakG = fmaxf(peakG, g); peakRot = fmaxf(peakRot, rot); peakTurn = fmaxf(peakTurn, turn);
  if ((g > 1.2f || rot > 120 || turn > 0.4f) && millis() - lastLog > 150) {  // 기준 맞추기용 기록
    Serial.printf("[털기] 가속 %.2fg 회전 %.0f도/초 자세변화 %.2fg%s\n", g, rot, turn, shake ? " → 감지" : "");
    lastLog = millis();
  }
  if (millis() - lastHeartbeat > 2000) {  // 2초마다 센서가 살아 있는지 (그 2초 동안 최고값)
    Serial.printf("[센서] 최고 가속 %.2fg 회전 %.0f도/초 자세변화 %.2fg 보낸 횟수 %u %s\n", peakG, peakRot, peakTurn, sentCount,
                  okA ? "" : "(읽기 실패)");
    peakG = peakRot = peakTurn = 0;
    lastHeartbeat = millis();
  }
  bool button = M5.BtnA.wasPressed();
  if (Serial.available() && Serial.read() == 'f') button = true;  // 맥에서 시험할 때

  if ((shake || button) && millis() - lastSend > COOLDOWN_MS) {
    lastSend = millis();
    sendFood(shake ? fmaxf(g, rot / 200) : 1.0f);
    // 라벨이 살짝 흔들리는 반응만 (글씨나 가짜 알갱이는 넣지 않음)
    for (int i = 0; i < 4; i++) { drawLabel((i % 2) ? 3 : -3, 0); delay(40); }
    drawLabel(0, 0);
  }
  delay(10);
}
