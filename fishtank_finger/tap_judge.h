#pragma once
// 톡 한 번이 "비콘으로 친 것(먹이)"인지 "손가락으로 친 것(깜짝)"인지 정하는 규칙
// 보드 없이도 시험할 수 있게 따로 뺌
//
// 2026-12-16 실측 (신호 3300번, 18분): 비콘은 블루투스 채널 세 개로 번갈아 신호를 보내고, 채널마다 세기가 다름.
//   - 놓아두면: 세 가지 값만 계속 나옴 (예: -43~-44, -45, -49). 그래서 가장 센 값과 약한 값의 차이만 보면 "움직인다"로 잘못 봄
//   - 손에 들면: 온갖 값이 다 나옴 (-41 ~ -64)
// → 최근 신호가 "폭 1짜리 값 세 무리" 안에 다 들어가면 놓아둔 것, 벗어나는 값이 있으면 손에 든 것
#include <algorithm>
#include <stdint.h>

#define JUDGE_N 13       // 최근 신호 이만큼을 봄 (1초에 3번 오는 비콘이면 약 4초)
#define JUDGE_MS 16000   // 신호를 띄엄띄엄 보내는 비콘(앱에서 설정 안 바꾼 것)도 되게 이만큼까지 거슬러 봄
#define HOLD_MS 1000     // 손이 잠깐 멈춰도 이만큼은 계속 든 것으로 봄
#define NEAR_TOP -66     // "가까이"의 가장 엄한 기준
#define NEAR_LOW -80     // 신호가 약한 비콘이어도 이보다 멀면 안 받음
#define NEAR_BELOW 14    // 그 비콘이 지금까지 가장 셌던 값에서 이만큼 아래까지를 "가까이"로 봄 (비콘마다 세기가 달라서)
#define REG_DB -65       // 처음 등록할 때: 이만큼은 가까워야 함
#define CHAIN_MS 3000    // 비콘으로 치고 이 시간 안에 또 치면 이어서 먹이

struct BcnHit { uint32_t at; int8_t rssi; };
static inline int nearDb(int strongest) { return std::max(NEAR_LOW, std::min(NEAR_TOP, strongest - NEAR_BELOW)); }

// 다른 신호와 부딪혀 혼자 뚝 떨어진 값(-80 같은 것)은 뺌
static inline int dropWeak(int8_t *v, int n) {
  if (!n) return 0;
  std::sort(v, v + n);
  int mid = v[n / 2], k = 0;
  for (int i = 0; i < n; i++) if (v[i] > mid - 18) v[k++] = v[i];
  return k;
}
// 신호를 폭 1짜리 무리로 묶을 때 무리가 최소 몇 개 필요한지 (v 는 정렬돼 있어야 함). 놓아두면 채널 수만큼, 세 개면 충분
static inline int groups(const int8_t *v, int n) {
  int g = 0, start = -1000;
  for (int i = 0; i < n; i++) if (v[i] > start + 1) { g++; start = v[i]; }
  return g;
}
// h: 오래된 것부터 정렬된 신호. now 이전 것만 봄
static inline bool heldAt(const BcnHit *h, int n, uint32_t now) {
  while (n && (int32_t)(h[n - 1].at - now) > 0) n--;
  int8_t v[64]; int k = 0;
  for (int i = n - 1; i >= 0 && k < JUDGE_N && now - h[i].at < JUDGE_MS; i--) v[k++] = h[i].rssi;
  k = dropWeak(v, k);
  if (k < 6) return k > 0;  // 신호가 너무 적어 알 수 없으면 든 것으로 (먹이가 안 나오는 것보다 나음)
  if (groups(v, k) > 3) return true;
  // 방금 집어 든 경우: 얼마 전까지 나오던 값에서 벗어난 신호가 두 개 이상
  int8_t ref[64]; int rn = 0;
  for (int i = n - 1; i >= 0 && i >= n - 40; i--) if (now - h[i].at >= 1500) ref[rn++] = h[i].rssi;
  rn = dropWeak(ref, rn);
  if (rn < 12 || groups(ref, rn) > 3) return false;
  int8_t rec[64]; int cn = 0, far = 0;
  for (int i = n - 1; i >= 0 && now - h[i].at < 1500; i--) rec[cn++] = h[i].rssi;
  cn = dropWeak(rec, cn);
  for (int i = 0; i < cn; i++) {
    bool nearRef = false;
    for (int j = 0; j < rn; j++) if (abs(rec[i] - ref[j]) <= 1) nearRef = true;
    far += !nearRef;
  }
  return far >= 2;
}
struct TapView { int n, best; bool held; };
static inline TapView tapView(const BcnHit *h, int n, uint32_t now) {
  TapView r{0, -127, false};
  for (int i = 0; i < n; i++) if ((int32_t)(now - h[i].at) >= 0 && now - h[i].at < 2500) { r.n++; r.best = std::max(r.best, (int)h[i].rssi); }
  if (r.n < 3) for (int i = 0; i < n; i++) if ((int32_t)(now - h[i].at) >= 0 && now - h[i].at < 5000) r.best = std::max(r.best, (int)h[i].rssi);  // 띄엄띄엄 보내는 비콘
  for (int d = 0; d <= HOLD_MS && !r.held; d += 250) r.held = heldAt(h, n, now - d);
  return r;
}
// sinceFeed = 마지막으로 비콘으로 쳐서 먹이 준 뒤 지난 시간(ms). 없으면 아주 큰 값
static inline bool isBeaconTap(const TapView &w, int strongest, uint32_t sinceFeed) {
  if (w.best < nearDb(strongest)) return false;
  return w.held || sinceFeed < CHAIN_MS;
}

