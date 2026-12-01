#pragma once
// 아두이노가 함수 선언을 맨 위로 자동으로 올리기 때문에, 함수에 쓰이는 구조체는 여기서 먼저 정의한다
struct Col { float r, g, b; };
struct Zone { float y0, y1, sp; };
struct Pose { float x, y, dir, tilt, s, k; };  // 위치, 방향(1 오른쪽, -1 왼쪽), 기울기, 크기, 밝기
struct Pt { float x, y; };
struct BgFish { float x, y, vx, vy, tx, ty, tTimer, swim, flipHold, s; int dir, kind; };
