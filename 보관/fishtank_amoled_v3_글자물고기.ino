// 물고기 어항 v3 — Waveshare ESP32-S3-Touch-AMOLED-1.64 (희동이 보드) + 크리스탈 큐브
// 움직임은 레퍼런스(@_re_pete) 영상을 0.2초 간격으로 측정한 값에 맞춤 (어항 높이 H 기준):
//   물고기 길이 0.5H, 먹이 볼 때 속도 0.15~0.17H/초, 처음 반응 0.24H/초, 1~2초마다 좌우로 휙휙,
//   위아래 ±0.12H, 먹이 10여 개를 4~5초에 다 먹음, 먹이는 위쪽 40% 안에서 먹힘, 평소엔 0.03H/초로 떠다님
// 디자인은 레퍼런스와 다르게: 그라데이션 물고기, 꿈틀거리는 몸, 깜빡이는 눈, 먹을 때 벌어지는 입,
//   반짝이는 물방울, 먹힐 때 튀는 불꽃, 수초 3줄과 자갈
//
// 먹이: 먹이통(M5StickS3)을 털기 / BOOT 버튼 / 시리얼 f (h 배부르게, s 굶기기, x 시간 720배)
// 되돌리기: 희동이/보드백업/되돌리기_안내.md

#include <Arduino_GFX_Library.h>
#include "FreeMonoBold18pt7b.h"
#include "FreeMonoBold12pt7b.h"
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include "fishtank_types.h"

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
static const int FLOOR_Y = H - 10;
static const int CH = 21;                 // 물고기 글자 한 칸 (18pt)
static const int FISH_LEN = 7 * CH;       // 147px ≈ 0.52H
// 측정값 → 픽셀/초
static const float SP_IDLE = 0.09f * H;   // 평소 아래쪽에서 느긋하게
static const float SP_DART = 0.20f * H;   // 평소에 가끔 옆으로 휙
static const float SP_FEED = 0.22f * H;   // 먹이 먹으면서 이리저리
static const float SP_BURST = 0.38f * H;  // 먹이를 보고 아래에서 확 치고 올라올 때
static const float SP_SINK = 0.05f * H;   // 다 먹고 다시 아래로 천천히

Arduino_DataBus *bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCK, LCD_D0, LCD_D1, LCD_D2, LCD_D3);
Arduino_CO5300 *panel = new Arduino_CO5300(bus, LCD_RST, 0, PANEL_W, PANEL_H, PANEL_X_OFFSET, 0, PANEL_X_OFFSET, 0);
Arduino_Canvas *cv = new Arduino_Canvas(PANEL_W, PANEL_H, panel);
Preferences prefs;

