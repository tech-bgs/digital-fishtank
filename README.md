# 디지털 어항 (Digital Fishtank)

**물 한 방울 없는 어항에서 물고기 키우기.**

작은 AMOLED 보드 위에 빔스플리터 크리스탈 큐브를 올리면, 화면의 까만 부분은 투명해지고 밝은 부분만 큐브 안에 떠 보입니다.
그 안에 물고기 한 마리가 살고, 먹이를 주면 위로 올라와 받아먹습니다.

## 두 가지 버전

| | 손가락 버전 | 먹이통 버전 |
|---|---|---|
| 폴더 | `fishtank_finger` | `fishtank_amoled` + `fishfood_sticks3` |
| 필요한 것 | 보드, 큐브 | 보드, 큐브, M5StickS3 |
| 먹이 주기 | 손가락으로 **톡톡 두 번** | 먹이통을 털기 |
| 놀라게 하기 | 손가락으로 **톡 한 번** | 어항을 톡 치기 |

처음이면 **손가락 버전**이 쉽습니다. 보드 하나만 구우면 됩니다.
두 버전은 섞어 쓸 수 없습니다. 손가락 버전 어항은 M5StickS3 먹이통 신호를 받지 않습니다.

## 할 수 있는 것

| 하면 | 물고기는 |
|---|---|
| 먹이 주기 | 위에서 먹이가 쏟아지고, 바닥에서 놀던 물고기가 확 올라와 뻐끔뻐끔 먹음 (기포도 같이) |
| 배부른데 계속 주기 | 과식 점수가 쌓여서 몸이 점점 동그래지고 느려짐 |
| 안 주고 두기 | 배고파지고, 과식 점수는 5분에 1점씩 빠짐 (다이어트) |
| 톡 한 번 치기 | 깜짝 놀라 눈이 커지며 반대편으로 도망 |
| 어항을 기울이기 | 수초·기포·먹이가 진짜 위쪽을 유지하고 물이 출렁임 |

배부름과 과식 점수는 보드에 저장돼서 전원을 껐다 켜도 이어집니다.

## 부품

