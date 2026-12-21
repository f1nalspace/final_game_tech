/***
fui_font_stbtt.h

--- About ---

A reference font provider for final_ui.h, built on nothing but stb_truetype.h. It bakes a coverage atlas
from a TrueType file once and then answers final_ui's glyph, kerning and metric callbacks out of it, so a
program can hand fuiInit a real font in three calls instead of writing a glyph cache first.

final_ui.h itself asks for glyphs and never loads a font, which is what keeps it dependency free. This
file is the other half of that bargain: one worked example of the fuiFont interface, small enough to read
in one sitting and to replace with your own.

--- Getting started ---

- Put this file next to final_ui.h, with stb_truetype.h reachable as <stb/stb_truetype.h>
- Define FUI_STBTT_IMPLEMENTATION in ONE translation unit before including it
- stb_truetype's OWN implementation is deliberately NOT emitted here. Define STB_TRUETYPE_IMPLEMENTATION
  in a translation unit of its own, because stb's implementation does not compile clean under a strict
  warning set and yours should not have to be lowered to hold it

--- Usage ---

	fuiStbttFont bakedFont;
	if(!fuiStbttFontBake(&bakedFont, myTrueTypeBytes, fui_null)) {
		return false;   // the file was not a font, or the atlas was too small to hold the range
	}

	// One channel, one byte of coverage per texel. Upload it however your renderer likes.
	fuiTextureId atlas = MyUploadAlphaTexture(bakedFont.atlasPixels, bakedFont.atlasWidth, bakedFont.atlasHeight);

	fuiFont font = fuiStbttFontToFuiFont(&bakedFont, atlas);
	fuiInit(&context, &font, fui_null);
	...
	fuiStbttFontRelease(&bakedFont);

The TrueType bytes are NOT copied and must outlive the font: kerning is asked for one pair at a time and
is read straight out of them. The same holds for the bytes of a fallback font.

Several ranges go into one atlas through fuiStbttBakeSettings.ranges, every other setting stays as it is:

	static const fuiStbttCodePointRange ranges[] = { { 32, 224 }, { 0x20AC, 1 }, { 0x2500, 160 } };
	fuiStbttBakeSettings settings = fuiStbttDefaultBakeSettings();
	settings.ranges = ranges;
	settings.rangeCount = 3;

What the font lacks of those ranges can come out of a second font, baked into the same atlas:

	settings.fallbackTtfData = myFallbackTrueTypeBytes;

--- Preprocessor overrides ---

	FUI_STBTT_IMPLEMENTATION      | Define in ONE translation unit to emit the implementation
	FUI_STBTT_TRUETYPE_HEADER     | Where stb_truetype.h is included from, defaults to <stb/stb_truetype.h>
	FUI_STBTT_MALLOC / _FREE      | Allocator, defaults to malloc and free from <stdlib.h>
	FUI_STBTT_MEMSET              | Defaults to memset from <string.h>
	FUI_STBTT_ASSERT              | Defaults to FUI_ASSERT

--- Changelog ---

## v0.9.4
- New: fuiStbttBakeSettings.ranges and rangeCount bake several codepoint ranges into one atlas
- New: fuiStbttCodePointRange, fuiStbttFont.ranges and fuiStbttFont.rangeCount
- New: fuiStbttBakeSettings.fallbackTtfData bakes the codepoints the font lacks from a second font
- New: fuiStbttGlyph.isFromFallback, fuiStbttFont.fallbackFontInfo, fallbackTtfData and fallbackRawToPixels
- New: A monospaced font stretches its fallback glyphs to its own width

## v0.9.3
- Fixed: Kerning was read out of the font per PAIR, per character, on every measurement and every draw.
  stbtt_GetCodepointKernAdvance is not a lookup - it walks the character map twice and then binary searches
  the kerning table - and it measured at over eighty percent of the whole frame on a dense interface. The
  baked range now gets a real table, one float per pair, filled once. Printable ASCII is 36 KB of it.
- New: A font whose whole baked range kerns to zero is handed back with NO kerning callback at all.
- New: fuiStbttFont.kerningPairs, fuiStbttFont.hasAnyKerning and fuiStbttGlyph.indexInFont.

--- License ---

MIT License, Copyright (c) 2017-2026 Torsten Spaete
***/

#ifndef FUI_FONT_STBTT_INCLUDE_H
#define FUI_FONT_STBTT_INCLUDE_H

#include <final_ui.h>

