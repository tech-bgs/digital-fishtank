// 물고기 어항 v5 (귀여운 물고기, 입 뻐끔) — v4 일러스트 베타는 보관/fishtank_amoled_v4_베타.ino
// 물고기 어항 v4 (일러스트) — Waveshare ESP32-S3-Touch-AMOLED-1.64 (희동이 보드) + 크리스탈 큐브
// 디자인: 사용자가 준 열대어 어항 일러스트(물고기 어항/Snipaste_2026-11-29_18-52-35.png)를 큐브용으로 옮김
//   - 큐브는 까만 부분만 투명하게 보이므로 물·유리 배경은 빼고 물고기와 장식만 그림
//   - 주인공: 파란 베타 (먹이를 먹고 배고파하는 다마고치)
//   - 배경 물고기: 노란 탱, 줄무늬 엔젤피시, 빨간 구피 (헤엄만 침)
//   - 바닥: 모래, 산호, 바위, 불가사리, 조개, 파란 자갈, 흔들리는 수초
// 움직임(v3에서 가져옴): 평소엔 아래쪽에서 놀다가 먹이가 위에서 떨어지면 확 올라와 먹고, 다 먹으면 천천히 내려감
// 이전 글자 물고기 버전: 물고기 어항/보관/fishtank_amoled_v3_글자물고기.ino
//
// 먹이: 먹이통(M5StickS3)을 털기 / BOOT 버튼 / 시리얼 f (h 배부르게, s 굶기기, x 시간 720배, d 상태 기록,
//   o 과식 점수 +25, n 과식 점수 0, z 밤 모드 바꾸기, T<시각> 시간 맞추기, a/g 기울기 축·방향 바꾸기)
// 되돌리기: 희동이/보드백업/되돌리기_안내.md

#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include "fishtank_types.h"
#include "fish_sprites.h"  // 귀여운 물고기 그림 27장 (tools/make_fish_sprites.py로 만듦)
#include <Wire.h>

// ---- 톡톡 감지: 보드의 기울기 센서 QMI8658 (모니펫 펌웨어와 같은 I2C 핀·주소) ----
#define IMU_SDA 47
#define IMU_SCL 48
#define QMI_ADDR 0x6B
#define TAP_G 0.30f  // 평소 자세와 이만큼(g) 순간적으로 달라지면 "톡"으로 봄. 둔하면 낮추고, 예민하면 올림
volatile bool tapFlag = false;
volatile float tapPeak = 0;
volatile bool imuReady = false;
volatile float gX = 0, gY = 0, gZ = 1;  // 천천히 따라가는 중력 방향 (기울기 계산용)
// 기울기: 장면의 가로축이 센서의 어느 축인지(0=x, 1=y)와 방향. 큐브에 올리고 기울여 보며 시리얼 a/g로 맞춤 (보드에 저장)
int tiltAxis = 1, tiltSign = 1;

static bool qmiWrite(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(QMI_ADDR);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}
// 화면 그리기와 따로 다른 코어에서 초당 250번 읽어야 짧은 "톡"을 놓치지 않음
static void imuTask(void *) {
  Wire.begin(IMU_SDA, IMU_SCL, 400000);
  Wire.beginTransmission(QMI_ADDR);
  Wire.write(0x00);
  uint8_t who = 0;
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom(QMI_ADDR, 1) == 1) who = Wire.read();
  bool ok = who == 0x05 && qmiWrite(0x08, 0x00) && qmiWrite(0x02, 0x40) && qmiWrite(0x03, 0x15) && qmiWrite(0x06, 0x00) &&
            qmiWrite(0x08, 0x01);  // 자동 주소 증가, 가속도 ±4g·약 250Hz, 거르기 없음, 가속도만 켬
  imuReady = ok;
  if (!ok) { vTaskDelete(nullptr); return; }
  float bx = 0, by = 0, bz = 0;
  bool init = false;
  uint32_t lastTap = 0;
  for (;;) {
    Wire.beginTransmission(QMI_ADDR);
    Wire.write(0x35);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(QMI_ADDR, 6) == 6) {
      int16_t rx = Wire.read() | (Wire.read() << 8), ry = Wire.read() | (Wire.read() << 8), rz = Wire.read() | (Wire.read() << 8);
      float ax = rx / 8192.0f, ay = ry / 8192.0f, az = rz / 8192.0f;
      if (!init) { bx = ax; by = ay; bz = az; init = true; }
      float j = sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
      bx += (ax - bx) * 0.05f; by += (ay - by) * 0.05f; bz += (az - bz) * 0.05f;
      gX = bx; gY = by; gZ = bz;
      if (j > TAP_G && millis() - lastTap > 800) { tapPeak = j; tapFlag = true; lastTap = millis(); }
    }
    vTaskDelay(pdMS_TO_TICKS(4));
  }
}

// ---- 보드 핀 (모니펫 펌웨어 board_amoled_1_64.c와 같음) ----
#define LCD_CS 46
#define LCD_SCK 10
#define LCD_D0 11
#define LCD_D1 12
#define LCD_D2 13
#define LCD_D3 14
#define LCD_RST 21
#define PANEL_W 280
#define PANEL_H 456
#define PANEL_X_OFFSET 20
#define BOOT_BTN 0

// ---- 어항 설정 ----
#define CUBE_MIRROR 1   // 큐브에 올리면 1, 큐브 없이 볼 때 0
#define ROTATE_180 0    // 화면이 위아래 거꾸로 보이면 1
// 먹이통 거리 조건은 없앰: 털면 무조건 먹이 (2026-11-29 사용자 요청)

static const int W = 456, H = 280;
static const int SAND_Y = H - 20;          // 모래 윗면
static const int FLOOR_Y = SAND_Y - 2;     // 먹이가 가라앉아 멈추는 높이
static const float MS = 1.15f;             // 베타 크기 (꼬리 끝~입 약 130px ≈ 0.46H)
#define MOUTH (SPR_CX - SPR_MOUTH[fatLevel()][0])  // 몸 중심에서 입까지 (살찌면 같이 커짐)
#define MARGIN 80.0f                             // 화면 끝에서 몸 중심까지 최소 거리 (그림 폭의 절반 남짓)
static const float SP_IDLE = 0.09f * H;    // 평소 아래쪽에서 느긋하게
static const float SP_DART = 0.20f * H;    // 평소에 가끔 옆으로 휙
static const float SP_FEED = 0.22f * H;    // 먹이 먹으면서 이리저리
static const float SP_BURST = 0.38f * H;   // 먹이를 보고 아래에서 확 치고 올라올 때
static const float SP_SINK = 0.05f * H;    // 다 먹고 다시 아래로 천천히

Arduino_DataBus *bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCK, LCD_D0, LCD_D1, LCD_D2, LCD_D3);
Arduino_CO5300 *panel = new Arduino_CO5300(bus, LCD_RST, 0, PANEL_W, PANEL_H, PANEL_X_OFFSET, 0, PANEL_X_OFFSET, 0);
Arduino_Canvas *cv = new Arduino_Canvas(PANEL_W, PANEL_H, panel);
Preferences prefs;
uint16_t *bgLayer = nullptr;  // 움직이지 않는 바닥 장식을 미리 그려 둔 화면

