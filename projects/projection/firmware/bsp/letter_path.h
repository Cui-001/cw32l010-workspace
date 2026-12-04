/**
 * @file    letter_path.h
 * @brief   字母 1px 笔画路径表（由 tools/make_letter_path.py 生成）
 */
#ifndef __LETTER_PATH_H
#define __LETTER_PATH_H

#include <stdint.h>

#define LETTER_COUNT            7u      /* 页数 = 字母个数 */
#define LETTER_SEG_COUNT        18u
#define LETTER_POINT_TOTAL      1031u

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