#ifdef __cplusplus
extern "C" {
#endif

//! One glyph as it came out of the bake, in font units where the nominal font size is 1.0
typedef struct fuiStbttGlyph {
	//! The geometry final_ui.h asks for, ready to be handed straight back
	fuiGlyph glyph;
	//! What the font calls this codepoint, resolved once so no lookup has to walk the cmap again
	int32_t indexInFont;
	//! False when the font has no glyph for this codepoint at all
	bool isKnown;
	//! True when the glyph came out of the fallback font, which is what indexInFont then refers to
	bool isFromFallback;
} fuiStbttGlyph;

//! A contiguous run of codepoints to bake
typedef struct fuiStbttCodePointRange {
	//! First codepoint of the range
	uint32_t firstCodePoint;
	//! How many codepoints the range covers
	uint32_t codePointCount;
} fuiStbttCodePointRange;

/**
* @struct fuiStbttBakeSettings
* @brief What to rasterize and how large. Pass null to @ref fuiStbttFontBake to take all of it as it comes.
* @note The atlas is baked at ONE size and scaled per draw, which is what lets one font serve every text
*       height in the interface. Bake it a little larger than the biggest text you draw.
*/
typedef struct fuiStbttBakeSettings {
	//! Height one em is rasterized at, in pixels
	float pixelHeight;
	//! First codepoint of the contiguous range to bake
	uint32_t firstCodePoint;
	//! How many codepoints the range covers
	uint32_t codePointCount;
	//! Width of the atlas to pack into, in texels
	uint32_t atlasWidth;
	//! Height of the atlas to pack into, in texels
	uint32_t atlasHeight;
	//! Several ranges to bake instead of firstCodePoint and codePointCount, or null for that one range. Copied by the bake
	const fuiStbttCodePointRange *ranges;
	//! How many ranges there are
	uint32_t rangeCount;
	//! A second TrueType font the codepoints this one lacks are baked from, or null for none. NOT copied, it must outlive the font
	const void *fallbackTtfData;
} fuiStbttBakeSettings;

/**
* @struct fuiStbttFont
* @brief One baked font: the atlas, the glyph table and what is needed to keep answering questions about it.
* @note All fields are public for inspection, but only the library writes them.
*/
typedef struct fuiStbttFont {
	//! Coverage atlas, one byte per texel and atlasWidth * atlasHeight of them. Upload as a one channel texture
	unsigned char *atlasPixels;
	//! Width of the atlas in texels
	uint32_t atlasWidth;
	//! Height of the atlas in texels
	uint32_t atlasHeight;
	//! Vertical metrics in font units, copied into the fuiFont as they are
	fuiFontMetrics metrics;
	//! One entry per baked codepoint, range after range
	fuiStbttGlyph *glyphs;
	//! First codepoint of the first range
	uint32_t firstCodePoint;
	//! How many entries the glyph table has, all ranges together
	uint32_t codePointCount;
	//! The baked ranges, in the order their entries follow each other in the glyph table
	fuiStbttCodePointRange *ranges;
	//! How many ranges there are
	uint32_t rangeCount;
	//! Kerning of every pair of baked codepoints, in font units, or null when there were too many to table
	//! and the pairs are read out of the font one at a time instead. Row major by glyph table entry, left first
	float *kerningPairs;
	//! False when every baked pair came back zero, which is what lets the callback be dropped entirely
	bool hasAnyKerning;
	//! The stbtt_fontinfo, kept alive for the codepoints the baked table does not cover
	void *fontInfo;
	//! The caller's TrueType bytes. NOT copied, and they must outlive this font
	const unsigned char *ttfData;
	//! What the atlas was rasterized at, which is what every measurement above was divided by
	float bakedPixelHeight;
	//! Scale from the font's own design units to the baked pixel height
	float rawToPixels;
	//! The stbtt_fontinfo of the fallback font, or null when there is none
	void *fallbackFontInfo;
	//! The caller's TrueType bytes of the fallback font. NOT copied, and they must outlive this font
	const unsigned char *fallbackTtfData;
	//! Scale from the fallback font's design units to the baked pixel height
	float fallbackRawToPixels;
} fuiStbttFont;

/**
* @brief Returns the settings a bake takes when it is given none.
* @return Returns 32 pixels, the printable ASCII range, a 256 by 256 atlas and no further ranges.
*/
fui_api fuiStbttBakeSettings fuiStbttDefaultBakeSettings(void);

/**
* @brief Rasterizes one or several codepoint ranges of a TrueType font into one coverage atlas and builds its glyph table.
* @param[out] font Receives the baked font @ref fuiStbttFont.
* @param[in] ttfData The TrueType file's bytes. NOT copied - they must outlive the font.
* @param[in] settings What to bake @ref fuiStbttBakeSettings, or null for @ref fuiStbttDefaultBakeSettings.
* @return Returns true when every range was baked.
* @note An atlas too small to hold the ranges is a FAILURE, not a partial bake. Half an alphabet that only
*       goes missing at run time is worse than a bake that says so.
* @note A range with no codepoints in it is a failure as well, and so is a fallback that is no font.
* @note A codepoint the font lacks is baked from the fallback when that has it. Both are scaled so their line
*       is the pixel height, and a pair from two different fonts does not kern.
* @note When every glyph of the font itself is equally wide, the fallback's glyphs are stretched to that width,
*       so box drawing out of the fallback stays on a monospaced font's grid.
* @note Release it with @ref fuiStbttFontRelease.
*/
fui_api bool fuiStbttFontBake(fuiStbttFont *font, const void *ttfData, const fuiStbttBakeSettings *settings);

/**
* @brief Releases everything a bake allocated and leaves the font safely empty.
* @param[in,out] font Reference to the baked font @ref fuiStbttFont.
* @note The caller's TrueType bytes are not touched - this file never owned them.
*/
fui_api void fuiStbttFontRelease(fuiStbttFont *font);

/**
* @brief Wraps a baked font as the @ref fuiFont final_ui.h draws with.
* @param[in] font Reference to the baked font @ref fuiStbttFont, which must outlive the returned font.
* @param[in] atlasTexture The already uploaded atlas, as the renderer identifies it.
* @return Returns the font to hand to @ref fuiInit or @ref fuiSetFont.
*/
fui_api fuiFont fuiStbttFontToFuiFont(fuiStbttFont *font, const fuiTextureId atlasTexture);

#ifdef __cplusplus
}
#endif

#endif // FUI_FONT_STBTT_INCLUDE_H

// ****************************************************************************
// ****************************************************************************
//
// > IMPLEMENTATION
//
// ****************************************************************************
// ****************************************************************************
#if (defined(FUI_STBTT_IMPLEMENTATION) && !defined(FUI_STBTT_IMPLEMENTED)) || (FUI_IS_IDE)

