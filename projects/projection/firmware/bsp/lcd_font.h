/**
 * @file    lcd_font.h
 * @brief   8x16 dot-matrix font (digits + a few punctuation)
 *
 * Each glyph = 16 bytes: 1 byte per row (MSB = leftmost pixel).
 * Add characters by extending the table in lcd_font.c + GetGlyph().
 */
#ifndef __LCD_FONT_H
#define __LCD_FONT_H

#include <stdint.h>

#define FONT_W   8
#define FONT_H   16

/**
 * @brief   Get 16-byte glyph for a character (unknown -> space).
 */
const uint8_t *Font8x16_GetGlyph(char ch);

#endif /* __LCD_FONT_H */
