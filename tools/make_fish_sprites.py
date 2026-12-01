# 귀여운 물고기 그림을 보드용 데이터(fish_sprites.h)로 만든다.
# 살찐 정도 3단계 × 꼬리 흔들림 3가지 × 입 모양 3가지 = 27장. 그림은 왼쪽을 봄 (보드에서 좌우 뒤집어 씀)
# 실행: python3 tools/make_fish_sprites.py   → fishtank_amoled/fish_sprites.h 와 tools/fish_sprites_preview.png
import os
from PIL import Image, ImageDraw, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_H = os.path.join(HERE, "..", "fishtank_amoled", "fish_sprites.h")
OUT_PNG = os.path.join(HERE, "fish_sprites_preview.png")

S = 4            # 크게 그린 뒤 줄여서 매끈하게
BW, BH = 180, 140  # 그리는 기준 크기
K = 0.75         # 보드에 넣을 크기 배율
SW, SH = round(BW * K), round(BH * K)  # 135 x 105
CX, CY = 76, 72  # 몸 중심 (기준 좌표)

FATS = [1.0, 1.18, 1.35]
TAILS = [-1.0, 0.0, 1.0]
MOUTHS = [0.0, 0.5, 1.0]

BODY, SHADE, STRIPE = (255, 200, 70), (244, 170, 40), (255, 226, 120)
FIN, FIN_D = (255, 138, 44), (236, 110, 30)


def layer():
    im = Image.new("RGBA", (BW * S, BH * S), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)


def fish(mouth, tail, fat):
    out, d = layer()
    def E(dr, x0, y0, x1, y1, c): dr.ellipse([x0 * S, y0 * S, x1 * S, y1 * S], fill=c)
    def P(dr, pts, c): dr.polygon([(x * S, y * S) for x, y in pts], fill=c)
    cx, cy = CX, CY
    rx, ry = 46 * (1 + (fat - 1) * 0.55), 37 * fat
    tw = tail * 7
    tx = cx + rx - 6
    # 꼬리: 둥근 부채꼴
    P(d, [(tx, cy - 10), (tx + 40, cy - 34 + tw), (tx + 46, cy - 14 + tw), (tx + 36, cy + tw * 0.6), (tx + 46, cy + 14 + tw),
          (tx + 40, cy + 34 + tw), (tx, cy + 10)], FIN)
    E(d, tx + 28, cy - 40 + tw, tx + 52, cy - 12 + tw, FIN)
    E(d, tx + 28, cy + 12 + tw, tx + 52, cy + 40 + tw, FIN)
    P(d, [(tx + 6, cy - 4), (tx + 36, cy - 22 + tw), (tx + 32, cy + tw * 0.6), (tx + 36, cy + 22 + tw), (tx + 6, cy + 4)], FIN_D)
    # 등·배 지느러미 (꼬리와 같이 살짝 흔들림)
    E(d, cx - 8 + tail * 2, cy - ry - 18, cx + 38 + tail * 2, cy - ry + 14, FIN)
    E(d, cx + 4 - tail * 2, cy + ry - 14, cx + 36 - tail * 2, cy + ry + 14, FIN)
    # 몸통 + 줄무늬·그림자 (몸 안에만)
    body_l, bd = layer()
    E(bd, cx - rx, cy - ry, cx + rx, cy + ry, BODY)
    mask = body_l.split()[3]
    deco, dd = layer()
    E(dd, cx - rx, cy + ry * 0.25, cx + rx * 1.2, cy + ry * 1.6, SHADE)
    for off in (-2, 16, 34):
        E(dd, cx + off - 7, cy - ry - 4, cx + off + 7, cy + ry + 4, STRIPE)
    deco.putalpha(ImageChops.multiply(deco.split()[3], mask))
    body_l.alpha_composite(deco)
    out.alpha_composite(body_l)
    # 가슴지느러미 (파닥)
    E(d, cx - 6, cy + 4 + tail * 1.5, cx + 14, cy + 20 + tail * 1.5, FIN_D)
    # 광택
    E(d, cx - rx * 0.62, cy - ry * 0.78, cx - rx * 0.1, cy - ry * 0.5, (255, 246, 214))
    E(d, cx - rx * 0.05, cy - ry * 0.74, cx + rx * 0.08, cy - ry * 0.6, (255, 246, 214))
    # 눈
    ex, ey = cx - rx * 0.46, cy - ry * 0.12
    E(d, ex - 13, ey - 13, ex + 13, ey + 13, (255, 255, 255))
    E(d, ex - 8, ey - 8, ex + 8, ey + 8, (58, 56, 62))
    E(d, ex - 5, ey - 7, ex, ey - 2, (255, 255, 255))
    # 입 (앞 = 왼쪽)
    mx, my = cx - rx + 5, cy + ry * 0.2
    if mouth < 0.15:
        d.arc([(mx - 3) * S, (my - 5) * S, (mx + 7) * S, (my + 5) * S], 110, 250, fill=(160, 84, 40), width=3 * S)
    else:
        r = 2.5 + mouth * 6.5
        E(d, mx - r * 0.85, my - r, mx + r * 0.85, my + r, (150, 60, 44))
        E(d, mx - r * 0.5, my - r * 0.45, mx + r * 0.5, my + r * 0.65, (226, 96, 96))
    img = out.resize((SW, SH), Image.LANCZOS)
    info = dict(eye=((ex) * K, (ey) * K), mouth=((mx) * K, (my) * K), rx=rx * K)
    return img, info


