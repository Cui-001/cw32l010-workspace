"""
make_letter_path.py -- 生成字母的「单像素笔画」路径表 + 预览图（1.77" 128x160）

目标（Kira 2026-12-03）：
    屏【中心一块 12 x 12 mm 的方形区域】里写出字母，线条严格 1px 宽，
    然后由固件按点表逐点显示 -> 就是书写动画。

★ 毫米换算（1.77" 128x160 模组，GC9106 / GC9109NA 同规格）：
    有效显示区 28.03 x 35.04 mm，128 x 160 像素  =>  0.2190 mm/px
    12 mm = 54.8 px  =>  取 54 px（向下取整，实际 11.83 mm，保证不超 12mm）
    居中后落在 (37,53) .. (90,106)，屏幕中心 (64,80)。

每个字母各自等比缩放到刚好填满这个方框，并居中 —— 这样翻页时
字形高度一致、位置不跳（所有字母设计高度都是 72 单位，缩放系数天然相同）。

输出：
    ../firmware/bsp/letter_path.c/.h   笔画点表 + 区域框参数
    path_preview_all.png               1:1（放大 4 倍）效果图，灰框 = 目标区域
    path_gif_<字母>.gif                逐点书写动画
    path_frames_<字母>.png             书写过程的关键帧拼图

用法：
    py -3.12 tools/make_letter_path.py       # 需要 numpy + Pillow
    python  tools/make_letter_path.py        # 没装依赖也能生成 C 文件（跳过图）
"""
import math
import os
import sys

W, H = 128, 160

# ---- 目标显示区域 ----
AREA_MM = 12.0
MM_PER_PX = 0.2190                                 # 1.77" 128x160：28.03mm / 128px
BOX_PX = min(W, int(AREA_MM / MM_PER_PX))          # 12mm -> 54px（向下取整，保证不超 12mm）
BOX_CX, BOX_CY = W / 2.0, H / 2.0                  # 区域中心 = 屏中心
# 字形离框边留一点余量（窗口有装配公差，笔画贴边容易被挡掉半根线）。
MARGIN_PX = 0 if BOX_PX <= 16 else max(1, int(round(BOX_PX * 0.04)))

# ==========================================================================
# 笔顺中心线（128 宽设计画布；y 44=上沿 116=下沿，所有字母设计高度都是 72）
#   每一项是一串折线 = 一笔。脚本会等比缩放到 12mm 方框里，所以这里的
#   绝对坐标只决定【比例】和【笔顺】，不影响最终大小。
# ==========================================================================
A_STROKES = [
    [(64.0, 44.0), (36.0, 116.0)],       # 左斜：顶点 -> 左下
    [(64.0, 44.0), (90.0, 116.0)],       # 右斜：顶点 -> 右下
    [(47.0, 93.0), (82.0, 93.0)],        # 横：左 -> 右
]


def bowl(x0, y0, x1, y1, depth, exp=0.85, n=400):
    """碗形弧：从 (x0,y0) 到 (x1,y1)，向 +x 鼓出 depth。

    exp 决定"胖瘦"：0.6 很方 / 1 椭圆 / 2 尖端瘦长。B、P 的碗都用 0.85。
    """
    return [(x0 + depth * (math.sin(math.pi * i / n) ** exp), y0 + (y1 - y0) * i / n)
            for i in range(n + 1)]


def arc(cx, cy, rx, ry, t0, t1, n=300):
    """椭圆弧，角度单位=度，屏幕 y 向下（t=0 右 / 90 下 / 180 左 / 270 上）。
    t0->t1 递减时是逆时针走（手写 C/G 就是这个方向）。"""
    out = []
    for i in range(n + 1):
        t = math.radians(t0 + (t1 - t0) * i / n)
        out.append((cx + rx * math.cos(t), cy + ry * math.sin(t)))
    return out


def _b_bowl(y0, y1):
    """B 的一个碗：平顶 -> 右侧半椭圆 -> 平底（回到竖笔这一侧）。"""
    cy = (y0 + y1) / 2.0
    ry = (y1 - y0) / 2.0
    return [(46.0, y0), (72.0, y0)] + arc(72.0, cy, 12.0, ry, -90.0, 90.0) + [(46.0, y1)]


