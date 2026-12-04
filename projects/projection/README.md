# CW32L010 + 1.77" 屏 —— 12×12mm 区域内的 1px 笔画字母（投影用）

独立工程，和 `project`（主工程）、`lcd24_demo`（2.4"）、`st7735_demo` 互不影响。

**只做一件事**：在 128×160 屏**正中心一块 12.0mm 见方**的区域里，用**严格 1 像素宽**的线条
把字母按笔顺一笔一笔写出来，写完后自上而下擦掉，换下一个字母，循环。

```
projection/
├─ project/
│  ├─ CW32L010_Proj12.uvprojx    ← 双击打开（Keil MDK 5，ARMCC V6.24）
│  ├─ Libraries/                 ← StdPeriph + startup（独立副本）
│  └─ output/exe/                ← CW32L010_Proj12.hex
├─ firmware/
│  ├─ inc/lcd_config.h           ← ★ 只改这里：IC / 偏移 / 方向 / 镜像 / 粗细 / SPI
│  ├─ bsp/lcd_panel.c/.h         ← 1.77" 驱动（GC9106 + GC9109NA 两套初始化序列）
│  ├─ bsp/lcd_font.c/.h          ← 8×16 ASCII（只给开机自检用）
│  ├─ bsp/letter_path.c/.h       ← ★ 7 个字母的 1px 笔画点表（脚本生成，别手改）
│  └─ src/main.c                 ← 书写动画状态机 + 两个按键
└─ tools/
   └─ make_letter_path.py        ← 改区域尺寸 / 换字母 / 换速度后重跑
```

## 尺寸（这是本工程的核心数字）

| 量 | 值 | 来源 |
|---|---|---|
| 有效显示区 | 28.03 × 35.04 mm | 1.77"，128×160 |
| 像素间距 | 0.2190 mm/px | 28.03 / 128 |
| 目标区域 | **12.0 mm → 54 px** | 12 / 0.219 = 54.8，向下取整 = 11.83 mm（保证不超 12mm） |
| 区域位置 | (37,53) ~ (90,106) | 居中于屏中心 (63.5, 79.5) |
| 字形高度 | 50 px = **10.95 mm** | 框内留 2px 余量（装配公差，笔画贴边会被挡掉半根线） |
| 线宽 | **1 px = 0.219 mm** | 点表本身就是 1px 折线 |

想让框「大一点/小一点」，只改 `tools/make_letter_path.py` 里的 `AREA_MM`，重跑脚本再编译。
（`AREA_MM = 6.0` 是 27px，`= 3.0` 是 13px —— 小框下笔画会开始糊在一起，脚本里 MARGIN 会自动收到 1px。）

## 接线（与原来那块板完全一致）

| 信号 | MCU | 封装脚 | 说明 |
|---|---|---|---|
| SCL | PA05 | 15 | SPI1_SCK |
| SDA | PA04 | 14 | SPI1_MOSI（本屏只写不读） |
| CS | PB01 | 12 | 片选 |
| DC | PB00 | 11 | 0=命令 1=数据 |
| RST | PB06 | 3 | 复位 |
| BL | PB02 | 19 | 背光 |
| 下一个字母 | PB05 | 20 | 输入+内部上拉，按下接地 |
| 上一个字母 | PB04 | 10 | 输入+内部上拉，按下接地 |

PA03 空着（本工程不读外挂 Flash），PA07/PA08 留给 SWD。

## 编译 / 烧写

```bat
cd /d D:\CW32L010\projection\project
"D:\Keil_v5\UV4\UV4.exe" -b CW32L010_Proj12.uvprojx -j0 -o build.log
```

产物 `project/output/exe/CW32L010_Proj12.hex`，DAP-Link 接 4 pin 下载口
（1=VCC 2=SWDIO 3=SWCLK 4=GND）。

## 动画时序（`firmware/src/main.c` 顶部）

| 参数 | 默认 | 含义 |
|---|---|---|
| `PTS_PER_TICK` / `TICK_MS` | 5 点 / 16ms | ≈ 310 像素/秒，一个字母写 0.4~0.7 秒 |
| `HOLD_MS` | 2200 | 写完停留多久 |
| `ERASE_STEP_ROWS` / `ERASE_TICK_MS` | 9 行 / 8ms | 自上而下擦除，56 行约 60ms |
| `GAP_MS` | 260 | 擦完到下一笔的空白 |
| `USE_DARK_THEME` | 0 | 0=白底黑字（反射看） 1=黑底白字（透射投影，对比度高得多） |

状态机：`WRITE → HOLD → ERASE → GAP → 下一个字母`，按键随时打断并立即切页。

## 休眠 / 唤醒（30 秒没按键就睡）

`IDLE_SLEEP_MS = 30000`：从最后一次按键算起，30 秒内没按任何键 →
**关背光 + MCU 深睡**（`SYSCTRL_GotoDeepSleep()`）；按下 PB05 或 PB04 的**下降沿**唤醒，
醒来清屏重写当前字母，演示继续。

