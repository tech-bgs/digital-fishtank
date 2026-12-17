// 물고기 어항 v5 (손가락 버전: 먹이통 없이 손가락이나 비콘으로) — Waveshare ESP32-S3-Touch-AMOLED-1.64 + 크리스탈 큐브
//   - 큐브는 까만 부분만 투명하게 보이므로 물·유리 배경은 빼고 물고기와 장식만 그림
//   - 주인공: 파란 베타 (먹이를 먹고 배고파하는 다마고치). 배경 물고기는 어항이 좁아서 꺼 둠
//   - 바닥: 모래, 산호, 바위, 불가사리, 조개, 파란 자갈, 흔들리는 수초
// 움직임: 평소엔 아래쪽에서 놀다가 먹이가 위에서 떨어지면 확 올라와 먹고, 다 먹으면 천천히 내려감
//
// 먹이: 비콘을 들고 어항을 톡 치기 (처음 친 비콘을 자동으로 기억) / BOOT 버튼 짧게 / 시리얼 f
//   비콘이 없거나 멀리 있으면: 손가락으로 톡톡 두 번 치기
// 놀라기: 비콘은 내려놓고 손가락으로 톡 한 번 치기
// 비콘 바꾸기: 쓰던 비콘이 15초 넘게 안 들리면, 새 비콘을 들고 톡 치는 것으로 바로 바뀜 (BOOT 버튼 3초 = 강제로 잊기)
// 와이파이는 안 씀: 와이파이를 켜면 블루투스와 무전기를 나눠 써서 비콘 신호가 거의 안 들림 (2026-12-15 실측)
// 시리얼: h 배부르게, s 굶기기, x 시간 720배, d 상태 기록, p 비콘 신호 보기, o/n 과식 +25/0, a/g 기울기 축·방향,
//   < > 톡 감도, B 비콘 잊기, S 지금 화면 보내기

#define FW_VERSION "5.2"
#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <NimBLEDevice.h>
#include "fishtank_types.h"
#include "tap_judge.h"
#include <Wire.h>

// ---- 톡톡 감지: 보드의 기울기 센서 QMI8658 (모니펫 펌웨어와 같은 I2C 핀·주소) ----
#define IMU_SDA 47
#define IMU_SCL 48
#define QMI_ADDR 0x6B
// 톡은 몇 ms 만에 끝나는 충격이라 1초에 1000번 잼 (250번으로는 대부분 놓쳤음, 2026-12-16 실측). 가만히 둘 때 잡음은 0.017g 아래
static volatile float tapG = 0.10f;  // 이만큼(g) 흔들리면 "톡". 시리얼 < / > 로 바꿈 (보드에 저장)
#define FINGER_ONLY_G PAIR_G         // 비콘이 없을 때는 손가락뿐이라, 톡으로 알아들은 건 약해도 다 놀람
#define FINGER_G 0.15f               // 손가락으로 친 건 이만큼은 돼야 놀람 (책상이 살짝 울린 걸로 놀라지 않게)
volatile bool tapFlag = false;
volatile float tapPeak = 0;
volatile bool tapTwice = false;      // 첫 톡 바로 뒤에 한 번 더 톡 (비콘이 없을 때 먹이 신호)
static volatile bool fingerMode = true;  // 비콘이 없거나 멀어서 손가락 한 번/두 번으로 노는 중
static FingerJudge finger;
volatile float jMax = 0;  // 상태 기록용: 마지막 기록 이후 가장 센 흔들림
volatile bool imuReady = false;
volatile float gX = 0, gY = 0, gZ = 1;  // 천천히 따라가는 중력 방향 (기울기 계산용)
// 기울기: 장면의 가로축이 센서의 어느 축인지(0=x, 1=y)와 방향. 큐브에 올리고 기울여 보며 시리얼 a/g로 맞춤 (보드에 저장)
int tiltAxis = 0, tiltSign = 1;  // 2026-12-01 실측: 좌우로 기울이면 센서 x축이 움직임