# B：竖 -> 上碗 -> 下碗（两碗等高，腰线 y=80）
B_STROKES = [
    [(46.0, 44.0), (46.0, 116.0)],
    _b_bowl(44.0, 80.0),
    _b_bowl(80.0, 116.0),
]

# C：从右上起笔，逆时针绕到右下（315度 -> 45度，走 270 度）
C_STROKES = [
    arc(64.0, 80.0, 26.0, 36.0, 315.0, 45.0),
]

# G：和 C 一样的弧，收笔后向上再向左折进里面（G 的那个"横折"）
G_STROKES = [
    arc(64.0, 80.0, 26.0, 36.0, 315.0, 45.0),
    [(82.0, 105.0), (82.0, 84.0), (68.0, 84.0)],
]

# P：竖 + 一个碗（碗回到竖笔的中部）
P_STROKES = [
    [(46.0, 44.0), (46.0, 116.0)],
    bowl(46.0, 48.0, 46.0, 88.0, 28.0),
]

# W：四段折线，下-上-下-上（设计宽度 64，小尺寸下四段才分得开）
W_STROKES = [
    [(32.0, 44.0), (48.0, 116.0)],
    [(48.0, 116.0), (64.0, 72.0)],
    [(64.0, 72.0), (80.0, 116.0)],
    [(80.0, 116.0), (96.0, 44.0)],
]

# Y：左斜 -> 右斜（交于中点）-> 竖
Y_STROKES = [
    [(46.0, 44.0), (64.0, 78.0)],
    [(82.0, 44.0), (64.0, 78.0)],
    [(64.0, 78.0), (64.0, 116.0)],
]

# 页面顺序 = 这里的顺序（按字母序；翻页按键就是按这个顺序走）
LETTERS = [
    ("A", A_STROKES),
    ("B", B_STROKES),
    ("C", C_STROKES),
    ("G", G_STROKES),
    ("P", P_STROKES),
    ("W", W_STROKES),
    ("Y", Y_STROKES),
]


def sample(poly, step=0.35):
    """按约 step 采样成浮点点列（不取整，留给后面缩放）。"""
    pts = []
    for i in range(len(poly) - 1):
        x0, y0 = poly[i]
        x1, y1 = poly[i + 1]
        n = max(1, int(math.hypot(x1 - x0, y1 - y0) / step))
        for k in range(n):
            t = k / n
            pts.append((x0 + (x1 - x0) * t, y0 + (y1 - y0) * t))
    pts.append(tuple(poly[-1]))
    return pts


def fit_to_box(strokes):
    """整体等比缩放 + 居中，使该字母刚好填满 BOX_PX 的方框。"""
    segs = [sample(p) for p in strokes]
    allp = [p for seg in segs for p in seg]
    xs = [p[0] for p in allp]
    ys = [p[1] for p in allp]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    bw, bh = x1 - x0, y1 - y0

    scale = (BOX_PX - 2 * MARGIN_PX) / max(bw, bh)
    cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0

    out = [[((p[0] - cx) * scale + BOX_CX,
             (p[1] - cy) * scale + BOX_CY) for p in seg] for seg in segs]
    return out, scale


