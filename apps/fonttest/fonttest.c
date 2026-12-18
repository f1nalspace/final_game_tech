/*
-------------------------------------------------------------------------------
Name:
	Font Test

Description:
	Test suite and benchmark for final_font.h.

	Covers UTF-8 decoding (valid sequences, every kind of malformed input, a short fuzz run),
	the code point lookup over all unicode planes, font fallback between pages, packing into several bitmaps,
	kerning and layout against demos/additions/final_fontloader.h, kerning tables against stb_truetype,
	line breaks, tabs, missing glyphs and UTF-32 input.

	With --bench it compares bake and layout times against final_fontloader.h.

	Supplementary-plane glyphs are tested with DejaVu Sans when it is found on the system, otherwise that part is skipped.

	Returns 0 when all tests pass, 1 otherwise.

Requirements:
	- C99 Compiler
	- Final Platform Layer (old loader translation unit and timing)

Author:
	Torsten Spaete

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define FNT_IMPLEMENTATION
#include <final_font.h>

#include <final_fonts.h>

#include "fonttest.h"

static int g_total = 0;
static int g_failed = 0;
static const char *g_section = "";

static void Section(const char *name) {
	g_section = name;
	printf("\n[%s]\n", name);
}

static void CheckImpl(const bool ok, const char *expr, const int line) {
	++g_total;
	if (ok) {
		printf("  ok   %s\n", expr);
	} else {
		++g_failed;
		printf("  FAIL %s  (%s:%d)\n", expr, g_section, line);
	}
}

#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)

static bool NearlyEqual(const float a, const float b, const float epsilon) {
	float difference = fabsf(a - b);
	return difference <= epsilon;
}

static const float LayoutEpsilon = 1e-3f;
static const float UnitEpsilon = 1e-5f;

//
// Font helpers
//

typedef struct FileData {
	uint8_t *data;
	size_t size;
} FileData;

static bool LoadFile(const char *filePath, FileData *outFile) {
	FILE *file = fopen(filePath, "rb");
	if (file == NULL) {
		return false;
	}
	fseek(file, 0, SEEK_END);
	long fileSize = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (fileSize <= 0) {
		fclose(file);
		return false;
	}
	uint8_t *data = (uint8_t *)malloc((size_t)fileSize);
	size_t readSize = fread(data, 1, (size_t)fileSize, file);
	fclose(file);
	if (readSize != (size_t)fileSize) {
		free(data);
		return false;
	}
	outFile->data = data;
	outFile->size = (size_t)fileSize;
	return true;
}

static fntFontData MakeFontData(const uint8_t *data, const size_t size, const char *name) {
	fntFontData result;
	memset(&result, 0, sizeof(result));
	result.data = data;
	result.size = size;
	result.name = name;
	result.index = 0;
	return result;
}

static uint32_t AddEmbeddedFont(fntFontAtlas *atlas, const uint8_t *data, const size_t size, const char *name, const float fontSize) {
	fntFontData fontData = MakeFontData(data, size, name);
	fntFontSize sizeInPixels = fntCreateFontSize(fontSize);
	uint32_t result = fntAddFont(atlas, &fontData, sizeInPixels);
	return result;
}

//
// UTF-8
//

static bool DecodesTo(const char *utf8, const size_t length, const fntCodePoint *expected, const size_t expectedCount) {
	fntCodePoint decoded[64];
	size_t count = fntDecodeUTF8(utf8, length, decoded, 64);
	if (count != expectedCount) {
		printf("       decoded %zu code points, expected %zu\n", count, expectedCount);
		return false;
	}
	for (size_t index = 0; index < count; ++index) {
		if (decoded[index] != expected[index]) {
			printf("       code point %zu is U+%04X, expected U+%04X\n", index, decoded[index], expected[index]);
			return false;
		}
	}
	return true;
}

#define DECODES_TO(bytes, ...) DecodesTo(bytes, sizeof(bytes) - 1, (const fntCodePoint[]){__VA_ARGS__}, sizeof((const fntCodePoint[]){__VA_ARGS__}) / sizeof(fntCodePoint))

static uint32_t g_randomState = 0x12345678u;

static uint32_t NextRandom(void) {
	// xorshift32
	uint32_t x = g_randomState;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	g_randomState = x;
	return x;
}

static void TestUTF8(void) {
	Section("UTF-8 decoding");

	const fntCodePoint R = FNT_REPLACEMENT_CODEPOINT;
	CHECK(DECODES_TO("Hello", 'H', 'e', 'l', 'l', 'o'));
	CHECK(DECODES_TO("\xC3\xBC", 0xFC));
	CHECK(DECODES_TO("\xE2\x82\xAC", 0x20AC));
	CHECK(DECODES_TO("\xF0\x9F\x98\x80", 0x1F600));
	CHECK(DECODES_TO("\xF4\x8F\xBF\xBF", 0x10FFFF));
	CHECK(DECODES_TO("a\xE3\x82\xA2" "b", 'a', 0x30A2, 'b'));

	// Malformed input, one U+FFFD per maximal subpart
	CHECK(DECODES_TO("\xC0\xAF", R, R));
	CHECK(DECODES_TO("\xE0\x80\x80", R, R, R));
	CHECK(DECODES_TO("\xED\xA0\x80", R, R, R));
	CHECK(DECODES_TO("\xF4\x90\x80\x80", R, R, R, R));
	CHECK(DECODES_TO("A\xF0\x9F\x98", 'A', R));
	CHECK(DECODES_TO("\xF0\x9F" "B", R, 'B'));
	CHECK(DECODES_TO("\x80" "C", R, 'C'));
	CHECK(DECODES_TO("\xF5\xFF", R, R));
	CHECK(DECODES_TO("\xE2\x82" "\xE2\x82\xAC", R, 0x20AC));

	// Explicit length
	CHECK(fntDecodeUTF8("abc", 2, NULL, 0) == 2);
	CHECK(fntDecodeUTF8("a\0b", 3, NULL, 0) == 3);
	CHECK(fntDecodeUTF8("\xE2\x82\xAC", 2, NULL, 0) == 1);
	CHECK(fntGetQuadCountFromUTF8("\xE3\x82\xA2\xE3\x83\x8B\xE3\x83\xA1", 9) == 3);
	CHECK(fntDecodeUTF8(NULL, 0, NULL, 0) == 0);

	// Fuzz: random bytes never give more code points than bytes, nor surrogates or values above U+10FFFF
	const int fuzzRunCount = 2000;
	const int maxFuzzLength = 16;
	int badRuns = 0;
	for (int run = 0; run < fuzzRunCount; ++run) {
		char bytes[16];
		fntCodePoint decoded[16];
		uint32_t randomValue = NextRandom();
		size_t length = randomValue % (maxFuzzLength + 1);
		for (size_t index = 0; index < length; ++index) {
			uint32_t byteValue = NextRandom();
			bytes[index] = (char)(byteValue & 0xFF);
		}
		size_t count = fntDecodeUTF8(bytes, length, decoded, 16);
		bool ok = count <= length;
		for (size_t index = 0; index < count && ok; ++index) {
			fntCodePoint codePoint = decoded[index];
			bool isSurrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
			if (codePoint > FNT_MAX_CODEPOINT || isSurrogate) {
				ok = false;
			}
		}
		if (!ok) {
			++badRuns;
		}
	}
	CHECK(badRuns == 0);
}

//
// Lookup
//

static void TestLookup(void) {
	Section("Lookup over all planes");

	fntFontAtlas atlas;
	CHECK(fntInitFontAtlas(&atlas));
	uint32_t notoIndex = AddEmbeddedFont(&atlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", 32.0f);
	CHECK(notoIndex == 0);
	CHECK(AddEmbeddedFont(&atlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "noto sans", 32.0f) == 0);

	fntFontContext *context = fntCreateFontContext(512);
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x20, 0x7E, fntCodePointFlags_None));
	CHECK(atlas.pageCount == 1 && atlas.pages[0].glyphCount == 95);

	// Noto Sans has no emoji: the page is recorded but empty
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x1F600, 0x1F64F, fntCodePointFlags_None));
	CHECK(atlas.pageCount == 2 && atlas.pages[1].glyphCount == 0);

	// Surrogates and the end of the code space
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0xD7F0, 0xE00F, fntCodePointFlags_None));
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x10FF00, FNT_MAX_CODEPOINT, fntCodePointFlags_None));
	CHECK(!fntAddCodePoints(context, &atlas, notoIndex, 0x10FF00, FNT_MAX_CODEPOINT + 1, fntCodePointFlags_None));
	CHECK(!fntAddCodePoints(context, &atlas, notoIndex, 0x7E, 0x20, fntCodePointFlags_None));
	fntReleaseFontContext(context);

	const fntFontGlyph *glyphA = fntFindGlyph(&atlas, 'A');
	CHECK(glyphA != NULL && glyphA->codePoint == 'A' && glyphA->fontIndex == notoIndex);
	CHECK(fntFindGlyph(&atlas, 0x1F600) == NULL);
	CHECK(fntFindGlyph(&atlas, FNT_MAX_CODEPOINT + 1) == NULL);
	CHECK(fntFindGlyph(&atlas, 0xFFFFFFFFu) == NULL);
	CHECK(fntFindGlyph(&atlas, 0xD800) == NULL);

	const fntFontGlyph *space = fntFindGlyph(&atlas, ' ');
	CHECK(space != NULL && (space->flags & fntGlyphFlags_Empty) && (space->flags & fntGlyphFlags_WhiteSpace) && space->advance > 0.0f);

	fntFreeFontAtlas(&atlas);

	// Supplementary planes need a font that has glyphs there
	const char *dejaVuPath = "/usr/share/fonts/TTF/DejaVuSans.ttf";
	FileData dejaVu;
	if (!LoadFile(dejaVuPath, &dejaVu)) {
		printf("  skip supplementary planes, %s not found\n", dejaVuPath);
		return;
	}

	CHECK(fntInitFontAtlas(&atlas));
	fntFontData dejaVuData = MakeFontData(dejaVu.data, dejaVu.size, "DejaVu Sans");
	uint32_t dejaVuIndex = fntAddFont(&atlas, &dejaVuData, fntCreateFontSize(32.0f));
	context = fntCreateFontContext(512);
	CHECK(fntAddCodePoints(context, &atlas, dejaVuIndex, 0x20, 0x7E, fntCodePointFlags_None));
	CHECK(fntAddCodePoints(context, &atlas, dejaVuIndex, 0x1F600, 0x1F64F, fntCodePointFlags_None)); // Emoticons
	CHECK(fntAddCodePoints(context, &atlas, dejaVuIndex, 0x1D538, 0x1D56B, fntCodePointFlags_None)); // Mathematical double-struck, with gaps
	fntReleaseFontContext(context);
	CHECK(atlas.pages[1].glyphCount > 0);
	CHECK(atlas.pages[2].glyphCount > 0);

	const fntFontGlyph *smile = fntFindGlyph(&atlas, 0x1F600);
	CHECK(smile != NULL && smile->codePoint == 0x1F600 && smile->bitmapIndex < atlas.bitmapCount && smile->size.w > 0.0f);
	const fntFontGlyph *doubleStruckA = fntFindGlyph(&atlas, 0x1D538);
	CHECK(doubleStruckA != NULL && doubleStruckA->codePoint == 0x1D538);
	CHECK(fntFindGlyph(&atlas, 0x1D53A) == NULL); // Double-struck C lives in the BMP (U+2102), the font has no glyph here

	const char *smileText = "A\xF0\x9F\x98\x80" "B";
	fntFontQuad quads[4];
	fntTextLayout layout;
	CHECK(fntComputeQuadsFromUTF8(&atlas, smileText, strlen(smileText), 32.0f, fntComputeQuadsFlags_None, 4, quads, &layout));
	CHECK(layout.quadCount == 3 && quads[1].codePoint == 0x1F600);
	CHECK(quads[1].coords[0].x > quads[0].coords[0].x && quads[2].coords[0].x > quads[1].coords[0].x);

	fntFreeFontAtlas(&atlas);
	free(dejaVu.data);
}

//
// Fallback
//

static void TestFallback(void) {
	Section("Font fallback between pages");

	fntFontAtlas atlas;
	fntInitFontAtlas(&atlas);
	uint32_t sulphurIndex = AddEmbeddedFont(&atlas, ptr_fontSulphurPointRegular, sizeOf_fontSulphurPointRegular, "Sulphur Point", 32.0f);
	uint32_t notoIndex = AddEmbeddedFont(&atlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", 32.0f);
	CHECK(sulphurIndex == 0 && notoIndex == 1);

	fntFontContext *context = fntCreateFontContext(1024);
	CHECK(fntAddCodePoints(context, &atlas, sulphurIndex, 0x20, 0x17F, fntCodePointFlags_None));
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x20, 0x17F, fntCodePointFlags_None));
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x370, 0x3FF, fntCodePointFlags_None));
	fntReleaseFontContext(context);

	CHECK(atlas.pageCount == 3);
	uint32_t pageGlyphSum = atlas.pages[0].glyphCount + atlas.pages[1].glyphCount + atlas.pages[2].glyphCount;
	CHECK(pageGlyphSum == atlas.glyphCount);

	// Every code point of the first range belongs to the first font that has it
	uint32_t fromSulphur = 0;
	uint32_t fromNoto = 0;
	uint32_t wrongFont = 0;
	stbtt_fontinfo sulphurInfo;
	stbtt_InitFont(&sulphurInfo, ptr_fontSulphurPointRegular, 0);
	for (fntCodePoint codePoint = 0x20; codePoint <= 0x17F; ++codePoint) {
		const fntFontGlyph *glyph = fntFindGlyph(&atlas, codePoint);
		bool sulphurHasIt = stbtt_FindGlyphIndex(&sulphurInfo, (int)codePoint) != 0;
		if (glyph == NULL) {
			continue;
		}
		if (glyph->fontIndex == sulphurIndex) {
			++fromSulphur;
		} else {
			++fromNoto;
		}
		uint32_t expectedFont = sulphurHasIt ? sulphurIndex : notoIndex;
		if (glyph->fontIndex != expectedFont) {
			++wrongFont;
		}
	}
	printf("       Latin from Sulphur Point: %u, filled in by Noto Sans: %u\n", fromSulphur, fromNoto);
	CHECK(fromSulphur > 0 && fromNoto > 0);
	CHECK(wrongFont == 0);

	const fntFontGlyph *alpha = fntFindGlyph(&atlas, 0x3B1);
	CHECK(alpha != NULL && alpha->fontIndex == notoIndex);

	// The fallback font gets the em size of the first font: one em is the same in normalized units
	const fntFont *sulphurFont = fntGetFont(&atlas, sulphurIndex);
	const fntFont *notoFont = fntGetFont(&atlas, notoIndex);
	stbtt_fontinfo notoInfo;
	stbtt_InitFont(&notoInfo, ptr_fontNotoSansRegular, 0);
	const float unitSize = 1.0f;
	float sulphurEm = sulphurFont->rawToPixels / stbtt_ScaleForMappingEmToPixels(&sulphurInfo, unitSize) * sulphurFont->size.inverse;
	float notoEm = notoFont->rawToPixels / stbtt_ScaleForMappingEmToPixels(&notoInfo, unitSize) * notoFont->size.inverse;
	printf("       em in normalized units: Sulphur Point %f, Noto Sans %f\n", sulphurEm, notoEm);
	CHECK(NearlyEqual(sulphurEm, notoEm, UnitEpsilon));
	CHECK(sulphurFont->packFontSize > 0.0f && notoFont->packFontSize < 0.0f);

	// Mixed text takes quads from both fonts
	const char *mixedText = "A\xC5\x9F\xCE\xB1"; // A, s with cedilla, alpha
	fntFontQuad quads[4];
	fntTextLayout layout;
	CHECK(fntComputeQuadsFromUTF8(&atlas, mixedText, strlen(mixedText), 20.0f, fntComputeQuadsFlags_None, 4, quads, &layout));
	CHECK(layout.quadCount == 3 && quads[2].codePoint == 0x3B1);

	fntFreeFontAtlas(&atlas);
}

//
// Bitmaps
//

static bool RectsOverlap(const fntBitmapRect *a, const fntBitmapRect *b) {
	bool separated = a->x + a->width <= b->x || b->x + b->width <= a->x || a->y + a->height <= b->y || b->y + b->height <= a->y;
	return !separated;
}

typedef struct BitmapProblems {
	uint32_t badSizes;
	uint32_t badRects;
	uint32_t badUVs;
	uint32_t blankGlyphs;
	uint32_t overlaps;
} BitmapProblems;

static bool IsPowerOfTwo(const uint32_t value) {
	bool result = value > 0 && (value & (value - 1)) == 0;
	return(result);
}

// Every bitmap keeps the width and has a power of two height, every glyph lies inside its bitmap with ink and UVs from its own bitmap size
static BitmapProblems FindBitmapProblems(const fntFontAtlas *atlas, const uint32_t bitmapSize) {
	BitmapProblems result = {0};
	for (uint32_t bitmapIndex = 0; bitmapIndex < atlas->bitmapCount; ++bitmapIndex) {
		const fntBitmap *bitmap = atlas->bitmaps + bitmapIndex;
		bool heightIsPowerOfTwo = IsPowerOfTwo(bitmap->height);
		if (bitmap->width != bitmapSize || bitmap->height > bitmapSize || !heightIsPowerOfTwo) {
			++result.badSizes;
		}
	}
	for (uint32_t glyphIndex = 0; glyphIndex < atlas->glyphCount; ++glyphIndex) {
		const fntFontGlyph *glyph = atlas->glyphs + glyphIndex;
		if (glyph->flags & fntGlyphFlags_Empty) {
			continue;
		}
		const fntBitmapRect *rect = &glyph->bitmapRect;
		if (glyph->bitmapIndex >= atlas->bitmapCount) {
			++result.badRects;
			continue;
		}
		const fntBitmap *bitmap = atlas->bitmaps + glyph->bitmapIndex;
		if (rect->x + rect->width > bitmap->width || rect->y + rect->height > bitmap->height) {
			++result.badRects;
			continue;
		}
		const float texelU = 1.0f / (float)bitmap->width;
		const float texelV = 1.0f / (float)bitmap->height;
		bool uMatches = NearlyEqual(glyph->uvMin.u, rect->x * texelU, UnitEpsilon) && NearlyEqual(glyph->uvMax.u, (rect->x + rect->width) * texelU, UnitEpsilon);
		bool vMatches = NearlyEqual(glyph->uvMin.v, rect->y * texelV, UnitEpsilon) && NearlyEqual(glyph->uvMax.v, (rect->y + rect->height) * texelV, UnitEpsilon);
		if (!uMatches || !vMatches) {
			++result.badUVs;
		}
		uint32_t inkSum = 0;
		for (uint32_t y = 0; y < rect->height; ++y) {
			for (uint32_t x = 0; x < rect->width; ++x) {
				inkSum += bitmap->pixels[(rect->y + y) * bitmap->width + rect->x + x];
			}
		}
		if (inkSum == 0) {
			++result.blankGlyphs;
		}
		for (uint32_t otherIndex = glyphIndex + 1; otherIndex < atlas->glyphCount; ++otherIndex) {
			const fntFontGlyph *other = atlas->glyphs + otherIndex;
			if (!(other->flags & fntGlyphFlags_Empty) && other->bitmapIndex == glyph->bitmapIndex && RectsOverlap(rect, &other->bitmapRect)) {
				++result.overlaps;
			}
		}
	}
	return(result);
}

static void TestBitmaps(void) {
	Section("Several bitmaps");

	const uint32_t bitmapSize = 128;
	fntFontAtlas atlas;
	fntInitFontAtlas(&atlas);
	uint32_t notoIndex = AddEmbeddedFont(&atlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", 32.0f);
	fntFontContext *context = fntCreateFontContext(bitmapSize);
	CHECK(fntAddCodePoints(context, &atlas, notoIndex, 0x20, 0x24F, fntCodePointFlags_None));
	fntReleaseFontContext(context);
	const fntBitmap *lastBitmap = atlas.bitmaps + (atlas.bitmapCount - 1);
	printf("       %u glyphs in %u bitmaps of %ux%u, the last one %ux%u\n", atlas.glyphCount, atlas.bitmapCount, bitmapSize, bitmapSize, lastBitmap->width, lastBitmap->height);
	CHECK(atlas.bitmapCount > 1);

	BitmapProblems problems = FindBitmapProblems(&atlas, bitmapSize);
	CHECK(problems.badSizes == 0);
	CHECK(problems.badRects == 0);
	CHECK(problems.badUVs == 0);
	CHECK(problems.blankGlyphs == 0);
	CHECK(problems.overlaps == 0);

	// ASCII leaves most of a large bitmap empty, its height shrinks to a power of two that still holds every glyph
	const uint32_t largeBitmapSize = 1024;
	fntFontAtlas asciiAtlas;
	fntInitFontAtlas(&asciiAtlas);
	uint32_t asciiIndex = AddEmbeddedFont(&asciiAtlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", 32.0f);
	fntFontContext *asciiContext = fntCreateFontContext(largeBitmapSize);
	CHECK(fntAddCodePoints(asciiContext, &asciiAtlas, asciiIndex, 0x20, 0x7E, fntCodePointFlags_None));
	CHECK(asciiAtlas.bitmaps[0].height == largeBitmapSize); // Still open
	fntReleaseFontContext(asciiContext);
	const fntBitmap *asciiBitmap = asciiAtlas.bitmaps;
	uint32_t lowestRectBottom = 0;
	for (uint32_t glyphIndex = 0; glyphIndex < asciiAtlas.glyphCount; ++glyphIndex) {
		const fntBitmapRect *rect = &asciiAtlas.glyphs[glyphIndex].bitmapRect;
		uint32_t rectBottom = rect->y + rect->height;
		lowestRectBottom = rectBottom > lowestRectBottom ? rectBottom : lowestRectBottom;
	}
	printf("       ASCII in a %ux%u bitmap: shrunk to %ux%u, glyphs end at row %u\n", largeBitmapSize, largeBitmapSize, asciiBitmap->width, asciiBitmap->height, lowestRectBottom);
	CHECK(asciiAtlas.bitmapCount == 1);
	CHECK(asciiBitmap->width == largeBitmapSize && asciiBitmap->height < largeBitmapSize);
	CHECK(asciiBitmap->height > lowestRectBottom && asciiBitmap->height / 2 <= lowestRectBottom);
	BitmapProblems asciiProblems = FindBitmapProblems(&asciiAtlas, largeBitmapSize);
	CHECK(asciiProblems.badSizes == 0);
	CHECK(asciiProblems.badRects == 0);
	CHECK(asciiProblems.badUVs == 0);
	CHECK(asciiProblems.blankGlyphs == 0);
	CHECK(asciiProblems.overlaps == 0);
	fntFreeFontAtlas(&asciiAtlas);

	// A glyph larger than the bitmap fails instead of overflowing
	fntFontAtlas tinyAtlas;
	fntInitFontAtlas(&tinyAtlas);
	uint32_t bigIndex = AddEmbeddedFont(&tinyAtlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", 96.0f);
	fntFontContext *tinyContext = fntCreateFontContext(32);
	CHECK(!fntAddCodePoints(tinyContext, &tinyAtlas, bigIndex, 'W', 'W', fntCodePointFlags_None));
	fntReleaseFontContext(tinyContext);
	fntFreeFontAtlas(&tinyAtlas);

	fntFreeFontAtlas(&atlas);
}

//
// Comparison with the old loader
//

static void TestAgainstOldLoader(void) {
	Section("Kerning and layout against final_fontloader.h");

	const float fontSize = 32.0f;
	const uint32_t firstChar = 32;
	const uint32_t lastChar = 255;
	const uint32_t atlasSize = 1024;

	// Bitstream Vera has a kern table, Arimo GPOS kerning
	typedef struct TestFont {
		const char *name;
		const uint8_t *data;
		size_t size;
	} TestFont;
	TestFont testFonts[] = {
		{ "Bitstream Vera Sans", ptr_fontBitstreamVeraRegular, sizeOf_fontBitstreamVeraRegular },
		{ "Arimo", ptr_fontArimoRegular, sizeOf_fontArimoRegular },
	};

	for (size_t fontIndex = 0; fontIndex < FNT_ARRAYCOUNT(testFonts); ++fontIndex) {
		const TestFont *testFont = testFonts + fontIndex;
		printf("  %s\n", testFont->name);

		OldLoaderFont *oldFont = NULL;
		CHECK(OldLoaderCreate(testFont->data, testFont->size, fontSize, firstChar, lastChar, atlasSize, true, &oldFont));

		// Two kerning pages, so pairs across pages are covered as well
		fntFontAtlas atlas;
		fntInitFontAtlas(&atlas);
		uint32_t newIndex = AddEmbeddedFont(&atlas, testFont->data, testFont->size, testFont->name, fontSize);
		fntFontContext *context = fntCreateFontContext(atlasSize);
		CHECK(fntAddCodePoints(context, &atlas, newIndex, 0x20, 0x7E, fntCodePointFlags_Kerning));
		CHECK(fntAddCodePoints(context, &atlas, newIndex, 0xA0, 0xFF, fntCodePointFlags_Kerning));
		fntReleaseFontContext(context);

		const fntFont *font = fntGetFont(&atlas, newIndex);
		printf("       %u kerning pairs, %u glyphs in the kerning table\n", font->kerningPairCount, font->kerningGlyphCount);
		CHECK(font->kerningPairCount > 0);

		// Old loader skips pairs of the same code point, so those are left out
		uint32_t mismatches = 0;
		uint32_t comparedPairs = 0;
		uint32_t kernedPairs = 0;
		uint32_t samePairs = 0;
		for (fntCodePoint left = firstChar; left <= lastChar; ++left) {
			const fntFontGlyph *leftGlyph = fntFindGlyph(&atlas, left);
			if (leftGlyph == NULL) {
				continue;
			}
			for (fntCodePoint right = firstChar; right <= lastChar; ++right) {
				const fntFontGlyph *rightGlyph = fntFindGlyph(&atlas, right);
				if (rightGlyph == NULL) {
					continue;
				}
				float kerning = fntGetKerning(&atlas, leftGlyph, rightGlyph);
				if (left == right) {
					if (kerning != 0.0f) {
						++samePairs;
					}
					continue;
				}
				float newAdvance = leftGlyph->advance + kerning;
				float oldAdvance = OldLoaderGetAdvance(oldFont, left, right);
				if (!NearlyEqual(newAdvance, oldAdvance, UnitEpsilon)) {
					if (mismatches < 3) {
						printf("       U+%04X U+%04X: new %f old %f\n", left, right, newAdvance, oldAdvance);
					}
					++mismatches;
				}
				if (kerning != 0.0f) {
					++kernedPairs;
				}
				++comparedPairs;
			}
		}
		printf("       %u pairs compared, %u kerned, %u kerned pairs of the same glyph (old loader drops these)\n", comparedPairs, kernedPairs, samePairs);
		CHECK(mismatches == 0);

		// Quad positions of a kerned line
		const char *text = "Five Wax Quacking Zephyrs AV To Y\xC3\xA0 L'\xC3\x96l";
		const char latin1Text[] = "Five Wax Quacking Zephyrs AV To Y\xE0 L'\xD6l";
		const float scale = 48.0f;
		BenchQuad oldQuads[64];
		fntFontQuad newQuads[64];
		fntTextLayout layout;
		size_t oldCount = OldLoaderLayoutQuads(oldFont, latin1Text, strlen(latin1Text), scale, oldQuads, 64);
		CHECK(fntComputeQuadsFromUTF8(&atlas, text, strlen(text), scale, fntComputeQuadsFlags_None, 64, newQuads, &layout));
		CHECK(layout.quadCount == oldCount);
		uint32_t positionMismatches = 0;
		uint32_t pixelMismatches = 0;
		for (uint32_t quadIndex = 0; quadIndex < layout.quadCount && quadIndex < oldCount; ++quadIndex) {
			const fntFontQuad *newQuad = newQuads + quadIndex;
			const BenchQuad *oldQuad = oldQuads + quadIndex;
			bool samePosition = NearlyEqual(newQuad->coords[0].x, oldQuad->x0, LayoutEpsilon) && NearlyEqual(newQuad->coords[0].y, oldQuad->y0, LayoutEpsilon) && NearlyEqual(newQuad->coords[1].x, oldQuad->x1, LayoutEpsilon) && NearlyEqual(newQuad->coords[1].y, oldQuad->y1, LayoutEpsilon);
			if (!samePosition) {
				if (positionMismatches < 3) {
					printf("       quad %u: new %f,%f-%f,%f old %f,%f-%f,%f\n", quadIndex, newQuad->coords[0].x, newQuad->coords[0].y, newQuad->coords[1].x, newQuad->coords[1].y, oldQuad->x0, oldQuad->y0, oldQuad->x1, oldQuad->y1);
				}
				++positionMismatches;
			}

			// Same stb settings, so the rendered pixels must be identical too
			uint8_t oldPixels[128 * 128];
			uint32_t oldWidth = 0;
			uint32_t oldHeight = 0;
			const fntFontGlyph *glyph = fntFindGlyph(&atlas, newQuad->codePoint);
			bool copied = OldLoaderCopyGlyphPixels(oldFont, newQuad->codePoint, oldPixels, sizeof(oldPixels), &oldWidth, &oldHeight);
			if (!copied || glyph == NULL || oldWidth != glyph->bitmapRect.width || oldHeight != glyph->bitmapRect.height) {
				++pixelMismatches;
				continue;
			}
			const fntBitmap *bitmap = atlas.bitmaps + glyph->bitmapIndex;
			for (uint32_t y = 0; y < oldHeight; ++y) {
				const uint8_t *newRow = bitmap->pixels + (glyph->bitmapRect.y + y) * bitmap->width + glyph->bitmapRect.x;
				if (memcmp(newRow, oldPixels + y * oldWidth, oldWidth) != 0) {
					++pixelMismatches;
					break;
				}
			}
		}
		CHECK(positionMismatches == 0);
		CHECK(pixelMismatches == 0);

		OldLoaderDestroy(oldFont);
		fntFreeFontAtlas(&atlas);
	}
}

//
// Kerning tables
//

// Every pair against stbtt_GetGlyphKernAdvance(), the pages come one by one so both new and old left glyphs are read
static void TestKerningTables(void) {
	Section("Kerning tables against stb_truetype");

	const float fontSize = 32.0f;
	const uint32_t atlasSize = 1024;
	const uint32_t maxPrintedMismatches = 3;

	// HemiHead has a kern and a GPOS table, Bitstream Vera a kern table only, the others GPOS only
	typedef struct KerningFont {
		const char *name;
		const uint8_t *data;
		size_t size;
	} KerningFont;
	KerningFont kerningFonts[] = {
		{ "Sulphur Point", ptr_fontSulphurPointRegular, sizeOf_fontSulphurPointRegular },
		{ "HemiHead", ptr_fontHemiHeadBoldItalic, sizeOf_fontHemiHeadBoldItalic },
		{ "Noto Sans", ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular },
		{ "Arimo", ptr_fontArimoRegular, sizeOf_fontArimoRegular },
		{ "Bitstream Vera Sans", ptr_fontBitstreamVeraRegular, sizeOf_fontBitstreamVeraRegular },
		{ "Fira Code", ptr_fontFiraCodeRegular, sizeOf_fontFiraCodeRegular },
	};

	typedef struct KerningRange {
		fntCodePoint first;
		fntCodePoint last;
	} KerningRange;
	const KerningRange kerningRanges[] = {
		{ 0x20, 0x7E }, // ASCII
		{ 0xA0, 0x17F }, // Latin-1 and Latin Extended-A
		{ 0x370, 0x3FF }, // Greek
		{ 0x400, 0x4FF }, // Cyrillic
	};

	for (size_t fontIndex = 0; fontIndex < FNT_ARRAYCOUNT(kerningFonts); ++fontIndex) {
		const KerningFont *kerningFont = kerningFonts + fontIndex;

		fntFontAtlas atlas;
		fntInitFontAtlas(&atlas);
		uint32_t atlasFontIndex = AddEmbeddedFont(&atlas, kerningFont->data, kerningFont->size, kerningFont->name, fontSize);
		fntFontContext *context = fntCreateFontContext(atlasSize);
		bool allAdded = true;
		for (size_t rangeIndex = 0; rangeIndex < FNT_ARRAYCOUNT(kerningRanges); ++rangeIndex) {
			const KerningRange *range = kerningRanges + rangeIndex;
			bool added = fntAddCodePoints(context, &atlas, atlasFontIndex, range->first, range->last, fntCodePointFlags_Kerning);
			allAdded = allAdded && added;
		}
		fntReleaseFontContext(context);
		CHECK(allAdded);

		const fntFont *font = fntGetFont(&atlas, atlasFontIndex);
		const float rawToUnits = font->rawToPixels * font->size.inverse;
		int fontOffset = stbtt_GetFontOffsetForIndex(kerningFont->data, 0);
		stbtt_fontinfo fontInfo;
		bool initialized = stbtt_InitFont(&fontInfo, kerningFont->data, fontOffset) != 0;
		CHECK(initialized);

		uint32_t mismatches = 0;
		uint32_t kernedPairs = 0;
		for (uint32_t leftIndex = 0; leftIndex < font->kerningCandidateCount; ++leftIndex) {
			const fntFontGlyph *leftGlyph = atlas.glyphs + font->kerningCandidates[leftIndex];
			for (uint32_t rightIndex = 0; rightIndex < font->kerningCandidateCount; ++rightIndex) {
				const fntFontGlyph *rightGlyph = atlas.glyphs + font->kerningCandidates[rightIndex];
				int expectedRaw = stbtt_GetGlyphKernAdvance(&fontInfo, leftGlyph->fontGlyphIndex, rightGlyph->fontGlyphIndex);
				float expected = (float)expectedRaw * rawToUnits;
				float kerning = fntGetKerning(&atlas, leftGlyph, rightGlyph);
				if (kerning != expected) {
					if (mismatches < maxPrintedMismatches) {
						printf("       U+%04X U+%04X: table %f, stb_truetype %f\n", leftGlyph->codePoint, rightGlyph->codePoint, kerning, expected);
					}
					++mismatches;
				}
				if (kerning != 0.0f) {
					++kernedPairs;
				}
			}
		}
		printf("  %-20s %4u glyphs, %6u kerned pairs\n", kerningFont->name, font->kerningCandidateCount, kernedPairs);
		CHECK(mismatches == 0);

		fntFreeFontAtlas(&atlas);
	}
}

//
// Layout
//

static void TestLayout(void) {
	Section("Layout");

	const float scale = 20.0f;
	fntFontAtlas atlas;
	fntInitFontAtlas(&atlas);
	uint32_t veraIndex = AddEmbeddedFont(&atlas, ptr_fontBitstreamVeraRegular, sizeOf_fontBitstreamVeraRegular, "Vera", 32.0f);
	fntFontContext *context = fntCreateFontContext(512);
	fntAddCodePoints(context, &atlas, veraIndex, 0x20, 0x7E, fntCodePointFlags_Kerning);
	fntReleaseFontContext(context);

	fntFontMetrics metrics;
	CHECK(fntGetFontMetrics(&atlas, veraIndex, scale, &metrics));
	float lineAdvance = metrics.ascent - metrics.descent + metrics.lineGap;

	fntFontQuad quads[16];
	fntTextLayout layout;

	// Line breaks: LF, CR LF and a lone CR
	const char *lineTexts[] = { "A\nB", "A\r\nB", "A\rB" };
	for (size_t index = 0; index < FNT_ARRAYCOUNT(lineTexts); ++index) {
		const char *lineText = lineTexts[index];
		bool computed = fntComputeQuadsFromUTF8(&atlas, lineText, strlen(lineText), scale, fntComputeQuadsFlags_None, 16, quads, &layout);
		CHECK(computed && layout.lineCount == 2 && layout.quadCount == 2);
	}
	const fntFontGlyph *glyphA = fntFindGlyph(&atlas, 'A');
	const fntFontGlyph *glyphB = fntFindGlyph(&atlas, 'B');
	float expectedSecondTop = metrics.ascent + lineAdvance + glyphB->offset.y * scale;
	CHECK(NearlyEqual(quads[1].coords[0].y, expectedSecondTop, LayoutEpsilon));
	CHECK(NearlyEqual(quads[1].coords[0].x, glyphB->offset.x * scale, LayoutEpsilon));
	CHECK(NearlyEqual(layout.height, lineAdvance + metrics.ascent - metrics.descent, LayoutEpsilon));
	CHECK(NearlyEqual(layout.baselineOffset, metrics.ascent, LayoutEpsilon));

	// Cartesian goes down into negative Y
	fntComputeQuadsFromUTF8(&atlas, "A\nB", 3, scale, fntComputeQuadsFlags_Cartesian, 16, quads, &layout);
	CHECK(quads[1].coords[0].y < quads[0].coords[0].y && quads[0].coords[0].y > quads[0].coords[1].y);
	CHECK(layout.bounds.top > layout.bounds.bottom && NearlyEqual(layout.baselineOffset, -metrics.ascent, LayoutEpsilon));

	// Baseline origin
	fntComputeQuadsFromUTF8(&atlas, "A", 1, scale, fntComputeQuadsFlags_OriginBaseline, 16, quads, &layout);
	CHECK(NearlyEqual(quads[0].coords[1].y, (glyphA->offset.y + glyphA->size.h) * scale, LayoutEpsilon) && layout.baselineOffset == 0.0f);

	// Tab is four spaces, it breaks kerning
	fntComputeQuadsFromUTF8(&atlas, "A\tB", 3, scale, fntComputeQuadsFlags_None, 16, quads, &layout);
	float expectedTabX = (glyphA->advance + 4.0f * metrics.spaceAdvance / scale) * scale + glyphB->offset.x * scale;
	CHECK(NearlyEqual(quads[1].coords[0].x, expectedTabX, LayoutEpsilon));

	// Kerning moves the pen, without kerning it does not
	const fntFontGlyph *glyphV = fntFindGlyph(&atlas, 'V');
	float kerningAV = fntGetKerning(&atlas, glyphA, glyphV);
	CHECK(kerningAV < 0.0f);
	fntComputeQuadsFromUTF8(&atlas, "AV", 2, scale, fntComputeQuadsFlags_None, 16, quads, &layout);
	float kernedX = quads[1].coords[0].x;
	fntComputeQuadsFromUTF8(&atlas, "AV", 2, scale, fntComputeQuadsFlags_WithoutKerning, 16, quads, &layout);
	CHECK(NearlyEqual(quads[1].coords[0].x - kernedX, -kerningAV * scale, LayoutEpsilon));

	// Missing glyph: no U+FFFD in the atlas, so '?' stands in, also for malformed UTF-8
	const char *missingText = "\xE4\xB8\x80" "\xC0";
	fntComputeQuadsFromUTF8(&atlas, missingText, strlen(missingText), scale, fntComputeQuadsFlags_None, 16, quads, &layout);
	CHECK(layout.quadCount == 2 && quads[0].codePoint == '?' && quads[1].codePoint == '?');

	// Zero width, control characters and missing whitespace
	const char *zeroWidthText = "A\xE2\x80\x8B\x7F\xC2\x80\x01" "B";
	fntComputeQuadsFromUTF8(&atlas, zeroWidthText, strlen(zeroWidthText), scale, fntComputeQuadsFlags_WithoutKerning, 16, quads, &layout);
	CHECK(layout.quadCount == 2 && NearlyEqual(quads[1].coords[0].x, (glyphA->advance + glyphB->offset.x) * scale, LayoutEpsilon));
	const char *emSpaceText = "A\xE2\x80\x83" "B";
	fntComputeQuadsFromUTF8(&atlas, emSpaceText, strlen(emSpaceText), scale, fntComputeQuadsFlags_WithoutKerning, 16, quads, &layout);
	CHECK(layout.quadCount == 2 && NearlyEqual(quads[1].coords[0].x, (glyphA->advance + glyphB->offset.x) * scale + metrics.spaceAdvance, LayoutEpsilon));

	// Too small quad array: false, but the needed count is reported
	const char *longText = "Hello World, how are you?";
	CHECK(!fntComputeQuadsFromUTF8(&atlas, longText, strlen(longText), scale, fntComputeQuadsFlags_None, 4, quads, &layout));
	CHECK(layout.quadCount == 21);
	CHECK(fntComputeQuadsFromUTF8(&atlas, longText, strlen(longText), scale, fntComputeQuadsFlags_None, 0, NULL, &layout) && layout.quadCount == 21);

	// Measuring matches the layout
	const char *multiLineText = "Hello\nWide World\tTabbed\r\nEnd";
	fntComputeQuadsFromUTF8(&atlas, multiLineText, strlen(multiLineText), scale, fntComputeQuadsFlags_None, 0, NULL, &layout);
	fntTextSize size = fntComputeTextSizeFromUTF8(&atlas, multiLineText, strlen(multiLineText), scale, fntComputeQuadsFlags_None);
	CHECK(size.lineCount == 3 && layout.lineCount == 3);
	CHECK(NearlyEqual(size.totalWidth, layout.width, LayoutEpsilon) && NearlyEqual(size.totalHeight, layout.height, LayoutEpsilon));

	// UTF-32 input gives the same quads as UTF-8
	const char *utf8Text = "Ab\xC3\xA4\n\xE2\x82\xAC" "c";
	fntCodePoint codePoints[16];
	size_t codePointCount = fntDecodeUTF8(utf8Text, strlen(utf8Text), codePoints, 16);
	fntFontQuad utf32Quads[16];
	fntTextLayout utf32Layout;
	fntComputeQuadsFromUTF8(&atlas, utf8Text, strlen(utf8Text), scale, fntComputeQuadsFlags_None, 16, quads, &layout);
	fntComputeQuadsFromCodePoints(&atlas, codePoints, codePointCount, scale, fntComputeQuadsFlags_None, 16, utf32Quads, &utf32Layout);
	CHECK(layout.quadCount == utf32Layout.quadCount && memcmp(quads, utf32Quads, sizeof(fntFontQuad) * layout.quadCount) == 0);

	// Empty text
	CHECK(fntComputeQuadsFromUTF8(&atlas, "", 0, scale, fntComputeQuadsFlags_None, 16, quads, &layout) && layout.lineCount == 0 && layout.quadCount == 0);
	CHECK(fntComputeQuadsFromUTF8(&atlas, NULL, 0, scale, fntComputeQuadsFlags_None, 16, quads, &layout));

	fntFreeFontAtlas(&atlas);
}

//
// Benchmark
//

#define BENCH_TEXT_CAPACITY 16384

static char g_benchText[BENCH_TEXT_CAPACITY + 1];
static fntFontQuad g_newQuads[BENCH_TEXT_CAPACITY];
static BenchQuad g_oldQuads[BENCH_TEXT_CAPACITY];

static size_t BuildBenchText(const char *sentence) {
	size_t sentenceLength = strlen(sentence);
	size_t position = 0;
	while (position + sentenceLength <= BENCH_TEXT_CAPACITY) {
		memcpy(g_benchText + position, sentence, sentenceLength);
		position += sentenceLength;
	}
	g_benchText[position] = 0;
	return position;
}

static double BestOf(const double current, const double start, const double end) {
	double elapsed = end - start;
	return elapsed < current ? elapsed : current;
}

typedef struct BenchFont {
	const char *name;
	const uint8_t *data;
	size_t size;
} BenchFont;

static void BenchBake(const BenchFont *benchFont) {
	const float fontSize = 32.0f;
	const uint32_t atlasSize = 1024;
	const int roundCount = 3;
	double oldBest = 1e9;
	double newBest = 1e9;
	for (int round = 0; round < roundCount; ++round) {
		double start = BenchNow();
		OldLoaderFont *oldFont = NULL;
		OldLoaderCreate(benchFont->data, benchFont->size, fontSize, 32, 255, atlasSize, true, &oldFont);
		double end = BenchNow();
		OldLoaderDestroy(oldFont);
		oldBest = BestOf(oldBest, start, end);

		start = BenchNow();
		fntFontAtlas atlas;
		fntInitFontAtlas(&atlas);
		uint32_t fontIndex = AddEmbeddedFont(&atlas, benchFont->data, benchFont->size, benchFont->name, fontSize);
		fntFontContext *context = fntCreateFontContext(atlasSize);
		fntAddCodePoints(context, &atlas, fontIndex, 32, 255, fntCodePointFlags_Kerning);
		fntReleaseFontContext(context);
		end = BenchNow();
		fntFreeFontAtlas(&atlas);
		newBest = BestOf(newBest, start, end);
	}
	printf("  bake %-20s 32..255 @32px kerning: old %7.2f ms, new %7.2f ms\n", benchFont->name, oldBest * 1000.0, newBest * 1000.0);
}

static void BenchLayout(const char *label, const OldLoaderFont *oldFont, const char *oldText, const size_t oldLength, const fntFontAtlas *atlas, const char *newText, const size_t newLength, const size_t charCount) {
	const float scale = 32.0f;
	const int roundCount = 5;
	const int iterationCount = 64;
	// Keeps the optimizer from dropping the measured calls
	volatile float sink = 0.0f;
	(void)sink;

	double oldQuadsBest = 1e9, newQuadsBest = 1e9, oldMeasureBest = 1e9, newMeasureBest = 1e9;
	for (int round = 0; round < roundCount; ++round) {
		double start;
		if (oldFont != NULL) {
			start = BenchNow();
			for (int iteration = 0; iteration < iterationCount; ++iteration) {
				size_t count = OldLoaderLayoutQuads(oldFont, oldText, oldLength, scale, g_oldQuads, BENCH_TEXT_CAPACITY);
				sink += g_oldQuads[count - 1].x1;
			}
			oldQuadsBest = BestOf(oldQuadsBest, start, BenchNow());

			start = BenchNow();
			for (int iteration = 0; iteration < iterationCount; ++iteration) {
				sink += OldLoaderMeasureWidth(oldFont, oldText, oldLength, scale);
			}
			oldMeasureBest = BestOf(oldMeasureBest, start, BenchNow());
		}

		start = BenchNow();
		for (int iteration = 0; iteration < iterationCount; ++iteration) {
			fntTextLayout layout;
			fntComputeQuadsFromUTF8(atlas, newText, newLength, scale, fntComputeQuadsFlags_None, BENCH_TEXT_CAPACITY, g_newQuads, &layout);
			sink += layout.bounds.right;
		}
		newQuadsBest = BestOf(newQuadsBest, start, BenchNow());

		start = BenchNow();
		for (int iteration = 0; iteration < iterationCount; ++iteration) {
			fntTextSize size = fntComputeTextSizeFromUTF8(atlas, newText, newLength, scale, fntComputeQuadsFlags_None);
			sink += size.totalWidth;
		}
		newMeasureBest = BestOf(newMeasureBest, start, BenchNow());
	}

	const double nanoseconds = 1e9;
	double chars = (double)charCount * iterationCount;
	if (oldFont != NULL) {
		printf("  %-22s quads:   old %5.2f ns/char, new %5.2f ns/char (%.2fx)\n", label, oldQuadsBest / chars * nanoseconds, newQuadsBest / chars * nanoseconds, newQuadsBest / oldQuadsBest);
		printf("  %-22s measure: old %5.2f ns/char, new %5.2f ns/char (%.2fx)\n", label, oldMeasureBest / chars * nanoseconds, newMeasureBest / chars * nanoseconds, newMeasureBest / oldMeasureBest);
	} else {
		printf("  %-22s quads:   new %5.2f ns/char\n", label, newQuadsBest / chars * nanoseconds);
		printf("  %-22s measure: new %5.2f ns/char\n", label, newMeasureBest / chars * nanoseconds);
	}
}

static void RunBenchmarks(void) {
	Section("Benchmark (best of several rounds)");

	BenchFont bakeFonts[] = {
		{ "Sulphur Point", ptr_fontSulphurPointRegular, sizeOf_fontSulphurPointRegular },
		{ "Bitstream Vera Sans", ptr_fontBitstreamVeraRegular, sizeOf_fontBitstreamVeraRegular },
		{ "Arimo", ptr_fontArimoRegular, sizeOf_fontArimoRegular },
	};
	for (size_t index = 0; index < FNT_ARRAYCOUNT(bakeFonts); ++index) {
		BenchBake(bakeFonts + index);
	}

	const float fontSize = 32.0f;
	const uint32_t atlasSize = 1024;

	for (size_t fontIndex = 0; fontIndex < FNT_ARRAYCOUNT(bakeFonts); ++fontIndex) {
		const BenchFont *benchFont = bakeFonts + fontIndex;
		printf("  %s\n", benchFont->name);

		OldLoaderFont *oldFont = NULL;
		OldLoaderCreate(benchFont->data, benchFont->size, fontSize, 32, 255, atlasSize, true, &oldFont);

		fntFontAtlas atlas;
		fntInitFontAtlas(&atlas);
		uint32_t newIndex = AddEmbeddedFont(&atlas, benchFont->data, benchFont->size, benchFont->name, fontSize);
		fntFontContext *context = fntCreateFontContext(atlasSize);
		fntAddCodePoints(context, &atlas, newIndex, 32, 255, fntCodePointFlags_Kerning);
		fntReleaseFontContext(context);

		// ASCII: both get the same bytes
		size_t asciiLength = BuildBenchText("The quick brown fox jumps over the lazy dog. Five Wax Quacking Zephyrs! Pack my box with five dozen liquor jugs? 0123456789 ");
		char *asciiText = (char *)malloc(asciiLength + 1);
		memcpy(asciiText, g_benchText, asciiLength + 1);
		BenchLayout("ASCII", oldFont, asciiText, asciiLength, &atlas, asciiText, asciiLength, asciiLength);

		// German: the old loader gets Latin-1 bytes, the new one UTF-8 with two bytes per umlaut
		size_t latin1Length = BuildBenchText("Gr\xFC\xDF" "e aus K\xF6ln, \xC4rger \xFC" "ber \xD6l und S\xFC\xDFigkeiten. ");
		char *latin1Text = (char *)malloc(latin1Length + 1);
		memcpy(latin1Text, g_benchText, latin1Length + 1);
		size_t utf8Length = BuildBenchText("Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln, \xC3\x84rger \xC3\xBC" "ber \xC3\x96l und S\xC3\xBC\xC3\x9Figkeiten. ");
		size_t sentenceCount = utf8Length / strlen("Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln, \xC3\x84rger \xC3\xBC" "ber \xC3\x96l und S\xC3\xBC\xC3\x9Figkeiten. ");
		size_t latin1Sentence = strlen("Gr\xFC\xDF" "e aus K\xF6ln, \xC4rger \xFC" "ber \xD6l und S\xFC\xDFigkeiten. ");
		size_t latin1Chars = sentenceCount * latin1Sentence;
		BenchLayout("German (Latin-1/UTF-8)", oldFont, latin1Text, latin1Chars, &atlas, g_benchText, utf8Length, latin1Chars);

		free(latin1Text);
		free(asciiText);
		OldLoaderDestroy(oldFont);
		fntFreeFontAtlas(&atlas);
	}

	// Mixed scripts only the new library can do: Latin + Greek + Cyrillic from Noto Sans
	fntFontAtlas atlas;
	fntInitFontAtlas(&atlas);
	uint32_t notoIndex = AddEmbeddedFont(&atlas, ptr_fontNotoSansRegular, sizeOf_fontNotoSansRegular, "Noto Sans", fontSize);
	fntFontContext *context = fntCreateFontContext(atlasSize);
	fntAddCodePoints(context, &atlas, notoIndex, 0x20, 0x17F, fntCodePointFlags_Kerning);
	fntAddCodePoints(context, &atlas, notoIndex, 0x370, 0x3FF, fntCodePointFlags_Kerning);
	fntAddCodePoints(context, &atlas, notoIndex, 0x400, 0x4FF, fntCodePointFlags_Kerning);
	fntReleaseFontContext(context);
	const fntFont *notoFont = fntGetFont(&atlas, notoIndex);
	printf("  Noto Sans Latin+Greek+Cyrillic: %u glyphs, %u bitmaps, %u kerning pairs, kerning table %u x %u\n", atlas.glyphCount, atlas.bitmapCount, notoFont->kerningPairCount, notoFont->kerningGlyphCount, notoFont->kerningGlyphCount);
	const char *mixedSentence = "Hello \xCE\x9A\xCF\x8C\xCF\x83\xCE\xBC\xCE\xB5 \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 world! ";
	size_t mixedLength = BuildBenchText(mixedSentence);
	size_t mixedChars = fntDecodeUTF8(g_benchText, mixedLength, NULL, 0);
	BenchLayout("Latin/Greek/Cyrillic", NULL, NULL, 0, &atlas, g_benchText, mixedLength, mixedChars);
	fntFreeFontAtlas(&atlas);
}

int main(int argc, char **argv) {
	bool runBenchmarks = false;
	bool runTests = true;
	for (int argIndex = 1; argIndex < argc; ++argIndex) {
		if (strcmp(argv[argIndex], "--bench") == 0) {
			runBenchmarks = true;
		} else if (strcmp(argv[argIndex], "--bench-only") == 0) {
			runBenchmarks = true;
			runTests = false;
		}
	}

	if (runTests) {
		TestUTF8();
		TestLookup();
		TestFallback();
		TestBitmaps();
		TestAgainstOldLoader();
		TestKerningTables();
		TestLayout();
		printf("\n%d checks, %d failed\n", g_total, g_failed);
	}

	if (runBenchmarks) {
		RunBenchmarks();
	}

	return g_failed == 0 ? 0 : 1;
}