#ifndef FUI_STBTT_IMPLEMENTED
#	define FUI_STBTT_IMPLEMENTED
#endif

#if !defined(FUI_STBTT_TRUETYPE_HEADER)
	//! Where stb_truetype.h is included from
#	define FUI_STBTT_TRUETYPE_HEADER <stb/stb_truetype.h>
#endif

// Interface only. stb's implementation belongs in a translation unit of its own, see "Getting started".
//
// Included only when it is not here yet, because stb_truetype.h puts its implementation OUTSIDE its own
// include guard: a second include while STB_TRUETYPE_IMPLEMENTATION is still defined emits every one of
// its functions a second time. A caller that includes stb first - which a single file demo naturally does
// - would otherwise not link.
#if !defined(__STB_INCLUDE_STB_TRUETYPE_H__)
#	include FUI_STBTT_TRUETYPE_HEADER
#endif

#if !defined(FUI_STBTT_MALLOC) || !defined(FUI_STBTT_FREE)
#	include <stdlib.h>
#	if !defined(FUI_STBTT_MALLOC)
#		define FUI_STBTT_MALLOC(size) malloc(size)
#	endif
#	if !defined(FUI_STBTT_FREE)
#		define FUI_STBTT_FREE(ptr) free(ptr)
#	endif
#endif

#if !defined(FUI_STBTT_MEMSET)
#	include <string.h>
#	define FUI_STBTT_MEMSET(destination, value, size) memset(destination, value, size)
#endif

#if !defined(FUI_STBTT_ASSERT)
#	define FUI_STBTT_ASSERT(expression) FUI_ASSERT(expression)
#endif