// ---------- 도우미 ----------
static float rnd(float a, float b) { return a + (b - a) * (esp_random() / 4294967295.0f); }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static float mixf(float a, float b, float u) { return a + (b - a) * u; }
static uint16_t rgb(float r, float g, float b, float k = 1.0f) {
  uint8_t R = (uint8_t)clampf(r * k, 0, 255), G = (uint8_t)clampf(g * k, 0, 255), B = (uint8_t)clampf(b * k, 0, 255);
  return ((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3);
}
static uint16_t colk(Col c, float k) { return rgb(c.r, c.g, c.b, k); }

// 물고기 몸 좌표(오른쪽을 보는 기준) → 화면 좌표
static Pt xf(const Pose &p, float lx, float ly) {
  float sx = lx * p.s * p.dir, sy = ly * p.s;
  float a = p.tilt * p.dir, c = cosf(a), s = sinf(a);
  return {p.x + sx * c - sy * s, p.y + sx * s + sy * c};
}
// 볼록한 다각형 채우기 (첫 점에서 부채꼴로)
static void fillPoly(const Pose &p, const Pt *pts, int n, uint16_t color) {
  Pt a = xf(p, pts[0].x, pts[0].y);
  Pt b = xf(p, pts[1].x, pts[1].y);
  for (int i = 2; i < n; i++) {
    Pt c = xf(p, pts[i].x, pts[i].y);
    cv->fillTriangle((int)a.x, (int)a.y, (int)b.x, (int)b.y, (int)c.x, (int)c.y, color);
    b = c;
  }
}
// 타원 몸통 (기울어져도 되게 다각형으로)
static void fillOval(const Pose &p, float cx, float cy, float rx, float ry, uint16_t color) {
  Pt pts[18];
  for (int i = 0; i < 18; i++) {
    float a = i * 6.2832f / 18;
    pts[i] = {cx + cosf(a) * rx, cy + sinf(a) * ry};
  }
  fillPoly(p, pts, 18, color);
}
static void lineL(const Pose &p, float x0, float y0, float x1, float y1, uint16_t color) {
  Pt a = xf(p, x0, y0), b = xf(p, x1, y1);
  cv->drawLine((int)a.x, (int)a.y, (int)b.x, (int)b.y, color);
}
static void dotL(const Pose &p, float x, float y, float r, uint16_t color) {
  Pt a = xf(p, x, y);
  cv->fillCircle((int)a.x, (int)a.y, (int)fmaxf(1, r * p.s), color);
}

// ---------- 상태 ----------
const float RATE = 100.0f / (16 * 3600);  // 배부름 감소: 실제 시간 16시간이면 100 → 0
float hunger = 100, speedMul = 1, t = 0;
// 살찌기: 배부른데(95 이상) 먹으면 한 알에 과식 1점. 20점부터 통통, 50점부터 뚱뚱 (최대 100)
// 과식을 안 하면 20분에 1점씩 빠짐 (배고플 땐 두 배). 화면 크기는 점수를 천천히 따라감
float fat = 0, fatShown = 0;
static float fatScale() { return 1.0f + clampf(fatShown, 0, 100) / 100.0f * 0.30f; }  // 50점 1.15배, 100점 1.3배
static int fatLevel() { return fatShown < 25 ? 0 : (fatShown < 65 ? 1 : 2); }  // 그림 단계: 보통, 통통, 뚱뚱
static float fatSlow() { return 1.0f - clampf(fatShown, 0, 100) / 100.0f * 0.35f; }   // 뚱뚱할수록 느리게

struct Fish {
  float x, y, vx, vy, tx, ty, tTimer, bubbleIn, flipHold, bite, burst, swim, blinkIn, blink, dart, dartIn, afterFeed, scare, scareX, gulp;
  int dir; bool hasTarget, feeding;
} fish;
enum { TANG = 0, ANGEL = 1, GUPPY = 2 };
BgFish others[3];
struct Food { float x, y, vx, vy, r, ph, age, rest; bool light, on; };
struct Bubble { float x, y, r, vy, ph, linger; bool on; };
struct Spark { float x, y, vx, vy, life; bool on; };
Food foods[64];
Bubble bubbles[40];
Spark sparks[30];
volatile bool feedRequest = false;
volatile int lastRssi = 0, lastSeq = -1;

static void addBubble(float x, float y, float r, float vy) {
  for (auto &b : bubbles) if (!b.on) { b = {x, y, r, vy, rnd(0, 6), rnd(0.3f, 0.8f), true}; return; }
}
static void addSparks(float x, float y, int n) {
  for (auto &s : sparks) {
    if (n <= 0) break;
    if (s.on) continue;
    float a = rnd(0, 6.283f), v = rnd(20, 45);
    s = {x, y, cosf(a) * v, sinf(a) * v, rnd(0.2f, 0.35f), true};
    n--;
  }
}

// 먹이: 화면 위 바깥에서 두 무리로 10~12알이 쏟아져 들어와, 빠르게 떨어지다 물속에서 느려짐
static void dropFood(float x) {
  float cx[2] = {clampf(x - rnd(25, 55), 30, W - 30), clampf(x + rnd(25, 55), 30, W - 30)};
  int n = (int)rnd(10, 13), made = 0;
  for (; made < n; made++) {
    Food *slot = nullptr;  // 빈자리, 없으면 가장 오래된 먹이 자리를 씀 (몇 번을 털어도 항상 새 먹이)
    for (auto &f : foods) if (!f.on) { slot = &f; break; }
    if (!slot) { slot = &foods[0]; for (auto &f : foods) if (f.age > slot->age) slot = &f; }
    int g = made % 2;
    *slot = {cx[g] + rnd(-16, 16), rnd(-24, -4), rnd(-12, 12), rnd(55, 75), rnd(2.6f, 3.6f), rnd(0, 6), -made * 0.04f, 0,
             (esp_random() & 1) != 0, true};
  }
  fish.burst = 1.0f;
  Serial.printf("[먹이] 뿌림 %d알\n", made);
}
static void saveHunger() { prefs.putFloat("hunger", hunger); prefs.putFloat("fat", fat); }

// ---------- 움직임: 주인공 베타 ----------
static void updateFish(float dt) {
  bool sick = hunger <= 0;
  float mouthX = fish.x + fish.dir * MOUTH, mouthY = fish.y;
  Food *goal = nullptr;
  float best = 1e9;
  bool night = isNight();
  float notice = night ? 1.2f : 0.35f;  // 밤엔 졸려서 늦게 알아챔
  for (auto &f : foods) {
    if (!f.on || f.age < notice || f.y < 2) continue;  // 물에 들어온 걸 보고 0.35초 뒤 알아챔
    float d = hypotf(f.x - mouthX, (f.y - mouthY) * 1.3f);
    if (d < best) { best = d; goal = &f; }
  }
  if (fish.feeding && !goal) { fish.afterFeed = rnd(1.2f, 2.0f); fish.hasTarget = false; }  // 다 먹으면 잠깐 머묾
  fish.feeding = goal != nullptr;
  fish.afterFeed = fmaxf(0, fish.afterFeed - dt);
  fish.burst = fmaxf(0, fish.burst - dt * 0.5f);
  fish.scare = fmaxf(0, fish.scare - dt);

  float tx, ty, sp;
  if (fish.scare > 0) {
    // 톡 치면 깜짝 놀라 반대편으로 쏜살같이 도망 (먹이도 잠깐 무시)
    goal = nullptr;
    tx = fish.scareX; ty = fish.y; sp = 0.55f * H;
  } else if (goal) {
    int wantDir = goal->x >= fish.x ? 1 : -1;
    tx = goal->x - wantDir * (MOUTH - 4);
    ty = goal->y;
    sp = sick ? 0.05f * H : mixf(SP_FEED, SP_BURST, fish.burst);
    if (night) sp *= 0.55f;  // 밤엔 졸린 듯 천천히
  } else {
    // 평소: 아래쪽(0.58~0.78H)에서 느긋하게. 배고프면 더 아래에서 느리게
    float y0 = hunger < 30 ? 0.68f * H : 0.58f * H, y1 = hunger < 30 ? 0.82f * H : 0.78f * H;
    if (sick || night) { y0 = SAND_Y - 26.0f; y1 = SAND_Y - 22.0f; }  // 아프거나 밤이면 바닥에 내려가 있음
    if (night) { fish.dartIn = fmaxf(fish.dartIn, 2); }               // 밤엔 휙 튀어나가지 않음
    fish.tTimer -= dt;
    fish.dartIn -= dt;
    fish.dart = fmaxf(0, fish.dart - dt);
    bool newTarget = !fish.hasTarget || fish.tTimer <= 0 || hypotf(fish.tx - fish.x, fish.ty - fish.y) < 14;
    if (!sick && hunger >= 30 && fish.afterFeed <= 0 && fish.y > y0 - 10 && fish.dartIn <= 0) {
      fish.dart = 0.9f; fish.dartIn = rnd(4, 8); newTarget = true;
    }
    if (newTarget) {
      float lo = MARGIN, hi = W - MARGIN, nx = rnd(lo, hi);
      for (int i = 0; i < 4 && fabsf(nx - fish.x) < 80; i++) nx = rnd(lo, hi);
      if (fish.dart > 0) nx = fish.x < W / 2.0f ? rnd(W * 0.62f, hi) : rnd(lo, W * 0.38f);
      fish.tx = nx; fish.ty = rnd(y0, y1); fish.tTimer = rnd(3, 6); fish.hasTarget = true;
    }
    tx = fish.tx; ty = fish.ty;
    sp = sick ? 3 : (hunger < 30 ? SP_IDLE * 0.6f : (fish.dart > 0 ? SP_DART : SP_IDLE));
    if (night && fish.y > y0 - 10) sp = SP_IDLE * 0.25f;  // 자는 중엔 거의 제자리
    if (fish.afterFeed > 0) { tx = fish.x + fish.dir * 10; ty = fish.y; sp = 0.04f * H; }
    else if (fish.y < y0 - 10 && fish.dart <= 0) sp = SP_SINK;
  }

  float dx = tx - fish.x, dy = ty - fish.y, dl = hypotf(dx, dy);
  if (dl < 0.001f) dl = 1;
  float want = dl < 4 ? 0 : sp * clampf(dl / 30, 0.35f, 1) * fatSlow();
  float k = fminf(1, dt * (fish.scare > 0 ? 8.0f : (goal ? 5.0f : (fish.dart > 0 ? 4.0f : 2.0f))));
  fish.vx += (dx / dl * want - fish.vx) * k;
  fish.vy += (dy / dl * want - fish.vy) * k;
  fish.x = clampf(fish.x + fish.vx * dt, MARGIN, W - MARGIN);
  fish.y = clampf(fish.y + fish.vy * dt, 26, SAND_Y - 20);

  int moving = fish.vx > 3 ? 1 : (fish.vx < -3 ? -1 : 0);
  if (goal) moving = goal->x >= fish.x ? 1 : -1;
  if (moving && moving != fish.dir) {
    fish.flipHold += dt;
    if (fish.flipHold > (goal ? 0.12f : 0.35f)) { fish.dir = moving; fish.flipHold = 0; }
  } else fish.flipHold = 0;

  float speed = hypotf(fish.vx, fish.vy);
  fish.swim += dt * (2.5f + speed * 0.12f);
  fish.bite = fmaxf(0, fish.bite - dt);
  fish.gulp += dt * (fish.feeding ? 1.8f : 0.62f);  // 뻐끔 리듬: 평소 1.6초, 먹이 쫓을 땐 0.55초마다
  fish.blinkIn -= dt;
  if (fish.blinkIn <= 0) { fish.blink = 0.14f; fish.blinkIn = rnd(2.5f, 6); }
  fish.blink = fmaxf(0, fish.blink - dt);

  // 먹기
  mouthX = fish.x + fish.dir * MOUTH;
  for (auto &f : foods) {
    if (!f.on || f.age < 0) continue;
    if (fabsf(f.x - mouthX) < 14 && fabsf(f.y - mouthY) < 13) {
      f.on = false;
      bool wasSick = hunger <= 0;
      if (hunger >= 95) fat = fminf(100, fat + 1);  // 배부른데 또 먹으면 과식
      hunger = fminf(100, hunger + 5);
      fish.bite = 0.22f;
      addSparks(f.x, f.y, 4);
      if (rnd(0, 1) < 0.5f) addBubble(mouthX + rnd(-4, 4), mouthY - 10, rnd(5.0f, 7.0f), rnd(26, 34));  // 두 입에 한 번꼴
      Serial.println(wasSick ? "[냠] 기운을 차리는 중" : "[냠]");
      saveHunger();
    }
  }

  // 물방울: 평소엔 3~5초마다 하나(가끔 두 개), 먹이를 쫓는 동안엔 0.8~1.4초마다 하나
  fish.bubbleIn -= dt;
  if (fish.bubbleIn <= 0 && !sick) {
    float bx = mouthX + fish.dir * 4, by = mouthY - 10;
    if (fish.feeding) { addBubble(bx + rnd(-4, 4), by, rnd(4.5f, 6.0f), rnd(24, 32)); fish.bubbleIn = rnd(0.8f, 1.4f); }
    else {
      addBubble(bx, by, rnd(6.0f, 7.5f), rnd(20, 28));
      if (rnd(0, 1) < 0.2f) addBubble(bx, by + 15, rnd(5.0f, 6.5f), rnd(20, 28));
      fish.bubbleIn = night ? rnd(8, 14) : (hunger >= 30 ? rnd(3.0f, 5.0f) : rnd(6, 10));
    }
  }
}

// ---------- 움직임: 배경 물고기 (가운데 높이를 느긋하게 오감) ----------
static void updateOthers(float dt) {
  for (auto &o : others) {
    o.tTimer -= dt;
    if (o.tTimer <= 0 || hypotf(o.tx - o.x, o.ty - o.y) < 10) {
      o.tx = rnd(40, W - 40); o.ty = rnd(0.25f * H, 0.70f * H); o.tTimer = rnd(4, 9);
    }
    float sp = o.kind == GUPPY ? 34 : 20;
    float dx = o.tx - o.x, dy = o.ty - o.y, dl = hypotf(dx, dy);
    if (dl < 0.001f) dl = 1;
    float want = dl < 4 ? 0 : sp * clampf(dl / 30, 0.3f, 1);
    float k = fminf(1, dt * 1.2f);
    o.vx += (dx / dl * want - o.vx) * k;
    o.vy += (dy / dl * want * 0.5f - o.vy) * k;
    o.x = clampf(o.x + o.vx * dt, 30, W - 30);
    o.y = clampf(o.y + o.vy * dt, 30, SAND_Y - 30);
    int moving = o.vx > 2 ? 1 : (o.vx < -2 ? -1 : 0);
    if (moving && moving != o.dir) { o.flipHold += dt; if (o.flipHold > 0.4f) { o.dir = moving; o.flipHold = 0; } }
    else o.flipHold = 0;
    o.swim += dt * (2.0f + hypotf(o.vx, o.vy) * 0.12f);
  }
}

// 기울기와 출렁임: tiltA = 어항이 기운 각도(라디안). 진짜 위쪽 방향 = (sin(tiltA), -cos(tiltA))
float tiltA = 0, slosh = 0;
static void updateTilt(float dt) {
  if (!imuReady) return;
  float side = tiltAxis == 0 ? gX : gY;
  float raw = atan2f(side * tiltSign, fabsf(gZ) + 0.0001f);
  // 켜지고 1~2.5초 사이의 평균 자세를 "수평"으로 삼음 (책상이나 보드가 살짝 기울어 있어도 가만히 있게)
  static float zero = 0, acc = 0;
  static int n = 0;
  static bool zeroSet = false;
  if (!zeroSet) {
    if (t > 1.0f) { acc += raw; n++; }
    if (t > 2.5f && n > 0) { zero = acc / n; zeroSet = true; Serial.printf("[기울기] 수평 기준 %.0f도로 맞춤\n", zero * 57.3f); }
    return;
  }
  float want = clampf(raw - zero, -0.7f, 0.7f);
  if (fabsf(want) < 0.05f) want = 0;  // 살짝 기운 건 무시 (책상이 완전히 수평이 아니어도 가만히 있게)
  float prev = tiltA;
  tiltA += (want - tiltA) * fminf(1, dt * 6);
  slosh = fminf(1.5f, slosh + fabsf(tiltA - prev) * 6);  // 빨리 기울일수록 크게 출렁
  slosh = fmaxf(0, slosh - dt * 0.8f);
}
static float upX() { return sinf(tiltA); }
static float upY() { return -cosf(tiltA); }

// ---------- 밤 모드: 맥이 시리얼로 보낸 시각을 기억. 밤 11시~아침 7시엔 어둡게 자요 ----------
bool timeKnown = false;
int forceNight = 0;  // 0 = 시간대로, 1 = 강제로 밤, -1 = 강제로 낮 (시리얼 z로 바꿈, 영상 촬영용)
#define NIGHT_MODE 0  // 밤 모드 끔: 큐브가 투명해서 어두워지면 그냥 흐려 보임 (2026-11-29 사용자 판단). 다시 쓰려면 1
static bool isNight() {
  if (!NIGHT_MODE) return false;
  if (forceNight) return forceNight > 0;
  if (!timeKnown) return false;
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  return lt.tm_hour >= 23 || lt.tm_hour < 7;
}

static void update(float dt) {
  t += dt;
  updateTilt(dt);
  hunger = clampf(hunger - RATE * speedMul * dt, 0, 100);
  fat = fmaxf(0, fat - speedMul * dt / 1200.0f * (hunger < 30 ? 2 : 1));  // 다이어트
  fatShown += (fat - fatShown) * fminf(1, dt * 0.5f);
  updateFish(dt);
  // updateOthers(dt);  // 배경 물고기는 뺌: 어항이 좁아서 주인공 한 마리만 (2026-11-29 사용자 요청)

  // 먹이: 위에서 빠르게 떨어져 들어오다가 물속에서 점점 느려져 천천히 가라앉음
  for (auto &f : foods) {
    if (!f.on) continue;
    f.age += dt;
    if (f.age < 0) continue;
    if (f.y < FLOOR_Y) {
      float term = 0.05f * H + (f.r - 3.0f) * 2;
      f.vy += (term - f.vy) * fminf(1, dt * (f.y < 0 ? 0.3f : 1.6f));
      f.vx *= 1 - fminf(1, dt * 1.2f);
      // 먹이는 진짜 아래쪽으로 가라앉음 (어항이 기울면 비스듬히)
      f.x = clampf(f.x + f.vx * dt - upX() * f.vy * dt + sinf(t * 1.7f + f.ph) * 4.0f * dt, 8, W - 8);
      f.y += -upY() * f.vy * dt;
    } else f.rest += dt;
    if (f.rest > 12 || f.age > 90) f.on = false;
  }
  for (auto &b : bubbles) {
    if (!b.on) continue;
    if (b.y > 14) {
      // 기포는 진짜 위쪽으로 올라감 (어항이 기울면 비스듬히), 출렁일 땐 좌우로 더 흔들림
      b.y += upY() * b.vy * dt;
      b.x = clampf(b.x + upX() * b.vy * dt + sinf(t * 2.0f + b.ph) * (6 + slosh * 20) * dt, 6, W - 6);
      b.r = fminf(b.r + dt * 0.8f, 10.0f);
    } else {
      b.linger -= dt;
      if (b.linger <= 0) b.on = false;
    }
  }
  for (auto &s : sparks) {
    if (!s.on) continue;
    s.x += s.vx * dt; s.y += s.vy * dt;
    s.vx *= 1 - dt * 3; s.vy *= 1 - dt * 3;
    s.life -= dt;
    if (s.life <= 0) s.on = false;
  }
}

// ---------- 색 (일러스트에서 가져옴) ----------
static const Col BETTA_BODY{78, 118, 236}, BETTA_FIN{88, 66, 214}, BETTA_EDGE{150, 170, 255}, BETTA_BELLY{120, 160, 255};
static const Col TANG_C{246, 208, 58}, TANG_D{222, 170, 30};
static const Col ANGEL_C{214, 222, 232}, ANGEL_S{48, 58, 82}, ANGEL_FIN{170, 182, 200};
static const Col GUPPY_C{238, 112, 96}, GUPPY_T{214, 52, 74};
static const Col EYE_W{245, 245, 250}, EYE_P{18, 20, 40}, SICK_C{120, 128, 136};
static const Col SAND_C{214, 176, 108}, SAND_D{186, 146, 84}, CORAL_C{236, 112, 92}, CORAL_L{250, 150, 128};
static const Col ROCK_C{78, 76, 112}, ROCK_L{110, 108, 146}, STAR_C{206, 58, 92}, SHELL_C{240, 222, 204}, PEBBLE_C{62, 82, 170};
static const Col WEED_A{52, 132, 82}, WEED_B{96, 182, 108};
static const Col FOOD_A{196, 72, 56}, FOOD_B{236, 140, 74}, BUBBLE_C{176, 214, 255}, BUBBLE_HI{240, 248, 255}, SPARK_C{255, 236, 190};

// ---------- 그리기: 물고기 ----------
static void drawBetta() {
  bool sick = hunger <= 0;
  float k = sick ? 1 : clampf(0.45f + hunger / 45, 0.45f, 1);
  float tilt = sick ? 0.55f : clampf(fish.vy / 80, -0.3f, 0.3f);
  tilt += tiltA * fish.dir;  // 어항이 기울어도 물고기는 진짜 수평을 유지
  Pose p{fish.x, fish.y, (float)fish.dir, tilt, MS * fatScale(), k};
  bool sleeping = isNight() && !fish.feeding && fish.scare <= 0 && !sick;
  float chub = clampf(fatShown, 0, 100) / 100.0f;  // 살찌면 배가 둥글게
  Col body = sick ? SICK_C : BETTA_BODY, fin = sick ? SICK_C : BETTA_FIN, edge = sick ? SICK_C : BETTA_EDGE;
  float sw = sinf(fish.swim * 5.0f), sw2 = sinf(fish.swim * 5.0f + 1.3f);
  float w = sw * (5 + clampf(hypotf(fish.vx, fish.vy) / 12, 0, 5));  // 꼬리 흔들림 (빠를수록 크게)

  // 꼬리: 크게 펼쳐지는 부채꼴
  Pt tail[] = {{-22, 0}, {-24, -9}, {-60, -32 + w}, {-74, -18 + w * 1.2f}, {-80, 0 + w * 1.3f}, {-74, 18 + w * 1.2f}, {-60, 32 + w}, {-24, 9}};
  fillPoly(p, tail, 8, colk(fin, k));
  for (int i = -2; i <= 2; i++) lineL(p, -24, i * 3.0f, -76, i * 12.0f + w * 1.2f, colk(edge, k * 0.8f));  // 꼬리 줄기
  // 등지느러미, 배지느러미 (물결치듯)
  Pt dorsal[] = {{-18, -10}, {6, -12}, {-2, -24 + sw2 * 3}, {-26, -26 + sw2 * 4}};
  fillPoly(p, dorsal, 4, colk(fin, k));
  Pt anal[] = {{-20, 10}, {8, 12}, {-4, 26 - sw2 * 3}, {-30, 24 - sw2 * 4}};
  fillPoly(p, anal, 4, colk(fin, k));
  // 몸통
  fillOval(p, 2, 0, 30 * (1 + chub * 0.12f), 12.5f * (1 + chub * 0.6f), colk(body, k));
  fillOval(p, 6, 4 + chub * 3, 20, 6 * (1 + chub * 0.9f), colk(sick ? SICK_C : BETTA_BELLY, k));  // 밝은 배
  // 가슴지느러미 (파닥)
  Pt pect[] = {{6, 4}, {-4, 10 + sw * 3}, {2, 13 + sw * 3}};
  fillPoly(p, pect, 3, colk(edge, k));
  // 눈
  if (sick) {
    lineL(p, 16, -6, 22, 0, colk(EYE_P, 1)); lineL(p, 22, -6, 16, 0, colk(EYE_P, 1));
  } else if (fish.blink > 0 || sleeping) {
    lineL(p, 15, -3, 23, -3, colk(EYE_P, 1));  // 깜빡임, 자는 중엔 눈 감음
    lineL(p, 15, -2, 23, -2, colk(EYE_W, k * 0.6f));
  } else if (fish.scare > 0) {
    dotL(p, 19, -3, 5.4f, colk(EYE_W, k));  // 놀라서 눈이 커지고 눈동자는 작게
    dotL(p, 19, -3, 1.4f, colk(EYE_P, 1));
  } else {
    dotL(p, 19, -3, 4.2f, colk(EYE_W, k));
    dotL(p, 20, -3, 2.3f, colk(EYE_P, 1));
  }
  // 입: 먹을 때 벌어짐
  if (fish.bite > 0) {
    Pt mouth[] = {{31, 0}, {24, -4}, {24, 4}};
    fillPoly(p, mouth, 3, colk(EYE_P, 1));
  }
  // 자는 중: 머리 위로 z가 천천히 떠오름
  if (sleeping) {
    for (int i = 0; i < 2; i++) {
      float ph = fmodf(t * 0.35f + i * 0.5f, 1.0f);
      Pt hz = xf(p, 22, -18);
      drawZ(hz.x + fish.dir * ph * 14 + i * 4, hz.y - ph * 34, 3 + ph * 3, rgb(BUBBLE_C.r, BUBBLE_C.g, BUBBLE_C.b, 1 - ph));
    }
  }
}

static void drawOther(const BgFish &o) {
  Pose p{o.x, o.y, (float)o.dir, 0, o.s, 1};
  float sw = sinf(o.swim * 5.0f);
  if (o.kind == TANG) {
    Pt tail[] = {{-18, 0}, {-30, -11 + sw * 3}, {-28, 0}, {-30, 11 + sw * 3}};
    fillPoly(p, tail, 4, colk(TANG_D, 1));
    Pt dorsal[] = {{-14, -14}, {14, -16}, {-6, -24}};
    fillPoly(p, dorsal, 3, colk(TANG_D, 1));
    Pt anal[] = {{-12, 14}, {12, 14}, {-4, 22}};
    fillPoly(p, anal, 3, colk(TANG_D, 1));
    fillOval(p, 0, 0, 20, 17, colk(TANG_C, 1));
    Pt snout[] = {{16, -5}, {26, 2}, {16, 7}};
    fillPoly(p, snout, 3, colk(TANG_C, 1));
    dotL(p, -14, 0, 1.6f, colk(EYE_W, 1));  // 꼬리 쪽 하얀 가시
    dotL(p, 10, -4, 2.6f, colk(EYE_W, 1));
    dotL(p, 11, -4, 1.4f, colk(EYE_P, 1));
  } else if (o.kind == ANGEL) {
    Pt dorsal[] = {{0, -15}, {-8, -42 + sw * 3}, {-16, -10}};
    fillPoly(p, dorsal, 3, colk(ANGEL_FIN, 1));
    Pt anal[] = {{0, 15}, {-8, 42 - sw * 3}, {-16, 10}};
    fillPoly(p, anal, 3, colk(ANGEL_FIN, 1));
    Pt tail[] = {{-14, 0}, {-26, -9 + sw * 2}, {-26, 9 + sw * 2}};
    fillPoly(p, tail, 3, colk(ANGEL_FIN, 1));
    Pt body[] = {{22, 0}, {6, -15}, {-14, -6}, {-14, 6}, {6, 15}};
    fillPoly(p, body, 5, colk(ANGEL_C, 1));
    for (float sx : {-8.0f, 2.0f, 12.0f}) {  // 검은 세로 줄무늬
      float hh = sx > 6 ? 15 * (22 - sx) / 16 : 15 - fabsf(sx - 6) * 0.45f;
      for (int d = -1; d <= 1; d++) lineL(p, sx + d, -hh, sx + d, hh, colk(ANGEL_S, 1));
    }
    dotL(p, 14, -3, 2.4f, colk(EYE_W, 1));
    dotL(p, 15, -3, 1.3f, colk(EYE_P, 1));
  } else {  // GUPPY
    Pt tail[] = {{-9, 0}, {-24, -11 + sw * 3}, {-28, 0 + sw * 3}, {-24, 11 + sw * 3}};
    fillPoly(p, tail, 4, colk(GUPPY_T, 1));
    fillOval(p, 0, 0, 12, 5, colk(GUPPY_C, 1));
    dotL(p, 7, -1.5f, 1.8f, colk(EYE_W, 1));
    dotL(p, 7.5f, -1.5f, 1.0f, colk(EYE_P, 1));
  }
}

// ---------- 그리기: 바닥 장식 (한 번만 그려서 저장) ----------
static void drawStatic() {
  cv->fillScreen(0x0000);
  // 모래: 물결 모양 윗면
  for (int x = 0; x < W; x++) {
    int top = SAND_Y + (int)(sinf(x * 0.035f) * 2.5f + sinf(x * 0.011f + 1) * 2);
    cv->drawFastVLine(x, top, H - top, colk(SAND_C, 1));
  }
  for (int i = 0; i < 70; i++) {  // 모래 알갱이 무늬
    int x = (i * 53) % W, y = SAND_Y + 5 + (i * 29) % 14;
    cv->fillCircle(x, y, 1, colk(SAND_D, 1));
  }
  // 바위 (오른쪽)
  cv->fillEllipse(318, SAND_Y - 6, 40, 26, colk(ROCK_C, 1));
  cv->fillEllipse(352, SAND_Y - 2, 26, 15, colk(ROCK_C, 0.85f));
  cv->fillEllipse(306, SAND_Y - 18, 16, 8, colk(ROCK_L, 1));
  // 산호 (왼쪽 가운데): 굵은 가지
  struct Br { float x0, y0, x1, y1; };
  const Br br[] = {{150, SAND_Y, 152, SAND_Y - 34}, {152, SAND_Y - 20, 136, SAND_Y - 42}, {136, SAND_Y - 42, 128, SAND_Y - 56},
                   {152, SAND_Y - 30, 168, SAND_Y - 50}, {168, SAND_Y - 50, 176, SAND_Y - 62}, {152, SAND_Y - 34, 150, SAND_Y - 58},
                   {136, SAND_Y - 42, 142, SAND_Y - 60}, {168, SAND_Y - 50, 160, SAND_Y - 66}};
  for (auto &b : br) {
    for (int i = 0; i <= 10; i++) {
      float u = i / 10.0f;
      cv->fillCircle((int)mixf(b.x0, b.x1, u), (int)mixf(b.y0, b.y1, u), 3, colk(CORAL_C, 1));
    }
    cv->fillCircle((int)b.x1, (int)b.y1, 3, colk(CORAL_L, 1));
  }
  // 불가사리
  {
    float cx = 268, cy = SAND_Y + 2, R = 11, r = 4.5f;
    for (int i = 0; i < 5; i++) {
      float a0 = -1.5708f + i * 1.2566f, a1 = a0 + 0.6283f, am = a0 - 0.6283f;
      cv->fillTriangle((int)(cx + cosf(a0) * R), (int)(cy + sinf(a0) * R), (int)(cx + cosf(a1) * r), (int)(cy + sinf(a1) * r),
                       (int)(cx + cosf(am) * r), (int)(cy + sinf(am) * r), colk(STAR_C, 1));
    }
    cv->fillCircle((int)cx, (int)cy, (int)r, colk(STAR_C, 1));
  }
  // 조개, 파란 자갈
  cv->fillEllipse(196, SAND_Y + 6, 6, 4, colk(SHELL_C, 1));
  cv->fillEllipse(404, SAND_Y + 8, 7, 5, colk(SHELL_C, 1));
  const int pebbles[][2] = {{40, 6}, {228, 10}, {244, 8}, {120, 9}, {430, 7}};
  for (auto &pb : pebbles) cv->fillEllipse(pb[0], SAND_Y + pb[1], 5, 3, colk(PEBBLE_C, 1));
}

// 수초: 끝이 뾰족한 잎이 흔들림 (매 장면 그림)
// 뿌리는 모래에 박혀 있고 잎은 진짜 위쪽(물에 뜨는 방향)을 향함. 어항을 기울이는 순간엔 출렁여서 크게 흔들림
static void drawWeed(float x, float h, float lean, float ph, Col c) {
  float ux = upX(), uy = upY(), qx = -uy, qy = ux;  // 진짜 위쪽 방향과, 그에 직각인 옆 방향
  float bx0 = x, by0 = SAND_Y + 2, wBase = 6;
  float px = bx0, py = by0;
  float amp = 7 * (1 + slosh * 2.5f);
  for (int i = 1; i <= 7; i++) {
    float u = i / 7.0f;
    float sway = sinf(t * (1.1f + slosh * 2) + ph + u * 2.2f) * amp * u * u + lean * u * h * 0.35f;
    float nx = bx0 + ux * h * u + qx * sway, ny = by0 + uy * h * u + qy * sway;
    float w0 = wBase * (1 - (u - 1.0f / 7)), w1 = wBase * (1 - u);
    cv->fillTriangle((int)(px - qx * w0), (int)(py - qy * w0), (int)(px + qx * w0), (int)(py + qy * w0), (int)(nx + qx * w1),
                     (int)(ny + qy * w1), colk(c, 1));
    cv->fillTriangle((int)(px - qx * w0), (int)(py - qy * w0), (int)(nx - qx * w1), (int)(ny - qy * w1), (int)(nx + qx * w1),
                     (int)(ny + qy * w1), colk(c, 1));
    px = nx; py = ny;
  }
}

// 잠잘 때 머리 위로 떠오르는 z
static void drawZ(float x, float y, float s, uint16_t c) {
  cv->drawLine((int)(x - s), (int)(y - s), (int)(x + s), (int)(y - s), c);
  cv->drawLine((int)(x + s), (int)(y - s), (int)(x - s), (int)(y + s), c);
  cv->drawLine((int)(x - s), (int)(y + s), (int)(x + s), (int)(y + s), c);
}

// ---------- 그리기: 귀여운 물고기 (미리 그린 그림을 화면 메모리에 바로 찍음) ----------
static inline uint16_t shade565(uint16_t c, float k, bool gray) {
  float r = ((c >> 11) & 31) * 8.226f, g = ((c >> 5) & 63) * 4.048f, b = (c & 31) * 8.226f;
  if (gray) { float l = r * 0.3f + g * 0.59f + b * 0.11f; r = g = b = l * 0.75f; }
  return rgb(r, g, b, k);
}
static inline void putPx(int x, int y, uint16_t c) {
  if (x < 0 || x >= W || y < 0 || y >= H) return;
  uint16_t *fb = cv->getFramebuffer();
#if ROTATE_180
  fb[(W - 1 - x) * PANEL_W + y] = c;
#else
  fb[x * PANEL_W + (PANEL_W - 1 - y)] = c;  // 가로 장면 → 세로 화면 (setRotation(1)과 같은 계산)
#endif
}
// 그림은 왼쪽을 봄. dir > 0(오른쪽을 볼 때)이면 좌우를 뒤집어 찍음
static void blitFish(int idx, float cx, float cy, int dir, float k, bool gray) {
  const uint16_t *spr = FISH_SPR[idx];
  int x0 = (int)(cx - (dir > 0 ? (SPR_W - 1 - SPR_CX) : SPR_CX)), y0 = (int)(cy - SPR_CY);
  bool plain = k > 0.99f && !gray;
  for (int sy = 0; sy < SPR_H; sy++) {
    const uint16_t *row = spr + sy * SPR_W;
    for (int sx = 0; sx < SPR_W; sx++) {
      uint16_t c = pgm_read_word(row + (dir > 0 ? SPR_W - 1 - sx : sx));
      if (!c) continue;
      putPx(x0 + sx, y0 + sy, plain ? c : shade565(c, k, gray));
    }
  }
}

static void drawCute() {
  bool sick = hunger <= 0;
  bool sleeping = isNight() && !fish.feeding && fish.scare <= 0 && !sick;
  float k = sick ? 1 : clampf(0.45f + hunger / 45, 0.45f, 1);  // 배고플수록 흐려짐
  int lvl = fatLevel();
  float sw = sinf(fish.swim * 5.0f);
  int tailI = sw < -0.33f ? 0 : (sw > 0.33f ? 2 : 1);
  // 뻐끔: 한 번 뻐끔할 때 반쯤 → 크게 → 반쯤 → 닫힘. 먹는 순간엔 크게
  float ph = fmodf(fish.gulp, 1.0f);
  int mouthI = ph < 0.10f ? 1 : (ph < 0.24f ? 2 : (ph < 0.36f ? 1 : 0));
  if (fish.bite > 0) mouthI = 2;
  if (sleeping || sick) mouthI = 0;
  float cy = fish.y + (sick ? 0 : sinf(t * 2.0f) * 1.2f);  // 숨 쉬듯 살짝 오르내림
  blitFish(lvl * 9 + tailI * 3 + mouthI, fish.x, cy, fish.dir, k, sick);

  // 눈 효과: 그림 위에 덧그림
  float ex = fish.x + (fish.dir > 0 ? (SPR_CX - SPR_EYE[lvl][0]) : (SPR_EYE[lvl][0] - SPR_CX));
  float ey = cy + (SPR_EYE[lvl][1] - SPR_CY);
  int er = (int)SPR_EYE_R;
  uint16_t skin = sick ? rgb(150, 150, 150, 0.75f) : rgb(255, 200, 70, k);
  if (sick) {
    cv->fillCircle((int)ex, (int)ey, er, skin);
    cv->drawLine((int)ex - 5, (int)ey - 5, (int)ex + 5, (int)ey + 5, rgb(40, 40, 50));
    cv->drawLine((int)ex - 5, (int)ey + 5, (int)ex + 5, (int)ey - 5, rgb(40, 40, 50));
  } else if (fish.blink > 0 || sleeping) {
    cv->fillCircle((int)ex, (int)ey, er, skin);  // 눈 감기: 몸 색으로 덮고 감은 눈 선
    cv->drawLine((int)ex - 7, (int)ey + 1, (int)ex + 7, (int)ey + 1, rgb(110, 60, 30));
    cv->drawLine((int)ex - 6, (int)ey + 2, (int)ex + 6, (int)ey + 2, rgb(110, 60, 30));
  } else if (fish.scare > 0) {
    cv->fillCircle((int)ex, (int)ey, er + 2, rgb(255, 255, 255, k));  // 놀라서 눈이 커지고 눈동자는 작게
    cv->fillCircle((int)ex, (int)ey, 2, rgb(58, 56, 62));
  }
  if (sleeping) {
    for (int i = 0; i < 2; i++) {
      float zp = fmodf(t * 0.35f + i * 0.5f, 1.0f);
      drawZ(ex + fish.dir * (4 + zp * 14) + i * 4, ey - 14 - zp * 34, 3 + zp * 3, rgb(BUBBLE_C.r, BUBBLE_C.g, BUBBLE_C.b, 1 - zp));
    }
  }
}

uint32_t drawUs = 0, flushUs = 0;
static void draw() {
  uint32_t t0 = micros();
  uint16_t *fb = cv->getFramebuffer();
  memcpy(fb, bgLayer, PANEL_W * PANEL_H * 2);  // 바닥 장식

  drawWeed(70, 78, -0.3f, 0.0f, WEED_A);
  drawWeed(84, 56, 0.4f, 1.3f, WEED_B);
  drawWeed(58, 46, -0.6f, 2.1f, WEED_B);
  drawWeed(232, 60, 0.2f, 0.7f, WEED_A);
  drawWeed(404, 84, 0.3f, 2.6f, WEED_A);
  drawWeed(418, 60, -0.4f, 1.9f, WEED_B);

  // for (auto &o : others) drawOther(o);  // 배경 물고기는 뺌

  for (auto &f : foods) {
    if (!f.on || f.age < 0) continue;
    float a = f.rest > 8 ? fmaxf(0, 1 - (f.rest - 8) / 4) : 1;
    cv->fillCircle((int)f.x, (int)f.y, (int)f.r, colk(f.light ? FOOD_B : FOOD_A, a));
  }
  for (auto &b : bubbles) {
    if (!b.on) continue;
    int bx = (int)b.x, by = (int)b.y, r = (int)(b.r + 0.5f);
    cv->drawCircle(bx, by, r, colk(BUBBLE_C, 1));
    cv->drawCircle(bx, by, r - 1, colk(BUBBLE_C, 0.55f));
    cv->fillCircle((int)(b.x - b.r * 0.4f), (int)(b.y - b.r * 0.4f), r >= 7 ? 2 : 1, colk(BUBBLE_HI, 1));
  }
  drawCute();
  for (auto &s : sparks) if (s.on) cv->fillCircle((int)s.x, (int)s.y, 1, colk(SPARK_C, clampf(s.life * 4, 0, 1)));

#if CUBE_MIRROR
  static uint16_t tmp[PANEL_W];
  for (int r = 0; r < PANEL_H / 2; r++) {
    uint16_t *a = fb + r * PANEL_W, *b = fb + (PANEL_H - 1 - r) * PANEL_W;
    memcpy(tmp, a, sizeof(tmp)); memcpy(a, b, sizeof(tmp)); memcpy(b, tmp, sizeof(tmp));
  }
#endif
  uint32_t t1 = micros();
  cv->flush();
  drawUs += t1 - t0;
  flushUs += micros() - t1;
}

// ---------- 먹이 신호 받기 ----------
static void onEspNow(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len < 8 || memcmp(data, "FISHFOOD", 8) != 0) return;
  // 같은 털기를 3번 보낸 것만 걸러냄 (같은 번호가 0.5초 안에 다시 오면). 거리 조건 없이 무조건 받음
  static uint32_t lastSeqAt = 0;
  int seq = len >= 10 ? data[9] : -2;
  uint32_t now = millis();
  if (seq >= 0 && seq == lastSeq && now - lastSeqAt < 500) return;
  lastSeq = seq;
  lastSeqAt = now;
  lastRssi = (info && info->rx_ctrl) ? info->rx_ctrl->rssi : 0;
  feedRequest = true;
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // 맥이 기록을 안 읽어도 기다리지 않고 버림 (기다리면 화면이 멈춤)
  pinMode(BOOT_BTN, INPUT_PULLUP);
  if (!cv->begin()) Serial.println("화면 시작 실패");  // 화면 전송 40MHz (기본값)
  cv->setRotation(ROTATE_180 ? 3 : 1);
  panel->setBrightness(255);

  // 바닥 장식을 한 번 그려서 저장
  drawStatic();
  bgLayer = (uint16_t *)ps_malloc(PANEL_W * PANEL_H * 2);
  if (bgLayer) memcpy(bgLayer, cv->getFramebuffer(), PANEL_W * PANEL_H * 2);
  cv->flush();

  prefs.begin("fishtank", false);
  hunger = prefs.getFloat("hunger", 100);
  fat = prefs.getFloat("fat", 0);
  fatShown = fat;
  tiltAxis = prefs.getInt("tiltAxis", 1);
  tiltSign = prefs.getInt("tiltSign", 1);
  setenv("TZ", "KST-9", 1);  // 한국 시간
  tzset();

  fish = {W * 0.5f, H * 0.7f, 6, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 3, 0, 0, 3, 0, 0, 0, 0, 1, false, false};
  others[0] = {W * 0.25f, H * 0.35f, 0, 0, 0, 0, 0, 0, 0, 1.0f, 1, TANG};
  others[1] = {W * 0.70f, H * 0.45f, 0, 0, 0, 0, 0, 1.5f, 0, 1.0f, -1, ANGEL};
  others[2] = {W * 0.55f, H * 0.30f, 0, 0, 0, 0, 0, 3.0f, 0, 1.0f, 1, GUPPY};
  for (auto &f : foods) f.on = false;
  for (auto &b : bubbles) b.on = false;
  for (auto &s : sparks) s.on = false;

  WiFi.mode(WIFI_STA);
  if (esp_now_init() == ESP_OK) esp_now_register_recv_cb(onEspNow);
  xTaskCreatePinnedToCore(imuTask, "imu", 4096, nullptr, 1, nullptr, 0);  // 톡톡 감지는 다른 코어에서
  delay(300);
  Serial.printf("물고기 어항 v4(일러스트) 시작. 배부름 %.0f, 톡톡 센서 %s\n", hunger, imuReady ? "켜짐" : "못 찾음");
}

