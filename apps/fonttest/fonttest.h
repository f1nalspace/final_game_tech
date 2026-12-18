/*
-------------------------------------------------------------------------------
Name:
	Font Test - shared declarations

Description:
	The old loader (demos/additions/final_fontloader.h) lives in a translation unit of its own,
	because it compiles stb_truetype non-static and final_font.h compiles a static copy of it.
	This header is the small bridge between both translation units.

Author:
	Torsten Spaete

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#ifndef FONTTEST_H
#define FONTTEST_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

//! A positioned quad in pixels, Y-down, origin at the top of the first line box
typedef struct BenchQuad {
	float x0, y0, x1, y1;
	float u0, v0, u1, v1;
} BenchQuad;

typedef struct OldLoaderFont OldLoaderFont;

extern bool OldLoaderCreate(const uint8_t *data, const size_t size, const float fontSize, const uint32_t firstChar, const uint32_t lastChar, const uint32_t atlasSize, const bool withKerning, OldLoaderFont **outFont);
extern void OldLoaderDestroy(OldLoaderFont *font);

//! Lays out single-byte text the way the old loader's users do it (FontGetQuad + FontGetCharacterAdvance per character)
extern size_t OldLoaderLayoutQuads(const OldLoaderFont *font, const char *text, const size_t textLength, const float scale, BenchQuad *outQuads, const size_t maxQuadCount);

//! FontGetTextSize width
extern float OldLoaderMeasureWidth(const OldLoaderFont *font, const char *text, const size_t textLength, const float scale);

//! Advance plus kerning in font units, as FontGetCharacterAdvance returns it
extern float OldLoaderGetAdvance(const OldLoaderFont *font, const uint32_t codePoint, const uint32_t nextCodePoint);

//! Ascent in font units
extern float OldLoaderGetAscent(const OldLoaderFont *font);

//! Copies the atlas pixels of a glyph, returns false when the code point is outside the range or the destination too small
extern bool OldLoaderCopyGlyphPixels(const OldLoaderFont *font, const uint32_t codePoint, uint8_t *destPixels, const size_t destCapacity, uint32_t *outWidth, uint32_t *outHeight);

//! Seconds since an arbitrary point, high resolution
extern double BenchNow(void);

#endif // FONTTEST_H
