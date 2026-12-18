/*
-------------------------------------------------------------------------------
Name:
	Font Test - old loader translation unit

Description:
	Holds the implementations of final_platform_layer.h and demos/additions/final_fontloader.h,
	and wraps the old loader behind the functions of fonttest.h for the comparison tests and benchmarks.

Author:
	Torsten Spaete

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#define FPL_IMPLEMENTATION
#define FPL_NO_VIDEO
#define FPL_NO_AUDIO
#define FPL_NO_WINDOW
#include <final_platform_layer.h>

#define FINAL_FONTLOADER_IMPLEMENTATION
#include <final_fontloader.h>

#include "fonttest.h"

struct OldLoaderFont {
	LoadedFont loaded;
};

extern bool OldLoaderCreate(const uint8_t *data, const size_t size, const float fontSize, const uint32_t firstChar, const uint32_t lastChar, const uint32_t atlasSize, const bool withKerning, OldLoaderFont **outFont) {
	OldLoaderFont *font = (OldLoaderFont *)fplMemoryAllocate(sizeof(OldLoaderFont));
	if (font == fpl_null) {
		return false;
	}
	if (!FontLoadFromMemoryEx(fpl_null, data, size, 0, fontSize, firstChar, lastChar, atlasSize, atlasSize, withKerning, FontQuality_Packed1x, &font->loaded)) {
		fplMemoryFree(font);
		return false;
	}
	*outFont = font;
	return true;
}

extern void OldLoaderDestroy(OldLoaderFont *font) {
	if (font != fpl_null) {
		FontFree(fpl_null, &font->loaded);
		fplMemoryFree(font);
	}
}

extern size_t OldLoaderLayoutQuads(const OldLoaderFont *font, const char *text, const size_t textLength, const float scale, BenchQuad *outQuads, const size_t maxQuadCount) {
	const LoadedFont *loaded = &font->loaded;
	const uint32_t firstChar = loaded->firstChar;
	const uint32_t lastChar = loaded->firstChar + loaded->charCount - 1;
	const float baseline = loaded->info.ascent * scale;
	float penX = 0.0f;
	size_t quadCount = 0;
	for (size_t textIndex = 0; textIndex < textLength; ++textIndex) {
		uint32_t codePoint = (uint8_t)text[textIndex];
		uint32_t nextCodePoint = (textIndex + 1 < textLength) ? (uint8_t)text[textIndex + 1] : 0;
		if (codePoint < firstChar || codePoint > lastChar) {
			penX += loaded->info.spaceAdvance * scale;
			continue;
		}
		FontQuad quad = FontGetQuad(loaded, codePoint, scale);
		if (quad.size.x > 0.0f && quadCount < maxQuadCount) {
			// FontGetQuad returns the center of the glyph, Y-up
			float left = quad.offset.x - quad.size.x * 0.5f;
			float top = quad.offset.y + quad.size.y * 0.5f;
			BenchQuad *outQuad = outQuads + quadCount;
			outQuad->x0 = penX + left;
			outQuad->y0 = baseline - top;
			outQuad->x1 = outQuad->x0 + quad.size.x;
			outQuad->y1 = outQuad->y0 + quad.size.y;
			outQuad->u0 = quad.uvMin.x;
			outQuad->v0 = quad.uvMax.y;
			outQuad->u1 = quad.uvMax.x;
			outQuad->v1 = quad.uvMin.y;
			++quadCount;
		}
		float advance = FontGetCharacterAdvance(loaded, codePoint, nextCodePoint);
		penX += advance * scale;
	}
	return quadCount;
}

extern float OldLoaderMeasureWidth(const OldLoaderFont *font, const char *text, const size_t textLength, const float scale) {
	Vec2f size = FontGetTextSize(&font->loaded, text, textLength, scale);
	return size.x;
}

extern float OldLoaderGetAdvance(const OldLoaderFont *font, const uint32_t codePoint, const uint32_t nextCodePoint) {
	float result = FontGetCharacterAdvance(&font->loaded, codePoint, nextCodePoint);
	return result;
}

extern float OldLoaderGetAscent(const OldLoaderFont *font) {
	return font->loaded.info.ascent;
}

extern bool OldLoaderCopyGlyphPixels(const OldLoaderFont *font, const uint32_t codePoint, uint8_t *destPixels, const size_t destCapacity, uint32_t *outWidth, uint32_t *outHeight) {
	const LoadedFont *loaded = &font->loaded;
	if (codePoint < loaded->firstChar || codePoint >= loaded->firstChar + loaded->charCount) {
		return false;
	}
	// FontGetGlyph is a plain C99 inline without an external definition, so it does not link at -O0
	const FontGlyph *glyph = loaded->glyphs + (codePoint - loaded->firstChar);
	// uvMax.y holds the top row, uvMin.y the bottom row
	const float roundingOffset = 0.5f;
	uint32_t left = (uint32_t)(glyph->uvMin.x * (float)loaded->atlasWidth + roundingOffset);
	uint32_t right = (uint32_t)(glyph->uvMax.x * (float)loaded->atlasWidth + roundingOffset);
	uint32_t top = (uint32_t)(glyph->uvMax.y * (float)loaded->atlasHeight + roundingOffset);
	uint32_t bottom = (uint32_t)(glyph->uvMin.y * (float)loaded->atlasHeight + roundingOffset);
	uint32_t width = right - left;
	uint32_t height = bottom - top;
	if ((size_t)width * height > destCapacity) {
		return false;
	}
	for (uint32_t y = 0; y < height; ++y) {
		const uint8_t *sourceRow = loaded->atlasAlphaBitmap + (size_t)(top + y) * loaded->atlasWidth + left;
		fplMemoryCopy(sourceRow, width, destPixels + (size_t)y * width);
	}
	*outWidth = width;
	*outHeight = height;
	return true;
}

extern double BenchNow(void) {
	static fplTimestamp startTimestamp = fplZeroInit;
	static bool hasStart = false;
	fplTimestamp now = fplTimestampQuery();
	if (!hasStart) {
		startTimestamp = now;
		hasStart = true;
	}
	fplSeconds elapsed = fplTimestampElapsed(startTimestamp, now);
	return (double)elapsed;
}