def rasterize(poly):
    """浮点折线 -> 整像素点列，保证 8 邻接（相邻点最多差 1px）。"""
    pts = [(int(round(x)), int(round(y))) for (x, y) in poly]
    out = []
    for p in pts:
        if not out or out[-1] != p:
            out.append(p)
    fixed = [out[0]]
    for p in out[1:]:
        px, py = fixed[-1]
        if max(abs(p[0] - px), abs(p[1] - py)) > 1:
            fixed.append(((px + p[0]) // 2, (py + p[1]) // 2))
        fixed.append(p)
    return fixed


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    fw = os.path.join(here, "..", "firmware", "bsp")

    data, scales = {}, {}
    for name, strokes in LETTERS:
        segs, sc = fit_to_box(strokes)
        data[name] = [rasterize(s) for s in segs]
        scales[name] = sc

    bx0 = int(round(BOX_CX - BOX_PX / 2.0))
    by0 = int(round(BOX_CY - BOX_PX / 2.0))
    names = [n for n, _ in LETTERS]

    # ---------- C 文件 ----------
    all_seg_off, all_pts, seg_letter, letter_off = [], [], [], []
    for li, name in enumerate(names):
        letter_off.append(len(all_pts))
        for seg in data[name]:
            all_seg_off.append(len(all_pts))
            seg_letter.append(li)
            all_pts.extend(seg)
    total_pts = len(all_pts)
    all_seg_off.append(total_pts)
    letter_off.append(total_pts)

    L = []
    L.append("/**")
    L.append(" * @file    letter_path.c")
    L.append(" * @brief   字母 1px 笔画路径表（%dx%d，已缩放居中到 %.1fmm 方框）" % (W, H, AREA_MM))
    L.append(" *")
    L.append(" * 由 tools/make_letter_path.py 自动生成，不要手改。")
    L.append(" * 每笔是一条 1 像素宽的折线，相邻点保证 8 邻接（最多差 1px），顺序画即成线。")
    L.append(" * 目标区域 %.2f mm -> %d px（面板 %d px = %.1f mm 宽，整块屏 %.1f x %.1f mm）"
             % (AREA_MM, BOX_PX, W, W * MM_PER_PX, W * MM_PER_PX, H * MM_PER_PX))
    L.append(" *")
    L.append(" * 页面顺序：" + " ".join(names))
    L.append(" */")
    L.append('#include "letter_path.h"')
    L.append("")
    L.append("const uint16_t g_panel_w = %du;" % W)
    L.append("const uint16_t g_panel_h = %du;" % H)
    L.append("const uint16_t g_box_x0 = %du;" % bx0)
    L.append("const uint16_t g_box_y0 = %du;" % by0)
    L.append("const uint16_t g_box_size = %du;" % BOX_PX)
    L.append("")
    L.append("/* 页序号 -> 字符（自检画面上打印用） */")
    L.append("const char g_letter_char[%d] = { %s };"
             % (len(names), ", ".join("'%s'" % n for n in names)))
    L.append("")
    L.append("/* 每个字母的起始点号（末尾补总数）：翻页用这个，跟每个字母几笔无关 */")
    L.append("const uint16_t g_letter_off[%d] = {" % len(letter_off))
    for i in range(0, len(letter_off), 10):
        L.append("    " + ", ".join("%du" % v for v in letter_off[i:i + 10]) + ",")
    L.append("};")
    L.append("")
    L.append("const uint16_t g_seg_off[%d] = {" % len(all_seg_off))
    for i in range(0, len(all_seg_off), 10):
        L.append("    " + ", ".join("%du" % v for v in all_seg_off[i:i + 10]) + ",")
    L.append("};")
    L.append("")
    L.append("/* 每笔属于哪个字母（页序号，0 起） */")
    L.append("const uint8_t g_seg_letter[%d] = { %s };"
             % (len(seg_letter), ", ".join("%du" % v for v in seg_letter)))
    L.append("")
    L.append("const uint8_t g_pts_xy[%d] = {" % (total_pts * 2))
    for i in range(0, total_pts, 8):
        L.append("    " + ", ".join("%3d,%3d" % (x, y) for (x, y) in all_pts[i:i + 8]) + ",")
    L.append("};")
    L.append("")
    with open(os.path.join(fw, "letter_path.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L))

    hdr = """/**
 * @file    letter_path.h
 * @brief   字母 1px 笔画路径表（由 tools/make_letter_path.py 生成）
 */
#ifndef __LETTER_PATH_H
#define __LETTER_PATH_H

#include <stdint.h>

#define LETTER_COUNT            %du      /* 页数 = 字母个数 */
#define LETTER_SEG_COUNT        %du
#define LETTER_POINT_TOTAL      %du

/* 面板分辨率（校验脚本与固件共用的唯一真值） */
extern const uint16_t g_panel_w;
extern const uint16_t g_panel_h;

/* 目标显示区域（屏坐标，方形）：字母保证全部落在这个框内 */
extern const uint16_t g_box_x0;
extern const uint16_t g_box_y0;
extern const uint16_t g_box_size;

extern const char     g_letter_char[];      /* 每页对应的字母 */
extern const uint16_t g_letter_off[];       /* 每字母起始点号，len = LETTER_COUNT+1 */
extern const uint16_t g_seg_off[];          /* 每笔起始点号，len = 段数+1 */
extern const uint8_t  g_seg_letter[];       /* 每笔所属字母（页序号） */
extern const uint8_t  g_pts_xy[];           /* 点表，每点 (x,y) 两字节 */

#endif /* __LETTER_PATH_H */
""" % (len(names), len(seg_letter), total_pts)
    with open(os.path.join(fw, "letter_path.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write(hdr)

    per = {n: 0 for n in names}
    for i, lb in enumerate(seg_letter):
        per[names[lb]] += all_seg_off[i + 1] - all_seg_off[i]

    print("区域 %.1fmm -> %dpx，居中 (%d,%d)，框 (%d,%d)..(%d,%d)"
          % (AREA_MM, BOX_PX, BOX_CX, BOX_CY, bx0, by0, bx0 + BOX_PX - 1, by0 + BOX_PX - 1))
    print("缩放 " + "  ".join("%s=%.3f" % (k, v) for k, v in scales.items()))
    print("字母 %d 个：" % len(names) + "  ".join("%s=%d" % (k, per[k]) for k in names))
    print("点数共 %d，点表 %d B，笔画 %d 笔" % (total_pts, total_pts * 2, len(seg_letter)))

    # ---------- 预览（没装 numpy/Pillow 就跳过） ----------
    try:
        import numpy as np
        from PIL import Image
    except ImportError:
        print("(!) 没装 numpy / Pillow，跳过预览图（C 文件已生成）")
        return

    def render(name, upto=None, left_to_right=False):
        img = np.full((H, W), 255, dtype=np.uint8)
        total = 0
        for seg in data[name]:
            for (x, y) in seg:
                if upto is not None and total >= upto:
                    return img
                if 0 <= x < W and 0 <= y < H:
                    img[y, x] = 0
                total += 1
        return img

    # 1:1 效果图（放大 4 倍，灰框标出 12mm 目标区域）
    pad = 4
    sheet = np.full((H, len(names) * (W + pad) + pad, 3), 255, dtype=np.uint8)
    for i, name in enumerate(names):
        im = render(name).copy()
        for k in range(BOX_PX):
            for (xx, yy) in ((bx0 + k, by0), (bx0 + k, by0 + BOX_PX - 1),
                             (bx0, by0 + k), (bx0 + BOX_PX - 1, by0 + k)):
                if 0 <= xx < W and 0 <= yy < H:
                    im[yy, xx] = 200
        xo = pad + i * (W + pad)
        for c in range(3):
            sheet[:, xo:xo + W, c] = im
    Image.fromarray(sheet).resize((sheet.shape[1] * 4, H * 4), Image.NEAREST).save(
        os.path.join(here, "path_preview_all.png"))

    # 每个字母的书写 GIF
    for name in names:
        n = sum(len(s) for s in data[name])
        step = max(1, n // 40)
        frames = [Image.fromarray(render(name, k)).convert("RGB") for k in range(0, n + 1, step)]
        frames.append(Image.fromarray(render(name)).convert("RGB"))
        frames = [f.resize((W * 4, H * 4), Image.NEAREST) for f in frames]
        frames[0].save(os.path.join(here, "path_gif_%s.gif" % name), save_all=True,
                       append_images=frames[1:], duration=70, loop=0, optimize=False)

    # 整屏 1:1 观感图（第一个字母），和无裁剪的书写过程拼图
    first = names[0]
    full = Image.fromarray(render(first)).convert("RGB")
    full.resize((W * 3, H * 3), Image.NEAREST).save(
        os.path.join(here, "path_screen_%s.png" % first))

    n = sum(len(s) for s in data[first])
    stages = [int(n * f) for f in (0.0, 0.15, 0.35, 0.55, 0.75, 1.0)]
    crops = []
    m = 8
    for k in stages:
        im = Image.fromarray(render(first, k)).convert("RGB")
        crops.append(im.crop((bx0 - m, by0 - m, bx0 + BOX_PX + m, by0 + BOX_PX + m))
                     .resize((((BOX_PX + 2 * m)) * 4, (BOX_PX + 2 * m) * 4), Image.NEAREST))
    w, h = crops[0].size
    strip = Image.new("RGB", (w * len(crops) + 8 * (len(crops) - 1), h), (255, 255, 255))
    for i, c in enumerate(crops):
        strip.paste(c, (i * (w + 8), 0))
    strip.save(os.path.join(here, "path_timeline_%s.png" % first))

    print("预览图：path_preview_all.png（4 倍放大，灰框 = 12mm 区域）")
    print("        path_screen_%s.png / path_timeline_%s.png" % (first, first))


if __name__ == "__main__":
    main()