- **어항**: [Waveshare ESP32-S3-Touch-AMOLED-1.64](https://www.waveshare.com/esp32-s3-touch-amoled-1.64.htm) (280×456 AMOLED, QMI8658 가속도 센서 내장)
- **큐브**: 빔스플리터 크리스탈 큐브 (화면 위에 올림. 큐브는 좌우가 뒤집혀 보여서 장면을 뒤집어 그림)
- **먹이통** (먹이통 버전만): M5StickS3 (털기 감지 → ESP-NOW로 신호. 공유기 필요 없음)

## 폴더

```
fishtank_finger/     손가락 버전 어항 (v5, 먹이통 필요 없음)
fishtank_amoled/     먹이통 버전 어항 (v4)
fishfood_sticks3/    먹이통 버전의 먹이통 (M5StickS3)
fishfood_ideaspark/  첫 먹이통 (ideaspark ESP32 + OLED, 지금은 안 씀)
web-proto/           브라우저 시제품 (index.html을 열면 움직임 확인 가능)
tools/               귀여운 물고기 그림 만드는 스크립트 (v5용)
보관/                예전 버전들 (v3 글자 물고기, v4, v5 귀여운 물고기)
시간맞추기.sh         밤 모드용 시간 보내기 (지금은 밤 모드를 꺼서 안 씀)
```

## 굽는 방법 (Arduino IDE 또는 arduino-cli)

### 어항 — `fishtank_finger` 또는 `fishtank_amoled`
- 보드: **esp32 by Espressif 3.3.x** → ESP32S3 Dev Module
- 설정: PSRAM **OPI**, Flash **16MB**, USB CDC On Boot **Enabled**, Partition **16M Flash (3MB APP/9.9MB FATFS)**
- 라이브러리: **GFX Library for Arduino** 1.6.7, 손가락 버전은 **NimBLE-Arduino** 2.5.1도 필요

아래는 손가락 버전입니다. 먹이통 버전은 끝의 폴더 이름만 `fishtank_amoled`로 바꾸면 됩니다.

```bash
arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB" fishtank_finger
arduino-cli upload  --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB" -p <포트> fishtank_finger
```

### 먹이통 — `fishfood_sticks3` (먹이통 버전만)
- 보드: **M5Stack** 보드 패키지 → M5StickS3 (`m5stack:esp32:m5stack_sticks3`)
- 라이브러리: **M5Unified**

```bash
arduino-cli compile --fqbn m5stack:esp32:m5stack_sticks3 fishfood_sticks3
arduino-cli upload  --fqbn m5stack:esp32:m5stack_sticks3 -p <포트> fishfood_sticks3
```

> 굽기 전에 원래 보드 내용을 백업해 두세요. (`esptool read-flash 0 ALL backup.bin`)

## 손가락 버전: 톡 치는 법

- 톡톡 두 번은 0.13~0.5초 간격으로 칩니다. 살살 쳐도 됩니다.
- 큐브는 바닥에 놓고 치세요. 들거나 떨어뜨리면 그 흔들림을 톡으로 알아들을 수 있습니다.
- 판정 기준은 `tap_judge.h`의 `FingerJudge`에 있습니다 (`SPIKE_G`, `PAIR_G`, `TWICE_MIN`, `TWICE_MAX`).
- 블루투스 비콘(iBeacon/Eddystone)이 있으면 먹이통으로 쓸 수 있습니다. 비콘을 손에 들고 어항을 톡 치면 등록되고, 그 뒤로는 비콘으로 칠 때만 먹이가 나옵니다. 비콘을 멀리 두거나 끄면 다시 손가락으로 줍니다.

## 어항 설정 (스케치 위쪽)

| 이름 | 뜻 |
|---|---|
| `CUBE_MIRROR` | 큐브에 올리면 1, 큐브 없이 화면으로 볼 때 0 |
| `ROTATE_180` | 화면이 위아래 거꾸로면 1 |
| `TAP_G` (먹이통 버전) | 톡 치기 감도 (기본 0.15g. 둔하면 낮추고, 예민하면 올림) |

## 시리얼 명령 (115200)

| 입력 | 하는 일 |
|---|---|
| `f` | 먹이 주기 (보드의 BOOT 버튼도 같음) |
| `h` / `s` | 배부르게 / 굶기기 |
| `o` / `n` | 과식 점수 +25 / 0으로 (날씬하게) |
| `x` | 시간 720배 빠르게 (켜고 끔) |
| `d` | 2초마다 상태 기록 (초당 장수, 위치, 배부름, 과식, 기울기, 흔들림) |
| `p` / `B` | 비콘 신호 보기 / 등록한 비콘 잊기 (손가락 버전만) |
| `a` / `g` | 기울기 센서 축(x/y) / 방향 바꾸기 (보드에 저장) |

## 먹이통 신호 (먹이통 버전)

M5StickS3가 ESP-NOW broadcast로 `"FISHFOOD"` + 세기 + 번호를 3번 보냅니다. 어항은 0.5초 안에 같은 번호가 오면 한 번으로 셉니다.
털기 감지: 가속 1.3g 또는 회전 150dps 또는 자세 변화 0.6g, 400ms 쿨다운.

## 알려진 문제

- 손가락 버전의 기준은 제 보드와 책상에서 맞춘 값입니다. 잘 안 되면 이슈로 알려 주세요.
- 손가락 버전의 비콘 기능은 아직 시험이 충분하지 않습니다.
- 기울기의 좌우 방향(`tiltSign`)은 아직 실물로 확인 중입니다. 수초가 기울인 쪽으로 같이 누우면 시리얼 `g`로 뒤집으세요.
- 짧은 시간에 과식 점수가 크게 오르는 경우가 있어 원인을 확인 중입니다 (`[먹이]`, `[냠]` 기록으로 추적).

## 라이선스

MIT. 자유롭게 쓰고, 고치고, 나눠도 됩니다 (출처만 남겨 주세요). 단, `FreeMonoBold*.h` 글꼴 파일은 Adafruit GFX 라이브러리의 것이라 원래 라이선스(GNU FreeFont)를 따릅니다. 자세한 내용은 [LICENSE](LICENSE)와 [THIRD_PARTY.md](THIRD_PARTY.md)를 보세요.

## 만든 곳

방구석테크랩
