/**
 * @file    lcd_config.h
 * @brief   CW32L010 <-> 1.77" 128x160 TFT (GC9106 / GC9109NA) 硬件抽象配置
 *
 * 本工程：屏中心 12x12mm 见方区域里，用 1px 线条逐笔写出字母（投影用）。
 * 所有硬件差异都收在这一个文件里，驱动 lcd_panel.c 不用动。
 *
 * 接线（和原来那块板完全一致）：
 *   信号      MCU   封装脚   复用
 *   -------   ----  -------  --------------------
 *   LCD_SCL   PA05    15      AF3 SPI1_SCK
 *   LCD_SDA   PA04    14      AF3 SPI1_MOSI
 *   LCD_CS    PB01    12      GPIO 输出
 *   LCD_DC    PB00    11      GPIO 输出
 *   LCD_RST   PB06     3      GPIO 输出
 *   LCD_BL    PB02    19      GPIO 输出
 *   按键"下一个" PB05   20      输入 + 内部上拉，按下接地
 *   按键"上一个" PB04   10      输入 + 内部上拉，按下接地
 */
#ifndef __LCD_CONFIG_H
#define __LCD_CONFIG_H

#include "cw32l010.h"

/* ==========================================================================
 * 0. 驱动 IC（换屏只改这一行）
 * ==========================================================================
 *   1 = GC9109NA  1.77" 128x160（厂商给了扩展寄存器序列）
 *   2 = GC9106    1.77" 128x160（当前这块，按 datasheet 最小初始化）
 *
 * ★ 两块屏的 4 线 SPI 时序完全一样，只有初始化序列不同。
 *   把 GC9109NA 的序列发给 GC9106 = 寄存器全错位 -> 整屏竖条纹 + 图形拖斜。
 *   当前默认 2（2026-12-02 在这块屏上实机验证过）。
 *   如果上电看到竖条纹而不是白底，把它改成 1 再烧一次。
 * ========================================================================== */
#define LCD_IC                  2

/* ==========================================================================
 * 1. 屏幕几何
 * ========================================================================== */
#define LCD_WIDTH               128
#define LCD_HEIGHT              160

/* GC9109/GC9106 显存按 132x162 组织，128x160 可视区在其中，需要偏移。
 * 上电后如果画面整体偏了 / 边缘出现彩条，按下面顺序试：
 *     (1,2) 当前 -> (0,0) -> (2,1) -> (2,3)
 * 偏移只影响 SetWindow 的起止地址。 */
#define LCD_X_OFFSET            1
#define LCD_Y_OFFSET            2

/* 面板方向：MADCTL(0x36)。只改这一个值，不用动驱动。
 *   MY=bit7(0x80) 行方向  MX=bit6(0x40) 列方向  MV=bit5(0x20) 行列交换
 *   0xD0  竖屏原厂(GC9109NA)   0x10  竖屏（GC9106 实测，MY 位对这块是反的）
 *   0x50  竖屏 + 左右镜像（光路里有一面反射镜时用这个！）
 *   0x00  竖屏 180 度
 *   0x70 / 0xA0  横屏 90 / 270 度
 *
 * ★ 光路装了反射镜 -> 画面会左右反，写字看着像从右往左写。
 *   处理办法二选一：改这里 0x10 -> 0x50（整幅镜像），
 *   或者保持 0x10 而打开下面的 LCD_DRAW_MIRROR_X（只镜像点，逻辑更干净）。
 * ========================================================================== */
#define LCD_MADCTL              0x10

/* 绘制层左右镜像：1 = DrawPointsRun / DrawPixel 的 x 取反（128-1-x）。
 * 字形点表、区域框都是居中对称的，所以只翻点就等价于翻整幅画面。
 * 光路装反（投影出来是反字）时把这里改 1，不用重新生成点表。 */
#define LCD_DRAW_MIRROR_X       0

/* 笔画粗细：每个路径点画出 N x N 的方块。
 *   1 = 严格 1px（默认，点表本来就是按 1px 设计的）
 *   2 = 2x2，投影放大后 1px 会淡到看不见时用这个（代价 4 倍 SPI，仍然够快）
 * ★ 改这里不用重新生成点表。 */
#define LCD_POINT_SIZE          1

/* ==========================================================================
 * 2. 引脚
 * ========================================================================== */
#define LCD_SCK_AF()            PA05_AFx_SPI1SCK()
#define LCD_SDA_AF()            PA04_AFx_SPI1MOSI()

#define LCD_CS_LOW()            PB01_SETLOW()
#define LCD_CS_HIGH()           PB01_SETHIGH()

#define LCD_DC_CMD()            PB00_SETLOW()      /* DC=0 -> 命令 */
#define LCD_DC_DATA()           PB00_SETHIGH()     /* DC=1 -> 数据 */

#define LCD_RST_LOW()           PB06_SETLOW()
#define LCD_RST_HIGH()          PB06_SETHIGH()

#define LCD_BL_ON()             PB02_SETHIGH()
#define LCD_BL_OFF()            PB02_SETLOW()

/* ---- 两个翻页按键（与屏同在 GPIOB） ---- */
#define KEY_PORT                CW_GPIOB
#define KEY_NEXT_PIN            GPIO_PIN_5      /* PB05，脚20 */
#define KEY_PREV_PIN            GPIO_PIN_4      /* PB04，脚10 */
#define KEY_PIN_MASK            (KEY_NEXT_PIN | KEY_PREV_PIN)

#define KEY_NEXT_PRESSED()      (PB05_GETVALUE() == 0)   /* 接地，按下=低 */
#define KEY_PREV_PRESSED()      (PB04_GETVALUE() == 0)
#define KEY_PRESSED()           (KEY_NEXT_PRESSED() || KEY_PREV_PRESSED())

/* ==========================================================================
 * 3. SPI 参数
 * ==========================================================================
 * HSI 48MHz，分频 4 -> SCK 12MHz。本工程只局部刷 54x54 的方框，
 * 单点 1x1 窗口约 13 字节 SPI，12MHz 下一点约 9us。 */
#define LCD_SPI_PRESCALER       SPI_BaudRatePrescaler_4
#define LCD_SPI_SPEED           SPI_Speed_High

/* ==========================================================================
 * 4. 功能开关
 * ========================================================================== */
/* 本工程不读外挂 Flash（笔画是点表，不是位图），所以 PA03 保持空闲 */
#define LCD_USE_EXT_FLASH       0

#endif /* __LCD_CONFIG_H */