static bool qmiWrite(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(QMI_ADDR);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}
// 센서를 처음부터 다시 켬. 보드가 다시 켜지는 순간 센서가 말하던 중이었으면 통신선(SDA)을 붙잡고 안 놓아서
// 한 번에 안 켜질 때가 있음 (2026-12-16: 이때 포기하는 바람에 아무리 쳐도 반응이 없었음) → 선을 풀어 주고 될 때까지 다시 함
static bool imuStart() {
  Wire.end();
  pinMode(IMU_SDA, INPUT_PULLUP);
  pinMode(IMU_SCL, OUTPUT_OPEN_DRAIN);
  for (int i = 0; i < 18; i++) { digitalWrite(IMU_SCL, i & 1); delayMicroseconds(10); }  // 시계 신호 9번이면 센서가 선을 놓음
  pinMode(IMU_SDA, OUTPUT_OPEN_DRAIN);  // 통신 끝 신호
  digitalWrite(IMU_SDA, LOW); delayMicroseconds(10);
  digitalWrite(IMU_SCL, HIGH); delayMicroseconds(10);
  digitalWrite(IMU_SDA, HIGH); delayMicroseconds(10);
  Wire.begin(IMU_SDA, IMU_SCL, 400000);
  Wire.setTimeOut(20);
  qmiWrite(0x60, 0xB0);  // 센서 초기화
  vTaskDelay(pdMS_TO_TICKS(30));
  Wire.beginTransmission(QMI_ADDR);
  Wire.write(0x00);
  uint8_t who = 0;
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom(QMI_ADDR, 1) == 1) who = Wire.read();
  return who == 0x05 && qmiWrite(0x08, 0x00) && qmiWrite(0x02, 0x40) && qmiWrite(0x03, 0x13) && qmiWrite(0x06, 0x00) &&
         qmiWrite(0x08, 0x01);  // 자동 주소 증가, 가속도 ±4g·약 1000Hz, 거르기 없음, 가속도만 켬
}
volatile uint32_t imuRestarts = 0;  // 센서를 다시 켠 횟수 (상태 기록용)
// 화면 그리기와 따로 다른 코어에서 초당 1000번 읽어야 짧은 "톡"을 놓치지 않음
static void imuTask(void *) {
  float bx = 0, by = 0, bz = 0;
  uint32_t lastTap = 0;
  for (;;) {
    imuReady = imuStart();
    if (!imuReady) { imuRestarts = imuRestarts + 1; vTaskDelay(pdMS_TO_TICKS(200)); continue; }
    bool init = false;
    uint32_t startAt = millis(), goodAt = startAt, changeAt = startAt;
    int16_t px = 0, py = 0, pz = 0;
    for (;;) {
      uint32_t ms = millis();
      Wire.beginTransmission(QMI_ADDR);
      Wire.write(0x35);
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom(QMI_ADDR, 6) == 6) {
        goodAt = ms;
        int16_t rx = Wire.read(); rx |= Wire.read() << 8;
        int16_t ry = Wire.read(); ry |= Wire.read() << 8;
        int16_t rz = Wire.read(); rz |= Wire.read() << 8;
        if (rx != px || ry != py || rz != pz) { changeAt = ms; px = rx; py = ry; pz = rz; }
        float ax = rx / 8192.0f, ay = ry / 8192.0f, az = rz / 8192.0f;
        if (ms - startAt > 50) {  // 켜진 직후 값은 버림
          if (!init) { bx = ax; by = ay; bz = az; init = true; }
          float j = sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
          bx += (ax - bx) * 0.0125f; by += (ay - by) * 0.0125f; bz += (az - bz) * 0.0125f;
          gX = bx; gY = by; gZ = bz;
          if (j > jMax) jMax = j;
          int e = finger.feed(ms, j);
          if (fingerMode) {
            if (e == 1 || e == 3) { tapPeak = finger.curPk; if (e == 3) tapPeak = PAIR_G; tapTwice = e == 3; tapFlag = true; lastTap = ms; }
            else if (e == 2) tapTwice = true;
            else if (ms - lastTap < 60 && j > tapPeak) tapPeak = j;
          } else if (j > tapG && ms - lastTap > 500) { tapPeak = j; tapTwice = false; tapFlag = true; lastTap = ms; }
          else if (ms - lastTap < 60 && j > tapPeak) tapPeak = j;  // 닿는 순간이 아니라 가장 세게 흔들린 값
        }
      }
      // 0.5초 동안 못 읽거나 값이 얼어붙었으면 (멀쩡하면 잡음 때문에 계속 조금씩 바뀜) 센서를 다시 켬
      if (ms - goodAt > 500 || ms - changeAt > 500) { imuReady = false; imuRestarts = imuRestarts + 1; break; }
      vTaskDelay(pdMS_TO_TICKS(1));
    }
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

static const int W = 456, H = 280;
static const int SAND_Y = H - 20;          // 모래 윗면
static const int FLOOR_Y = SAND_Y - 2;     // 먹이가 가라앉아 멈추는 높이
static const float MS = 1.15f;             // 베타 크기 (꼬리 끝~입 약 130px ≈ 0.46H)
#define MOUTH (32 * MS * fatScale())     // 몸 중심에서 입까지 (살찌면 같이 커짐)
#define MARGIN (62 * fatScale())         // 화면 끝에서 몸 중심까지 최소 거리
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
// 과식을 안 하면 5분에 1점씩 빠짐 (배고플 땐 두 배). 화면 크기는 점수를 천천히 따라감
float fat = 0, fatShown = 0;
static float fatScale() { return 1.0f + clampf(fatShown, 0, 100) / 100.0f * 0.30f; }  // 50점 1.15배, 100점 1.3배
static float fatSlow() { return 1.0f - clampf(fatShown, 0, 100) / 100.0f * 0.35f; }   // 뚱뚱할수록 느리게

struct Fish {
  float x, y, vx, vy, tx, ty, tTimer, bubbleIn, flipHold, bite, burst, swim, blinkIn, blink, dart, dartIn, afterFeed, scare, scareX;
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
      if (hunger >= 95) fat = fminf(100, fat + 0.3f);  // 배부른데 또 먹으면 과식 (한 번 털면 약 3점, 10번쯤 과식해야 통통)
      hunger = fminf(100, hunger + 5);
      fish.bite = 0.22f;
      addSparks(f.x, f.y, 4);
      if (rnd(0, 1) < 0.5f) addBubble(mouthX + rnd(-4, 4), mouthY - 10, rnd(5.0f, 7.0f), rnd(26, 34));  // 두 입에 한 번꼴
      Serial.printf("[냠]%s 배부름 %.0f 과식 %.1f\n", wasSick ? " 기운을 차리는 중" : "", hunger, fat);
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
  // 진짜 중력 기준으로 잼 (물은 책상이 아니라 중력을 따라 수평이 됨). 켜자마자 1초는 센서가 안정될 때까지 기다림
  // (예전엔 켜질 때 자세를 수평으로 삼았는데, 켜는 순간 손에 들려 있으면 기울어진 채로 기준이 잡혀서 없앰)
  if (t < 1.0f) return;
  float want = clampf(raw, -0.7f, 0.7f);
  if (fabsf(want) < 0.07f) want = 0;  // 4도까지는 무시 (책상이 살짝 기울어 있어도 가만히 있게. 지금 책상은 약 3도)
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
  fat = fmaxf(0, fat - speedMul * dt / 300.0f * (hunger < 30 ? 2 : 1));  // 다이어트: 5분에 1점 (97점 → 보통까지 약 6시간)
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

// 비콘을 기억하거나 잊었을 때 잠깐 보여 주는 글자
static const char *note = nullptr;
static uint32_t noteAt = 0;
static void showNote(const char *s) { note = s; noteAt = millis(); }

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
  drawBetta();
  for (auto &s : sparks) if (s.on) cv->fillCircle((int)s.x, (int)s.y, 1, colk(SPARK_C, clampf(s.life * 4, 0, 1)));

  if (note && millis() - noteAt < 2500) {
    cv->setTextSize(3);
    cv->setTextColor(colk(BUBBLE_HI, 1));
    cv->setCursor((W - (int)strlen(note) * 18) / 2, 70);
    cv->print(note);
  }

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

// ---------- 비콘 먹이통 (블루투스) ----------
// 비콘은 주소(MAC)로 알아봄. iBeacon·Eddystone 형식을 번갈아 보내는 비콘이 많아서, 기억한 주소면 어떤 형식이든 신호로 침
static char bcnKey[13] = "";     // 기억한 비콘 (비었으면 아직 없음)
static int bcnStrong = -100;     // 그 비콘이 지금까지 가장 셌던 값 (비콘마다 세기가 달라서 "가까이" 기준을 여기서 정함)
#define BCN_N 64
static BcnHit bcnHits[BCN_N];
static uint8_t bcnHead = 0;
struct BcnCand { char key[13]; uint32_t at; int8_t rssi; };  // 아직 기억한 비콘이 없을 때: 근처 비콘 후보들
static BcnCand cands[8];
static uint32_t lastBcnFeed = 0;
static volatile uint32_t bcnLastAt = 0;  // 기억한 비콘 신호를 마지막으로 들은 때
// 쓸 비콘이 없는 상태: 등록한 적이 없거나, 15초 넘게 안 들림 (꺼졌거나 다른 비콘으로 바꿈)
static bool bcnGone(uint32_t now) { return !bcnKey[0] || now - bcnLastAt > 15000; }
static bool bcnPrint = false;
static volatile uint32_t advCount = 0;  // 근처 블루투스 신호 받은 횟수 (p 로 볼 때)
static portMUX_TYPE bmux = portMUX_INITIALIZER_UNLOCKED;

static bool looksLikeBeacon(const NimBLEAdvertisedDevice *d) {  // 이어폰·휴대폰이 등록되지 않게 비콘 모양만 받음
  const auto &pl = d->getPayload();
  for (size_t i = 0; i + 1 < pl.size();) {  // [길이][종류][내용...] 이 이어짐
    uint8_t len = pl[i];
    if (!len || i + len >= pl.size()) break;
    const uint8_t *q = &pl[i + 1];
    if (q[0] == 0xFF && len >= 24 && q[1] == 0x4C && q[2] == 0x00 && q[3] == 0x02 && q[4] == 0x15) return true;  // iBeacon
    if (q[0] == 0x16 && len >= 4 && q[1] == 0xAA && q[2] == 0xFE) return true;                                    // Eddystone
    i += len + 1;
  }
  return false;
}
class BeaconCB : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice *d) override {
    advCount = advCount + 1;
    char key[13];
    const uint8_t *a = d->getAddress().getVal();
    for (int i = 0; i < 6; i++) snprintf(key + i * 2, 3, "%02X", a[5 - i]);
    int8_t rssi = (int8_t)d->getRSSI();
    uint32_t now = millis();
    bool mine = bcnKey[0] && strcmp(key, bcnKey) == 0;
    bool like = !mine && bcnGone(now) && looksLikeBeacon(d);
    portENTER_CRITICAL(&bmux);
    if (mine) {
      bcnHits[bcnHead] = {now, rssi}; bcnHead = (bcnHead + 1) % BCN_N; bcnLastAt = now;
    } else if (like) {
      BcnCand *slot = &cands[0];
      for (auto &c : cands) { if (strcmp(c.key, key) == 0) { slot = &c; break; } if (c.at < slot->at) slot = &c; }
      if (strcmp(slot->key, key) != 0 || now - slot->at > 2500 || rssi >= slot->rssi) { memcpy(slot->key, key, 13); slot->at = now; slot->rssi = rssi; }
    }
    portEXIT_CRITICAL(&bmux);
  }
};
static BeaconCB beaconCB;
static void beaconBegin() {
  NimBLEDevice::init("");
  NimBLEScan *sc = NimBLEDevice::getScan();
  sc->setScanCallbacks(&beaconCB, true);  // 같은 신호도 매번 받음
  sc->setActiveScan(false);
  sc->setInterval(100);
  sc->setWindow(100);  // 쉬지 않고 들음
  sc->setMaxResults(0);
  sc->start(0, false, true);
}
static int bcnCopy(BcnHit *out) {  // 받은 신호를 오래된 것부터
  int n = 0;
  portENTER_CRITICAL(&bmux);
  for (int i = 0; i < BCN_N; i++) { const BcnHit &h = bcnHits[(bcnHead + i) % BCN_N]; if (h.at) out[n++] = h; }
  portEXIT_CRITICAL(&bmux);
  return n;
}
static TapView bcnView(uint32_t now) {
  BcnHit h[BCN_N];
  int n = bcnCopy(h);
  return tapView(h, n, now);
}
static void forgetBeacon() {
  portENTER_CRITICAL(&bmux);
  bcnKey[0] = 0; bcnStrong = -100;
  for (auto &h : bcnHits) h.at = 0;
  for (auto &c : cands) c = {};
  portEXIT_CRITICAL(&bmux);
  lastBcnFeed = 0;
  prefs.remove("bcnKey"); prefs.remove("bcnStrong");
  Serial.println("[비콘] 잊음. 새 비콘을 들고 어항을 톡 치면 등록돼요");
  showNote("BEACON RESET");
}
// 쓸 비콘이 없을 때 톡 치면, 바짝 붙어 있는 비콘을 바로 기억함 (비콘을 새것으로 바꿔도 톡 한 번이면 됨)
static bool learnBeacon(uint32_t now) {
  BcnCand best = {"", 0, -127};
  portENTER_CRITICAL(&bmux);
  for (auto &c : cands) if (c.key[0] && c.at && now - c.at < 2500 && c.rssi > best.rssi) best = c;
  if (best.rssi >= REG_DB) { memcpy(bcnKey, best.key, 13); bcnStrong = best.rssi; bcnLastAt = now; for (auto &h : bcnHits) h.at = 0; }
  portEXIT_CRITICAL(&bmux);
  if (best.rssi < REG_DB) return false;
  prefs.putString("bcnKey", bcnKey);
  prefs.putInt("bcnStrong", bcnStrong);
  Serial.printf("[비콘] 기억함 %s (신호 %d)\n", bcnKey, best.rssi);
  showNote("BEACON OK");
  return true;
}
static void scareFish() {
  if (fish.scare > 0) return;
  fish.scare = 0.9f;
  fish.scareX = fish.x < W / 2.0f ? W - MARGIN : MARGIN;  // 반대편으로
  fish.dir = fish.scareX > fish.x ? 1 : -1;
  addBubble(fish.x + fish.dir * MOUTH, fish.y - 10, 5.5f, 30);
  addBubble(fish.x + fish.dir * MOUTH - 6, fish.y - 22, 4.5f, 30);
}
// 톡 = 비콘을 들고 쳤으면 먹이, 아니면 손가락으로 친 것이니 깜짝
// 치는 순간 이미 비콘이 움직이고 있었으면 바로 먹이. 아니면 0.35초 더 들어 보고 정함
// 아직 등록 안 한 비콘을 바짝 대고 있는지 (이때 치는 건 손가락이 아니라 비콘으로 봄)
static bool candNear(uint32_t now) {
  bool y = false;
  portENTER_CRITICAL(&bmux);
  for (auto &c : cands) if (c.key[0] && c.at && now - c.at < 2500 && c.rssi >= REG_DB) y = true;
  portEXIT_CRITICAL(&bmux);
  return y;
}
static void handleTap() {
  static uint32_t tapAt = 0;
  uint32_t now = millis();
  if (t < 2.0f) tapFlag = false;  // 켜진 직후 센서가 처음 잡히는 순간은 "톡"이 아님
  if (tapFlag) { if (!tapAt) tapAt = now; tapFlag = false; }
  static uint32_t modeAt = 0;
  if (!tapAt) {
    if (now - modeAt > 300) { modeAt = now; fingerMode = bcnGone(now) ? !candNear(now) : bcnView(now).best < nearDb(bcnStrong); }
    return;
  }
  TapView w = {0, -127, false};
  bool feed = false, learned = false;
  bool gone = bcnGone(now), far = false;
  if (!gone) {
    w = bcnView(now);
    feed = isBeaconTap(w, bcnStrong, lastBcnFeed ? now - lastBcnFeed : 0xFFFFFFFF);
    far = !feed && w.best < nearDb(bcnStrong);  // 비콘이 다른 방 등 멀리 있으면 없는 것과 같음
  } else {
    feed = learned = learnBeacon(now);
  }
  bool twice = !feed && (gone || far) && tapTwice;  // 비콘이 없거나 멀면 손가락으로 톡톡 두 번 = 먹이
  if (twice) feed = true;
  if (!feed && now - tapAt <= (gone || far ? TWICE_MAX + 60 : 350)) return;
  bool scare = !feed && tapPeak >= ((gone || far) ? FINGER_ONLY_G : FINGER_G);
  Serial.printf("[톡] %s (충격 %.2fg, 비콘 %d번 최고 %d 기준 %d %s, %d ms 만에) @%u\n", feed ? "먹이!" : (scare ? "깜짝!" : "약해서 넘김"),
                (float)tapPeak, w.n, w.best, nearDb(bcnStrong), learned ? "새로 등록" : (gone || far) ? (twice ? "비콘 없음·두 번" : "비콘 없음·한 번") : (w.held ? "손에 듦" : "놓여 있음"), (int)(now - tapAt), (unsigned)tapAt);
  tapAt = 0;
  if (feed) {
    feedRequest = true;
    if (!twice) lastBcnFeed = now;  // 손가락으로 준 먹이는 비콘 연달아 치기로 안 침
    if (!gone && w.best > bcnStrong) { bcnStrong = w.best; prefs.putInt("bcnStrong", bcnStrong); }
  } else if (scare) scareFish();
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
  tiltAxis = prefs.getInt("tiltAxis", 0);
  tiltSign = prefs.getInt("tiltSign", 1);
  tapG = prefs.getFloat("tapG", 0.10f);
  prefs.getString("bcnKey", bcnKey, sizeof(bcnKey));
  bcnStrong = prefs.getInt("bcnStrong", -100);
  setenv("TZ", "KST-9", 1);  // 한국 시간
  tzset();

  fish = {W * 0.5f, H * 0.7f, 6, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 3, 0, 0, 3, 0, 0, 0, 1, false, false};
  others[0] = {W * 0.25f, H * 0.35f, 0, 0, 0, 0, 0, 0, 0, 1.0f, 1, TANG};
  others[1] = {W * 0.70f, H * 0.45f, 0, 0, 0, 0, 0, 1.5f, 0, 1.0f, -1, ANGEL};
  others[2] = {W * 0.55f, H * 0.30f, 0, 0, 0, 0, 0, 3.0f, 0, 1.0f, 1, GUPPY};
  for (auto &f : foods) f.on = false;
  for (auto &b : bubbles) b.on = false;
  for (auto &s : sparks) s.on = false;

  beaconBegin();
  xTaskCreatePinnedToCore(imuTask, "imu", 4096, nullptr, 1, nullptr, 0);  // 톡톡 감지는 다른 코어에서
  for (int i = 0; i < 100 && !imuReady; i++) delay(10);  // 센서가 켜질 때까지 최대 1초 (안 켜져도 뒤에서 계속 다시 켬)
  delay(100);
  Serial.printf("물고기 어항 v" FW_VERSION " 시작. 배부름 %.0f, 톡톡 센서 %s, 비콘 %s\n", hunger, imuReady ? "켜짐" : "다시 켜는 중",
                bcnKey[0] ? bcnKey : "아직 없음 (비콘을 들고 톡 치면 등록)");
}