void loop() {
  static uint32_t last = millis(), lastSave = millis(), lastBtn = 0, fpsAt = millis(), feedAt = 0;
  static int frames = 0;
  static bool debugLog = false;  // 시리얼 d로 켜고 끔
  static bool prevBtn = true, counting = false;

  bool btn = digitalRead(BOOT_BTN);
  if (!btn && prevBtn && millis() - lastBtn > 300) { feedRequest = true; lastBtn = millis(); }
  prevBtn = btn;

  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == 'f') feedRequest = true;
    if (ch == 'h') { hunger = 100; Serial.println("[설정] 배부르게"); }
    if (ch == 's') { hunger = 5; Serial.println("[설정] 굶기기"); }
    if (ch == 'x') { speedMul = speedMul > 1 ? 1 : 720; Serial.printf("[설정] 시간 %.0f배\n", speedMul); }
    if (ch == 'd') { debugLog = !debugLog; Serial.printf("[설정] 상태 기록 %s\n", debugLog ? "켬" : "끔"); }
    if (ch == 'o') { fat = fminf(100, fat + 25); Serial.printf("[설정] 과식 점수 %.0f\n", fat); }
    if (ch == 'n') { fat = 0; saveHunger(); Serial.println("[설정] 과식 점수 0"); }
    if (ch == 'T') {  // 맥이 보낸 현재 시각: T1764400000
      Serial.setTimeout(50);
      long epoch = Serial.readStringUntil('\n').toInt();
      if (epoch > 1700000000) {
        struct timeval tv = {epoch, 0};
        settimeofday(&tv, nullptr);
        timeKnown = true;
        time_t now = epoch;
        struct tm lt;
        localtime_r(&now, &lt);
        Serial.printf("[시간] %02d:%02d 로 맞춤 (밤 11시~아침 7시엔 잠)\n", lt.tm_hour, lt.tm_min);
      }
    }
    if (ch == 'z') {  // 밤 모드: 시간대로 → 강제 밤 → 강제 낮 → 시간대로
      forceNight = forceNight == 0 ? 1 : (forceNight == 1 ? -1 : 0);
      Serial.printf("[설정] 밤 모드: %s\n", forceNight == 1 ? "강제로 밤" : (forceNight == -1 ? "강제로 낮" : "시간대로"));
    }
    if (ch == 'a') { tiltAxis = 1 - tiltAxis; prefs.putInt("tiltAxis", tiltAxis); Serial.printf("[설정] 기울기 축 %c\n", tiltAxis ? 'y' : 'x'); }
    if (ch == 'g') { tiltSign = -tiltSign; prefs.putInt("tiltSign", tiltSign); Serial.printf("[설정] 기울기 방향 %d\n", tiltSign); }
  }
  // 밤엔 화면을 어둡게 (바뀔 때만 명령을 보냄)
  static int shownBright = -1;
  int wantBright = isNight() ? 70 : 255;
  if (wantBright != shownBright) { panel->setBrightness(wantBright); shownBright = wantBright; }
  if (tapFlag) {
    tapFlag = false;
    if (fish.scare <= 0) {
      fish.scare = 0.9f;
      fish.scareX = fish.x < W / 2.0f ? W - MARGIN : MARGIN;  // 반대편으로
      fish.dir = fish.scareX > fish.x ? 1 : -1;
      addBubble(fish.x + fish.dir * MOUTH, fish.y - 10, 5.5f, 30);
      addBubble(fish.x + fish.dir * MOUTH - 6, fish.y - 22, 4.5f, 30);
      Serial.printf("[톡] 깜짝! (세기 %.2fg)\n", (float)tapPeak);
    }
  }
  if (feedRequest) {
    feedRequest = false;
    if (lastRssi) Serial.printf("[먹이통] 받음 (신호 %d)\n", lastRssi);
    lastRssi = 0;
    dropFood(W * rnd(0.3f, 0.7f));
    feedAt = millis();
    counting = true;
  }

  uint32_t now = millis();
  float dt = fminf(0.05f, (now - last) / 1000.0f);
  last = now;
  update(dt);
  draw();

  if (counting) {
    int left = 0;
    for (auto &f : foods) left += f.on;
    if (left == 0) { Serial.printf("[측정] 먹이를 다 먹는 데 %.1f초\n", (now - feedAt) / 1000.0f); counting = false; }
  }

  frames++;
  if (now - fpsAt >= 2000) {
    if (debugLog)
      Serial.printf("[화면] 초당 %.1f장 그리기 %.1fms 전송 %.1fms | 물고기 x=%.0f y=%.0f 속도 %.0f 배부름 %.0f 과식 %.0f 크기 %.2f배 기울기 %.0f도 (센서 x%.2f y%.2f z%.2f) %s\n",
                    frames * 1000.0f / (now - fpsAt), drawUs / 1000.0f / frames, flushUs / 1000.0f / frames, fish.x, fish.y,
                    hypotf(fish.vx, fish.vy), hunger, fat, fatScale(), tiltA * 57.3f, (float)gX, (float)gY, (float)gZ, isNight() ? "밤" : "낮");
    drawUs = flushUs = 0;
    frames = 0;
    fpsAt = now;
  }
  if (now - lastSave > 60000) { saveHunger(); lastSave = now; }
}