| 开关（`main.c` 顶部） | 默认 | 说明 |
|---|---|---|
| `IDLE_SLEEP_MS` | 30000 | 超时时间。调试试 `5000` 更快看到效果 |
| `SLEEP_PANEL` | 0 | 0=面板不睡、GRAM 保留（唤醒几毫秒、**不闪白**）；1=面板也发 0x10，再省 20~50µA，但唤醒必须硬复位重跑 `LCD_Init`（约 600ms，会闪一下） |

睡眠时 GPIO 的处理（这段是踩过坑的，别随手改）：

- **PB06(RST) 必须留高**：拉低 = 硬复位面板，清寄存器+显存，唤醒只开背光就是白屏。
- **PB01(CS) 必须留高**：拉低后唤醒初期 SCK/MOSI 重配的电平抖动会被面板当前钟吃进去。
- **PB04/PB05 内部上拉**：按键另一端接地，配下拉会恒低 —— 既睡不着也没有唤醒沿。
- **PA04/PA05 要先 `PAxx_AFx_GPIO()` 再设输出低**：`GPIO_Init` 不复位 AF，不切回来脚还挂在 SPI 上。
- **PB03(Flash CS#)** 板上 10k 上拉，设浮空输入即可（不选中＝不耗电）。
- 每次 `WFI` 前必须清掉 GPIOB / SysTick 的挂起标志，否则 WFI 立刻返回、满速空转
  （背光关了看着像睡了，实际几十 mA）。
- 唤醒后顺序：`HSI 重开 → SystemCoreClockUpdate → InitTick → 等手松开(≤3s) →
  LCD_HwInit()（内含 SPI1_DeInit，深睡会残留 SPI 状态）→ 开背光`。
  `InitTick` 必须在任何 `LCD_DelayMs` 之前。

## 换字母 / 加字母

`tools/make_letter_path.py` 里的 `LETTERS` 是有序列表，每项 `("A", A_STROKES)`：

- 一笔 = 一串折线点 `[(x0,y0), (x1,y1), ...]`，脚本负责采样、等比缩放、居中、8 邻接光栅化。
- 设计画布高度固定 72 单位（y 44 上沿 / 116 下沿），所有字母因此缩放系数相同、视觉高度一致。
- 现有的 7 个：**A B C G P W Y**（笔顺都按手写习惯，C/G 逆时针起笔，B 是三笔）。
- 加字母只需往 `LETTERS` 里加一项，然后：

```bat
py -3.12 tools\make_letter_path.py     rem 需要 numpy + Pillow（渲染预览图/动图）
python  tools\make_letter_path.py      rem 没装依赖也能生成 C 文件，跳过图
```

生成 `firmware/bsp/letter_path.c/.h`，同时输出 `tools/path_preview_all.png`
（4 倍放大，灰框 = 12mm 区域）和 `tools/path_gif_<字母>.gif`（逐点书写动画）。

## 三个常见问题的处理

| 现象 | 原因 / 处理 |
|---|---|
| 上电满屏竖条纹、图形拖斜 | 面板 IC 认错了。`lcd_config.h` 里 `LCD_IC`：当前这块是 **2 = GC9106**，另一块 1.77" 是 **1 = GC9109NA** |
| 画面整体偏了 / 边缘彩条 | `LCD_X_OFFSET` / `LCD_Y_OFFSET`，按 `(1,2) → (0,0) → (2,1) → (2,3)` 顺序试 |
| 投影出来是**反字**（光路里有反射镜） | `lcd_config.h` 的 `LCD_DRAW_MIRROR_X` 改 1（只镜像绘制，不用重新生成点表）；或 `LCD_MADCTL` 0x10 → 0x50 |
| 放大投影后 1px 太淡 | `LCD_POINT_SIZE` 改 2（每点画 2×2，代价 4 倍 SPI，仍然够快） |

## 资源占用（0 Error 0 Warning）

| 项 | 值 |
|---|---|
| Code | 5978 B |
| RO-data | 2374 B（含 2062 B 笔画点表） |
| RW + ZI | 12 + 1316 B / 4096 B |
| Hex | 约 20 KB |

无帧缓冲：整屏 RGB565 = 40KB > 4KB SRAM，全部流式写屏（行缓冲 256 B）。

## 改动记录

- 2026-12-03 建工程。驱动由主工程 `bsp/lcd_gc9109na.c` 精简而来：去掉外挂 Flash 贴图与
  16×32 大字库，补 `LCD_DrawPixel / HLine / VLine / DrawRect / DrawPointsRun`，
  并加了 `LCD_DRAW_MIRROR_X`、`LCD_POINT_SIZE` 两个编译开关。
- 笔画点表由 `lcd24_demo/tools/make_letter_path.py` 改造：屏换 128×160、区域 30mm → 12mm、
  字母从 1 个扩到 7 个，输出里加了 `g_letter_char[]`（页号 → 字符）。
- 2026-12-03 加休眠：30s 无按键 → 关背光 + 深睡（`GPIOB` 下降沿唤醒），
  唤醒后重写当前字母继续播放。面板默认不睡（`SLEEP_PANEL=0`），换来毫秒级无闪唤醒。