def to565(img):
    # 까만 바탕(큐브에서 투명) 위에 합성. 거의 투명한 가장자리는 0(=그리지 않음), 나머지는 0이 안 되게
    px = []
    for r, g, b, a in img.getdata():
        if a < 90:
            px.append(0)
            continue
        f = a / 255.0
        R, G, B = int(r * f), int(g * f), int(b * f)
        v = ((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3)
        px.append(v if v else 0x0821)
    return px


frames, infos = [], []
for fat in FATS:
    for tail in TAILS:
        for mouth in MOUTHS:
            img, info = fish(mouth, tail, fat)
            frames.append(img)
            infos.append(info)

# 미리보기
sheet = Image.new("RGB", (SW * 9 + 10 * 10, SH * 3 + 40), (0, 0, 0))
for i, img in enumerate(frames):
    r, c = divmod(i, 9)
    sheet.paste(img, (10 + c * (SW + 10), 10 + r * (SH + 10)), img)
sheet.save(OUT_PNG)

with open(OUT_H, "w") as f:
    f.write("#pragma once\n// tools/make_fish_sprites.py 로 만든 파일 (직접 고치지 말고 스크립트를 고쳐서 다시 만들 것)\n")
    f.write("// [살찐 정도 3][꼬리 3][입 3], 각 %d x %d, RGB565, 0 = 투명, 그림은 왼쪽을 봄\n" % (SW, SH))
    f.write("#define SPR_W %d\n#define SPR_H %d\n" % (SW, SH))
    f.write("#define SPR_CX %.1ff  // 몸 중심\n#define SPR_CY %.1ff\n" % (CX * K, CY * K))
    for li, fat in enumerate(FATS):
        inf = infos[li * 9]
        f.write("// 살찐 정도 %d: 눈 (%.1f, %.1f), 입 (%.1f, %.1f)\n" % (li, inf["eye"][0], inf["eye"][1], inf["mouth"][0], inf["mouth"][1]))
    f.write("static const float SPR_EYE[3][2] = {%s};\n" % ", ".join("{%.1ff, %.1ff}" % infos[i * 9]["eye"] for i in range(3)))
    f.write("static const float SPR_MOUTH[3][2] = {%s};\n" % ", ".join("{%.1ff, %.1ff}" % infos[i * 9]["mouth"] for i in range(3)))
    f.write("static const float SPR_EYE_R = %.1ff;\n" % (13 * K))
    f.write("static const uint16_t FISH_SPR[27][SPR_W * SPR_H] PROGMEM = {\n")
    for img in frames:
        px = to565(img)
        f.write("{" + ",".join(str(v) for v in px) + "},\n")
    f.write("};\n")
print("만듦:", OUT_H, "미리보기:", OUT_PNG, "크기", SW, "x", SH)
