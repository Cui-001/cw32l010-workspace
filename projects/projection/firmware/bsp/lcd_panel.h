/**
 * @file    lcd_panel.h
 * @brief   1.77" 128x160 TFT 驱动（GC9106 / GC9109NA，4线SPI，CW32L010）
 *
 * 设计约束（很重要）：
 *   CW32L010 只有 4KB SRAM，而整屏 RGB565 帧缓冲 = 128*160*2 = 40KB。
 *   所以本驱动【不分配帧缓冲】，全部采用"源头 -> SPI"流式写屏。
 *
 * 本工程只用到：纯色填充、1px 点/线/框、8x16 文本（自检用）。
 * 外挂 Flash 贴图相关函数已剥离（笔画动画走点表，不需要位图）。
 */
#ifndef __LCD_PANEL_H
#define __LCD_PANEL_H

#include "cw32l010.h"
#include "cw32l010_gpio.h"
#include "cw32l010_spi.h"
#include "cw32l010_sysctrl.h"
#include "cw32l010_systick.h"
#include "lcd_config.h"
#include "lcd_font.h"           /* FONT_W / FONT_H */

/* --------------------------------------------------------------------------
 * 颜色：RGB565
 * ------------------------------------------------------------------------ */
#define RGB565(r, g, b)   (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define COLOR_BLACK       0x0000
#define COLOR_WHITE       0xFFFF
#define COLOR_RED         0xF800
#define COLOR_GREEN       0x07E0
#define COLOR_BLUE        0x001F
#define COLOR_YELLOW      0xFFE0
#define COLOR_CYAN        0x07FF
#define COLOR_MAGENTA     0xF81F
#define COLOR_GRAY        0x8410

/* --------------------------------------------------------------------------
 * 底层：初始化 / 基础写
 * ------------------------------------------------------------------------ */

/** 硬件(SPI+GPIO)初始化，不含面板初始化 */
void LCD_HwInit(void);

/** 面板初始化（复位 + 寄存器序列；按 LCD_IC 选序列） */
void LCD_Init(void);

/** 写一条命令（DC=0） */
void LCD_WriteCmd(uint8_t cmd);

/** 写一个数据字节（DC=1） */
void LCD_WriteData8(uint8_t dat);

/** 写一段数据（DC=1，连续突发） */
void LCD_WriteDataBuf(const uint8_t *buf, uint32_t len);

/** 写一个 16bit 数据（大端，供 RGB565 使用） */
void LCD_WriteData16(uint16_t dat);

/* --------------------------------------------------------------------------
 * 显示控制
 * ------------------------------------------------------------------------ */

/** 设置绘图窗口（含偏移修正），之后连续写显存都会落在该窗口内 */
void LCD_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);

/** 全屏填充单色 */
void LCD_FillColor(uint16_t color);

/** 填充一个矩形区域（左上角 x,y；宽 w 高 h） */
void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/** 画一个 1px 像素点 */
void LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);

/** 1px 水平线 / 垂直线 */
void LCD_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color);
void LCD_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color);

/** 1px 空心矩形（x,y 左上角，w/h 含边框） */
void LCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/**
 * @brief 连续画一串 1px 点（笔画路径用）。xy 每点 2 字节 (x, y)
 * @note  整段只在开头/结尾各动一次 CS，中间每个点重设 1x1 窗口。
 *        LCD_DRAW_MIRROR_X=1 时 x 取反（光路里装了反射镜时用）。
 */
void LCD_DrawPointsRun(const uint8_t *xy, uint16_t count, uint16_t color);

/** 在 (x,y) 处绘制字符串（8x16 点阵，fg=前景色 bg=背景色） */
void LCD_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);

/** 背光开关 */
void LCD_Backlight(uint8_t on);

/** 进入 / 退出面板休眠 */
void LCD_SleepIn(void);
void LCD_SleepOut(void);

/* --------------------------------------------------------------------------
 * 延时（毫秒级，面板复位序列需要；依赖 InitTick）
 * ------------------------------------------------------------------------ */
void LCD_DelayMs(uint32_t ms);

#endif /* __LCD_PANEL_H */