void loop() {
  static uint32_t last = millis(), lastSave = millis(), lastBtn = 0, fpsAt = millis(), feedAt = 0;
  static int frames = 0;
  static bool debugLog = false;  // 시리얼 d로 켜고 끔
  static bool prevBtn = true, counting = false;

  // BOOT 버튼: 짧게 누르면 먹이, 3초 누르면 기억한 비콘 잊기
  bool btn = digitalRead(BOOT_BTN);
  static bool longDone = false;
  if (!btn && prevBtn) { lastBtn = millis(); longDone = false; }
  if (!btn && !longDone && millis() - lastBtn > 3000) { longDone = true; forgetBeacon(); }
  if (btn && !prevBtn && !longDone && millis() - lastBtn > 30) { feedRequest = true; Serial.println("[먹이] 보드 BOOT 버튼"); }
  prevBtn = btn;

  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == 'f') { feedRequest = true; Serial.println("[먹이] 시리얼 f"); }
    if (ch == 'p') { bcnPrint = !bcnPrint; Serial.printf("[비콘] 신호 보기 %s\n", bcnPrint ? "켬" : "끔"); }
    if (ch == 'B') forgetBeacon();
    if (ch == '<' || ch == '>') { tapG = constrain(tapG + (ch == '>' ? 0.01f : -0.01f), 0.03f, 0.5f); prefs.putFloat("tapG", tapG);
                                  Serial.printf("[톡] 기준 %.2fg\n", (float)tapG); }
    if (ch == 'S') {  // 지금 화면을 컴퓨터로 보냄 (그림 확인용)
      const uint8_t *q = (const uint8_t *)cv->getFramebuffer();
      size_t left = PANEL_W * PANEL_H * 2;
      Serial.printf("\n@SHOT %u\n", (unsigned)left);
      for (uint32_t s0 = millis(); left && millis() - s0 < 4000;) {
        size_t n = Serial.write(q, left > 512 ? 512 : left);
        q += n; left -= n;
        if (!n) delay(1);
      }
      Serial.println();
    }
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
  static uint32_t lastPrint = 0, envAt = 0;
  if (bcnPrint && tapFlag) envAt = millis();
  if (envAt && millis() - envAt > 900) {  // 톡 하나의 흔들림 모양 (두 번 치기 기준을 맞출 때 봄)
    envAt = 0;
    Serial.print("E");
    uint32_t b1 = finger.bin;
    for (uint32_t b = b1 - 150; b != b1; b++) Serial.printf(" %d", finger.env[b & 255]);
    Serial.println();
  }
  handleTap();
  if (bcnPrint && !bcnKey[0] && millis() - lastPrint > 1000) {  // 등록 전: 근처에 어떤 비콘이 보이는지
    lastPrint = millis();
    BcnCand c[8];
    portENTER_CRITICAL(&bmux);
    memcpy(c, cands, sizeof(c));
    portEXIT_CRITICAL(&bmux);
    Serial.printf("[비콘] 블루투스 신호 %u번, 비콘 후보:", (unsigned)advCount);
    for (auto &x : c) if (x.key[0] && lastPrint - x.at < 2500) Serial.printf(" %s(%d)", x.key, x.rssi);
    Serial.println();
    advCount = 0;
  }
  if (bcnPrint && bcnKey[0]) {  // 받은 신호를 하나도 빼지 않고 보여 줌 (시각, 세기). 판정 규칙을 컴퓨터에서 다시 돌려 볼 때 씀
    static uint8_t rawTail = 0;
    char line[200]; int ln = 0;
    portENTER_CRITICAL(&bmux);
    uint8_t head = bcnHead;
    static BcnHit got[BCN_N]; int gn = 0;
    while (rawTail != head) { got[gn++] = bcnHits[rawTail]; rawTail = (rawTail + 1) % BCN_N; }
    portEXIT_CRITICAL(&bmux);
    for (int i = 0; i < gn && ln < 180; i++) ln += snprintf(line + ln, sizeof(line) - ln, " %u:%d", (unsigned)got[i].at, got[i].rssi);
    if (gn) Serial.printf("R%s\n", line);
  }
  if (bcnPrint && bcnKey[0] && millis() - lastPrint > 500) {
    lastPrint = millis();
    TapView w = bcnView(lastPrint);
    Serial.printf("[비콘] %d번 최고 %d 기준 %d %s\n", w.n, w.best, nearDb(bcnStrong), w.held ? "손에 듦" : "놓여 있음");
  }
  if (feedRequest) {
    feedRequest = false;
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
      Serial.printf("[화면] 초당 %.1f장 그리기 %.1fms 전송 %.1fms | 베타 x=%.0f y=%.0f 속도 %.0f 배부름 %.0f 과식 %.0f 크기 %.2f배 기울기 %.0f도 (센서 x%.2f y%.2f z%.2f) 최대흔들림 %.2fg 센서 %s(다시 켬 %u번) %s\n",
                    frames * 1000.0f / (now - fpsAt), drawUs / 1000.0f / frames, flushUs / 1000.0f / frames, fish.x, fish.y,
                    hypotf(fish.vx, fish.vy), hunger, fat, fatScale(), tiltA * 57.3f, (float)gX, (float)gY, (float)gZ, (float)jMax, imuReady ? "정상" : "멈춤", (unsigned)imuRestarts, isNight() ? "밤" : "낮");
    drawUs = flushUs = 0;
    jMax = 0;
    frames = 0;
    fpsAt = now;
  }
  if (now - lastSave > 60000) { saveHunger(); lastSave = now; }
}