// ---------- 도우미 ----------
static float rnd(float a, float b) { return a + (b - a) * (esp_random() / 4294967295.0f); }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static float mixf(float a, float b, float u) { return a + (b - a) * u; }
static uint16_t rgb(float r, float g, float b, float k = 1.0f) {
  uint8_t R = (uint8_t)clampf(r * k, 0, 255), G = (uint8_t)clampf(g * k, 0, 255), B = (uint8_t)clampf(b * k, 0, 255);
  return ((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3);
}
static Col mix(Col a, Col b, float u) { return {mixf(a.r, b.r, u), mixf(a.g, b.g, u), mixf(a.b, b.b, u)}; }

// 빛나는 글자 하나
static void glowChar(char ch, int x, int baseY, Col c, float k, int spread) {
  char s[2] = {ch, 0};
  cv->setTextColor(rgb(c.r, c.g, c.b, 0.20f * k));
  for (int d = 1; d <= spread; d++) {
    cv->setCursor(x - d, baseY); cv->print(s);
    cv->setCursor(x + d, baseY); cv->print(s);
    cv->setCursor(x, baseY - d); cv->print(s);
    cv->setCursor(x, baseY + d); cv->print(s);
  }
  cv->setTextColor(rgb(c.r, c.g, c.b, k));
  cv->setCursor(x, baseY);
  cv->print(s);
}

// ---------- 상태 ----------
const float RATE = 100.0f / (16 * 3600);  // 배부름 감소: 실제 시간 16시간이면 100 → 0
float hunger = 100, speedMul = 1, t = 0;

struct Fish {
  float x, y, vx, vy, tx, ty, tTimer, bubbleIn, flipHold, bite, burst, swim, blinkIn, blink, dart, dartIn, afterFeed;
  int dir; bool hasTarget, feeding;
} fish;
struct Food { float x, y, vx, vy, r, ph, age, rest; bool yellow, on; };
struct Bubble { float x, y, r, vy, ph, linger; bool on; };
struct Spark { float x, y, vx, vy, life; bool on; };
Food foods[64];
Bubble bubbles[48];
Spark sparks[40];
volatile bool feedRequest = false;
volatile int lastRssi = 0, lastSeq = -1;

static void addBubble(float x, float y, float r, float vy) {
  for (auto &b : bubbles) if (!b.on) { b = {x, y, r, vy, rnd(0, 6), rnd(0.3f, 0.8f), true}; return; }
}
static void addSparks(float x, float y, int n) {
  for (auto &s : sparks) {
    if (n <= 0) break;
    if (s.on) continue;
    float a = rnd(0, 6.283f), v = rnd(25, 60);
    s = {x, y, cosf(a) * v, sinf(a) * v, rnd(0.25f, 0.45f), true};
    n--;
  }
}

// 먹이: 화면 위 바깥에서 두 무리로 10~12알이 쏟아져 들어와, 빠르게 떨어지다 물속에서 느려짐
static void dropFood(float x) {
  float cx[2] = {clampf(x - rnd(25, 55), 30, W - 30), clampf(x + rnd(25, 55), 30, W - 30)};
  int n = (int)rnd(10, 13), made = 0;
  for (; made < n; made++) {
    // 빈자리, 없으면 가장 오래된 먹이 자리를 씀 (몇 번을 털어도 항상 새 먹이가 나오게)
    Food *slot = nullptr;
    for (auto &f : foods) if (!f.on) { slot = &f; break; }
    if (!slot) {
      slot = &foods[0];
      for (auto &f : foods) if (f.age > slot->age) slot = &f;
    }
    int g = made % 2;
    *slot = {cx[g] + rnd(-16, 16), rnd(-24, -4), rnd(-12, 12), rnd(55, 75), rnd(3.6f, 4.6f), rnd(0, 6), -made * 0.04f, 0,
             (esp_random() & 1) != 0, true};
  }
  fish.burst = 1.0f;  // 처음 알아챌 때 확 튀어나감
  Serial.printf("[먹이] 뿌림 %d알\n", made);
}
static void saveHunger() { prefs.putFloat("hunger", hunger); }

// ---------- 움직임 ----------
static void update(float dt) {
  t += dt;
  hunger = clampf(hunger - RATE * speedMul * dt, 0, 100);
  bool sick = hunger <= 0;

  float mouthX = fish.x + fish.dir * (FISH_LEN / 2.0f), mouthY = fish.y;
  Food *goal = nullptr;
  float best = 1e9;
  for (auto &f : foods) {
    if (!f.on || f.age < 0.35f || f.y < 2) continue;  // 물에 들어온 걸 보고 0.35초 뒤 알아챔
    float d = hypotf(f.x - mouthX, (f.y - mouthY) * 1.3f);
    if (d < best) { best = d; goal = &f; }
  }
  // 다 먹었으면 위에서 잠깐 머물다가 천천히 내려감
  if (fish.feeding && !goal) { fish.afterFeed = rnd(1.2f, 2.0f); fish.hasTarget = false; }
  fish.feeding = goal != nullptr;
  fish.afterFeed = fmaxf(0, fish.afterFeed - dt);
  fish.burst = fmaxf(0, fish.burst - dt * 0.5f);

  float tx, ty, sp;
  if (goal) {
    int wantDir = goal->x >= fish.x ? 1 : -1;
    tx = goal->x - wantDir * (FISH_LEN / 2.0f - 6);  // 입이 먹이에 닿게
    ty = goal->y;
    sp = sick ? 0.05f * H : mixf(SP_FEED, SP_BURST, fish.burst);
  } else {
    // 평소: 아래쪽(0.60~0.80H)에서 느긋하게 놀다가, 먹이가 오면 위로 확 올라감. 배고프면 더 아래에서 느리게
    float y0 = hunger < 30 ? 0.70f * H : 0.60f * H, y1 = hunger < 30 ? 0.86f * H : 0.80f * H;
    if (sick) { y0 = y1 = FLOOR_Y - 18.0f; }
    fish.tTimer -= dt;
    fish.dartIn -= dt;
    fish.dart = fmaxf(0, fish.dart - dt);
    bool newTarget = !fish.hasTarget || fish.tTimer <= 0 || hypotf(fish.tx - fish.x, fish.ty - fish.y) < 14;
    // 4~8초마다 한 번씩 반대편으로 휙 튀어나감 (아래쪽에 내려와 있을 때만)
    if (!sick && hunger >= 30 && fish.afterFeed <= 0 && fish.y > y0 - 10 && fish.dartIn <= 0) {
      fish.dart = 0.9f; fish.dartIn = rnd(4, 8); newTarget = true;
    }
    if (newTarget) {
      float lo = FISH_LEN / 2.0f + 8, hi = W - FISH_LEN / 2.0f - 8;
      // 지금 위치에서 최소 80px 떨어진 곳으로 (제자리에서 머뭇거리지 않게)
      float nx = rnd(lo, hi);
      for (int i = 0; i < 4 && fabsf(nx - fish.x) < 80; i++) nx = rnd(lo, hi);
      if (fish.dart > 0) nx = fish.x < W / 2.0f ? rnd(W * 0.62f, hi) : rnd(lo, W * 0.38f);
      fish.tx = nx;
      fish.ty = rnd(y0, y1);
      fish.tTimer = rnd(3, 6);
      fish.hasTarget = true;
    }
    tx = fish.tx; ty = fish.ty;
    sp = sick ? 3 : (hunger < 30 ? SP_IDLE * 0.6f : (fish.dart > 0 ? SP_DART : SP_IDLE));
    if (fish.afterFeed > 0) { tx = fish.x + fish.dir * 10; ty = fish.y; sp = 0.04f * H; }  // 먹고 나서 잠깐 머묾
    else if (fish.y < y0 - 10 && fish.dart <= 0) sp = SP_SINK;                           // 위에서 천천히 내려옴
  }

  float dx = tx - fish.x, dy = ty - fish.y, dl = hypotf(dx, dy);
  if (dl < 0.001f) dl = 1;
  float want = dl < 4 ? 0 : sp * clampf(dl / 30, 0.35f, 1);
  float k = fminf(1, dt * (goal ? 5.0f : (fish.dart > 0 ? 4.0f : 2.0f)));  // 먹이 볼 땐 확확 방향을 바꿈
  fish.vx += (dx / dl * want - fish.vx) * k;
  fish.vy += (dy / dl * want - fish.vy) * k;
  fish.x = clampf(fish.x + fish.vx * dt, FISH_LEN / 2.0f + 4, W - FISH_LEN / 2.0f - 4);
  fish.y = clampf(fish.y + fish.vy * dt, 26, FLOOR_Y - 16);

  // 방향: 먹이 볼 땐 0.12초, 평소엔 0.35초 반대로 가면 뒤집음
  int moving = fish.vx > 3 ? 1 : (fish.vx < -3 ? -1 : 0);
  if (goal) moving = goal->x >= fish.x ? 1 : -1;
  if (moving && moving != fish.dir) {
    fish.flipHold += dt;
    if (fish.flipHold > (goal ? 0.12f : 0.35f)) { fish.dir = moving; fish.flipHold = 0; }
  } else fish.flipHold = 0;

  // 헤엄 리듬: 빠를수록 몸이 빠르게 꿈틀
  float speed = hypotf(fish.vx, fish.vy);
  fish.swim += dt * (2.5f + speed * 0.18f);
  fish.bite = fmaxf(0, fish.bite - dt);
  // 눈 깜빡임
  fish.blinkIn -= dt;
  if (fish.blinkIn <= 0) { fish.blink = 0.14f; fish.blinkIn = rnd(2.5f, 6); }
  fish.blink = fmaxf(0, fish.blink - dt);

  // 먹기
  mouthX = fish.x + fish.dir * (FISH_LEN / 2.0f);
  for (auto &f : foods) {
    if (!f.on || f.age < 0) continue;
    if (fabsf(f.x - mouthX) < 16 && fabsf(f.y - mouthY) < 14) {
      f.on = false;
      bool wasSick = hunger <= 0;
      hunger = fminf(100, hunger + 5);
      fish.bite = 0.22f;
      addSparks(f.x, f.y, 5);
      // 먹을 때 뻐끔: 두 입에 한 번꼴로 기포 하나
      if (rnd(0, 1) < 0.5f) addBubble(mouthX + rnd(-4, 4), mouthY - 12, rnd(5.0f, 7.0f), rnd(26, 34));
      Serial.println(wasSick ? "[냠] 기운을 차리는 중" : "[냠]");
      saveHunger();
    }
  }

  // 먹이: 위에서 빠르게 떨어져 들어오다가 물속에서 점점 느려져 0.05H/초로 천천히 가라앉음
  for (auto &f : foods) {
    if (!f.on) continue;
    f.age += dt;
    if (f.age < 0) continue;  // 아직 안 들어옴 (조금씩 시간차)
    if (f.y < FLOOR_Y - 5) {
      float term = 0.05f * H + (f.r - 3.6f) * 2;
      f.vy += (term - f.vy) * fminf(1, dt * (f.y < 0 ? 0.3f : 1.6f));  // 수면 위에선 거의 그대로, 물속에선 감속
      f.vx *= 1 - fminf(1, dt * 1.2f);
      f.x = clampf(f.x + f.vx * dt + sinf(t * 1.7f + f.ph) * 4.0f * dt, 8, W - 8);
      f.y += f.vy * dt;
    } else f.rest += dt;
    if (f.rest > 12 || f.age > 90) f.on = false;
  }

  // 물방울: 평소엔 3~5초마다 큰 방울 하나(가끔 두 개), 먹이를 쫓는 동안엔 0.8~1.4초마다 하나
  fish.bubbleIn -= dt;
  if (fish.bubbleIn <= 0 && !sick) {
    float bx = mouthX + fish.dir * 4, by = mouthY - 14;
    if (fish.feeding) {
      addBubble(bx + rnd(-4, 4), by, rnd(4.5f, 6.0f), rnd(24, 32));
      fish.bubbleIn = rnd(0.8f, 1.4f);
    } else {
      addBubble(bx, by, rnd(6.0f, 7.5f), rnd(20, 28));
      if (rnd(0, 1) < 0.2f) addBubble(bx, by + 15, rnd(5.0f, 6.5f), rnd(20, 28));
      fish.bubbleIn = hunger >= 30 ? rnd(3.0f, 5.0f) : rnd(6, 10);
    }
  }
  for (auto &b : bubbles) {
    if (!b.on) continue;
    if (b.y > 14) {
      b.y -= b.vy * dt;
      b.x += sinf(t * 2.0f + b.ph) * 6 * dt;
      b.r = fminf(b.r + dt * 0.8f, 10.0f);  // 올라갈수록 커짐 (수면 근처 지름 약 20px)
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

// ---------- 그리기 ----------
static const Col TAIL_C{0, 235, 205}, HEAD_C{175, 120, 255};       // 청록 → 보라
static const Col SICK_C{120, 130, 138}, BUBBLE_C{90, 170, 255}, BUBBLE_HI{220, 240, 255};
static const Col WEED_A{30, 200, 110}, WEED_B{150, 255, 120}, PEBBLE_C{120, 90, 60};
static const Col FOOD_O{255, 150, 40}, FOOD_Y{255, 220, 90}, SPARK_C{255, 240, 180};

static void drawWeed(float x, int n, float ph) {
  cv->setFont(&FreeMonoBold12pt7b);
  for (int i = 0; i < n; i++) {
    float u = (float)i / (n - 1);
    float sway = sinf(t * 1.2f + ph + i * 0.8f) * (0.8f + i * 1.6f);
    glowChar(i % 2 == 0 ? ')' : '(', (int)(x + sway), FLOOR_Y - 4 - i * 15, mix(WEED_A, WEED_B, u), 1, 1);
  }
}

static void drawFish() {
  bool sick = hunger <= 0;
  float bright = sick ? 1 : clampf(0.45f + hunger / 45, 0.45f, 1);
  // 오른쪽을 볼 때 꼬리→머리: > < ( ( ( [눈] 입. 왼쪽은 거울
  const char body[7] = {'>', '<', '(', '(', '(', ' ', '>'};
  const char bodyL[7] = {'<', '>', ')', ')', ')', ' ', '<'};
  float left = fish.x - FISH_LEN / 2.0f;
  int baseY = (int)(fish.y + 9);
  float amp = 2.0f + clampf(hypotf(fish.vx, fish.vy) / 20, 0, 4.0f);  // 빠를수록 크게 꿈틀
  cv->setFont(&FreeMonoBold18pt7b);
  for (int i = 0; i < 7; i++) {
    // i = 몸에서의 순서(0 꼬리 ~ 6 입). 화면 위치는 방향에 따라
    int slot = fish.dir > 0 ? i : 6 - i;
    float tailW = (6 - i) / 6.0f;  // 꼬리 쪽일수록 크게 흔들림
    float wave = sinf(fish.swim * 6.0f - i * 0.9f) * amp * tailW;
    Col c = sick ? SICK_C : mix(TAIL_C, HEAD_C, i / 6.0f);
    char ch = fish.dir > 0 ? body[i] : bodyL[i];
    if (i == 6 && fish.bite > 0) ch = fish.dir > 0 ? '<' : '>';  // 먹을 때 입이 벌어짐
    if (ch == ' ') continue;
    glowChar(ch, (int)(left + slot * CH), (int)(baseY + wave), c, bright, 2);
  }
  // 눈 (글자 대신 직접 그림: 깜빡임)
  int eyeSlot = fish.dir > 0 ? 5 : 1;
  int ex = (int)(left + eyeSlot * CH + CH / 2), ey = (int)(fish.y - 1);
  Col ec = sick ? SICK_C : HEAD_C;
  if (sick) {
    cv->drawLine(ex - 4, ey - 4, ex + 4, ey + 4, rgb(ec.r, ec.g, ec.b));
    cv->drawLine(ex - 4, ey + 4, ex + 4, ey - 4, rgb(ec.r, ec.g, ec.b));
  } else if (fish.blink > 0) {
    cv->drawFastHLine(ex - 5, ey, 11, rgb(ec.r, ec.g, ec.b, bright));
  } else {
    cv->fillCircle(ex, ey, 7, rgb(ec.r, ec.g, ec.b, 0.25f * bright));
    cv->drawCircle(ex, ey, 5, rgb(ec.r, ec.g, ec.b, bright));
    cv->fillCircle(ex + fish.dir * 1, ey, 2, rgb(255, 255, 255, bright));  // 눈동자
  }
}

uint32_t drawUs = 0, flushUs = 0;
static void draw() {
  uint32_t t0 = micros();
  cv->fillScreen(0x0000);

  // 바닥 자갈 (은은하게)
  for (int i = 0; i < 14; i++) {
    int px = 18 + i * 31 + (i * 13) % 11, r = 2 + (i * 7) % 3;
    cv->fillCircle(px, FLOOR_Y + 2, r, rgb(PEBBLE_C.r, PEBBLE_C.g, PEBBLE_C.b, 0.6f));
  }
  drawWeed(W * 0.16f, 5, 0.0f);
  drawWeed(W * 0.24f, 3, 1.7f);
  drawWeed(W * 0.80f, 4, 3.1f);

  // 먹이
  for (auto &f : foods) {
    if (!f.on || f.age < 0) continue;
    Col c = f.yellow ? FOOD_Y : FOOD_O;
    float a = f.rest > 8 ? fmaxf(0, 1 - (f.rest - 8) / 4) : 1;
    float tw = 0.85f + 0.15f * sinf(t * 7 + f.ph);  // 반짝임
    cv->fillCircle((int)f.x, (int)f.y, (int)(f.r + 3), rgb(c.r, c.g, c.b, 0.18f * a));
    cv->fillCircle((int)f.x, (int)f.y, (int)f.r, rgb(c.r, c.g, c.b, a * tw));
    cv->drawPixel((int)f.x - 1, (int)f.y - 1, rgb(255, 255, 230, a));
  }
  // 물방울: 테두리 + 반짝이는 점
  for (auto &b : bubbles) {
    if (!b.on) continue;
    int bx = (int)b.x, by = (int)b.y, r = (int)(b.r + 0.5f);
    cv->drawCircle(bx, by, r + 2, rgb(BUBBLE_C.r, BUBBLE_C.g, BUBBLE_C.b, 0.22f));  // 은은한 빛
    cv->drawCircle(bx, by, r, rgb(BUBBLE_C.r, BUBBLE_C.g, BUBBLE_C.b));               // 두꺼운 테두리
    cv->drawCircle(bx, by, r - 1, rgb(BUBBLE_C.r, BUBBLE_C.g, BUBBLE_C.b, 0.75f));
    int hr = r >= 7 ? 2 : 1;                                                           // 반짝이는 점
    cv->fillCircle((int)(b.x - b.r * 0.4f), (int)(b.y - b.r * 0.4f), hr, rgb(BUBBLE_HI.r, BUBBLE_HI.g, BUBBLE_HI.b));
  }
  drawFish();
  // 먹힐 때 불꽃
  for (auto &s : sparks) if (s.on) cv->fillCircle((int)s.x, (int)s.y, 1, rgb(SPARK_C.r, SPARK_C.g, SPARK_C.b, clampf(s.life * 3, 0, 1)));

#if CUBE_MIRROR
  uint16_t *fb = cv->getFramebuffer();
  static uint16_t tmp[PANEL_W];
  for (int r = 0; r < PANEL_H / 2; r++) {
    uint16_t *a = fb + r * PANEL_W, *b = fb + (PANEL_H - 1 - r) * PANEL_W;
    memcpy(tmp, a, sizeof(tmp));
    memcpy(a, b, sizeof(tmp));
    memcpy(b, tmp, sizeof(tmp));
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
  Serial.setTxTimeoutMs(0);  // 맥이 기록을 안 읽어도 기다리지 않고 버림 (기다리면 7초쯤 화면이 멈춤)
  pinMode(BOOT_BTN, INPUT_PULLUP);
  if (!cv->begin()) Serial.println("화면 시작 실패");  // 화면 전송 40MHz (기본값. 80MHz는 안정성 확인 전이라 쓰지 않음)
  cv->setRotation(ROTATE_180 ? 3 : 1);
  panel->setBrightness(255);
  cv->fillScreen(0x0000);
  cv->flush();

  prefs.begin("fishtank", false);
  hunger = prefs.getFloat("hunger", 100);

  fish = {W * 0.5f, H * 0.7f, 6, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 3, 0, 0, 3, 0, 1, false, false};
  for (auto &f : foods) f.on = false;
  for (auto &b : bubbles) b.on = false;
  for (auto &s : sparks) s.on = false;

  WiFi.mode(WIFI_STA);
  if (esp_now_init() == ESP_OK) esp_now_register_recv_cb(onEspNow);
  Serial.printf("물고기 어항 v3 시작. 배부름 %.0f\n", hunger);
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

  // 먹이를 다 먹는 데 걸린 시간 (레퍼런스 4~5초와 비교용)
  if (counting) {
    int left = 0;
    for (auto &f : foods) left += f.on;
    if (left == 0) { Serial.printf("[측정] 먹이를 다 먹는 데 %.1f초\n", (now - feedAt) / 1000.0f); counting = false; }
  }

  frames++;
  if (now - fpsAt >= 2000) {
    if (debugLog)
    Serial.printf("[화면] 초당 %.1f장 그리기 %.1fms 전송 %.1fms | 물고기 x=%.0f y=%.0f 속도 %.0f 배부름 %.0f\n",
                  frames * 1000.0f / (now - fpsAt), drawUs / 1000.0f / frames, flushUs / 1000.0f / frames, fish.x, fish.y,
                  hypotf(fish.vx, fish.vy), hunger);
    drawUs = flushUs = 0;
    frames = 0;
    fpsAt = now;
  }
  if (now - lastSave > 60000) { saveHunger(); lastSave = now; }
}