#ifdef __cplusplus
extern "C" {
#endif

//! Height one em is rasterized at when the caller says nothing
#define FUI__STBTT_DEFAULT_PIXEL_HEIGHT 32.0f

//! First codepoint of the default range, which is the space
#define FUI__STBTT_DEFAULT_FIRST_CODEPOINT 32u

//! How many codepoints the default range covers, which is printable ASCII up to the tilde
#define FUI__STBTT_DEFAULT_CODEPOINT_COUNT 95u

//! Side of the default atlas in texels
#define FUI__STBTT_DEFAULT_ATLAS_SIDE 256u

//! Glyph index a TrueType font gives a codepoint it does not have
#define FUI__STBTT_MISSING_GLYPH_INDEX 0

//! How many fonts a bake with a fallback packs from: the font itself and the fallback
#define FUI__STBTT_FONT_AND_FALLBACK_COUNT 2u

//! Which of those two is the fallback
#define FUI__STBTT_FALLBACK_FONT_INDEX 1u

//! How far two advances may differ and still count as the same, in font units
#define FUI__STBTT_SAME_ADVANCE_TOLERANCE 0.0001f

//! Largest range that gets a baked kerning table. The table is one float per PAIR, so this is the point
//! where it would cost a megabyte and reading the font per pair is the better trade after all
#define FUI__STBTT_MAX_KERNED_CODEPOINTS 512u

fui_api fuiStbttBakeSettings fuiStbttDefaultBakeSettings(void) {
	fuiStbttBakeSettings result;
	result.pixelHeight = FUI__STBTT_DEFAULT_PIXEL_HEIGHT;
	result.firstCodePoint = FUI__STBTT_DEFAULT_FIRST_CODEPOINT;
	result.codePointCount = FUI__STBTT_DEFAULT_CODEPOINT_COUNT;
	result.atlasWidth = FUI__STBTT_DEFAULT_ATLAS_SIDE;
	result.atlasHeight = FUI__STBTT_DEFAULT_ATLAS_SIDE;
	result.ranges = fui_null;
	result.rangeCount = 0;
	result.fallbackTtfData = fui_null;
	return(result);
}

//! Finds the glyph table entry of a codepoint, range after range. A handful of ranges, the first usually ASCII, so a walk beats a search
static bool fui__StbttFindTableIndex(const fuiStbttFont *font, const uint32_t codePoint, uint32_t *outTableIndex) {
	uint32_t rangeStart = 0;
	for(uint32_t rangeIndex = 0; rangeIndex < font->rangeCount; ++rangeIndex) {
		const fuiStbttCodePointRange *range = &font->ranges[rangeIndex];
		bool isInRange = (codePoint >= range->firstCodePoint) && ((codePoint - range->firstCodePoint) < range->codePointCount);
		if(isInRange) {
			*outTableIndex = rangeStart + (codePoint - range->firstCodePoint);
			return(true);
		}
		rangeStart += range->codePointCount;
	}
	return(false);
}

//! Answers one codepoint out of the baked table. The glyph callback final_ui.h calls per character
static bool fui__StbttGetGlyph(void *userData, uint32_t codePoint, fuiGlyph *outGlyph) {
	const fuiStbttFont *font = (const fuiStbttFont *)userData;
	if(font == fui_null || font->glyphs == fui_null || outGlyph == fui_null) {
		return(false);
	}
	uint32_t glyphIndex = 0;
	bool isBaked = fui__StbttFindTableIndex(font, codePoint, &glyphIndex);
	if(!isBaked) {
		return(false);
	}
	const fuiStbttGlyph *entry = &font->glyphs[glyphIndex];
	if(!entry->isKnown) {
		// Reported as missing rather than handed back as stb's .notdef box. A codepoint outside the baked
		// range comes back the same way, so one answer covers both and the caller sees no difference.
		return(false);
	}
	*outGlyph = entry->glyph;
	return(true);
}

/*
	Answers one kerning pair.

	This is called once per CHARACTER of every string the interface measures or draws, which for a table
	of a few hundred visible cells is tens of thousands of calls a frame. Asking the font each time is
	what that used to do, and stbtt_GetCodepointKernAdvance is not a lookup: it walks the character map
	twice to turn the two codepoints into glyph indices and then binary searches the kerning table. It
	measured at over eighty percent of the whole frame.

	So the baked codepoints get a real table, one entry per PAIR, filled once at bake time. A range of
	printable ASCII is 95 by 95, which is thirty six kilobytes and one indexed read per call. Ranges too
	large to table that way fall through to the old path, which is still correct, just slow.
*/
static float fui__StbttGetKerning(void *userData, uint32_t leftCodePoint, uint32_t rightCodePoint) {
	fuiStbttFont *font = (fuiStbttFont *)userData;
	if(font == fui_null || font->bakedPixelHeight <= 0.0f) {
		return(0.0f);
	}

	uint32_t leftIndex = 0;
	uint32_t rightIndex = 0;
	bool leftIsBaked = fui__StbttFindTableIndex(font, leftCodePoint, &leftIndex);
	bool rightIsBaked = fui__StbttFindTableIndex(font, rightCodePoint, &rightIndex);
	if(font->kerningPairs != fui_null && leftIsBaked && rightIsBaked) {
		size_t pairIndex = (size_t)leftIndex * (size_t)font->codePointCount + (size_t)rightIndex;
		return(font->kerningPairs[pairIndex]);
	}

	// Two glyphs out of two different fonts have no kerning to ask either font for.
	bool leftIsFromFallback = leftIsBaked && font->glyphs[leftIndex].isFromFallback;
	bool rightIsFromFallback = rightIsBaked && font->glyphs[rightIndex].isFromFallback;
	if(leftIsFromFallback != rightIsFromFallback) {
		return(0.0f);
	}
	void *pairFontInfo = leftIsFromFallback ? font->fallbackFontInfo : font->fontInfo;
	float pairRawToPixels = leftIsFromFallback ? font->fallbackRawToPixels : font->rawToPixels;
	if(pairFontInfo == fui_null) {
		return(0.0f);
	}
	stbtt_fontinfo *fontInfo = (stbtt_fontinfo *)pairFontInfo;
	int rawKerning = stbtt_GetCodepointKernAdvance(fontInfo, (int)leftCodePoint, (int)rightCodePoint);
	if(rawKerning == 0) {
		return(0.0f);
	}
	float kerningInPixels = (float)rawKerning * pairRawToPixels;
	float result = kerningInPixels / font->bakedPixelHeight;
	return(result);
}

//! Everything a bake allocates, so ONE place frees it whichever step went wrong
typedef struct fui__StbttBakeMemory {
	//! The font, handed to the baked font on success
	stbtt_fontinfo *fontInfo;
	//! The fallback font, handed to the baked font on success
	stbtt_fontinfo *fallbackFontInfo;
	//! The atlas, handed to the baked font on success
	unsigned char *atlasPixels;
	//! The glyph table, handed to the baked font on success
	fuiStbttGlyph *glyphs;
	//! The copied ranges, handed to the baked font on success
	fuiStbttCodePointRange *bakedRanges;
	//! Where the packer put every character, only needed during the bake
	stbtt_packedchar *packedCharacters;
	//! What the packer is asked for, only needed during the bake
	stbtt_pack_range *packRanges;
	//! With a fallback: the codepoints in packing order, the font's own first
	int *packedCodePoints;
	//! With a fallback: which glyph table entry every packed character belongs to
	uint32_t *tableIndexOfPacked;
} fui__StbttBakeMemory;

static void fui__StbttReleaseBakeMemory(fui__StbttBakeMemory *memory) {
	FUI_STBTT_FREE(memory->tableIndexOfPacked);
	FUI_STBTT_FREE(memory->packedCodePoints);
	FUI_STBTT_FREE(memory->packRanges);
	FUI_STBTT_FREE(memory->packedCharacters);
	FUI_STBTT_FREE(memory->bakedRanges);
	FUI_STBTT_FREE(memory->glyphs);
	FUI_STBTT_FREE(memory->atlasPixels);
	FUI_STBTT_FREE(memory->fallbackFontInfo);
	FUI_STBTT_FREE(memory->fontInfo);
	FUI_STBTT_MEMSET(memory, 0, sizeof(*memory));
}

//! Reads the first font out of a TrueType file, or answers null when the bytes are no font
static stbtt_fontinfo *fui__StbttLoadFontInfo(const unsigned char *fontBytes) {
	stbtt_fontinfo *fontInfo = (stbtt_fontinfo *)FUI_STBTT_MALLOC(sizeof(stbtt_fontinfo));
	if(fontInfo == fui_null) {
		return(fui_null);
	}
	const int firstFontInTheFile = 0;
	int fontOffset = stbtt_GetFontOffsetForIndex(fontBytes, firstFontInTheFile);
	if(fontOffset < 0 || !stbtt_InitFont(fontInfo, fontBytes, fontOffset)) {
		FUI_STBTT_FREE(fontInfo);
		return(fui_null);
	}
	return(fontInfo);
}

//! Fills one glyph table entry from where the packer put its character
static void fui__StbttFillGlyph(fuiStbttGlyph *entry, const stbtt_packedchar *packedCharacters, const uint32_t packedIndex, const fuiStbttBakeSettings *resolved, const int indexInFont, const bool isFromFallback) {
	// The pen starts at the origin, so the quad comes back as the offset from the pen to the glyph's
	// top-left corner and the pen is left holding this glyph's advance.
	float penX = 0.0f;
	float penY = 0.0f;
	stbtt_aligned_quad quad;
	const int doNotAlignToInteger = 0;
	stbtt_GetPackedQuad(packedCharacters, (int)resolved->atlasWidth, (int)resolved->atlasHeight, (int)packedIndex, &penX, &penY, &quad, doNotAlignToInteger);

	entry->indexInFont = (int32_t)indexInFont;
	entry->isKnown = (indexInFont != FUI__STBTT_MISSING_GLYPH_INDEX);
	entry->isFromFallback = isFromFallback;
	entry->glyph.offset = fuiV2(quad.x0 / resolved->pixelHeight, quad.y0 / resolved->pixelHeight);
	entry->glyph.size = fuiV2((quad.x1 - quad.x0) / resolved->pixelHeight, (quad.y1 - quad.y0) / resolved->pixelHeight);
	entry->glyph.uvMin = fuiV2(quad.s0, quad.t0);
	entry->glyph.uvMax = fuiV2(quad.s1, quad.t1);
	entry->glyph.advance = penX / resolved->pixelHeight;
}

//! Answers whether every glyph of the font itself is equally wide, and how wide, which is a monospaced font
static bool fui__StbttFindMonospaceAdvance(const fuiStbttGlyph *glyphs, const uint32_t glyphCount, float *outAdvance) {
	float sharedAdvance = 0.0f;
	bool hasAdvance = false;
	for(uint32_t glyphIndex = 0; glyphIndex < glyphCount; ++glyphIndex) {
		const fuiStbttGlyph *entry = &glyphs[glyphIndex];
		bool isOwnGlyph = entry->isKnown && !entry->isFromFallback;
		if(!isOwnGlyph || entry->glyph.advance <= 0.0f) {
			continue;
		}
		if(!hasAdvance) {
			sharedAdvance = entry->glyph.advance;
			hasAdvance = true;
			continue;
		}
		float difference = entry->glyph.advance - sharedAdvance;
		if(difference > FUI__STBTT_SAME_ADVANCE_TOLERANCE || difference < -FUI__STBTT_SAME_ADVANCE_TOLERANCE) {
			return(false);
		}
	}
	*outAdvance = sharedAdvance;
	return(hasAdvance);
}

fui_api bool fuiStbttFontBake(fuiStbttFont *font, const void *ttfData, const fuiStbttBakeSettings *settings) {
	FUI_STBTT_ASSERT(font != fui_null && ttfData != fui_null);
	if(font == fui_null || ttfData == fui_null) {
		return(false);
	}

	// Cleared BEFORE anything can go wrong, so every way out of this function leaves a font that is safe to
	// hand to fuiStbttFontRelease. An error path a caller has to remember not to unwind is a trap.
	FUI_STBTT_MEMSET(font, 0, sizeof(*font));

	fuiStbttBakeSettings resolved = (settings != fui_null) ? *settings : fuiStbttDefaultBakeSettings();

	// Without ranges the one range of the settings is baked, so both ways go down the same path.
	fuiStbttCodePointRange singleRange;
	singleRange.firstCodePoint = resolved.firstCodePoint;
	singleRange.codePointCount = resolved.codePointCount;
	bool hasRanges = (resolved.ranges != fui_null) && (resolved.rangeCount > 0);
	const fuiStbttCodePointRange *requestedRanges = hasRanges ? resolved.ranges : &singleRange;
	const uint32_t singleRangeCount = 1;
	uint32_t rangeCount = hasRanges ? resolved.rangeCount : singleRangeCount;

	uint32_t totalCodePointCount = 0;
	bool everyRangeHasCodePoints = true;
	for(uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
		uint32_t rangeCodePointCount = requestedRanges[rangeIndex].codePointCount;
		if(rangeCodePointCount == 0) {
			everyRangeHasCodePoints = false;
		}
		totalCodePointCount += rangeCodePointCount;
	}
	bool settingsAreUsable = (resolved.pixelHeight > 0.0f) && everyRangeHasCodePoints && (resolved.atlasWidth > 0) && (resolved.atlasHeight > 0);
	if(!settingsAreUsable) {
		return(false);
	}

	fui__StbttBakeMemory memory;
	FUI_STBTT_MEMSET(&memory, 0, sizeof(memory));

	const unsigned char *fontBytes = (const unsigned char *)ttfData;
	memory.fontInfo = fui__StbttLoadFontInfo(fontBytes);
	if(memory.fontInfo == fui_null) {
		fui__StbttReleaseBakeMemory(&memory);
		return(false);
	}
	const unsigned char *fallbackBytes = (const unsigned char *)resolved.fallbackTtfData;
	bool hasFallback = (fallbackBytes != fui_null);
	if(hasFallback) {
		memory.fallbackFontInfo = fui__StbttLoadFontInfo(fallbackBytes);
		if(memory.fallbackFontInfo == fui_null) {
			fui__StbttReleaseBakeMemory(&memory);
			return(false);
		}
	}

	// With a fallback the codepoints are packed out of two fonts, one stbtt_pack_range each.
	uint32_t packRangeCount = hasFallback ? FUI__STBTT_FONT_AND_FALLBACK_COUNT : rangeCount;
	size_t atlasByteCount = (size_t)resolved.atlasWidth * (size_t)resolved.atlasHeight;
	size_t glyphsByteCount = (size_t)totalCodePointCount * sizeof(fuiStbttGlyph);
	size_t packRangesByteCount = (size_t)packRangeCount * sizeof(stbtt_pack_range);
	memory.atlasPixels = (unsigned char *)FUI_STBTT_MALLOC(atlasByteCount);
	memory.glyphs = (fuiStbttGlyph *)FUI_STBTT_MALLOC(glyphsByteCount);
	memory.packedCharacters = (stbtt_packedchar *)FUI_STBTT_MALLOC((size_t)totalCodePointCount * sizeof(stbtt_packedchar));
	memory.bakedRanges = (fuiStbttCodePointRange *)FUI_STBTT_MALLOC((size_t)rangeCount * sizeof(fuiStbttCodePointRange));
	memory.packRanges = (stbtt_pack_range *)FUI_STBTT_MALLOC(packRangesByteCount);
	bool hasEverything = (memory.atlasPixels != fui_null) && (memory.glyphs != fui_null) && (memory.packedCharacters != fui_null) && (memory.bakedRanges != fui_null) && (memory.packRanges != fui_null);
	if(hasFallback) {
		memory.packedCodePoints = (int *)FUI_STBTT_MALLOC((size_t)totalCodePointCount * sizeof(int));
		memory.tableIndexOfPacked = (uint32_t *)FUI_STBTT_MALLOC((size_t)totalCodePointCount * sizeof(uint32_t));
		hasEverything = hasEverything && (memory.packedCodePoints != fui_null) && (memory.tableIndexOfPacked != fui_null);
	}
	if(!hasEverything) {
		fui__StbttReleaseBakeMemory(&memory);
		return(false);
	}
	FUI_STBTT_MEMSET(memory.atlasPixels, 0, atlasByteCount);
	FUI_STBTT_MEMSET(memory.glyphs, 0, glyphsByteCount);
	FUI_STBTT_MEMSET(memory.packRanges, 0, packRangesByteCount);
	for(uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
		memory.bakedRanges[rangeIndex] = requestedRanges[rangeIndex];
	}

	// Oversampling stays at one by one on purpose. It sharpens small text by packing the glyph at a higher
	// resolution, but only a sampler that knows it was done gets that back - and a backend handed a plain
	// atlas and a uv rectangle does not know. A reference implementation must not need a secret.
	const int noOversampling = 1;
	const int noPaddingBetweenGlyphs = 1;
	const int firstFontInTheFile = 0;
	stbtt_pack_context packContext;
	if(!stbtt_PackBegin(&packContext, memory.atlasPixels, (int)resolved.atlasWidth, (int)resolved.atlasHeight, 0, noPaddingBetweenGlyphs, fui_null)) {
		fui__StbttReleaseBakeMemory(&memory);
		return(false);
	}
	stbtt_PackSetOversampling(&packContext, (unsigned int)noOversampling, (unsigned int)noOversampling);

	bool packedEverything = true;
	uint32_t ownPackedCount = 0;
	uint32_t fallbackPackedCount = 0;
	if(!hasFallback) {
		// Every range packs into its own stretch of ONE packed character array, so a glyph table entry and
		// its packed character share an index whichever range they came from.
		uint32_t rangeStart = 0;
		for(uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
			const fuiStbttCodePointRange *bakedRange = &memory.bakedRanges[rangeIndex];
			stbtt_pack_range *packRange = &memory.packRanges[rangeIndex];
			packRange->font_size = resolved.pixelHeight;
			packRange->first_unicode_codepoint_in_range = (int)bakedRange->firstCodePoint;
			packRange->array_of_unicode_codepoints = fui_null;
			packRange->num_chars = (int)bakedRange->codePointCount;
			packRange->chardata_for_range = &memory.packedCharacters[rangeStart];
			rangeStart += bakedRange->codePointCount;
		}
		int packedEveryRange = stbtt_PackFontRanges(&packContext, fontBytes, firstFontInTheFile, memory.packRanges, (int)rangeCount);
		packedEverything = (packedEveryRange != 0);
	} else {
		// The font's own codepoints first, then what only the fallback has. A codepoint neither font has is
		// not packed at all and stays a table entry that answers missing.
		uint32_t packedCount = 0;
		for(uint32_t fontIndex = 0; fontIndex < FUI__STBTT_FONT_AND_FALLBACK_COUNT; ++fontIndex) {
			bool fromFallback = (fontIndex == FUI__STBTT_FALLBACK_FONT_INDEX);
			uint32_t tableIndex = 0;
			for(uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
				const fuiStbttCodePointRange *bakedRange = &memory.bakedRanges[rangeIndex];
				for(uint32_t indexInRange = 0; indexInRange < bakedRange->codePointCount; ++indexInRange, ++tableIndex) {
					int codePoint = (int)(bakedRange->firstCodePoint + indexInRange);
					int ownGlyph = stbtt_FindGlyphIndex(memory.fontInfo, codePoint);
					bool fontHasIt = (ownGlyph != FUI__STBTT_MISSING_GLYPH_INDEX);
					bool belongsHere = fontHasIt;
					if(fromFallback) {
						int fallbackGlyph = stbtt_FindGlyphIndex(memory.fallbackFontInfo, codePoint);
						belongsHere = !fontHasIt && (fallbackGlyph != FUI__STBTT_MISSING_GLYPH_INDEX);
					}
					if(belongsHere) {
						memory.packedCodePoints[packedCount] = codePoint;
						memory.tableIndexOfPacked[packedCount] = tableIndex;
						packedCount += 1;
					}
				}
			}
			if(!fromFallback) {
				ownPackedCount = packedCount;
			}
		}
		fallbackPackedCount = packedCount - ownPackedCount;

		const unsigned char *packedFontBytes[FUI__STBTT_FONT_AND_FALLBACK_COUNT] = { fontBytes, fallbackBytes };
		uint32_t packedCounts[FUI__STBTT_FONT_AND_FALLBACK_COUNT] = { ownPackedCount, fallbackPackedCount };
		uint32_t packedStarts[FUI__STBTT_FONT_AND_FALLBACK_COUNT] = { 0, ownPackedCount };
		for(uint32_t fontIndex = 0; fontIndex < FUI__STBTT_FONT_AND_FALLBACK_COUNT; ++fontIndex) {
			if(packedCounts[fontIndex] == 0) {
				continue;
			}
			stbtt_pack_range *packRange = &memory.packRanges[fontIndex];
			packRange->font_size = resolved.pixelHeight;
			packRange->first_unicode_codepoint_in_range = 0;
			packRange->array_of_unicode_codepoints = &memory.packedCodePoints[packedStarts[fontIndex]];
			packRange->num_chars = (int)packedCounts[fontIndex];
			packRange->chardata_for_range = &memory.packedCharacters[packedStarts[fontIndex]];
			const int oneRange = 1;
			int packedThisFont = stbtt_PackFontRanges(&packContext, packedFontBytes[fontIndex], firstFontInTheFile, packRange, oneRange);
			if(!packedThisFont) {
				packedEverything = false;
			}
		}
	}
	stbtt_PackEnd(&packContext);
	if(!packedEverything) {
		fui__StbttReleaseBakeMemory(&memory);
		return(false);
	}

	// stbtt_ScaleForPixelHeight is what PackFontRange used, and it maps ascent minus descent onto exactly
	// the pixel height asked for. Dividing by that height again is what puts everything into font units
	// where the nominal size is 1.0, which is the convention fuiFont is defined in.
	float scaleToPixels = stbtt_ScaleForPixelHeight(memory.fontInfo, resolved.pixelHeight);
	float fallbackScaleToPixels = hasFallback ? stbtt_ScaleForPixelHeight(memory.fallbackFontInfo, resolved.pixelHeight) : 0.0f;
	int rawAscent = 0;
	int rawDescent = 0;
	int rawLineGap = 0;
	stbtt_GetFontVMetrics(memory.fontInfo, &rawAscent, &rawDescent, &rawLineGap);
	float rawToFontUnits = scaleToPixels / resolved.pixelHeight;

	fuiStbttGlyph *glyphs = memory.glyphs;
	if(!hasFallback) {
		uint32_t glyphIndex = 0;
		for(uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
			const fuiStbttCodePointRange *bakedRange = &memory.bakedRanges[rangeIndex];
			for(uint32_t indexInRange = 0; indexInRange < bakedRange->codePointCount; ++indexInRange, ++glyphIndex) {
				int codePoint = (int)(bakedRange->firstCodePoint + indexInRange);
				int indexInFont = stbtt_FindGlyphIndex(memory.fontInfo, codePoint);
				const bool fromTheFontItself = false;
				fui__StbttFillGlyph(&glyphs[glyphIndex], memory.packedCharacters, glyphIndex, &resolved, indexInFont, fromTheFontItself);
			}
		}
	} else {
		uint32_t packedCount = ownPackedCount + fallbackPackedCount;
		for(uint32_t packedIndex = 0; packedIndex < packedCount; ++packedIndex) {
			bool isFromFallback = (packedIndex >= ownPackedCount);
			stbtt_fontinfo *packedFontInfo = isFromFallback ? memory.fallbackFontInfo : memory.fontInfo;
			int indexInFont = stbtt_FindGlyphIndex(packedFontInfo, memory.packedCodePoints[packedIndex]);
			uint32_t tableIndex = memory.tableIndexOfPacked[packedIndex];
			fui__StbttFillGlyph(&glyphs[tableIndex], memory.packedCharacters, packedIndex, &resolved, indexInFont, isFromFallback);
		}

		// A monospaced font keeps its grid: the fallback's glyphs take its one width, stretched sideways to fill it.
		float monospaceAdvance = 0.0f;
		bool isMonospaced = fui__StbttFindMonospaceAdvance(glyphs, totalCodePointCount, &monospaceAdvance);
		if(isMonospaced) {
			for(uint32_t glyphIndex = 0; glyphIndex < totalCodePointCount; ++glyphIndex) {
				fuiStbttGlyph *entry = &glyphs[glyphIndex];
				bool isFallbackGlyph = entry->isKnown && entry->isFromFallback;
				if(!isFallbackGlyph || entry->glyph.advance <= 0.0f) {
					continue;
				}
				float stretch = monospaceAdvance / entry->glyph.advance;
				entry->glyph.offset.x *= stretch;
				entry->glyph.size.x *= stretch;
				entry->glyph.advance = monospaceAdvance;
			}
		}
	}

	/*
		The kerning table.

		Every pair of baked codepoints, resolved once, so the callback that runs per character of every
		string is an array read. The glyph indices were resolved in the loop above, so this asks the font
		by GLYPH and never touches the character map again.

		Ranges too large to table are left alone: the callback falls back to reading the font per pair,
		which is what this used to do for everything.
	*/
	float *kerningPairs = fui_null;
	bool hasAnyKerning = false;
	if(totalCodePointCount <= FUI__STBTT_MAX_KERNED_CODEPOINTS) {
		size_t pairCount = (size_t)totalCodePointCount * (size_t)totalCodePointCount;
		kerningPairs = (float *)FUI_STBTT_MALLOC(pairCount * sizeof(float));
		if(kerningPairs != fui_null) {
			for(uint32_t leftIndex = 0; leftIndex < totalCodePointCount; ++leftIndex) {
				int leftGlyph = (int)glyphs[leftIndex].indexInFont;
				bool leftIsFromFallback = glyphs[leftIndex].isFromFallback;
				size_t rowBase = (size_t)leftIndex * (size_t)totalCodePointCount;
				for(uint32_t rightIndex = 0; rightIndex < totalCodePointCount; ++rightIndex) {
					int rightGlyph = (int)glyphs[rightIndex].indexInFont;
					bool isTheSameFont = (glyphs[rightIndex].isFromFallback == leftIsFromFallback);
					int rawKerning = 0;
					// A pair the font has no glyph for on either side cannot kern, and asking would walk
					// the kerning table for an answer that is always zero. Two fonts have no kerning between them.
					if(leftGlyph != FUI__STBTT_MISSING_GLYPH_INDEX && rightGlyph != FUI__STBTT_MISSING_GLYPH_INDEX && isTheSameFont) {
						const stbtt_fontinfo *pairFontInfo = leftIsFromFallback ? memory.fallbackFontInfo : memory.fontInfo;
						rawKerning = stbtt_GetGlyphKernAdvance(pairFontInfo, leftGlyph, rightGlyph);
					}
					float kerningInFontUnits = 0.0f;
					if(rawKerning != 0) {
						float pairScaleToPixels = leftIsFromFallback ? fallbackScaleToPixels : scaleToPixels;
						float kerningInPixels = (float)rawKerning * pairScaleToPixels;
						kerningInFontUnits = kerningInPixels / resolved.pixelHeight;
						hasAnyKerning = true;
					}
					kerningPairs[rowBase + rightIndex] = kerningInFontUnits;
				}
			}
		}
	} else {
		// Nothing is known about pairs that were not tabled, so the callback has to stay wired up.
		hasAnyKerning = true;
	}

	// The space is asked for by name rather than looked up per character, because it is what a codepoint
	// with no glyph falls back to and that lookup has already failed by then.
	int rawSpaceAdvance = 0;
	int rawSpaceLeftSideBearing = 0;
	stbtt_GetCodepointHMetrics(memory.fontInfo, (int)' ', &rawSpaceAdvance, &rawSpaceLeftSideBearing);

	font->atlasPixels = memory.atlasPixels;
	font->atlasWidth = resolved.atlasWidth;
	font->atlasHeight = resolved.atlasHeight;
	font->glyphs = memory.glyphs;
	font->firstCodePoint = memory.bakedRanges[0].firstCodePoint;
	font->codePointCount = totalCodePointCount;
	font->ranges = memory.bakedRanges;
	font->rangeCount = rangeCount;
	font->kerningPairs = kerningPairs;
	font->hasAnyKerning = hasAnyKerning;
	font->fontInfo = memory.fontInfo;
	font->ttfData = fontBytes;
	font->bakedPixelHeight = resolved.pixelHeight;
	font->rawToPixels = scaleToPixels;
	font->fallbackFontInfo = memory.fallbackFontInfo;
	font->fallbackTtfData = fallbackBytes;
	font->fallbackRawToPixels = fallbackScaleToPixels;

	// A descent points DOWN from the baseline and TrueType writes it as a negative number, while final_ui.h
	// wants both halves of the line as positive distances.
	font->metrics.ascent = (float)rawAscent * rawToFontUnits;
	font->metrics.descent = (float)(-rawDescent) * rawToFontUnits;
	font->metrics.lineHeight = (float)(rawAscent - rawDescent + rawLineGap) * rawToFontUnits;
	font->metrics.spaceAdvance = (float)rawSpaceAdvance * rawToFontUnits;

	// What the font holds now is no longer the bake's to free, everything else is.
	memory.atlasPixels = fui_null;
	memory.glyphs = fui_null;
	memory.bakedRanges = fui_null;
	memory.fontInfo = fui_null;
	memory.fallbackFontInfo = fui_null;
	fui__StbttReleaseBakeMemory(&memory);
	return(true);
}

fui_api void fuiStbttFontRelease(fuiStbttFont *font) {
	FUI_STBTT_ASSERT(font != fui_null);
	if(font == fui_null) {
		return;
	}
	FUI_STBTT_FREE(font->glyphs);
	FUI_STBTT_FREE(font->ranges);
	FUI_STBTT_FREE(font->kerningPairs);
	FUI_STBTT_FREE(font->atlasPixels);
	FUI_STBTT_FREE(font->fontInfo);
	FUI_STBTT_FREE(font->fallbackFontInfo);
	FUI_STBTT_MEMSET(font, 0, sizeof(*font));
}

fui_api fuiFont fuiStbttFontToFuiFont(fuiStbttFont *font, const fuiTextureId atlasTexture) {
	fuiFont result = fuiZeroFont();
	FUI_STBTT_ASSERT(font != fui_null);
	if(font == fui_null) {
		return(result);
	}
	result.getGlyph = fui__StbttGetGlyph;
	// A font whose every baked pair kerns to zero is handed back with NO kerning callback at all, which
	// is one indirect call per character that never happens. Plenty of faces are like this.
	result.getKerning = font->hasAnyKerning ? fui__StbttGetKerning : fui_null;
	// No measureText fast path: summing the advances final_ui.h already asks for cannot disagree with
	// itself, and a second measurement path is one more place for a caret to land on the wrong character.
	result.measureText = fui_null;
	result.metrics = font->metrics;
	result.atlasTexture = atlasTexture;
	result.atlasSize = fuiV2((float)font->atlasWidth, (float)font->atlasHeight);
	result.userData = font;
	return(result);
}

#ifdef __cplusplus
}
#endif

#endif // FUI_STBTT_IMPLEMENTATION