// ── 손가락 톡 (비콘이 없거나 멀 때): 한 번 = 깜짝, 두 번 = 먹이 ──
// 2026-12-17 실측: 손가락 톡은 0.01~0.02초짜리 뾰족한 흔들림이고 앞뒤는 거의 0. 세기는 0.03~1.2g 로 들쭉날쭉, 두 번 치는 간격은 0.15~0.3초
#define TWICE_MIN 130    // 두 번째 톡은 첫 톡에서 이만큼(ms) 뒤부터
#define TWICE_MAX 500    // 이만큼(ms) 안에 와야 함
#define SPIKE_G 0.03f    // 이만큼 뾰족하게 흔들리면 톡 후보
#define PAIR_G 0.06f     // 두 번 중 센 쪽은 이만큼은 돼야 함 (책상 울림과 구분)
struct FingerJudge {
  uint8_t env[256] = {0};  // 10ms마다 가장 센 흔들림 (0.01g 단위), 최근 2.56초
  uint32_t bin = 0, prevAt = 0, curAt = 0, startAt = 0, dead = 0;
  float prevPk = 0, curPk = 0;
  bool started = false, used = true;  // used: 지금 톡은 이미 처리함 (한 번 친 걸 거듭 세지 않게)
  // 돌려주는 값: 0 = 없음, 1 = 톡 시작 (한 번인지는 TWICE_MAX 뒤에 정함), 2 = 두 번 톡, 3 = 시작 없이 바로 두 번 톡 (첫 톡이 약했을 때)
  int feed(uint32_t ms, float j) {
    uint32_t b = ms / 10;
    if (b - bin > 255) { for (auto &e : env) e = 0; bin = b; }
    while (bin != b) env[++bin & 255] = 0;
    uint8_t q = j > 2.5f ? 250 : (uint8_t)(j * 100);
    if (q > env[b & 255]) env[b & 255] = q;
    if (curAt && ms - curAt < 60) curPk = std::max(curPk, j);
    else if (j >= SPIKE_G && (!curAt || ms - curAt >= TWICE_MIN)) {
      int ring = 0;  // 0.03~0.08초 전. 조용하다가 갑자기 튄 것만 톡 (여운이나 들고 흔드는 것은 아님)
      for (int i = 3; i <= 8; i++) ring = std::max(ring, (int)env[(b - i) & 255]);
      if (ring <= 5 && j * 100 > ring * 1.8f + 1) { prevAt = curAt; prevPk = curPk; curAt = ms; curPk = j; used = false; }
    }
    if (started && ms - startAt > TWICE_MAX + 60) started = false;
    if (used || ms - curAt < 60) return 0;  // 가장 센 값이 정해질 때까지 잠깐 기다림
    used = true;
    // 톡은 0.05초 안에 확 가라앉음. 안 가라앉으면 큐브를 들거나 민 것이라 없던 일로 함
    if (std::max(env[(curAt / 10 + 4) & 255], env[(curAt / 10 + 5) & 255]) * 2 > (int)(curPk * 100) + 1) { curAt = prevAt; curPk = prevPk; prevAt = 0; return 0; }
    if ((int32_t)(ms - dead) < 0) { prevAt = curAt = 0; return 0; }  // 먹이를 준 직후의 톡은 넘김
    if (prevAt && curAt - prevAt <= TWICE_MAX && std::max(prevPk, curPk) >= PAIR_G) {
      int r = started ? 2 : 3;
      dead = ms + 700; started = false; prevAt = curAt = 0;
      return r;
    }
    if (!started && curPk >= PAIR_G) { started = true; startAt = ms; return 1; }
    return 0;
  }
};
