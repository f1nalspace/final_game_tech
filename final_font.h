/***
final_font.h

-------------------------------------------------------------------------------
	About
-------------------------------------------------------------------------------

An open source single-header-library bitmap font atlas generator and text layouter.

This library is designed to load TTF/TTC fonts and create font atlases from them,
for rendering text in custom rendering engines.

-------------------------------------------------------------------------------
	Features
-------------------------------------------------------------------------------

- Full unicode code space (U+0000 to U+10FFFF, all 17 planes)
- UTF-8 and UTF-32 text input, malformed UTF-8 shows up as U+FFFD instead of being dropped
- Any number of code point ranges (pages) from any number of fonts in one atlas
- Font fallback: a code point the first font lacks is taken from the next page that has it,
  further fonts are scaled to the em size of the first font, so mixed scripts match in size
- Any number of alpha bitmaps per atlas, glyphs flow into the next bitmap when one is full
- Finished bitmaps shrink to the smallest power of two height their glyphs need
- Kerning per font, also across pages of the same font
- Multiple lines, Y-down or cartesian coordinates

-------------------------------------------------------------------------------
	Limitations
-------------------------------------------------------------------------------

- Kerning pairs are read straight out of the GPOS and kern tables, the same pairs stb_truetype finds:
  x advance pair adjustments (GPOS lookup types 2 and 9) and the first kern subtable for pairs without a GPOS value.
- The kerning table of a font is dense, (kerning glyphs + 1)^2 floats,
  so only enable kerning for ranges that need it (latin, greek, cyrillic), not for CJK.
  At most FNT_MAX_KERNING_GLYPH_COUNT glyphs per font take part in kerning.
- No shaping: no ligatures, no right-to-left, no combining of marks.
- Color fonts (emoji in CBDT/SBIX/COLR) are not supported, stb_truetype renders outlines only.

-------------------------------------------------------------------------------
	Dependencies
-------------------------------------------------------------------------------

- C99 compliant or C++ compiler

- stb_truetype.h and stb_image_write.h, included as <stb/stb_truetype.h> and <stb/stb_image_write.h>.
  Both are compiled static into the translation unit of the implementation.

-------------------------------------------------------------------------------
	Getting started
-------------------------------------------------------------------------------

- Drop this file into your main C/C++ project and include it in one place you do the rendering.
- Define FNT_IMPLEMENTATION before including this header file in that translation unit.

- Create an atlas and add your fonts to it.
  The font data is not copied and must stay valid as long as code points are added.

@code{.c}
fntFontAtlas atlas;
fntInitFontAtlas(&atlas);

fntFontData fontData = {0};
fontData.data = fontFileBytes;
fontData.size = fontFileSize;
fontData.name = "Arial"; // Any name, used to find the font again
fontData.index = 0; // Font index inside a TTC collection

uint32_t fontIndex = fntAddFont(&atlas, &fontData, fntCreateFontSize(32.0f));
@endcode

- Add code point ranges with a font context, it packs the glyphs into bitmaps of the given size.

@code{.c}
fntFontContext *context = fntCreateFontContext(1024);
fntAddCodePoints(context, &atlas, fontIndex, 0x20, 0x7E, fntCodePointFlags_Kerning); // ASCII
fntAddCodePoints(context, &atlas, fontIndex, 0xA0, 0xFF, fntCodePointFlags_Kerning); // Latin-1
fntAddCodePoints(context, &atlas, japaneseFontIndex, 0x3040, 0x30FF, fntCodePointFlags_None); // Hiragana + Katakana
fntReleaseFontContext(context);
@endcode

- Upload atlas.bitmaps[0..bitmapCount-1] as one-channel textures, the last one is mostly less high (a power of two).

- Compute quads for UTF-8 text and render them, each quad names its bitmap.

@code{.c}
fntFontQuad quads[256];
fntTextLayout layout;
size_t textLength = strlen(text);
if (fntComputeQuadsFromUTF8(&atlas, text, textLength, 24.0f, fntComputeQuadsFlags_None, 256, quads, &layout)) {
	for (uint32_t i = 0; i < layout.quadCount; ++i) {
		DrawQuad(textures[quads[i].bitmapIndex], quads[i].coords, quads[i].uv);
	}
}
@endcode

- Release everything with fntFreeFontAtlas(), after the font context was released.

-------------------------------------------------------------------------------
	License
-------------------------------------------------------------------------------

Final Font is released under the following license:

MIT License

Copyright (c) 2022-2026 Torsten Spaete

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
***/

/*!
	\file final_font.h
	\version v0.5.1 alpha
	\author Torsten Spaete
	\brief Final Font (FNT) - A open source C99 single header file bitmap font atlas creator library.
*/

// ****************************************************************************
//
// > Changelog
//
// ****************************************************************************

/*!
	\page page_changelog Changelog
	\tableofcontents

	# v0.5.1 alpha:
	- New: Finished bitmaps shrink to the smallest power of two height their glyphs need
	- Changed: Kerning pairs are read straight out of the GPOS and kern tables

	# v0.5.0 alpha:
	- New: Full unicode code space, fntCodePoint is 32-bit
	- New: Two-level code point lookup instead of a flat BMP table
	- New: Font fallback, code points a font lacks are left for later pages
	- New: Fonts after the first are scaled to its em size
	- New: Glyphs of a page flow over into further bitmaps, sorted by height
	- New: Kerning per font with fntCodePointFlags_Kerning, also across pages
	- New: Line breaks, tabs and U+FFFD for malformed UTF-8 and missing glyphs
	- New: fntComputeQuadsFromCodePoints(), fntDecodeUTF8(), fntFindGlyph(), fntGetKerning(), fntSetFontContextOversampling()
	- New: fntTextLayout with quad count, ink bounds, line count and logical size
	- Changed: Text functions take an explicit UTF-8 length
	- Changed: Glyph values are normalized to the font size
	- Changed: Layout origin is the top-left of the first line box, fntComputeQuadsFlags_OriginBaseline for the baseline
	- Removed: Whitespace table per font, fntComputeQuadConfig
	- Removed: The codePoint patch of stb_truetype.h
	- Fixed: Bitmap pixels were never freed

	# v0.1.0 alpha:
	- Initial version
*/

// ****************************************************************************
//
// > TODO
//
// ****************************************************************************

/*!
	\page page_todo Todo
	\tableofcontents

	- Custom allocator support
*/


// ****************************************************************************
//
// > Header
//
// ****************************************************************************
#ifndef FNT_INCLUDE_H
#define FNT_INCLUDE_H

//
// Includes
//
#include <stddef.h> // size_t
#include <stdint.h> // uint32_t
#include <stdbool.h> // bool

#if defined(FNT_AS_PRIVATE)
	//! API functions exported as static
#	define fnt_api static
#else
	//! API functions exported as extern
#	define fnt_api extern
#endif

// Malloc
#if !defined(FNT_MALLOC)
#	include <stdlib.h>
#	define FNT_MALLOC(size) malloc(size)
#	define FNT_REALLOC(block, size) realloc(block, size)
#	define FNT_FREE(block) free(block)
#else
#	if !defined(FNT_MALLOC) || !defined(FNT_REALLOC) || !defined(FNT_FREE)
#		error "Please implement all the required memory allocation macros: FNT_MALLOC, FNT_REALLOC, FNT_FREE"
#	endif
#endif

// Memset
#if !defined(FNT_MEMSET)
#	include <string.h>
#	define FNT_MEMSET(dst, value, size) memset(dst, value, size)
#	define FNT_MEMCOPY(dst, src, size) memcpy(dst, src, size)
#else
#	if !defined(FNT_MEMSET) || !defined(FNT_MEMCOPY)
#		error "Please implement all the required memory macros: FNT_MEMSET, FNT_MEMCOPY"
#	endif
#endif

// Assert
#if !defined(FNT_ASSERT)
#	include <assert.h>
#	define FNT_ASSERT(exp) assert(exp)
#endif

// File I/O
#if !defined(FNT_FILE_HANDLE)
#	include <stdio.h>
#	define FNT_FILE_HANDLE FILE *
#	define FNT_CREATE_BINARY_FILE(filePath, fileHandle) fopen(filePath, "wb")
#	define FNT_WRITE_TO_FILE(fileHandle, buffer, size) fwrite(buffer, size, 1, fileHandle)
#	define FNT_CLOSE_FILE(fileHandle) fclose(fileHandle)
#else
#	if !defined(FNT_FILE_HANDLE) || !defined(FNT_CREATE_BINARY_FILE) || !defined(FNT_WRITE_TO_FILE) || !defined(FNT_CLOSE_FILE)
#		error "Please implement all the required File/IO macros: FNT_FILE_HANDLE, FNT_CREATE_BINARY_FILE, FNT_WRITE_TO_FILE, FNT_CLOSE_FILE"
#	endif
#endif

//! The highest unicode code point, see https://www.unicode.org/glossary/#code_point
#define FNT_MAX_CODEPOINT 0x10FFFFu

//! The code point that stands in for malformed UTF-8 and missing glyphs
#define FNT_REPLACEMENT_CODEPOINT 0xFFFDu

//! Code points per lookup block, 256 code points share one block of glyph numbers
#define FNT_CODEPOINT_BLOCK_SIZE 256

//! Maximum number of glyphs per font that take part in kerning, the kerning table of a font holds this squared at most
#if !defined(FNT_MAX_KERNING_GLYPH_COUNT)
#	define FNT_MAX_KERNING_GLYPH_COUNT 2048
#endif

//! A tab advances by this many spaces
#if !defined(FNT_TAB_SPACE_COUNT)
#	define FNT_TAB_SPACE_COUNT 4
#endif

#define FNT_ARRAYCOUNT(arr) (sizeof(arr) / sizeof((arr)[0]))

// API
#ifdef __cplusplus
extern "C" {
#endif

	//! A unicode code point in range of U+0000 to U+10FFFF
	typedef uint32_t fntCodePoint;

	typedef struct fntFontData {
		//! The raw font file data, must stay valid as long as code points are added
		const uint8_t *data;
		//! The name of the font
		const char *name;
		//! The number of bytes
		size_t size;
		//! The font index
		uint32_t index;
	} fntFontData;

	typedef enum fntBitmapFormat {
		//! 8-bit alpha only
		fntFontBitmapFormat_Alpha8 = 0,
	} fntBitmapFormat;

	typedef struct fntBitmap {
		//! The pixels from top-to-bottom
		const uint8_t *pixels;
		//! The format
		fntBitmapFormat format;
		//! The width in pixels
		uint16_t width;
		//! The height in pixels, a finished bitmap is cut down to the smallest power of two its glyphs need
		uint16_t height;
	} fntBitmap;

	typedef struct fntBitmapRect {
		//! The left-position in the bitmap
		uint16_t x;
		//! The top-position in the bitmap
		uint16_t y;
		//! The width in the bitmap
		uint16_t width;
		//! The height in the bitmap
		uint16_t height;
	} fntBitmapRect;

	typedef struct fntFontSize {
		//! The font size in pixels
		float value;
		//! The inverse font size in pixels, to scale dimensions into range of 0.0 to 1.0
		float inverse;
	} fntFontSize;

	typedef union fntVec2 {
		struct {
			//! The X component of the vector
			float x;
			//! The Y component of the vector
			float y;
		};
		struct {
			//! The width component
			float w;
			//! The height component
			float h;
		};
		struct {
			//! The U texcoord component
			float u;
			//! The V texcoord component
			float v;
		};
		float m[2];
	} fntVec2;

	typedef struct fntBounds {
		//! The left edge
		float left;
		//! The right edge
		float right;
		//! The top edge (the larger Y in cartesian coordinates)
		float top;
		//! The bottom edge
		float bottom;
	} fntBounds;

	typedef enum fntGlyphFlags {
		fntGlyphFlags_None = 0,
		//! The glyph has no pixels (space and friends), it advances the pen but produces no quad
		fntGlyphFlags_Empty = 1 << 0,
		//! The code point is a unicode whitespace
		fntGlyphFlags_WhiteSpace = 1 << 1,
	} fntGlyphFlags;

	typedef struct fntFontGlyph {
		//! The UV coordinates of the top-left corner in the bitmap
		fntVec2 uvMin;
		//! The UV coordinates of the bottom-right corner in the bitmap
		fntVec2 uvMax;
		//! The offset from the pen position on the baseline to the top-left corner, Y-down, normalized to the font size
		fntVec2 offset;
		//! The size, normalized to the font size
		fntVec2 size;
		//! The horizontal advance to the next glyph, normalized to the font size
		float advance;
		//! The code point
		fntCodePoint codePoint;
		//! The rectangle in the bitmap in pixels
		fntBitmapRect bitmapRect;
		//! The glyph index inside the font file
		int32_t fontGlyphIndex;
		//! The index of the bitmap
		uint16_t bitmapIndex;
		//! The index of the font
		uint16_t fontIndex;
		//! Row and column in the kerning table of the font, zero when the glyph has no kerning pairs
		uint16_t kerningIndex;
		//! The glyph flags (fntGlyphFlags)
		uint16_t flags;
	} fntFontGlyph;

	typedef struct fntFontMetrics {
		//! The ascent from the baseline in pixels
		float ascent;
		//! The descent from the baseline in pixels, negative below the baseline
		float descent;
		//! The linegap in pixels
		float lineGap;
		//! The advance of the space in pixels
		float spaceAdvance;
	} fntFontMetrics;

	typedef struct fntKerningPair {
		//! The index of the left glyph in the atlas
		uint32_t leftGlyphIndex;
		//! The index of the right glyph in the atlas
		uint32_t rightGlyphIndex;
		//! The kerning value, normalized to the font size
		float value;
	} fntKerningPair;

	typedef struct fntFont {
		//! The name of the font
		char name[128];
		//! The font data
		fntFontData data;
		//! The font size
		fntFontSize size;
		//! The font metrics in pixels
		fntFontMetrics metrics;
		//! The scale from font units to pixels
		float rawToPixels;
		//! The font size handed to stb_truetype for packing, negative for an em size
		float packFontSize;
		//! The em size relative to ascent - descent
		float emPerHeight;
		//! The dense kerning table of (kerningGlyphCount + 1) x (kerningGlyphCount + 1) values, normalized to the font size, the row is the left glyph, row and column 0 stand for glyphs without kerning and are zero
		float *kerningValues;
		//! All kerning pairs with a value, the table is rebuilt from these when kerning ranges are added
		fntKerningPair *kerningPairs;
		//! The atlas glyph indices of all glyphs in kerning ranges of this font
		uint32_t *kerningCandidates;
		//! The number of glyphs in the kerning table
		uint32_t kerningGlyphCount;
		//! The number of kerning pairs
		uint32_t kerningPairCount;
		//! The capacity of kerning pairs
		uint32_t kerningPairCapacity;
		//! The number of kerning candidates
		uint32_t kerningCandidateCount;
		//! The capacity of kerning candidates
		uint32_t kerningCandidateCapacity;
	} fntFont;

	typedef enum fntCodePointFlags {
		fntCodePointFlags_None = 0,
		//! Read the kerning pairs of the range, against itself and all kerning ranges of the same font added before
		fntCodePointFlags_Kerning = 1 << 0,
	} fntCodePointFlags;

	typedef struct fntFontPage {
		//! The first code point of the range
		fntCodePoint firstCodePoint;
		//! The last code point of the range
		fntCodePoint lastCodePoint;
		//! The index of the first glyph in the atlas
		uint32_t firstGlyphIndex;
		//! The number of glyphs this range added, without the code points the font lacks or the atlas had already
		uint32_t glyphCount;
		//! The index of the font
		uint32_t fontIndex;
		//! The flags the range was added with (fntCodePointFlags)
		uint32_t flags;
	} fntFontPage;

	typedef struct fntCodePointBlock {
		//! One-based glyph indices for 256 code points, zero means no glyph
		uint32_t glyphNumbers[FNT_CODEPOINT_BLOCK_SIZE];
	} fntCodePointBlock;

	typedef struct fntFontAtlas {
		//! The fonts
		fntFont *fonts;
		//! The array of font pages, one per added code point range
		fntFontPage *pages;
		//! The array of alpha bitmaps
		fntBitmap *bitmaps;
		//! The array of glyphs of all pages
		fntFontGlyph *glyphs;
		//! The array of allocated code point blocks
		fntCodePointBlock *blocks;
		//! One-based block number per 256 code points of the unicode code space, zero means no glyphs in that block
		uint16_t *blockNumbers;
		//! The number of fonts
		uint32_t fontCount;
		//! The capacity of fonts
		uint32_t fontCapacity;
		//! The number of pages
		uint32_t pageCount;
		//! The capacity of pages
		uint32_t pageCapacity;
		//! The number of bitmaps
		uint32_t bitmapCount;
		//! The capacity of bitmaps
		uint32_t bitmapCapacity;
		//! The number of glyphs
		uint32_t glyphCount;
		//! The capacity of glyphs
		uint32_t glyphCapacity;
		//! The number of blocks
		uint32_t blockCount;
		//! The capacity of blocks
		uint32_t blockCapacity;
	} fntFontAtlas;

	//! Packs glyphs into bitmaps, one context per atlas
	typedef struct fntFontContext fntFontContext;
	fnt_api fntFontContext *fntCreateFontContext(const uint32_t bitmapSize);
	fnt_api void fntSetFontContextOversampling(fntFontContext *context, const uint32_t horizontal, const uint32_t vertical);
	//! Finishes the open bitmap, its height shrinks to the smallest power of two its glyphs need. Release the context before the bitmaps are uploaded and before the atlas is freed.
	fnt_api void fntReleaseFontContext(fntFontContext *context);

	fnt_api bool fntInitFontAtlas(fntFontAtlas *atlas);
	fnt_api void fntFreeFontAtlas(fntFontAtlas *atlas);

	//! Adds a font. The first font of an atlas defines the scale: its ascent - descent is the font size. Every further font is scaled to the em size of the first one.
	fnt_api uint32_t fntAddFont(fntFontAtlas *atlas, const fntFontData *data, const fntFontSize size);

	fnt_api uint32_t fntFontCount(const fntFontAtlas *atlas);

	fnt_api const fntFont *fntGetFont(const fntFontAtlas *atlas, const uint32_t index);

	fnt_api uint32_t fntGetFontIndex(const fntFontAtlas *atlas, const char *name, const fntFontSize size);

	fnt_api bool fntHasFont(const fntFontAtlas *atlas, const char *name, const fntFontSize size);

	fnt_api bool fntGetFontMetrics(const fntFontAtlas *atlas, const uint32_t fontIndex, const float charScale, fntFontMetrics *outMetrics);

	fnt_api bool fntAddCodePoints(fntFontContext *context, fntFontAtlas *atlas, const uint32_t fontIndex, const fntCodePoint firstCodePoint, const fntCodePoint lastCodePoint, const fntCodePointFlags flags);

	fnt_api const fntFontGlyph *fntFindGlyph(const fntFontAtlas *atlas, const fntCodePoint codePoint);

	//! The kerning between two glyphs, normalized to the font size, zero for glyphs of different fonts
	fnt_api float fntGetKerning(const fntFontAtlas *atlas, const fntFontGlyph *leftGlyph, const fntFontGlyph *rightGlyph);

	fnt_api bool fntSaveBitmapToFile(const fntBitmap *bitmap, const char *filePath);

	typedef struct fntFontQuad {
		//! The UV coordinates (top-left, bottom-right) in the bitmap
		fntVec2 uv[2];
		//! The output coordinates of the corners that match the UV coordinates (top-left, bottom-right)
		fntVec2 coords[2];
		//! The index of the bitmap
		uint32_t bitmapIndex;
		//! The code point
		fntCodePoint codePoint;
	} fntFontQuad;

	// Origin at the top-left of the first line box, Top-Down is default
	typedef enum fntComputeQuadsFlags {
		fntComputeQuadsFlags_None = 0,
		//! Y goes up, the lines go down into negative Y
		fntComputeQuadsFlags_Cartesian = 1 << 0,
		//! No kerning
		fntComputeQuadsFlags_WithoutKerning = 1 << 1,
		//! Glyphs advance by their width only
		fntComputeQuadsFlags_GlyphAdvancement = 1 << 2,
		//! The origin lies on the baseline of the first line instead of the top of its line box
		fntComputeQuadsFlags_OriginBaseline = 1 << 3,
	} fntComputeQuadsFlags;

	typedef struct fntTextLayout {
		//! The bounds of all quads, zero when there are none
		fntBounds bounds;
		//! The pen advance of the widest line
		float width;
		//! From the top of the first line box to the bottom of the last
		float height;
		//! The Y coordinate of the first baseline
		float baselineOffset;
		//! The number of lines
		uint32_t lineCount;
		//! The number of quads, also when they did not fit into the quad array
		uint32_t quadCount;
		//! The number of decoded code points
		uint32_t codePointCount;
	} fntTextLayout;

	typedef struct fntTextSize {
		//! The pen advance of the widest line
		float totalWidth;
		//! From the top of the first line box to the bottom of the last
		float totalHeight;
		//! The Y coordinate of the first baseline
		float baselineOffset;
		//! The number of lines
		uint32_t lineCount;
	} fntTextSize;

	fnt_api fntFontSize fntCreateFontSize(const float size);

	//! Decodes UTF-8 into code points, returns the number of code points, counts only when outCodePoints is NULL
	fnt_api size_t fntDecodeUTF8(const char *utf8, const size_t utf8Length, fntCodePoint *outCodePoints, const size_t maxCodePointCount);

	//! The maximum number of quads the text can produce, which is its number of code points
	fnt_api size_t fntGetQuadCountFromUTF8(const char *utf8, const size_t utf8Length);

	//! Computes the quads of UTF-8 text, returns false when the arguments are invalid or the quads did not fit, outQuads may be NULL to measure only
	fnt_api bool fntComputeQuadsFromUTF8(const fntFontAtlas *atlas, const char *utf8, const size_t utf8Length, const float charScale, const fntComputeQuadsFlags flags, const size_t maxQuadCount, fntFontQuad *outQuads, fntTextLayout *outLayout);

	//! Computes the quads of UTF-32 text, same as fntComputeQuadsFromUTF8()
	fnt_api bool fntComputeQuadsFromCodePoints(const fntFontAtlas *atlas, const fntCodePoint *codePoints, const size_t codePointCount, const float charScale, const fntComputeQuadsFlags flags, const size_t maxQuadCount, fntFontQuad *outQuads, fntTextLayout *outLayout);

	//! Measures UTF-8 text by its pen advance, without computing any quads
	fnt_api fntTextSize fntComputeTextSizeFromUTF8(const fntFontAtlas *atlas, const char *utf8, const size_t utf8Length, const float charScale, const fntComputeQuadsFlags flags);

#ifdef __cplusplus
}
#endif

#endif // FNT_INCLUDE_H

// ****************************************************************************
//
// > Implementation
//
// ****************************************************************************
#if defined(FNT_IMPLEMENTATION) && !defined(FNT_IMPLEMENTED)
#	define FNT_IMPLEMENTED

#if !defined(__cplusplus) && ((defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901L)) || (defined(_MSC_VER) && (_MSC_VER >= 1900)))
#	define FNT_IS_C99
#elif defined(__cplusplus)
#	define FNT_IS_CPP
#else
#	error "This C/C++ compiler is not supported!"
#endif

//! Macro for initialize a struct to zero
#if defined(FNT_IS_C99)
#	define FNT__ZERO_INIT {0}
#else
#	define FNT__ZERO_INIT {}
#endif

// stb_truetype and stb_image_write are compiled static and use the allocator of this library
#define STBTT_STATIC
#define STBTT_malloc(size, userData) ((void)(userData), FNT_MALLOC(size))
#define STBTT_free(block, userData) ((void)(userData), FNT_FREE(block))
#define STBTT_assert(exp) FNT_ASSERT(exp)
#define STB_TRUETYPE_IMPLEMENTATION

// Not STBI_WRITE_NO_STDIO: v1.16 then declares stbi_write_hdr_to_func static without defining it
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION

#if defined(__GNUC__) || defined(__clang__)
#	pragma GCC diagnostic push
#	pragma GCC diagnostic ignored "-Wunused-function"
#	pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <stb/stb_truetype.h>
#include <stb/stb_image_write.h>
#if defined(__GNUC__) || defined(__clang__)
#	pragma GCC diagnostic pop
#endif

#define FNT__MIN_BITMAP_SIZE 32
#define FNT__MAX_BITMAP_SIZE 32768
#define FNT__MIN_FONT_SIZE 4
#define FNT__MAX_OVERSAMPLING 8
#define FNT__BITMAP_PADDING 1
#define FNT__INITIAL_CAPACITY 16
#define FNT__INVALID_INDEX UINT32_MAX

#define FNT__CODEPOINT_BLOCK_SHIFT 8
#define FNT__CODEPOINT_BLOCK_MASK (FNT_CODEPOINT_BLOCK_SIZE - 1)
#define FNT__CODEPOINT_BLOCK_COUNT ((FNT_MAX_CODEPOINT >> FNT__CODEPOINT_BLOCK_SHIFT) + 1)

#define FNT__FIRST_SURROGATE_CODEPOINT 0xD800u
#define FNT__LAST_SURROGATE_CODEPOINT 0xDFFFu
#define FNT__FIRST_PRINTABLE_CODEPOINT 0x20u
#define FNT__DELETE_CODEPOINT 0x7Fu
#define FNT__LAST_C1_CONTROL_CODEPOINT 0x9Fu
#define FNT__QUESTION_MARK_CODEPOINT 0x3Fu
#define FNT__SPACE_CODEPOINT 0x20u
#define FNT__TAB_CODEPOINT 0x09u
#define FNT__LINE_FEED_CODEPOINT 0x0Au
#define FNT__VERTICAL_TAB_CODEPOINT 0x0Bu
#define FNT__FORM_FEED_CODEPOINT 0x0Cu
#define FNT__CARRIAGE_RETURN_CODEPOINT 0x0Du
#define FNT__NEXT_LINE_CODEPOINT 0x85u
#define FNT__LINE_SEPARATOR_CODEPOINT 0x2028u
#define FNT__PARAGRAPH_SEPARATOR_CODEPOINT 0x2029u

#define FNT__UTF8_SINGLE_BYTE_LIMIT 0x80u
#define FNT__UTF8_CONTINUATION_MASK 0x3Fu
#define FNT__UTF8_CONTINUATION_SHIFT 6
#define FNT__UTF8_TRANSITION_OFFSET 256
#define FNT__UTF8_STATE_STRIDE 16

// OpenType tables are big-endian, field and record positions are byte offsets
#define FNT__BYTE_SHIFT 8
#define FNT__UINT16_SHIFT 16
#define FNT__OT_UINT16_SIZE 2
#define FNT__OT_RANGE_RECORD_SIZE 6
#define FNT__OT_RANGE_END_FIELD 2
#define FNT__OT_RANGE_VALUE_FIELD 4
#define FNT__OT_INVALID_CLASS 0xFFFFu

#define FNT__OT_COVERAGE_FORMAT_GLYPHS 1
#define FNT__OT_COVERAGE_FORMAT_RANGES 2
#define FNT__OT_COVERAGE_HEADER_SIZE 4
#define FNT__OT_COVERAGE_COUNT_FIELD 2
#define FNT__OT_COVERAGE_RECORDS 4

#define FNT__OT_CLASSDEF_FORMAT_GLYPHS 1
#define FNT__OT_CLASSDEF_FORMAT_RANGES 2
#define FNT__OT_CLASSDEF_GLYPHS_HEADER_SIZE 6
#define FNT__OT_CLASSDEF_START_GLYPH_FIELD 2
#define FNT__OT_CLASSDEF_GLYPH_COUNT_FIELD 4
#define FNT__OT_CLASSDEF_CLASS_VALUES 6
#define FNT__OT_CLASSDEF_RANGES_HEADER_SIZE 4
#define FNT__OT_CLASSDEF_RANGE_COUNT_FIELD 2
#define FNT__OT_CLASSDEF_RANGE_RECORDS 4

#define FNT__GPOS_HEADER_SIZE 10
#define FNT__GPOS_MAJOR_VERSION 1
#define FNT__GPOS_MAX_MINOR_VERSION 1
#define FNT__GPOS_MINOR_VERSION_FIELD 2
#define FNT__GPOS_LOOKUP_LIST_FIELD 8
#define FNT__GPOS_LOOKUP_OFFSETS 2
#define FNT__GPOS_LOOKUP_HEADER_SIZE 6
#define FNT__GPOS_LOOKUP_SUBTABLE_COUNT_FIELD 4
#define FNT__GPOS_LOOKUP_SUBTABLE_OFFSETS 6
#define FNT__GPOS_LOOKUP_TYPE_PAIR 2
#define FNT__GPOS_LOOKUP_TYPE_EXTENSION 9
#define FNT__GPOS_EXTENSION_SIZE 8
#define FNT__GPOS_EXTENSION_FORMAT 1
#define FNT__GPOS_EXTENSION_TYPE_FIELD 2
#define FNT__GPOS_EXTENSION_OFFSET_FIELD 4
#define FNT__GPOS_PAIR_MIN_SIZE 4
#define FNT__GPOS_PAIR_COMMON_HEADER_SIZE 8
#define FNT__GPOS_PAIR_COVERAGE_FIELD 2
#define FNT__GPOS_PAIR_VALUE_FORMAT1_FIELD 4
#define FNT__GPOS_PAIR_VALUE_FORMAT2_FIELD 6
#define FNT__GPOS_PAIR_FORMAT_SETS 1
#define FNT__GPOS_PAIR_FORMAT_CLASSES 2
#define FNT__GPOS_PAIR_VALUE_FORMAT_X_ADVANCE 0x0004u
#define FNT__GPOS_PAIR_VALUE_FORMAT_X_ADVANCE_DEVICE 0x0044u
#define FNT__GPOS_PAIR_X_ADVANCE_RECORD_SIZE 2
#define FNT__GPOS_PAIR_X_ADVANCE_DEVICE_RECORD_SIZE 4
#define FNT__GPOS_PAIR_SETS_HEADER_SIZE 10
#define FNT__GPOS_PAIR_SET_COUNT_FIELD 8
#define FNT__GPOS_PAIR_SET_OFFSETS 10
#define FNT__GPOS_PAIR_SET_RECORDS 2
#define FNT__GPOS_PAIR_SET_VALUE_FIELD 2
#define FNT__GPOS_PAIR_CLASSES_HEADER_SIZE 16
#define FNT__GPOS_PAIR_CLASSDEF1_FIELD 8
#define FNT__GPOS_PAIR_CLASSDEF2_FIELD 10
#define FNT__GPOS_PAIR_CLASS1_COUNT_FIELD 12
#define FNT__GPOS_PAIR_CLASS2_COUNT_FIELD 14
#define FNT__GPOS_PAIR_CLASS_RECORDS 16

#define FNT__KERN_HEADER_SIZE 18
#define FNT__KERN_TABLE_COUNT_FIELD 2
#define FNT__KERN_COVERAGE_FIELD 8
#define FNT__KERN_PAIR_COUNT_FIELD 10
#define FNT__KERN_PAIRS 18
#define FNT__KERN_PAIR_SIZE 6
#define FNT__KERN_RIGHT_FIELD 2
#define FNT__KERN_VALUE_FIELD 4
#define FNT__KERN_COVERAGE_HORIZONTAL_FORMAT0 1

#define FNT__MIN(a, b) ((a) < (b) ? (a) : (b))
#define FNT__MAX(a, b) ((a) > (b) ? (a) : (b))

#ifdef __cplusplus
extern "C" {
#endif

	//
	// Basics
	//

	static void fnt__FreeNotNull(void *ptr) {
		if (ptr != NULL) {
			FNT_FREE(ptr);
		}
	}

	static inline fntVec2 fnt__MakeVec2(const float x, const float y) {
		fntVec2 result;
		result.x = x;
		result.y = y;
		return(result);
	}

	static size_t fnt__GetStringLength(const char *str) {
		size_t result = 0;
		if (str != NULL) {
			while (str[result] != 0) {
				++result;
			}
		}
		return(result);
	}

	static void fnt__CopyString(char *dest, const size_t destCapacity, const char *source) {
		FNT_ASSERT(dest != NULL && destCapacity > 0);
		size_t sourceLength = fnt__GetStringLength(source);
		size_t copyLength = FNT__MIN(sourceLength, destCapacity - 1);
		if (copyLength > 0) {
			FNT_MEMCOPY(dest, source, copyLength);
		}
		dest[copyLength] = 0;
	}

	static char fnt__ToLowerASCII(const char c) {
		if (c >= 'A' && c <= 'Z') {
			const char lowerCaseOffset = 'a' - 'A';
			return (char)(c + lowerCaseOffset);
		}
		return(c);
	}

	static bool fnt__IsEqualFontName(const char *nameA, const char *nameB) {
		if (nameA == NULL || nameB == NULL) {
			return false;
		}
		size_t index = 0;
		for (;;) {
			char a = fnt__ToLowerASCII(nameA[index]);
			char b = fnt__ToLowerASCII(nameB[index]);
			if (a != b) {
				return false;
			}
			if (a == 0) {
				return true;
			}
			++index;
		}
	}

	static bool fnt__IsValidFontSize(const fntFontSize size) {
		if (size.value < FNT__MIN_FONT_SIZE || size.inverse == 0) {
			return(false);
		}
		return(true);
	}

	static bool fnt__IsEqualFont(const char *nameA, const char *nameB, const fntFontSize sizeA, const fntFontSize sizeB) {
		if (!fnt__IsEqualFontName(nameA, nameB)) {
			return false;
		}
		return sizeA.value == sizeB.value;
	}

	// Grows an array to hold at least requiredCount items, returns the (moved) array or NULL when out of memory, the old array is kept then
	static void *fnt__GrowArray(void *items, uint32_t *capacity, const uint32_t requiredCount, const size_t itemSize) {
		if (requiredCount <= *capacity) {
			return(items);
		}
		uint32_t newCapacity = (*capacity > 0) ? *capacity : FNT__INITIAL_CAPACITY;
		while (newCapacity < requiredCount) {
			if (newCapacity > UINT32_MAX / 2) {
				return(NULL);
			}
			newCapacity *= 2;
		}
		void *newItems = FNT_REALLOC(items, itemSize * newCapacity);
		if (newItems == NULL) {
			return(NULL);
		}
		*capacity = newCapacity;
		return(newItems);
	}

	static inline bool fnt__IsValidFontData(const fntFontData *data) {
		if (data == NULL) {
			return(false);
		}
		if (data->size == 0 || data->data == NULL) {
			return(false);
		}
		size_t nameLength = fnt__GetStringLength(data->name);
		if (nameLength == 0) {
			return (false);
		}
		return(true);
	}

	static inline bool fnt__IsValidFontAtlas(const fntFontAtlas *atlas) {
		if (atlas == NULL || atlas->blockNumbers == NULL) {
			return(false);
		}
		return(true);
	}

	static inline bool fnt__IsValidFontIndex(const fntFontAtlas *atlas, const uint32_t index) {
		if (atlas == NULL || index == FNT__INVALID_INDEX) {
			return(false);
		}
		if (atlas->fontCount == 0 || atlas->fonts == NULL) {
			return(false);
		}
		return index < atlas->fontCount;
	}

	//
	// Unicode
	//

	// Unicode characters with property White_Space=yes, see https://en.wikipedia.org/wiki/Whitespace_character
	static const fntCodePoint fnt__global__WhiteSpaceCodePoints[] = {
		0x0009,	// HT, Basic Latin (\t)
		0x000A,	// LF, Basic Latin (\n)
		0x000B,	// VT, Basic Latin (\v)
		0x000C,	// FF, Basic Latin (\f)
		0x000D,	// CR, Basic Latin (\r)
		0x0020,	// Space, Basic Latin ( )
		0x0085,	// NEL, Next line
		0x00A0,	// Non-breaking space, identical to U+0020 ( )
		0x1680,	// Ogham Space Mark, Ogham
		0x2000,	// EN Quad, General Punctuation
		0x2001,	// EM Quad, General Punctuation
		0x2002,	// EN Space, General Punctuation
		0x2003,	// EM Space, General Punctuation
		0x2004, // Thick space, General Punctuation
		0x2005, // Mid space, General Punctuation
		0x2006, // Sixth of an em wide, General Punctuation
		0x2007, // Figure Space, General Punctuation
		0x2008, // Narrow punctuation, General Punctuation
		0x2009, // Thin Space, General Punctuation
		0x200A, // Hair Space, General Punctuation
		0x2028, // Line Separator, General Punctuation
		0x2029, // Paragraph Separator, General Punctuation
		0x202F, // Narrow no-break space, General Punctuation
		0x205F, // MMSP, General Punctuation
		0x3000, // CJK char, CJK Symbols and Punctuation
	};

	// Related unicode characters with property White_Space=no, they take no room at all
	static const fntCodePoint fnt__global__ZeroWidthCodePoints[] = {
		0x180E, // MVS, Mongolian
		0x200B, // ZWSP, zero-width space, General Punctuation
		0x200C, // ZWNJ, zero-width non-joiner, General Punctuation
		0x200D, // ZWJ, zero-width joiner, General Punctuation
		0x2060, // WJ, word joiner, General Punctuation
		0xFEFF, // WJ, Zero-width non-breaking space, Arabic Presentation Forms-B
	};

	static bool fnt__IsCodePointInList(const fntCodePoint codePoint, const fntCodePoint *list, const size_t count) {
		for (size_t index = 0; index < count; ++index) {
			if (list[index] == codePoint) {
				return(true);
			}
		}
		return(false);
	}

	static bool fnt__IsWhiteSpaceCodePoint(const fntCodePoint codePoint) {
		const size_t count = FNT_ARRAYCOUNT(fnt__global__WhiteSpaceCodePoints);
		bool result = fnt__IsCodePointInList(codePoint, fnt__global__WhiteSpaceCodePoints, count);
		return(result);
	}

	static bool fnt__IsZeroWidthCodePoint(const fntCodePoint codePoint) {
		const size_t count = FNT_ARRAYCOUNT(fnt__global__ZeroWidthCodePoints);
		bool result = fnt__IsCodePointInList(codePoint, fnt__global__ZeroWidthCodePoints, count);
		return(result);
	}

	static bool fnt__IsLineBreakCodePoint(const fntCodePoint codePoint) {
		bool result = codePoint == FNT__LINE_FEED_CODEPOINT || codePoint == FNT__VERTICAL_TAB_CODEPOINT || codePoint == FNT__FORM_FEED_CODEPOINT || codePoint == FNT__CARRIAGE_RETURN_CODEPOINT || codePoint == FNT__NEXT_LINE_CODEPOINT || codePoint == FNT__LINE_SEPARATOR_CODEPOINT || codePoint == FNT__PARAGRAPH_SEPARATOR_CODEPOINT;
		return(result);
	}

	// C0 controls, DEL and C1 controls
	static bool fnt__IsControlCodePoint(const fntCodePoint codePoint) {
		bool result = codePoint < FNT__FIRST_PRINTABLE_CODEPOINT || (codePoint >= FNT__DELETE_CODEPOINT && codePoint <= FNT__LAST_C1_CONTROL_CODEPOINT);
		return(result);
	}

	static bool fnt__IsSurrogateCodePoint(const fntCodePoint codePoint) {
		bool result = codePoint >= FNT__FIRST_SURROGATE_CODEPOINT && codePoint <= FNT__LAST_SURROGATE_CODEPOINT;
		return(result);
	}

	// See: https://bjoern.hoehrmann.de/utf-8/decoder/dfa/
	// The first 256 entries map a byte to its character class, the rest maps state and class to the next state.
	// Rejects overlong forms, surrogates and everything above U+10FFFF.
	static const uint8_t fnt__global__UTF8_DecodeTable[] = {
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 00..1f
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 20..3f
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 40..5f
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 60..7f
		1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9, // 80..9f
		7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7, // a0..bf
		8,8,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2, // c0..df
		0xa,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x3,0x4,0x3,0x3, // e0..ef
		0xb,0x6,0x6,0x6,0x5,0x8,0x8,0x8,0x8,0x8,0x8,0x8,0x8,0x8,0x8,0x8, // f0..ff
		0x0,0x1,0x2,0x3,0x5,0x8,0x7,0x1,0x1,0x1,0x4,0x6,0x1,0x1,0x1,0x1, // s0..s0
		1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0,1,1,1,1,1,0,1,0,1,1,1,1,1,1, // s1..s2
		1,2,1,1,1,1,1,2,1,2,1,1,1,1,1,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1, // s3..s4
		1,2,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,1,1,1,1,1,3,1,3,1,1,1,1,1,1, // s5..s6
		1,3,1,1,1,1,1,3,1,3,1,1,1,1,1,1,1,3,1,1,1,1,1,1,1,1,1,1,1,1,1,1, // s7..s8
	};

	typedef enum fnt__UTF8State {
		fnt__UTF8State_Accept = 0,
		fnt__UTF8State_Reject = 1,
	} fnt__UTF8State;

	static inline uint32_t fnt__DecodeUTF8Byte(uint32_t *state, uint32_t *codePoint, const uint32_t byte) {
		const uint32_t leadByteMask = 0xFFu;
		uint32_t type = fnt__global__UTF8_DecodeTable[byte];
		if (*state != fnt__UTF8State_Accept) {
			*codePoint = (byte & FNT__UTF8_CONTINUATION_MASK) | (*codePoint << FNT__UTF8_CONTINUATION_SHIFT);
		} else {
			*codePoint = (leadByteMask >> type) & byte;
		}
		uint32_t transitionIndex = FNT__UTF8_TRANSITION_OFFSET + *state * FNT__UTF8_STATE_STRIDE + type;
		*state = fnt__global__UTF8_DecodeTable[transitionIndex];
		return *state;
	}

	// Decodes the code point at the cursor and moves the cursor past it, the cursor must be before the end.
	// A malformed sequence returns U+FFFD once per maximal subpart (Unicode 15, chapter 3.9): a byte that breaks a sequence starts the next one.
	static inline fntCodePoint fnt__NextCodePointFromUTF8(const uint8_t **cursor, const uint8_t *end) {
		const uint8_t *current = *cursor;
		uint32_t leadByte = *current;
		if (leadByte < FNT__UTF8_SINGLE_BYTE_LIMIT) {
			*cursor = current + 1;
			return(leadByte);
		}
		uint32_t state = fnt__UTF8State_Accept;
		uint32_t codePoint = 0;
		while (current < end) {
			uint32_t previousState = state;
			uint32_t byte = *current;
			uint32_t newState = fnt__DecodeUTF8Byte(&state, &codePoint, byte);
			if (newState == fnt__UTF8State_Accept) {
				*cursor = current + 1;
				return(codePoint);
			}
			if (newState == fnt__UTF8State_Reject) {
				if (previousState == fnt__UTF8State_Accept) {
					*cursor = current + 1;
				} else {
					*cursor = current;
				}
				return(FNT_REPLACEMENT_CODEPOINT);
			}
			++current;
		}
		// Truncated sequence at the end
		*cursor = end;
		return(FNT_REPLACEMENT_CODEPOINT);
	}

	fnt_api size_t fntDecodeUTF8(const char *utf8, const size_t utf8Length, fntCodePoint *outCodePoints, const size_t maxCodePointCount) {
		if (utf8 == NULL || utf8Length == 0) {
			return(0);
		}
		const uint8_t *cursor = (const uint8_t *)utf8;
		const uint8_t *end = cursor + utf8Length;
		size_t count = 0;
		while (cursor < end) {
			fntCodePoint codePoint = fnt__NextCodePointFromUTF8(&cursor, end);
			if (outCodePoints != NULL) {
				if (count == maxCodePointCount) {
					break;
				}
				outCodePoints[count] = codePoint;
			}
			++count;
		}
		return(count);
	}

	fnt_api size_t fntGetQuadCountFromUTF8(const char *utf8, const size_t utf8Length) {
		size_t result = fntDecodeUTF8(utf8, utf8Length, NULL, 0);
		return(result);
	}

	//
	// Lookup
	//

	static inline uint32_t fnt__FindGlyphNumber(const fntFontAtlas *atlas, const fntCodePoint codePoint) {
		if (codePoint > FNT_MAX_CODEPOINT) {
			return(0);
		}
		uint32_t blockIndex = codePoint >> FNT__CODEPOINT_BLOCK_SHIFT;
		uint32_t blockNumber = atlas->blockNumbers[blockIndex];
		if (blockNumber == 0) {
			return(0);
		}
		const fntCodePointBlock *block = atlas->blocks + (blockNumber - 1);
		uint32_t result = block->glyphNumbers[codePoint & FNT__CODEPOINT_BLOCK_MASK];
		return(result);
	}

	fnt_api const fntFontGlyph *fntFindGlyph(const fntFontAtlas *atlas, const fntCodePoint codePoint) {
		if (!fnt__IsValidFontAtlas(atlas)) {
			return(NULL);
		}
		uint32_t glyphNumber = fnt__FindGlyphNumber(atlas, codePoint);
		if (glyphNumber == 0) {
			return(NULL);
		}
		const fntFontGlyph *result = atlas->glyphs + (glyphNumber - 1);
		return(result);
	}

	// Without branches on the kerning indices: row and column 0 of the table are zero, whether a glyph kerns is too random to predict
	static inline float fnt__GetKerningValue(const fntFontAtlas *atlas, const fntFontGlyph *leftGlyph, const fntFontGlyph *rightGlyph) {
		if (leftGlyph->fontIndex != rightGlyph->fontIndex) {
			return(0.0f);
		}
		const fntFont *font = atlas->fonts + rightGlyph->fontIndex;
		uint32_t stride = font->kerningGlyphCount + 1;
		uint32_t valueIndex = (uint32_t)leftGlyph->kerningIndex * stride + (uint32_t)rightGlyph->kerningIndex;
		float result = font->kerningValues[valueIndex];
		return(result);
	}

	fnt_api float fntGetKerning(const fntFontAtlas *atlas, const fntFontGlyph *leftGlyph, const fntFontGlyph *rightGlyph) {
		if (!fnt__IsValidFontAtlas(atlas) || leftGlyph == NULL || rightGlyph == NULL) {
			return(0.0f);
		}
		float result = fnt__GetKerningValue(atlas, leftGlyph, rightGlyph);
		return(result);
	}

	// Maps a code point to a one-based glyph number, allocates the block of the code point when needed
	static bool fnt__MapCodePoint(fntFontAtlas *atlas, const fntCodePoint codePoint, const uint32_t glyphNumber) {
		FNT_ASSERT(codePoint <= FNT_MAX_CODEPOINT);
		uint32_t blockIndex = codePoint >> FNT__CODEPOINT_BLOCK_SHIFT;
		uint32_t blockNumber = atlas->blockNumbers[blockIndex];
		if (blockNumber == 0) {
			uint32_t newBlockCount = atlas->blockCount + 1;
			void *grownBlocks = fnt__GrowArray(atlas->blocks, &atlas->blockCapacity, newBlockCount, sizeof(fntCodePointBlock));
			if (grownBlocks == NULL) {
				return(false);
			}
			atlas->blocks = (fntCodePointBlock *)grownBlocks;
			fntCodePointBlock *newBlock = atlas->blocks + atlas->blockCount;
			FNT_MEMSET(newBlock, 0, sizeof(*newBlock));
			atlas->blockCount = newBlockCount;
			blockNumber = newBlockCount;
			atlas->blockNumbers[blockIndex] = (uint16_t)blockNumber;
		}
		fntCodePointBlock *block = atlas->blocks + (blockNumber - 1);
		block->glyphNumbers[codePoint & FNT__CODEPOINT_BLOCK_MASK] = glyphNumber;
		return(true);
	}

	//
	// Atlas
	//

	static void fnt__FreeFont(fntFont *font) {
		if (font == NULL) {
			return;
		}
		fnt__FreeNotNull(font->kerningValues);
		fnt__FreeNotNull(font->kerningPairs);
		fnt__FreeNotNull(font->kerningCandidates);
		FNT_MEMSET(font, 0, sizeof(*font));
	}

	fnt_api void fntFreeFontAtlas(fntFontAtlas *atlas) {
		if (atlas == NULL) {
			return;
		}
		for (uint32_t fontIndex = 0; fontIndex < atlas->fontCount; ++fontIndex) {
			fnt__FreeFont(atlas->fonts + fontIndex);
		}
		for (uint32_t bitmapIndex = 0; bitmapIndex < atlas->bitmapCount; ++bitmapIndex) {
			fnt__FreeNotNull((void *)atlas->bitmaps[bitmapIndex].pixels);
		}
		fnt__FreeNotNull(atlas->blockNumbers);
		fnt__FreeNotNull(atlas->blocks);
		fnt__FreeNotNull(atlas->glyphs);
		fnt__FreeNotNull(atlas->pages);
		fnt__FreeNotNull(atlas->bitmaps);
		fnt__FreeNotNull(atlas->fonts);
		FNT_MEMSET(atlas, 0, sizeof(*atlas));
	}

	fnt_api bool fntInitFontAtlas(fntFontAtlas *atlas) {
		if (atlas == NULL) {
			return(false);
		}
		FNT_MEMSET(atlas, 0, sizeof(*atlas));
		size_t blockNumbersSize = sizeof(uint16_t) * FNT__CODEPOINT_BLOCK_COUNT;
		uint16_t *blockNumbers = (uint16_t *)FNT_MALLOC(blockNumbersSize);
		if (blockNumbers == NULL) {
			return(false);
		}
		FNT_MEMSET(blockNumbers, 0, blockNumbersSize);
		atlas->blockNumbers = blockNumbers;
		return(true);
	}

	static bool fnt__InitFontInfo(const fntFont *font, stbtt_fontinfo *outInfo) {
		int fontOffset = stbtt_GetFontOffsetForIndex(font->data.data, (int)font->data.index);
		if (fontOffset < 0) {
			return(false);
		}
		if (!stbtt_InitFont(outInfo, font->data.data, fontOffset)) {
			return(false);
		}
		return(true);
	}

	fnt_api uint32_t fntAddFont(fntFontAtlas *atlas, const fntFontData *data, const fntFontSize size) {
		if (!fnt__IsValidFontAtlas(atlas) || !fnt__IsValidFontData(data) || !fnt__IsValidFontSize(size)) {
			return FNT__INVALID_INDEX;
		}

		for (uint32_t fontIndex = 0; fontIndex < atlas->fontCount; ++fontIndex) {
			const fntFont *testFont = atlas->fonts + fontIndex;
			if (fnt__IsEqualFont(data->name, testFont->name, size, testFont->size)) {
				return fontIndex; // Font already exists
			}
		}

		fntFont newFont;
		FNT_MEMSET(&newFont, 0, sizeof(newFont));
		newFont.data = *data;
		newFont.size = size;
		fnt__CopyString(newFont.name, FNT_ARRAYCOUNT(newFont.name), data->name);

		stbtt_fontinfo fontInfo;
		if (!fnt__InitFontInfo(&newFont, &fontInfo)) {
			return FNT__INVALID_INDEX; // No font for index found or invalid data
		}

		// The em relative to ascent - descent, from the scales at size 1
		const float unitSize = 1.0f;
		const float heightScale = stbtt_ScaleForPixelHeight(&fontInfo, unitSize);
		const float emScale = stbtt_ScaleForMappingEmToPixels(&fontInfo, unitSize);
		newFont.emPerHeight = heightScale / emScale;

		// The first font maps ascent - descent to the size, the others get its em size, otherwise fallback glyphs come out larger or smaller
		float rawToPixels;
		if (atlas->fontCount == 0) {
			rawToPixels = stbtt_ScaleForPixelHeight(&fontInfo, size.value);
			newFont.packFontSize = size.value;
		} else {
			const fntFont *primaryFont = atlas->fonts;
			float emPixels = size.value * primaryFont->emPerHeight;
			rawToPixels = stbtt_ScaleForMappingEmToPixels(&fontInfo, emPixels);
			newFont.packFontSize = -emPixels;
		}
		newFont.rawToPixels = rawToPixels;

		int ascentRaw, descentRaw, lineGapRaw;
		stbtt_GetFontVMetrics(&fontInfo, &ascentRaw, &descentRaw, &lineGapRaw);

		int spaceAdvanceRaw, spaceLeftSideBearingRaw;
		stbtt_GetCodepointHMetrics(&fontInfo, (int)FNT__SPACE_CODEPOINT, &spaceAdvanceRaw, &spaceLeftSideBearingRaw);

		newFont.metrics.ascent = (float)ascentRaw * rawToPixels;
		newFont.metrics.descent = (float)descentRaw * rawToPixels;
		newFont.metrics.lineGap = (float)lineGapRaw * rawToPixels;
		newFont.metrics.spaceAdvance = (float)spaceAdvanceRaw * rawToPixels;

		// No kerning yet: the single entry for row and column 0
		float *kerningValues = (float *)FNT_MALLOC(sizeof(float));
		if (kerningValues == NULL) {
			return FNT__INVALID_INDEX;
		}
		kerningValues[0] = 0.0f;
		newFont.kerningValues = kerningValues;

		uint32_t newCount = atlas->fontCount + 1;
		void *grownFonts = fnt__GrowArray(atlas->fonts, &atlas->fontCapacity, newCount, sizeof(fntFont));
		if (grownFonts == NULL) {
			FNT_FREE(kerningValues);
			return FNT__INVALID_INDEX;
		}
		atlas->fonts = (fntFont *)grownFonts;

		uint32_t index = atlas->fontCount;
		atlas->fonts[index] = newFont;
		atlas->fontCount = newCount;
		return index;
	}

	fnt_api uint32_t fntFontCount(const fntFontAtlas *atlas) {
		if (atlas == NULL) {
			return 0;
		}
		return atlas->fontCount;
	}

	fnt_api const fntFont *fntGetFont(const fntFontAtlas *atlas, const uint32_t index) {
		if (!fnt__IsValidFontIndex(atlas, index)) {
			return NULL;
		}
		const fntFont *result = atlas->fonts + index;
		return result;
	}

	fnt_api uint32_t fntGetFontIndex(const fntFontAtlas *atlas, const char *name, const fntFontSize size) {
		if (atlas == NULL || atlas->fontCount == 0 || atlas->fonts == NULL) {
			return FNT__INVALID_INDEX;
		}
		for (uint32_t fontIndex = 0; fontIndex < atlas->fontCount; ++fontIndex) {
			const fntFont *testFont = atlas->fonts + fontIndex;
			if (fnt__IsEqualFont(testFont->name, name, testFont->size, size)) {
				return fontIndex;
			}
		}
		return FNT__INVALID_INDEX;
	}

	fnt_api bool fntHasFont(const fntFontAtlas *atlas, const char *name, const fntFontSize size) {
		uint32_t fontIndex = fntGetFontIndex(atlas, name, size);
		bool result = fontIndex != FNT__INVALID_INDEX;
		return result;
	}

	//
	// Packing
	//

	struct fntFontContext {
		//! The pack context of the open bitmap
		stbtt_pack_context packContext;
		//! The atlas the open bitmap belongs to
		fntFontAtlas *atlas;
		//! The width and height of every bitmap
		uint32_t bitmapSize;
		//! The index of the open bitmap or FNT__INVALID_INDEX
		uint32_t bitmapIndex;
		//! The bottom of the lowest glyph rect in the open bitmap
		uint32_t bitmapUsedHeight;
		//! The horizontal oversampling
		uint32_t oversampleX;
		//! The vertical oversampling
		uint32_t oversampleY;
		//! The open bitmap holds at least one glyph
		bool bitmapHasGlyphs;
	};

	fnt_api fntFontContext *fntCreateFontContext(const uint32_t bitmapSize) {
		if (bitmapSize < FNT__MIN_BITMAP_SIZE || bitmapSize > FNT__MAX_BITMAP_SIZE) {
			return(NULL);
		}
		fntFontContext *result = (fntFontContext *)FNT_MALLOC(sizeof(fntFontContext));
		if (result == NULL) {
			return(NULL);
		}
		FNT_MEMSET(result, 0, sizeof(*result));
		result->bitmapSize = bitmapSize;
		result->bitmapIndex = FNT__INVALID_INDEX;
		result->oversampleX = 1;
		result->oversampleY = 1;
		return(result);
	}

	// The smallest power of two from the minimum bitmap size on that holds the used height and the padding below it, at most the current height
	static uint32_t fnt__GetShrunkBitmapHeight(const uint32_t usedHeight, const uint32_t height) {
		uint32_t requiredHeight = usedHeight + FNT__BITMAP_PADDING;
		uint32_t result = FNT__MIN_BITMAP_SIZE;
		while (result < requiredHeight && result < height) {
			result *= 2;
		}
		result = FNT__MIN(result, height);
		return(result);
	}

	// Cuts the rows below the glyphs off a finished bitmap and moves the V coordinates of its glyphs to the new height
	static void fnt__ShrinkBitmap(fntFontAtlas *atlas, const uint32_t bitmapIndex, const uint32_t usedHeight) {
		fntBitmap *bitmap = atlas->bitmaps + bitmapIndex;
		uint32_t newHeight = fnt__GetShrunkBitmapHeight(usedHeight, bitmap->height);
		if (newHeight >= bitmap->height) {
			return;
		}

		// The rows are contiguous, the kept rows stay where they are. Without a smaller block the larger one stays.
		size_t pixelCount = (size_t)bitmap->width * (size_t)newHeight;
		uint8_t *shrunkPixels = (uint8_t *)FNT_REALLOC((void *)bitmap->pixels, pixelCount);
		if (shrunkPixels != NULL) {
			bitmap->pixels = shrunkPixels;
		}
		bitmap->height = (uint16_t)newHeight;

		const float texelV = 1.0f / (float)newHeight;
		for (uint32_t glyphIndex = 0; glyphIndex < atlas->glyphCount; ++glyphIndex) {
			fntFontGlyph *glyph = atlas->glyphs + glyphIndex;
			if (glyph->bitmapIndex != bitmapIndex || (glyph->flags & fntGlyphFlags_Empty)) {
				continue;
			}
			uint32_t rectTop = glyph->bitmapRect.y;
			uint32_t rectBottom = rectTop + glyph->bitmapRect.height;
			glyph->uvMin.v = (float)rectTop * texelV;
			glyph->uvMax.v = (float)rectBottom * texelV;
		}
	}

	static void fnt__EndBitmap(fntFontContext *context) {
		if (context->bitmapIndex != FNT__INVALID_INDEX) {
			stbtt_PackEnd(&context->packContext);
			fnt__ShrinkBitmap(context->atlas, context->bitmapIndex, context->bitmapUsedHeight);
			context->bitmapIndex = FNT__INVALID_INDEX;
			context->bitmapUsedHeight = 0;
			context->bitmapHasGlyphs = false;
			context->atlas = NULL;
		}
	}

	fnt_api void fntSetFontContextOversampling(fntFontContext *context, const uint32_t horizontal, const uint32_t vertical) {
		if (context == NULL) {
			return;
		}
		uint32_t oversampleX = FNT__MAX(1, FNT__MIN(horizontal, FNT__MAX_OVERSAMPLING));
		uint32_t oversampleY = FNT__MAX(1, FNT__MIN(vertical, FNT__MAX_OVERSAMPLING));
		context->oversampleX = oversampleX;
		context->oversampleY = oversampleY;
		if (context->bitmapIndex != FNT__INVALID_INDEX) {
			stbtt_PackSetOversampling(&context->packContext, oversampleX, oversampleY);
		}
	}

	fnt_api void fntReleaseFontContext(fntFontContext *context) {
		if (context != NULL) {
			fnt__EndBitmap(context);
			FNT_FREE(context);
		}
	}

	static bool fnt__BeginBitmap(fntFontContext *context, fntFontAtlas *atlas) {
		FNT_ASSERT(context->bitmapIndex == FNT__INVALID_INDEX);

		uint32_t size = context->bitmapSize;
		size_t pixelCount = (size_t)size * (size_t)size;
		uint8_t *pixels = (uint8_t *)FNT_MALLOC(pixelCount);
		if (pixels == NULL) {
			return(false);
		}

		uint32_t newCount = atlas->bitmapCount + 1;
		void *grownBitmaps = fnt__GrowArray(atlas->bitmaps, &atlas->bitmapCapacity, newCount, sizeof(fntBitmap));
		if (grownBitmaps == NULL) {
			FNT_FREE(pixels);
			return(false);
		}
		atlas->bitmaps = (fntBitmap *)grownBitmaps;

		// Clears the pixels as well
		const int strideInBytes = 0;
		if (!stbtt_PackBegin(&context->packContext, pixels, (int)size, (int)size, strideInBytes, FNT__BITMAP_PADDING, NULL)) {
			FNT_FREE(pixels);
			return(false);
		}
		stbtt_PackSetOversampling(&context->packContext, context->oversampleX, context->oversampleY);

		uint32_t index = atlas->bitmapCount;
		fntBitmap *newBitmap = atlas->bitmaps + index;
		FNT_MEMSET(newBitmap, 0, sizeof(*newBitmap));
		newBitmap->width = (uint16_t)size;
		newBitmap->height = (uint16_t)size;
		newBitmap->format = fntFontBitmapFormat_Alpha8;
		newBitmap->pixels = pixels;
		atlas->bitmapCount = newCount;

		context->bitmapIndex = index;
		context->bitmapUsedHeight = 0;
		context->bitmapHasGlyphs = false;
		context->atlas = atlas;
		return(true);
	}

	typedef struct fnt__PackItem {
		stbrp_rect rect;
		int codePoint;
		uint32_t glyphIndex;
	} fnt__PackItem;

	// Sorts the items by height, highest first, which the row packer of stb_truetype likes best
	static bool fnt__SortPackItemsByHeight(fnt__PackItem *items, fnt__PackItem *scratch, const uint32_t count, const uint32_t maxHeight) {
		size_t countsSize = sizeof(uint32_t) * (maxHeight + 1);
		uint32_t *heightCounts = (uint32_t *)FNT_MALLOC(countsSize);
		if (heightCounts == NULL) {
			return(false);
		}
		FNT_MEMSET(heightCounts, 0, countsSize);
		for (uint32_t index = 0; index < count; ++index) {
			uint32_t height = (uint32_t)items[index].rect.h;
			FNT_ASSERT(height <= maxHeight);
			heightCounts[height]++;
		}
		// Turn counts into start positions, highest first
		uint32_t position = 0;
		for (uint32_t height = maxHeight + 1; height-- > 0;) {
			uint32_t heightCount = heightCounts[height];
			heightCounts[height] = position;
			position += heightCount;
		}
		for (uint32_t index = 0; index < count; ++index) {
			uint32_t height = (uint32_t)items[index].rect.h;
			uint32_t target = heightCounts[height]++;
			scratch[target] = items[index];
		}
		FNT_MEMCOPY(items, scratch, sizeof(fnt__PackItem) * count);
		FNT_FREE(heightCounts);
		return(true);
	}

	static void fnt__WriteGlyphFromPackedChar(fntFontGlyph *glyph, const stbtt_packedchar *packedChar, const uint32_t bitmapIndex, const float texel, const float pixelsToUnits) {
		uint16_t x0 = packedChar->x0;
		uint16_t y0 = packedChar->y0;
		uint16_t x1 = packedChar->x1;
		uint16_t y1 = packedChar->y1;

		glyph->bitmapIndex = (uint16_t)bitmapIndex;
		glyph->bitmapRect.x = x0;
		glyph->bitmapRect.y = y0;
		glyph->bitmapRect.width = (uint16_t)(x1 - x0);
		glyph->bitmapRect.height = (uint16_t)(y1 - y0);

		glyph->uvMin = fnt__MakeVec2((float)x0 * texel, (float)y0 * texel);
		glyph->uvMax = fnt__MakeVec2((float)x1 * texel, (float)y1 * texel);

		// Screen-pixel size from xoff/xoff2, so oversampled bitmaps do not inflate the quad
		float width = packedChar->xoff2 - packedChar->xoff;
		float height = packedChar->yoff2 - packedChar->yoff;
		glyph->offset = fnt__MakeVec2(packedChar->xoff * pixelsToUnits, packedChar->yoff * pixelsToUnits);
		glyph->size = fnt__MakeVec2(width * pixelsToUnits, height * pixelsToUnits);
	}

	typedef struct fnt__PackBuffers {
		//! The glyphs to pack
		fnt__PackItem *items;
		//! Scratch space for sorting and partitioning, as large as items
		fnt__PackItem *scratch;
		//! The rects handed to stb_truetype
		stbrp_rect *rects;
		//! The packed chars stb_truetype renders into
		stbtt_packedchar *packedChars;
		//! The code points handed to stb_truetype
		int *codePoints;
		//! The number of items
		uint32_t itemCount;
	} fnt__PackBuffers;

	// Packs and renders the items, opens further bitmaps when one is full
	static bool fnt__PackItems(fntFontContext *context, fntFontAtlas *atlas, const fntFont *font, const stbtt_fontinfo *fontInfo, fnt__PackBuffers *buffers) {
		fnt__PackItem *items = buffers->items;
		fnt__PackItem *scratch = buffers->scratch;
		stbrp_rect *rects = buffers->rects;
		stbtt_packedchar *packedChars = buffers->packedChars;
		int *codePoints = buffers->codePoints;
		const uint32_t itemCount = buffers->itemCount;

		// A different atlas never shares a bitmap
		if (context->bitmapIndex != FNT__INVALID_INDEX && context->atlas != atlas) {
			fnt__EndBitmap(context);
		}
		if (context->bitmapIndex == FNT__INVALID_INDEX) {
			if (!fnt__BeginBitmap(context, atlas)) {
				return(false);
			}
		}

		const float texel = 1.0f / (float)context->bitmapSize;
		const float pixelsToUnits = font->size.inverse;
		const uint32_t maxRectSize = context->bitmapSize - FNT__BITMAP_PADDING;

		stbtt_pack_range range;
		FNT_MEMSET(&range, 0, sizeof(range));
		range.font_size = font->packFontSize;
		range.array_of_unicode_codepoints = codePoints;
		range.num_chars = (int)itemCount;
		range.chardata_for_range = packedChars;

		// The rect sizes depend on oversampling and padding only, which every bitmap of the context shares
		stbtt_PackFontRangesGatherRects(&context->packContext, fontInfo, &range, 1, rects);
		for (uint32_t index = 0; index < itemCount; ++index) {
			stbrp_rect *rect = rects + index;
			if ((uint32_t)rect->w > maxRectSize || (uint32_t)rect->h > maxRectSize) {
				return(false); // Glyph does not fit into an empty bitmap
			}
			items[index].rect = *rect;
		}

		if (!fnt__SortPackItemsByHeight(items, scratch, itemCount, maxRectSize)) {
			return(false);
		}

		uint32_t remainingStart = 0;
		while (remainingStart < itemCount) {
			if (context->bitmapIndex == FNT__INVALID_INDEX) {
				if (!fnt__BeginBitmap(context, atlas)) {
					return(false);
				}
			}

			uint32_t remainingCount = itemCount - remainingStart;
			for (uint32_t index = 0; index < remainingCount; ++index) {
				fnt__PackItem *item = items + remainingStart + index;
				rects[index] = item->rect;
				rects[index].id = (int)index;
				rects[index].was_packed = 0;
			}
			stbtt_PackFontRangesPackRects(&context->packContext, rects, (int)remainingCount);

			// Packed items move to the front in their order, the rest goes behind them
			uint32_t packedCount = 0;
			uint32_t unpackedCount = 0;
			for (uint32_t index = 0; index < remainingCount; ++index) {
				const stbrp_rect *rect = rects + index;
				fnt__PackItem item = items[remainingStart + rect->id];
				if (rect->was_packed) {
					uint32_t rectBottom = (uint32_t)rect->y + (uint32_t)rect->h;
					context->bitmapUsedHeight = FNT__MAX(context->bitmapUsedHeight, rectBottom);
					item.rect = *rect;
					scratch[packedCount++] = item;
				} else {
					scratch[remainingCount - 1 - unpackedCount] = item;
					++unpackedCount;
				}
			}
			// Unpacked items were written from the back, restore their order
			for (uint32_t index = 0; index < unpackedCount / 2; ++index) {
				uint32_t a = packedCount + index;
				uint32_t b = remainingCount - 1 - index;
				fnt__PackItem temp = scratch[a];
				scratch[a] = scratch[b];
				scratch[b] = temp;
			}
			FNT_MEMCOPY(items + remainingStart, scratch, sizeof(fnt__PackItem) * remainingCount);

			if (packedCount > 0) {
				for (uint32_t index = 0; index < packedCount; ++index) {
					const fnt__PackItem *item = items + remainingStart + index;
					rects[index] = item->rect;
					codePoints[index] = item->codePoint;
				}
				stbtt_pack_range packedRange = range;
				packedRange.array_of_unicode_codepoints = codePoints;
				packedRange.num_chars = (int)packedCount;
				packedRange.chardata_for_range = packedChars;
				stbtt_PackFontRangesRenderIntoRects(&context->packContext, fontInfo, &packedRange, 1, rects);

				for (uint32_t index = 0; index < packedCount; ++index) {
					const fnt__PackItem *item = items + remainingStart + index;
					fntFontGlyph *glyph = atlas->glyphs + item->glyphIndex;
					fnt__WriteGlyphFromPackedChar(glyph, packedChars + index, context->bitmapIndex, texel, pixelsToUnits);
				}
				context->bitmapHasGlyphs = true;
				remainingStart += packedCount;
			}

			if (unpackedCount > 0) {
				if (packedCount == 0 && !context->bitmapHasGlyphs) {
					return(false); // Not even an empty bitmap takes it
				}
				// Bitmap is full, the next iteration opens another one
				fnt__EndBitmap(context);
			}
		}

		return(true);
	}

	// Packs and renders all non-empty glyphs in [firstGlyphIndex, firstGlyphIndex + glyphCount)
	static bool fnt__PackGlyphs(fntFontContext *context, fntFontAtlas *atlas, const fntFont *font, const stbtt_fontinfo *fontInfo, const uint32_t firstGlyphIndex, const uint32_t glyphCount) {
		uint32_t itemCount = 0;
		for (uint32_t index = 0; index < glyphCount; ++index) {
			const fntFontGlyph *glyph = atlas->glyphs + firstGlyphIndex + index;
			if (!(glyph->flags & fntGlyphFlags_Empty)) {
				++itemCount;
			}
		}
		if (itemCount == 0) {
			return(true);
		}

		// One allocation for the items, the scratch, the rects, the packed chars and the code points
		size_t itemsSize = sizeof(fnt__PackItem) * itemCount;
		size_t rectsSize = sizeof(stbrp_rect) * itemCount;
		size_t packedCharsSize = sizeof(stbtt_packedchar) * itemCount;
		size_t codePointsSize = sizeof(int) * itemCount;
		size_t totalSize = itemsSize * 2 + rectsSize + packedCharsSize + codePointsSize;
		uint8_t *memory = (uint8_t *)FNT_MALLOC(totalSize);
		if (memory == NULL) {
			return(false);
		}

		fnt__PackBuffers buffers;
		buffers.items = (fnt__PackItem *)memory;
		buffers.scratch = (fnt__PackItem *)(memory + itemsSize);
		buffers.rects = (stbrp_rect *)(memory + itemsSize * 2);
		buffers.packedChars = (stbtt_packedchar *)(memory + itemsSize * 2 + rectsSize);
		buffers.codePoints = (int *)(memory + itemsSize * 2 + rectsSize + packedCharsSize);
		buffers.itemCount = itemCount;

		uint32_t itemIndex = 0;
		for (uint32_t index = 0; index < glyphCount; ++index) {
			uint32_t glyphIndex = firstGlyphIndex + index;
			const fntFontGlyph *glyph = atlas->glyphs + glyphIndex;
			if (!(glyph->flags & fntGlyphFlags_Empty)) {
				fnt__PackItem *item = buffers.items + itemIndex;
				FNT_MEMSET(item, 0, sizeof(*item));
				item->codePoint = (int)glyph->codePoint;
				item->glyphIndex = glyphIndex;
				buffers.codePoints[itemIndex] = (int)glyph->codePoint;
				++itemIndex;
			}
		}

		bool result = fnt__PackItems(context, atlas, font, fontInfo, &buffers);
		FNT_FREE(memory);
		return(result);
	}

	//
	// Kerning
	//

	// Rebuilds the dense kerning table of a font from its pairs
	static bool fnt__BuildKerningTable(fntFontAtlas *atlas, fntFont *font) {
		for (uint32_t index = 0; index < font->kerningCandidateCount; ++index) {
			uint32_t glyphIndex = font->kerningCandidates[index];
			atlas->glyphs[glyphIndex].kerningIndex = 0;
		}

		uint32_t kerningGlyphCount = 0;
		for (uint32_t pairIndex = 0; pairIndex < font->kerningPairCount; ++pairIndex) {
			const fntKerningPair *pair = font->kerningPairs + pairIndex;
			fntFontGlyph *leftGlyph = atlas->glyphs + pair->leftGlyphIndex;
			fntFontGlyph *rightGlyph = atlas->glyphs + pair->rightGlyphIndex;
			if (leftGlyph->kerningIndex == 0 && kerningGlyphCount < FNT_MAX_KERNING_GLYPH_COUNT) {
				leftGlyph->kerningIndex = (uint16_t)(++kerningGlyphCount);
			}
			if (rightGlyph->kerningIndex == 0 && kerningGlyphCount < FNT_MAX_KERNING_GLYPH_COUNT) {
				rightGlyph->kerningIndex = (uint16_t)(++kerningGlyphCount);
			}
		}

		// Row and column 0 belong to all glyphs without kerning and stay zero
		uint32_t stride = kerningGlyphCount + 1;
		size_t valuesSize = sizeof(float) * stride * stride;
		float *values = (float *)FNT_MALLOC(valuesSize);
		if (values == NULL) {
			// The old table does not know the new indices, without indices every lookup hits row and column 0
			for (uint32_t index = 0; index < font->kerningCandidateCount; ++index) {
				uint32_t glyphIndex = font->kerningCandidates[index];
				atlas->glyphs[glyphIndex].kerningIndex = 0;
			}
			return(false);
		}
		FNT_MEMSET(values, 0, valuesSize);

		// Pairs of glyphs beyond FNT_MAX_KERNING_GLYPH_COUNT have no kerning index and are left out
		for (uint32_t pairIndex = 0; pairIndex < font->kerningPairCount; ++pairIndex) {
			const fntKerningPair *pair = font->kerningPairs + pairIndex;
			uint32_t leftKerningIndex = atlas->glyphs[pair->leftGlyphIndex].kerningIndex;
			uint32_t rightKerningIndex = atlas->glyphs[pair->rightGlyphIndex].kerningIndex;
			if (leftKerningIndex > 0 && rightKerningIndex > 0) {
				uint32_t valueIndex = leftKerningIndex * stride + rightKerningIndex;
				values[valueIndex] = pair->value;
			}
		}

		fnt__FreeNotNull(font->kerningValues);
		font->kerningValues = values;
		font->kerningGlyphCount = kerningGlyphCount;
		return(true);
	}

	static bool fnt__AddKerningPair(fntFont *font, const uint32_t leftGlyphIndex, const uint32_t rightGlyphIndex, const float value) {
		uint32_t newCount = font->kerningPairCount + 1;
		void *grownPairs = fnt__GrowArray(font->kerningPairs, &font->kerningPairCapacity, newCount, sizeof(fntKerningPair));
		if (grownPairs == NULL) {
			return(false);
		}
		font->kerningPairs = (fntKerningPair *)grownPairs;
		fntKerningPair *pair = font->kerningPairs + font->kerningPairCount;
		pair->leftGlyphIndex = leftGlyphIndex;
		pair->rightGlyphIndex = rightGlyphIndex;
		pair->value = value;
		font->kerningPairCount = newCount;
		return(true);
	}

	//
	// Kerning tables
	//

	// The font data the kerning tables are read from, every read is checked against its size
	typedef struct fnt__FontBytes {
		//! The font data
		const uint8_t *data;
		//! The number of bytes
		size_t size;
	} fnt__FontBytes;

	static inline bool fnt__HasFontBytes(const fnt__FontBytes *bytes, const size_t offset, const size_t length) {
		bool result = offset <= bytes->size && length <= bytes->size - offset;
		return(result);
	}

	static inline uint16_t fnt__ReadFontUInt16(const fnt__FontBytes *bytes, const size_t offset) {
		const uint8_t *source = bytes->data + offset;
		uint32_t high = (uint32_t)source[0] << FNT__BYTE_SHIFT;
		uint16_t result = (uint16_t)(high | (uint32_t)source[1]);
		return(result);
	}

	static inline int16_t fnt__ReadFontInt16(const fnt__FontBytes *bytes, const size_t offset) {
		uint16_t value = fnt__ReadFontUInt16(bytes, offset);
		int16_t result = (int16_t)value;
		return(result);
	}

	static inline uint32_t fnt__ReadFontUInt32(const fnt__FontBytes *bytes, const size_t offset) {
		uint32_t high = fnt__ReadFontUInt16(bytes, offset);
		uint32_t low = fnt__ReadFontUInt16(bytes, offset + FNT__OT_UINT16_SIZE);
		uint32_t result = (high << FNT__UINT16_SHIFT) | low;
		return(result);
	}

	// Binary search in sorted range records (first glyph, last glyph, value), the caller checked that all records lie inside the font data
	static bool fnt__FindGlyphRange(const fnt__FontBytes *bytes, const size_t recordsOffset, const uint32_t recordCount, const uint32_t glyph, size_t *outRecordOffset) {
		uint32_t low = 0;
		uint32_t high = recordCount;
		while (low < high) {
			uint32_t middle = low + (high - low) / 2;
			size_t recordOffset = recordsOffset + (size_t)middle * FNT__OT_RANGE_RECORD_SIZE;
			uint32_t firstGlyph = fnt__ReadFontUInt16(bytes, recordOffset);
			uint32_t lastGlyph = fnt__ReadFontUInt16(bytes, recordOffset + FNT__OT_RANGE_END_FIELD);
			if (glyph < firstGlyph) {
				high = middle;
			} else if (glyph > lastGlyph) {
				low = middle + 1;
			} else {
				*outRecordOffset = recordOffset;
				return(true);
			}
		}
		return(false);
	}

	// The coverage index of a glyph, -1 when the coverage table does not cover it
	static int32_t fnt__GetCoverageIndex(const fnt__FontBytes *bytes, const size_t coverageOffset, const uint32_t glyph) {
		if (!fnt__HasFontBytes(bytes, coverageOffset, FNT__OT_COVERAGE_HEADER_SIZE)) {
			return(-1);
		}
		uint16_t format = fnt__ReadFontUInt16(bytes, coverageOffset);
		uint32_t recordCount = fnt__ReadFontUInt16(bytes, coverageOffset + FNT__OT_COVERAGE_COUNT_FIELD);
		size_t recordsOffset = coverageOffset + FNT__OT_COVERAGE_RECORDS;
		if (format == FNT__OT_COVERAGE_FORMAT_GLYPHS) {
			size_t recordsSize = (size_t)recordCount * FNT__OT_UINT16_SIZE;
			if (!fnt__HasFontBytes(bytes, recordsOffset, recordsSize)) {
				return(-1);
			}
			uint32_t low = 0;
			uint32_t high = recordCount;
			while (low < high) {
				uint32_t middle = low + (high - low) / 2;
				size_t glyphOffset = recordsOffset + (size_t)middle * FNT__OT_UINT16_SIZE;
				uint32_t coveredGlyph = fnt__ReadFontUInt16(bytes, glyphOffset);
				if (glyph < coveredGlyph) {
					high = middle;
				} else if (glyph > coveredGlyph) {
					low = middle + 1;
				} else {
					return((int32_t)middle);
				}
			}
		} else if (format == FNT__OT_COVERAGE_FORMAT_RANGES) {
			size_t recordsSize = (size_t)recordCount * FNT__OT_RANGE_RECORD_SIZE;
			if (!fnt__HasFontBytes(bytes, recordsOffset, recordsSize)) {
				return(-1);
			}
			size_t rangeOffset;
			if (fnt__FindGlyphRange(bytes, recordsOffset, recordCount, glyph, &rangeOffset)) {
				uint32_t firstGlyph = fnt__ReadFontUInt16(bytes, rangeOffset);
				uint32_t firstCoverageIndex = fnt__ReadFontUInt16(bytes, rangeOffset + FNT__OT_RANGE_VALUE_FIELD);
				int32_t result = (int32_t)(firstCoverageIndex + glyph - firstGlyph);
				return(result);
			}
		}
		return(-1);
	}

	// The class of a glyph, 0 when the class definition leaves it out and -1 for an unsupported or broken class definition
	static int32_t fnt__GetGlyphClass(const fnt__FontBytes *bytes, const size_t classDefOffset, const uint32_t glyph) {
		if (!fnt__HasFontBytes(bytes, classDefOffset, FNT__OT_UINT16_SIZE)) {
			return(-1);
		}
		uint16_t format = fnt__ReadFontUInt16(bytes, classDefOffset);
		if (format == FNT__OT_CLASSDEF_FORMAT_GLYPHS) {
			if (!fnt__HasFontBytes(bytes, classDefOffset, FNT__OT_CLASSDEF_GLYPHS_HEADER_SIZE)) {
				return(-1);
			}
			uint32_t startGlyph = fnt__ReadFontUInt16(bytes, classDefOffset + FNT__OT_CLASSDEF_START_GLYPH_FIELD);
			uint32_t glyphCount = fnt__ReadFontUInt16(bytes, classDefOffset + FNT__OT_CLASSDEF_GLYPH_COUNT_FIELD);
			if (glyph < startGlyph || glyph >= startGlyph + glyphCount) {
				return(0);
			}
			size_t valueOffset = classDefOffset + FNT__OT_CLASSDEF_CLASS_VALUES + (size_t)(glyph - startGlyph) * FNT__OT_UINT16_SIZE;
			if (!fnt__HasFontBytes(bytes, valueOffset, FNT__OT_UINT16_SIZE)) {
				return(-1);
			}
			int32_t result = fnt__ReadFontUInt16(bytes, valueOffset);
			return(result);
		}
		if (format == FNT__OT_CLASSDEF_FORMAT_RANGES) {
			if (!fnt__HasFontBytes(bytes, classDefOffset, FNT__OT_CLASSDEF_RANGES_HEADER_SIZE)) {
				return(-1);
			}
			uint32_t recordCount = fnt__ReadFontUInt16(bytes, classDefOffset + FNT__OT_CLASSDEF_RANGE_COUNT_FIELD);
			size_t recordsOffset = classDefOffset + FNT__OT_CLASSDEF_RANGE_RECORDS;
			size_t recordsSize = (size_t)recordCount * FNT__OT_RANGE_RECORD_SIZE;
			if (!fnt__HasFontBytes(bytes, recordsOffset, recordsSize)) {
				return(-1);
			}
			size_t rangeOffset;
			if (!fnt__FindGlyphRange(bytes, recordsOffset, recordCount, glyph, &rangeOffset)) {
				return(0);
			}
			int32_t result = fnt__ReadFontUInt16(bytes, rangeOffset + FNT__OT_RANGE_VALUE_FIELD);
			return(result);
		}
		return(-1);
	}

	typedef enum fnt__PairSubtableKind {
		//! Unsupported format or value format, a covered left glyph ends the GPOS lookup like in stb_truetype
		fnt__PairSubtableKind_Stop = 0,
		//! PairPos format 1, a set of right glyphs per left glyph
		fnt__PairSubtableKind_Sets,
		//! PairPos format 2, a value per pair of glyph classes
		fnt__PairSubtableKind_Classes,
	} fnt__PairSubtableKind;

	typedef struct fnt__PairSubtable {
		//! Offset of the PairPos subtable in the font data
		size_t offset;
		//! Offset of its coverage table in the font data
		size_t coverageOffset;
		//! Format 2: the class of every kerning candidate in the second class definition, FNT__OT_INVALID_CLASS for none
		uint16_t *candidateClasses;
		//! How the subtable is read
		fnt__PairSubtableKind kind;
		//! The bytes of one value record: the x advance, maybe followed by a device table offset
		uint32_t valueRecordSize;
	} fnt__PairSubtable;

	// Reads the kerning of the kerning candidates of one font straight out of its GPOS and kern tables, one left candidate (row) at a time.
	// The values match stbtt_GetGlyphKernAdvance(): the first GPOS pair adjustment that has the pair wins, the kern table only fills the pairs GPOS leaves at zero.
	typedef struct fnt__KerningReader {
		//! The font data
		fnt__FontBytes bytes;
		//! The PairPos subtables of the GPOS table in lookup order
		fnt__PairSubtable *subtables;
		//! The classes of the format 2 subtables, one block of candidates per subtable
		uint16_t *candidateClasses;
		//! The font glyph of every kerning candidate
		uint32_t *candidateGlyphs;
		//! The first kerning candidate per font glyph, FNT__INVALID_INDEX for none
		uint32_t *firstCandidates;
		//! The next kerning candidate with the same font glyph, FNT__INVALID_INDEX for none
		uint32_t *nextCandidates;
		//! The row in which a candidate got its value
		uint32_t *valueRows;
		//! The raw kerning value per candidate, valid when its value row is the current row
		int32_t *rowValues;
		//! The right candidates of the current row with a value other than zero
		uint32_t *rowCandidates;
		//! Offset of the pairs of the kern table in the font data
		size_t kernPairsOffset;
		//! The number of pairs in the kern table, zero without a usable kern table
		uint32_t kernPairCount;
		//! The number of PairPos subtables
		uint32_t subtableCount;
		//! The capacity of PairPos subtables
		uint32_t subtableCapacity;
		//! The number of kerning candidates
		uint32_t candidateCount;
		//! The number of glyphs in the font
		uint32_t fontGlyphCount;
		//! The current row, the first row is one
		uint32_t row;
		//! The number of right candidates of the current row with a value
		uint32_t rowCandidateCount;
	} fnt__KerningReader;

	// Unsupported formats and value formats become a stop, stb_truetype ends its lookup at them
	static void fnt__DescribePairSubtable(const fnt__FontBytes *bytes, const size_t subtableOffset, fnt__PairSubtable *outSubtable) {
		FNT_MEMSET(outSubtable, 0, sizeof(*outSubtable));
		uint32_t coverageField = fnt__ReadFontUInt16(bytes, subtableOffset + FNT__GPOS_PAIR_COVERAGE_FIELD);
		outSubtable->offset = subtableOffset;
		outSubtable->coverageOffset = subtableOffset + coverageField;
		outSubtable->kind = fnt__PairSubtableKind_Stop;
		if (!fnt__HasFontBytes(bytes, subtableOffset, FNT__GPOS_PAIR_COMMON_HEADER_SIZE)) {
			return;
		}
		uint16_t format = fnt__ReadFontUInt16(bytes, subtableOffset);
		uint16_t valueFormat1 = fnt__ReadFontUInt16(bytes, subtableOffset + FNT__GPOS_PAIR_VALUE_FORMAT1_FIELD);
		uint16_t valueFormat2 = fnt__ReadFontUInt16(bytes, subtableOffset + FNT__GPOS_PAIR_VALUE_FORMAT2_FIELD);
		if (valueFormat2 != 0) {
			return;
		}
		if (valueFormat1 == FNT__GPOS_PAIR_VALUE_FORMAT_X_ADVANCE) {
			outSubtable->valueRecordSize = FNT__GPOS_PAIR_X_ADVANCE_RECORD_SIZE;
		} else if (valueFormat1 == FNT__GPOS_PAIR_VALUE_FORMAT_X_ADVANCE_DEVICE) {
			outSubtable->valueRecordSize = FNT__GPOS_PAIR_X_ADVANCE_DEVICE_RECORD_SIZE;
		} else {
			return;
		}
		if (format == FNT__GPOS_PAIR_FORMAT_SETS && fnt__HasFontBytes(bytes, subtableOffset, FNT__GPOS_PAIR_SETS_HEADER_SIZE)) {
			outSubtable->kind = fnt__PairSubtableKind_Sets;
		} else if (format == FNT__GPOS_PAIR_FORMAT_CLASSES && fnt__HasFontBytes(bytes, subtableOffset, FNT__GPOS_PAIR_CLASSES_HEADER_SIZE)) {
			outSubtable->kind = fnt__PairSubtableKind_Classes;
		}
	}

	static bool fnt__AppendPairSubtable(fnt__KerningReader *reader, const fnt__PairSubtable *subtable) {
		uint32_t newCount = reader->subtableCount + 1;
		void *grownSubtables = fnt__GrowArray(reader->subtables, &reader->subtableCapacity, newCount, sizeof(fnt__PairSubtable));
		if (grownSubtables == NULL) {
			return(false);
		}
		reader->subtables = (fnt__PairSubtable *)grownSubtables;
		reader->subtables[reader->subtableCount] = *subtable;
		reader->subtableCount = newCount;
		return(true);
	}

	// The PairPos subtables of all pair adjustment lookups, also inside extension lookups, in the order stb_truetype visits them
	static bool fnt__CollectPairSubtables(fnt__KerningReader *reader, const size_t gposOffset) {
		const fnt__FontBytes *bytes = &reader->bytes;
		if (gposOffset == 0 || !fnt__HasFontBytes(bytes, gposOffset, FNT__GPOS_HEADER_SIZE)) {
			return(true);
		}
		uint16_t majorVersion = fnt__ReadFontUInt16(bytes, gposOffset);
		uint16_t minorVersion = fnt__ReadFontUInt16(bytes, gposOffset + FNT__GPOS_MINOR_VERSION_FIELD);
		if (majorVersion != FNT__GPOS_MAJOR_VERSION || minorVersion > FNT__GPOS_MAX_MINOR_VERSION) {
			return(true);
		}
		uint32_t lookupListField = fnt__ReadFontUInt16(bytes, gposOffset + FNT__GPOS_LOOKUP_LIST_FIELD);
		size_t lookupListOffset = gposOffset + lookupListField;
		if (!fnt__HasFontBytes(bytes, lookupListOffset, FNT__OT_UINT16_SIZE)) {
			return(true);
		}
		uint32_t lookupCount = fnt__ReadFontUInt16(bytes, lookupListOffset);
		size_t lookupFieldsSize = (size_t)lookupCount * FNT__OT_UINT16_SIZE;
		if (!fnt__HasFontBytes(bytes, lookupListOffset + FNT__GPOS_LOOKUP_OFFSETS, lookupFieldsSize)) {
			return(true);
		}
		for (uint32_t lookupIndex = 0; lookupIndex < lookupCount; ++lookupIndex) {
			size_t lookupFieldOffset = lookupListOffset + FNT__GPOS_LOOKUP_OFFSETS + (size_t)lookupIndex * FNT__OT_UINT16_SIZE;
			uint32_t lookupField = fnt__ReadFontUInt16(bytes, lookupFieldOffset);
			size_t lookupOffset = lookupListOffset + lookupField;
			if (!fnt__HasFontBytes(bytes, lookupOffset, FNT__GPOS_LOOKUP_HEADER_SIZE)) {
				continue;
			}
			uint16_t lookupType = fnt__ReadFontUInt16(bytes, lookupOffset);
			if (lookupType != FNT__GPOS_LOOKUP_TYPE_PAIR && lookupType != FNT__GPOS_LOOKUP_TYPE_EXTENSION) {
				continue;
			}
			uint32_t subtableCount = fnt__ReadFontUInt16(bytes, lookupOffset + FNT__GPOS_LOOKUP_SUBTABLE_COUNT_FIELD);
			size_t subtableFieldsSize = (size_t)subtableCount * FNT__OT_UINT16_SIZE;
			if (!fnt__HasFontBytes(bytes, lookupOffset + FNT__GPOS_LOOKUP_SUBTABLE_OFFSETS, subtableFieldsSize)) {
				continue;
			}
			for (uint32_t subtableIndex = 0; subtableIndex < subtableCount; ++subtableIndex) {
				size_t subtableFieldOffset = lookupOffset + FNT__GPOS_LOOKUP_SUBTABLE_OFFSETS + (size_t)subtableIndex * FNT__OT_UINT16_SIZE;
				uint32_t subtableField = fnt__ReadFontUInt16(bytes, subtableFieldOffset);
				size_t subtableOffset = lookupOffset + subtableField;
				if (lookupType == FNT__GPOS_LOOKUP_TYPE_EXTENSION) {
					if (!fnt__HasFontBytes(bytes, subtableOffset, FNT__GPOS_EXTENSION_SIZE)) {
						continue;
					}
					uint16_t extensionFormat = fnt__ReadFontUInt16(bytes, subtableOffset);
					uint16_t extensionType = fnt__ReadFontUInt16(bytes, subtableOffset + FNT__GPOS_EXTENSION_TYPE_FIELD);
					uint32_t extensionField = fnt__ReadFontUInt32(bytes, subtableOffset + FNT__GPOS_EXTENSION_OFFSET_FIELD);
					if (extensionFormat != FNT__GPOS_EXTENSION_FORMAT || extensionType != FNT__GPOS_LOOKUP_TYPE_PAIR || extensionField > bytes->size - subtableOffset) {
						continue;
					}
					subtableOffset += extensionField;
				}
				if (!fnt__HasFontBytes(bytes, subtableOffset, FNT__GPOS_PAIR_MIN_SIZE)) {
					continue;
				}
				fnt__PairSubtable subtable;
				fnt__DescribePairSubtable(bytes, subtableOffset, &subtable);
				if (!fnt__AppendPairSubtable(reader, &subtable)) {
					return(false);
				}
			}
		}
		return(true);
	}

	// The second class of every candidate per format 2 subtable, so a row only looks up values
	static bool fnt__ComputeCandidateClasses(fnt__KerningReader *reader) {
		const fnt__FontBytes *bytes = &reader->bytes;
		uint32_t classSubtableCount = 0;
		for (uint32_t subtableIndex = 0; subtableIndex < reader->subtableCount; ++subtableIndex) {
			if (reader->subtables[subtableIndex].kind == fnt__PairSubtableKind_Classes) {
				++classSubtableCount;
			}
		}
		if (classSubtableCount == 0) {
			return(true);
		}
		size_t classesSize = sizeof(uint16_t) * classSubtableCount * reader->candidateCount;
		reader->candidateClasses = (uint16_t *)FNT_MALLOC(classesSize);
		if (reader->candidateClasses == NULL) {
			return(false);
		}
		uint16_t *subtableClasses = reader->candidateClasses;
		for (uint32_t subtableIndex = 0; subtableIndex < reader->subtableCount; ++subtableIndex) {
			fnt__PairSubtable *subtable = reader->subtables + subtableIndex;
			if (subtable->kind != fnt__PairSubtableKind_Classes) {
				continue;
			}
			uint32_t classDef2Field = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_CLASSDEF2_FIELD);
			size_t classDef2Offset = subtable->offset + classDef2Field;
			uint32_t class2Count = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_CLASS2_COUNT_FIELD);
			for (uint32_t candidate = 0; candidate < reader->candidateCount; ++candidate) {
				uint32_t glyph = reader->candidateGlyphs[candidate];
				int32_t glyphClass = fnt__GetGlyphClass(bytes, classDef2Offset, glyph);
				bool isValidClass = glyphClass >= 0 && (uint32_t)glyphClass < class2Count;
				subtableClasses[candidate] = isValidClass ? (uint16_t)glyphClass : (uint16_t)FNT__OT_INVALID_CLASS;
			}
			subtable->candidateClasses = subtableClasses;
			subtableClasses += reader->candidateCount;
		}
		return(true);
	}

	// Only the first kern subtable counts and only when it is horizontal format 0, like in stb_truetype
	static void fnt__FindKernPairs(fnt__KerningReader *reader, const size_t kernOffset) {
		const fnt__FontBytes *bytes = &reader->bytes;
		if (kernOffset == 0 || !fnt__HasFontBytes(bytes, kernOffset, FNT__KERN_HEADER_SIZE)) {
			return;
		}
		uint32_t tableCount = fnt__ReadFontUInt16(bytes, kernOffset + FNT__KERN_TABLE_COUNT_FIELD);
		uint16_t coverage = fnt__ReadFontUInt16(bytes, kernOffset + FNT__KERN_COVERAGE_FIELD);
		if (tableCount == 0 || coverage != FNT__KERN_COVERAGE_HORIZONTAL_FORMAT0) {
			return;
		}
		uint32_t pairCount = fnt__ReadFontUInt16(bytes, kernOffset + FNT__KERN_PAIR_COUNT_FIELD);
		size_t pairsOffset = kernOffset + FNT__KERN_PAIRS;
		size_t pairsSize = (size_t)pairCount * FNT__KERN_PAIR_SIZE;
		if (!fnt__HasFontBytes(bytes, pairsOffset, pairsSize)) {
			return;
		}
		reader->kernPairsOffset = pairsOffset;
		reader->kernPairCount = pairCount;
	}

	static void fnt__FreeKerningReader(fnt__KerningReader *reader) {
		fnt__FreeNotNull(reader->subtables);
		fnt__FreeNotNull(reader->candidateClasses);
		fnt__FreeNotNull(reader->candidateGlyphs);
		fnt__FreeNotNull(reader->firstCandidates);
		fnt__FreeNotNull(reader->nextCandidates);
		fnt__FreeNotNull(reader->valueRows);
		fnt__FreeNotNull(reader->rowValues);
		fnt__FreeNotNull(reader->rowCandidates);
		FNT_MEMSET(reader, 0, sizeof(*reader));
	}

	static bool fnt__InitKerningReader(fnt__KerningReader *reader, const fntFontAtlas *atlas, const fntFont *font, const stbtt_fontinfo *fontInfo) {
		FNT_MEMSET(reader, 0, sizeof(*reader));
		reader->bytes.data = font->data.data;
		reader->bytes.size = font->data.size;
		reader->candidateCount = font->kerningCandidateCount;
		reader->fontGlyphCount = (fontInfo->numGlyphs > 0) ? (uint32_t)fontInfo->numGlyphs : 0;
		if (reader->candidateCount == 0 || reader->fontGlyphCount == 0) {
			return(true);
		}

		size_t candidatesSize = sizeof(uint32_t) * reader->candidateCount;
		size_t fontGlyphsSize = sizeof(uint32_t) * reader->fontGlyphCount;
		reader->candidateGlyphs = (uint32_t *)FNT_MALLOC(candidatesSize);
		reader->firstCandidates = (uint32_t *)FNT_MALLOC(fontGlyphsSize);
		reader->nextCandidates = (uint32_t *)FNT_MALLOC(candidatesSize);
		reader->valueRows = (uint32_t *)FNT_MALLOC(candidatesSize);
		reader->rowValues = (int32_t *)FNT_MALLOC(candidatesSize);
		reader->rowCandidates = (uint32_t *)FNT_MALLOC(candidatesSize);
		if (reader->candidateGlyphs == NULL || reader->firstCandidates == NULL || reader->nextCandidates == NULL || reader->valueRows == NULL || reader->rowValues == NULL || reader->rowCandidates == NULL) {
			return(false);
		}

		// Font glyph to candidates, built backwards so every list runs in candidate order
		for (uint32_t fontGlyph = 0; fontGlyph < reader->fontGlyphCount; ++fontGlyph) {
			reader->firstCandidates[fontGlyph] = FNT__INVALID_INDEX;
		}
		for (uint32_t candidateNumber = reader->candidateCount; candidateNumber > 0; --candidateNumber) {
			uint32_t candidate = candidateNumber - 1;
			uint32_t glyphIndex = font->kerningCandidates[candidate];
			const fntFontGlyph *glyph = atlas->glyphs + glyphIndex;
			uint32_t fontGlyph = (uint32_t)glyph->fontGlyphIndex;
			reader->candidateGlyphs[candidate] = fontGlyph;
			reader->valueRows[candidate] = 0;
			reader->nextCandidates[candidate] = FNT__INVALID_INDEX;
			if (fontGlyph < reader->fontGlyphCount) {
				reader->nextCandidates[candidate] = reader->firstCandidates[fontGlyph];
				reader->firstCandidates[fontGlyph] = candidate;
			}
		}

		size_t gposOffset = (size_t)fontInfo->gpos;
		size_t kernOffset = (size_t)fontInfo->kern;
		if (!fnt__CollectPairSubtables(reader, gposOffset)) {
			return(false);
		}
		if (!fnt__ComputeCandidateClasses(reader)) {
			return(false);
		}
		fnt__FindKernPairs(reader, kernOffset);
		return(true);
	}

	static inline bool fnt__HasKerningTables(const fnt__KerningReader *reader) {
		bool result = reader->subtableCount > 0 || reader->kernPairCount > 0;
		return(result);
	}

	static inline bool fnt__HasRowValue(const fnt__KerningReader *reader, const uint32_t candidate) {
		bool result = reader->valueRows[candidate] == reader->row;
		return(result);
	}

	// A value of zero counts as well, GPOS gives a pair one value only
	static inline void fnt__SetRowValue(fnt__KerningReader *reader, const uint32_t candidate, const int32_t value) {
		reader->valueRows[candidate] = reader->row;
		reader->rowValues[candidate] = value;
		if (value != 0) {
			reader->rowCandidates[reader->rowCandidateCount] = candidate;
			++reader->rowCandidateCount;
		}
	}

	// PairPos format 1: the pair set of the left glyph, returns false when the subtable ends the GPOS lookup
	static bool fnt__ReadPairSetRow(fnt__KerningReader *reader, const fnt__PairSubtable *subtable, const uint32_t coverageIndex, const uint32_t firstRightCandidate) {
		const fnt__FontBytes *bytes = &reader->bytes;
		uint32_t pairSetCount = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_SET_COUNT_FIELD);
		if (coverageIndex >= pairSetCount) {
			return(false);
		}
		size_t pairSetFieldOffset = subtable->offset + FNT__GPOS_PAIR_SET_OFFSETS + (size_t)coverageIndex * FNT__OT_UINT16_SIZE;
		if (!fnt__HasFontBytes(bytes, pairSetFieldOffset, FNT__OT_UINT16_SIZE)) {
			return(false);
		}
		uint32_t pairSetField = fnt__ReadFontUInt16(bytes, pairSetFieldOffset);
		size_t pairSetOffset = subtable->offset + pairSetField;
		if (!fnt__HasFontBytes(bytes, pairSetOffset, FNT__OT_UINT16_SIZE)) {
			return(true);
		}
		uint32_t pairCount = fnt__ReadFontUInt16(bytes, pairSetOffset);
		size_t recordSize = FNT__OT_UINT16_SIZE + subtable->valueRecordSize;
		size_t recordsOffset = pairSetOffset + FNT__GPOS_PAIR_SET_RECORDS;
		size_t recordsSize = (size_t)pairCount * recordSize;
		if (!fnt__HasFontBytes(bytes, recordsOffset, recordsSize)) {
			return(true);
		}
		for (uint32_t pairIndex = 0; pairIndex < pairCount; ++pairIndex) {
			size_t recordOffset = recordsOffset + (size_t)pairIndex * recordSize;
			uint32_t rightGlyph = fnt__ReadFontUInt16(bytes, recordOffset);
			if (rightGlyph >= reader->fontGlyphCount) {
				continue;
			}
			int32_t value = fnt__ReadFontInt16(bytes, recordOffset + FNT__GPOS_PAIR_SET_VALUE_FIELD);
			uint32_t candidate = reader->firstCandidates[rightGlyph];
			while (candidate != FNT__INVALID_INDEX) {
				if (candidate >= firstRightCandidate && !fnt__HasRowValue(reader, candidate)) {
					fnt__SetRowValue(reader, candidate, value);
				}
				candidate = reader->nextCandidates[candidate];
			}
		}
		return(true);
	}

	// PairPos format 2: the class row of the left glyph gives every right candidate its value and always ends the GPOS lookup
	static void fnt__ReadClassRow(fnt__KerningReader *reader, const fnt__PairSubtable *subtable, const uint32_t leftGlyph, const uint32_t firstRightCandidate) {
		const fnt__FontBytes *bytes = &reader->bytes;
		uint32_t classDef1Field = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_CLASSDEF1_FIELD);
		size_t classDef1Offset = subtable->offset + classDef1Field;
		uint32_t class1Count = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_CLASS1_COUNT_FIELD);
		uint32_t class2Count = fnt__ReadFontUInt16(bytes, subtable->offset + FNT__GPOS_PAIR_CLASS2_COUNT_FIELD);
		int32_t leftClass = fnt__GetGlyphClass(bytes, classDef1Offset, leftGlyph);
		if (leftClass < 0 || (uint32_t)leftClass >= class1Count) {
			return;
		}
		size_t classRowSize = (size_t)class2Count * subtable->valueRecordSize;
		size_t classRowOffset = subtable->offset + FNT__GPOS_PAIR_CLASS_RECORDS + (size_t)leftClass * classRowSize;
		if (!fnt__HasFontBytes(bytes, classRowOffset, classRowSize)) {
			return;
		}
		for (uint32_t candidate = firstRightCandidate; candidate < reader->candidateCount; ++candidate) {
			uint32_t rightClass = subtable->candidateClasses[candidate];
			if (rightClass == FNT__OT_INVALID_CLASS || fnt__HasRowValue(reader, candidate)) {
				continue;
			}
			size_t valueOffset = classRowOffset + (size_t)rightClass * subtable->valueRecordSize;
			int32_t value = fnt__ReadFontInt16(bytes, valueOffset);
			fnt__SetRowValue(reader, candidate, value);
		}
	}

	// The kern table fills the pairs without a GPOS value, its pairs are sorted by left and right glyph
	static void fnt__ReadKernRow(fnt__KerningReader *reader, const uint32_t leftGlyph, const uint32_t firstRightCandidate) {
		const fnt__FontBytes *bytes = &reader->bytes;
		uint32_t firstKey = leftGlyph << FNT__UINT16_SHIFT;
		uint32_t low = 0;
		uint32_t high = reader->kernPairCount;
		while (low < high) {
			uint32_t middle = low + (high - low) / 2;
			size_t pairOffset = reader->kernPairsOffset + (size_t)middle * FNT__KERN_PAIR_SIZE;
			uint32_t pairKey = fnt__ReadFontUInt32(bytes, pairOffset);
			if (pairKey < firstKey) {
				low = middle + 1;
			} else {
				high = middle;
			}
		}
		for (uint32_t pairIndex = low; pairIndex < reader->kernPairCount; ++pairIndex) {
			size_t pairOffset = reader->kernPairsOffset + (size_t)pairIndex * FNT__KERN_PAIR_SIZE;
			uint32_t pairLeftGlyph = fnt__ReadFontUInt16(bytes, pairOffset);
			if (pairLeftGlyph != leftGlyph) {
				break;
			}
			uint32_t rightGlyph = fnt__ReadFontUInt16(bytes, pairOffset + FNT__KERN_RIGHT_FIELD);
			int32_t value = fnt__ReadFontInt16(bytes, pairOffset + FNT__KERN_VALUE_FIELD);
			if (rightGlyph >= reader->fontGlyphCount || value == 0) {
				continue;
			}
			uint32_t candidate = reader->firstCandidates[rightGlyph];
			while (candidate != FNT__INVALID_INDEX) {
				bool hasValue = fnt__HasRowValue(reader, candidate) && reader->rowValues[candidate] != 0;
				if (candidate >= firstRightCandidate && !hasValue) {
					fnt__SetRowValue(reader, candidate, value);
				}
				candidate = reader->nextCandidates[candidate];
			}
		}
	}

	// Reads the kerning of one left candidate against the right candidates from firstRightCandidate on
	static void fnt__ReadKerningRow(fnt__KerningReader *reader, const uint32_t leftCandidate, const uint32_t firstRightCandidate) {
		++reader->row;
		reader->rowCandidateCount = 0;
		const uint32_t leftGlyph = reader->candidateGlyphs[leftCandidate];
		for (uint32_t subtableIndex = 0; subtableIndex < reader->subtableCount; ++subtableIndex) {
			const fnt__PairSubtable *subtable = reader->subtables + subtableIndex;
			int32_t coverageIndex = fnt__GetCoverageIndex(&reader->bytes, subtable->coverageOffset, leftGlyph);
			if (coverageIndex < 0) {
				continue;
			}
			bool continueLookup = false;
			if (subtable->kind == fnt__PairSubtableKind_Sets) {
				continueLookup = fnt__ReadPairSetRow(reader, subtable, (uint32_t)coverageIndex, firstRightCandidate);
			} else if (subtable->kind == fnt__PairSubtableKind_Classes) {
				fnt__ReadClassRow(reader, subtable, leftGlyph, firstRightCandidate);
			}
			if (!continueLookup) {
				break;
			}
		}
		if (reader->kernPairCount > 0) {
			fnt__ReadKernRow(reader, leftGlyph, firstRightCandidate);
		}
	}

	static bool fnt__AddKerningRow(fntFont *font, const fnt__KerningReader *reader, const uint32_t leftCandidate, const float rawToUnits) {
		uint32_t leftGlyphIndex = font->kerningCandidates[leftCandidate];
		for (uint32_t index = 0; index < reader->rowCandidateCount; ++index) {
			uint32_t rightCandidate = reader->rowCandidates[index];
			uint32_t rightGlyphIndex = font->kerningCandidates[rightCandidate];
			float value = (float)reader->rowValues[rightCandidate] * rawToUnits;
			if (!fnt__AddKerningPair(font, leftGlyphIndex, rightGlyphIndex, value)) {
				return(false);
			}
		}
		return(true);
	}

	// Reads the pairs of the new glyphs against all kerning glyphs of the font (both orders) and rebuilds the table
	static bool fnt__AddKerning(fntFontAtlas *atlas, const uint32_t fontIndex, const stbtt_fontinfo *fontInfo, const uint32_t firstGlyphIndex, const uint32_t glyphCount, const float rawToUnits) {
		fntFont *font = atlas->fonts + fontIndex;

		uint32_t oldCandidateCount = font->kerningCandidateCount;
		uint32_t newCandidateCount = oldCandidateCount + glyphCount;
		void *grownCandidates = fnt__GrowArray(font->kerningCandidates, &font->kerningCandidateCapacity, newCandidateCount, sizeof(uint32_t));
		if (grownCandidates == NULL) {
			return(false);
		}
		font->kerningCandidates = (uint32_t *)grownCandidates;
		for (uint32_t index = 0; index < glyphCount; ++index) {
			font->kerningCandidates[oldCandidateCount + index] = firstGlyphIndex + index;
		}
		font->kerningCandidateCount = newCandidateCount;

		uint32_t oldPairCount = font->kerningPairCount;

		fnt__KerningReader reader;
		bool result = fnt__InitKerningReader(&reader, atlas, font, fontInfo);
		bool hasTables = fnt__HasKerningTables(&reader);

		// New glyph on the left, any glyph on the right
		for (uint32_t leftCandidate = oldCandidateCount; result && hasTables && leftCandidate < newCandidateCount; ++leftCandidate) {
			fnt__ReadKerningRow(&reader, leftCandidate, 0);
			result = fnt__AddKerningRow(font, &reader, leftCandidate, rawToUnits);
		}

		// Old glyph on the left, new glyph on the right
		for (uint32_t leftCandidate = 0; result && hasTables && leftCandidate < oldCandidateCount; ++leftCandidate) {
			fnt__ReadKerningRow(&reader, leftCandidate, oldCandidateCount);
			result = fnt__AddKerningRow(font, &reader, leftCandidate, rawToUnits);
		}

		fnt__FreeKerningReader(&reader);
		if (!result) {
			return(false);
		}
		if (font->kerningPairCount == oldPairCount) {
			return(true);
		}
		result = fnt__BuildKerningTable(atlas, font);
		return(result);
	}

	//
	// Code points
	//

	static bool fnt__AppendPage(fntFontAtlas *atlas, const fntFontPage *page) {
		uint32_t newCount = atlas->pageCount + 1;
		void *grownPages = fnt__GrowArray(atlas->pages, &atlas->pageCapacity, newCount, sizeof(fntFontPage));
		if (grownPages == NULL) {
			return(false);
		}
		atlas->pages = (fntFontPage *)grownPages;
		atlas->pages[atlas->pageCount] = *page;
		atlas->pageCount = newCount;
		return(true);
	}

	static bool fnt__AppendGlyph(fntFontAtlas *atlas, const fntFontGlyph *glyph) {
		uint32_t newCount = atlas->glyphCount + 1;
		void *grownGlyphs = fnt__GrowArray(atlas->glyphs, &atlas->glyphCapacity, newCount, sizeof(fntFontGlyph));
		if (grownGlyphs == NULL) {
			return(false);
		}
		atlas->glyphs = (fntFontGlyph *)grownGlyphs;
		// The glyph number is the index plus one
		if (!fnt__MapCodePoint(atlas, glyph->codePoint, newCount)) {
			return(false);
		}
		atlas->glyphs[atlas->glyphCount] = *glyph;
		atlas->glyphCount = newCount;
		return(true);
	}

	fnt_api bool fntAddCodePoints(fntFontContext *context, fntFontAtlas *atlas, const uint32_t fontIndex, const fntCodePoint firstCodePoint, const fntCodePoint lastCodePoint, const fntCodePointFlags flags) {
		if (context == NULL || !fnt__IsValidFontAtlas(atlas) || !fnt__IsValidFontIndex(atlas, fontIndex)) {
			return(false);
		}
		if (firstCodePoint > lastCodePoint || lastCodePoint > FNT_MAX_CODEPOINT) {
			return(false);
		}

		const fntFont *font = atlas->fonts + fontIndex;

		stbtt_fontinfo fontInfo;
		if (!fnt__InitFontInfo(font, &fontInfo)) {
			return(false);
		}

		const float rawToUnits = font->rawToPixels * font->size.inverse;

		// Glyphs for all code points the font has and the atlas has not
		const uint32_t firstGlyphIndex = atlas->glyphCount;
		for (fntCodePoint codePoint = firstCodePoint; codePoint <= lastCodePoint; ++codePoint) {
			if (fnt__IsSurrogateCodePoint(codePoint)) {
				continue;
			}
			uint32_t existingGlyphNumber = fnt__FindGlyphNumber(atlas, codePoint);
			if (existingGlyphNumber != 0) {
				continue;
			}
			int fontGlyphIndex = stbtt_FindGlyphIndex(&fontInfo, (int)codePoint);
			if (fontGlyphIndex == 0) {
				continue;
			}

			int advanceRaw, leftSideBearingRaw;
			stbtt_GetGlyphHMetrics(&fontInfo, fontGlyphIndex, &advanceRaw, &leftSideBearingRaw);

			fntFontGlyph glyph;
			FNT_MEMSET(&glyph, 0, sizeof(glyph));
			glyph.codePoint = codePoint;
			glyph.fontGlyphIndex = fontGlyphIndex;
			glyph.fontIndex = (uint16_t)fontIndex;
			glyph.advance = (float)advanceRaw * rawToUnits;
			if (stbtt_IsGlyphEmpty(&fontInfo, fontGlyphIndex)) {
				glyph.flags |= fntGlyphFlags_Empty;
			}
			if (fnt__IsWhiteSpaceCodePoint(codePoint)) {
				glyph.flags |= fntGlyphFlags_WhiteSpace;
			}
			if (!fnt__AppendGlyph(atlas, &glyph)) {
				return(false);
			}
		}
		const uint32_t glyphCount = atlas->glyphCount - firstGlyphIndex;

		fntFontPage page;
		FNT_MEMSET(&page, 0, sizeof(page));
		page.firstCodePoint = firstCodePoint;
		page.lastCodePoint = lastCodePoint;
		page.firstGlyphIndex = firstGlyphIndex;
		page.glyphCount = glyphCount;
		page.fontIndex = fontIndex;
		page.flags = (uint32_t)flags;
		if (!fnt__AppendPage(atlas, &page)) {
			return(false);
		}

		if (glyphCount == 0) {
			return(true);
		}

		if (!fnt__PackGlyphs(context, atlas, font, &fontInfo, firstGlyphIndex, glyphCount)) {
			return(false);
		}

		if (flags & fntCodePointFlags_Kerning) {
			if (!fnt__AddKerning(atlas, fontIndex, &fontInfo, firstGlyphIndex, glyphCount, rawToUnits)) {
				return(false);
			}
		}

		return(true);
	}

	//
	// Layout
	//

	typedef struct fnt__LayoutSetup {
		//! The atlas, for the glyphs looked up on demand
		const fntFontAtlas *atlas;
		//! The glyph that stands in for missing code points, valid after hasReplacementGlyph
		const fntFontGlyph *replacementGlyph;
		//! The line advance, scaled
		float lineAdvance;
		//! The ascent of the first font, scaled
		float ascent;
		//! The descent of the first font, scaled
		float descent;
		//! The advance of a space, normalized, valid after hasSpaceAdvance
		float spaceAdvance;
		//! The Y of the first baseline in Y-down coordinates, scaled
		float firstBaseline;
		//! The replacement glyph was looked up
		bool hasReplacementGlyph;
		//! The space advance was looked up
		bool hasSpaceAdvance;
		//! Apply kerning
		bool useKerning;
		//! Advance by glyph width
		bool advanceByWidth;
	} fnt__LayoutSetup;

	// The metrics of a layout come from the first font of the atlas.
	// Space and replacement glyph are looked up when the text needs them, short texts mostly do not.
	static void fnt__InitLayoutSetup(const fntFontAtlas *atlas, const float charScale, const fntComputeQuadsFlags flags, fnt__LayoutSetup *outSetup) {
		const fntFont *primaryFont = atlas->fonts;
		const float scale = primaryFont->size.inverse * charScale;

		FNT_MEMSET(outSetup, 0, sizeof(*outSetup));
		outSetup->atlas = atlas;
		outSetup->ascent = primaryFont->metrics.ascent * scale;
		outSetup->descent = primaryFont->metrics.descent * scale;
		outSetup->lineAdvance = (primaryFont->metrics.ascent - primaryFont->metrics.descent + primaryFont->metrics.lineGap) * scale;
		outSetup->firstBaseline = (flags & fntComputeQuadsFlags_OriginBaseline) ? 0.0f : outSetup->ascent;
		outSetup->advanceByWidth = (flags & fntComputeQuadsFlags_GlyphAdvancement) != 0;
		outSetup->useKerning = !(flags & fntComputeQuadsFlags_WithoutKerning) && !outSetup->advanceByWidth;
	}

	static float fnt__GetSpaceAdvance(fnt__LayoutSetup *setup) {
		if (!setup->hasSpaceAdvance) {
			const fntFontGlyph *spaceGlyph = fntFindGlyph(setup->atlas, FNT__SPACE_CODEPOINT);
			if (spaceGlyph != NULL) {
				setup->spaceAdvance = spaceGlyph->advance;
			} else {
				const fntFont *primaryFont = setup->atlas->fonts;
				setup->spaceAdvance = primaryFont->metrics.spaceAdvance * primaryFont->size.inverse;
			}
			setup->hasSpaceAdvance = true;
		}
		return(setup->spaceAdvance);
	}

	static const fntFontGlyph *fnt__GetReplacementGlyph(fnt__LayoutSetup *setup) {
		if (!setup->hasReplacementGlyph) {
			const fntFontGlyph *replacementGlyph = fntFindGlyph(setup->atlas, FNT_REPLACEMENT_CODEPOINT);
			if (replacementGlyph == NULL) {
				replacementGlyph = fntFindGlyph(setup->atlas, FNT__QUESTION_MARK_CODEPOINT);
			}
			setup->replacementGlyph = replacementGlyph;
			setup->hasReplacementGlyph = true;
		}
		return(setup->replacementGlyph);
	}

	typedef enum fnt__SpecialAction {
		//! Code point is a glyph
		fnt__SpecialAction_Glyph = 0,
		//! Code point moves the pen
		fnt__SpecialAction_Advance,
		//! Code point starts a new line
		fnt__SpecialAction_NewLine,
		//! Code point is skipped
		fnt__SpecialAction_Skip,
	} fnt__SpecialAction;

	// Everything that is no glyph in the atlas: control characters, line breaks and missing glyphs. The advance is normalized.
	static fnt__SpecialAction fnt__ResolveSpecialCodePoint(fnt__LayoutSetup *setup, const fntCodePoint codePoint, bool *lastWasCarriageReturn, float *outAdvance, const fntFontGlyph **outGlyph) {
		bool wasCarriageReturn = *lastWasCarriageReturn;
		*lastWasCarriageReturn = codePoint == FNT__CARRIAGE_RETURN_CODEPOINT;
		*outAdvance = 0.0f;
		*outGlyph = NULL;
		if (codePoint == FNT__LINE_FEED_CODEPOINT && wasCarriageReturn) {
			return(fnt__SpecialAction_Skip); // CR LF is one line break
		}
		if (fnt__IsLineBreakCodePoint(codePoint)) {
			return(fnt__SpecialAction_NewLine);
		}
		if (codePoint == FNT__TAB_CODEPOINT) {
			float spaceAdvance = fnt__GetSpaceAdvance(setup);
			*outAdvance = spaceAdvance * FNT_TAB_SPACE_COUNT;
			return(fnt__SpecialAction_Advance);
		}
		if (fnt__IsControlCodePoint(codePoint) || fnt__IsZeroWidthCodePoint(codePoint)) {
			return(fnt__SpecialAction_Skip);
		}
		const fntFontGlyph *replacementGlyph = fnt__GetReplacementGlyph(setup);
		if (fnt__IsWhiteSpaceCodePoint(codePoint) || replacementGlyph == NULL) {
			*outAdvance = fnt__GetSpaceAdvance(setup);
			return(fnt__SpecialAction_Advance);
		}
		*outGlyph = replacementGlyph;
		return(fnt__SpecialAction_Glyph);
	}

	// One unsigned compare for FNT__FIRST_PRINTABLE_CODEPOINT <= codePoint <= FNT_MAX_CODEPOINT
	static inline bool fnt__IsLookupCodePoint(const fntCodePoint codePoint) {
		const uint32_t lookupRange = FNT_MAX_CODEPOINT - FNT__FIRST_PRINTABLE_CODEPOINT;
		bool result = (uint32_t)(codePoint - FNT__FIRST_PRINTABLE_CODEPOINT) <= lookupRange;
		return(result);
	}

	// The shared loop of UTF-8 and UTF-32 text: exactly one of utf8 or codePoints is set.
	// The pen moves in normalized units, so a glyph costs one addition on the pen and the scale is applied per quad only.
	static bool fnt__ComputeQuads(const fntFontAtlas *atlas, const uint8_t *utf8, const uint8_t *utf8End, const fntCodePoint *codePoints, const fntCodePoint *codePointsEnd, const float charScale, const fntComputeQuadsFlags flags, const size_t maxQuadCount, fntFontQuad *outQuads, fntTextLayout *outLayout) {
		fnt__LayoutSetup setup;
		fnt__InitLayoutSetup(atlas, charScale, flags, &setup);

		const bool isCartesian = (flags & fntComputeQuadsFlags_Cartesian) != 0;
		const float ySign = isCartesian ? -1.0f : 1.0f;
		const bool useKerning = setup.useKerning;
		const bool advanceByWidth = setup.advanceByWidth;
		const fntFontGlyph *glyphs = atlas->glyphs;
		const uint16_t *blockNumbers = atlas->blockNumbers;
		const fntCodePointBlock *blocks = atlas->blocks;

		float penX = 0.0f;
		float penY = setup.firstBaseline;
		float maxLineWidth = 0.0f;
		uint32_t lineCount = 0;
		uint32_t quadCount = 0;
		uint32_t codePointCount = 0;
		bool lastWasCarriageReturn = false;

		// Ink bounds in Y-down coordinates
		float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;

		const fntFontGlyph *previousGlyph = NULL;
		uint32_t cachedBlockIndex = FNT__INVALID_INDEX;
		const uint32_t *cachedGlyphNumbers = NULL;

		for (;;) {
			fntCodePoint codePoint;
			if (utf8 != NULL) {
				if (utf8 >= utf8End) {
					break;
				}
				codePoint = fnt__NextCodePointFromUTF8(&utf8, utf8End);
			} else {
				if (codePoints >= codePointsEnd) {
					break;
				}
				codePoint = *codePoints++;
			}
			++codePointCount;

			// Lookup through the cached block, code points of one text mostly share a few blocks
			uint32_t glyphNumber = 0;
			if (fnt__IsLookupCodePoint(codePoint)) {
				uint32_t blockIndex = codePoint >> FNT__CODEPOINT_BLOCK_SHIFT;
				if (blockIndex != cachedBlockIndex) {
					cachedBlockIndex = blockIndex;
					uint32_t blockNumber = blockNumbers[blockIndex];
					cachedGlyphNumbers = (blockNumber > 0) ? blocks[blockNumber - 1].glyphNumbers : NULL;
				}
				if (cachedGlyphNumbers != NULL) {
					glyphNumber = cachedGlyphNumbers[codePoint & FNT__CODEPOINT_BLOCK_MASK];
				}
			}

			const fntFontGlyph *glyph;
			if (glyphNumber > 0) {
				glyph = glyphs + (glyphNumber - 1);
				lastWasCarriageReturn = false;
			} else {
				float specialAdvance;
				fnt__SpecialAction action = fnt__ResolveSpecialCodePoint(&setup, codePoint, &lastWasCarriageReturn, &specialAdvance, &glyph);
				if (action != fnt__SpecialAction_Glyph) {
					if (action == fnt__SpecialAction_NewLine) {
						maxLineWidth = FNT__MAX(maxLineWidth, penX);
						penX = 0.0f;
						penY += setup.lineAdvance;
						++lineCount;
					} else {
						penX += specialAdvance;
					}
					previousGlyph = NULL;
					continue;
				}
			}

			float kerning = 0.0f;
			if (useKerning && previousGlyph != NULL) {
				kerning = fnt__GetKerningValue(atlas, previousGlyph, glyph);
			}

			float glyphAdvance = glyph->advance;
			if (!(glyph->flags & fntGlyphFlags_Empty)) {
				float offsetX = glyph->offset.x;
				if (advanceByWidth) {
					offsetX = 0.0f;
					glyphAdvance = glyph->size.w;
				}
				float x0 = (penX + kerning + offsetX) * charScale;
				float y0 = penY + glyph->offset.y * charScale;
				float x1 = x0 + glyph->size.w * charScale;
				float y1 = y0 + glyph->size.h * charScale;

				if (quadCount == 0) {
					minX = x0;
					minY = y0;
					maxX = x1;
					maxY = y1;
				} else {
					minX = FNT__MIN(minX, x0);
					minY = FNT__MIN(minY, y0);
					maxX = FNT__MAX(maxX, x1);
					maxY = FNT__MAX(maxY, y1);
				}

				if (outQuads != NULL && quadCount < maxQuadCount) {
					fntFontQuad *quad = outQuads + quadCount;
					quad->uv[0] = glyph->uvMin;
					quad->uv[1] = glyph->uvMax;
					quad->coords[0].x = x0;
					quad->coords[0].y = y0 * ySign;
					quad->coords[1].x = x1;
					quad->coords[1].y = y1 * ySign;
					quad->bitmapIndex = glyph->bitmapIndex;
					quad->codePoint = glyph->codePoint;
				}
				++quadCount;
			}

			penX += kerning + glyphAdvance;
			previousGlyph = glyph;
		}

		maxLineWidth = FNT__MAX(maxLineWidth, penX);
		if (codePointCount > 0) {
			++lineCount;
		}

		if (outLayout != NULL) {
			FNT_MEMSET(outLayout, 0, sizeof(*outLayout));
			outLayout->bounds.left = minX;
			outLayout->bounds.right = maxX;
			outLayout->bounds.top = minY * ySign;
			outLayout->bounds.bottom = maxY * ySign;
			outLayout->width = maxLineWidth * charScale;
			if (lineCount > 0) {
				outLayout->height = (float)(lineCount - 1) * setup.lineAdvance + (setup.ascent - setup.descent);
			}
			outLayout->baselineOffset = setup.firstBaseline * ySign;
			outLayout->lineCount = lineCount;
			outLayout->quadCount = quadCount;
			outLayout->codePointCount = codePointCount;
		}

		bool result = (outQuads == NULL) || (quadCount <= maxQuadCount);
		return(result);
	}

	static bool fnt__IsValidLayoutAtlas(const fntFontAtlas *atlas, const float charScale) {
		if (!fnt__IsValidFontAtlas(atlas) || atlas->fontCount == 0 || charScale <= 0.0f) {
			return(false);
		}
		return(true);
	}

	fnt_api bool fntComputeQuadsFromUTF8(const fntFontAtlas *atlas, const char *utf8, const size_t utf8Length, const float charScale, const fntComputeQuadsFlags flags, const size_t maxQuadCount, fntFontQuad *outQuads, fntTextLayout *outLayout) {
		if (!fnt__IsValidLayoutAtlas(atlas, charScale) || (utf8 == NULL && utf8Length > 0)) {
			return(false);
		}
		// An empty string still needs a non-null cursor to take the UTF-8 path
		const char *text = (utf8 != NULL) ? utf8 : "";
		const uint8_t *start = (const uint8_t *)text;
		const uint8_t *end = start + utf8Length;
		bool result = fnt__ComputeQuads(atlas, start, end, NULL, NULL, charScale, flags, maxQuadCount, outQuads, outLayout);
		return(result);
	}

	fnt_api bool fntComputeQuadsFromCodePoints(const fntFontAtlas *atlas, const fntCodePoint *codePoints, const size_t codePointCount, const float charScale, const fntComputeQuadsFlags flags, const size_t maxQuadCount, fntFontQuad *outQuads, fntTextLayout *outLayout) {
		if (!fnt__IsValidLayoutAtlas(atlas, charScale) || (codePoints == NULL && codePointCount > 0)) {
			return(false);
		}
		static const fntCodePoint emptyText[1] = FNT__ZERO_INIT;
		const fntCodePoint *start = (codePoints != NULL) ? codePoints : emptyText;
		const fntCodePoint *end = start + codePointCount;
		bool result = fnt__ComputeQuads(atlas, NULL, NULL, start, end, charScale, flags, maxQuadCount, outQuads, outLayout);
		return(result);
	}

	// Same walk as fnt__ComputeQuads without quads and bounds
	fnt_api fntTextSize fntComputeTextSizeFromUTF8(const fntFontAtlas *atlas, const char *utf8, const size_t utf8Length, const float charScale, const fntComputeQuadsFlags flags) {
		fntTextSize result = FNT__ZERO_INIT;
		if (!fnt__IsValidLayoutAtlas(atlas, charScale) || utf8 == NULL || utf8Length == 0) {
			return(result);
		}

		fnt__LayoutSetup setup;
		fnt__InitLayoutSetup(atlas, charScale, flags, &setup);

		const bool useKerning = setup.useKerning;
		const bool advanceByWidth = setup.advanceByWidth;
		const fntFontGlyph *glyphs = atlas->glyphs;
		const uint16_t *blockNumbers = atlas->blockNumbers;
		const fntCodePointBlock *blocks = atlas->blocks;
		const uint8_t *cursor = (const uint8_t *)utf8;
		const uint8_t *end = cursor + utf8Length;

		float penX = 0.0f;
		float maxLineWidth = 0.0f;
		uint32_t lineCount = 1;
		bool lastWasCarriageReturn = false;
		const fntFontGlyph *previousGlyph = NULL;
		uint32_t cachedBlockIndex = FNT__INVALID_INDEX;
		const uint32_t *cachedGlyphNumbers = NULL;

		while (cursor < end) {
			fntCodePoint codePoint = fnt__NextCodePointFromUTF8(&cursor, end);

			uint32_t glyphNumber = 0;
			if (fnt__IsLookupCodePoint(codePoint)) {
				uint32_t blockIndex = codePoint >> FNT__CODEPOINT_BLOCK_SHIFT;
				if (blockIndex != cachedBlockIndex) {
					cachedBlockIndex = blockIndex;
					uint32_t blockNumber = blockNumbers[blockIndex];
					cachedGlyphNumbers = (blockNumber > 0) ? blocks[blockNumber - 1].glyphNumbers : NULL;
				}
				if (cachedGlyphNumbers != NULL) {
					glyphNumber = cachedGlyphNumbers[codePoint & FNT__CODEPOINT_BLOCK_MASK];
				}
			}

			const fntFontGlyph *glyph;
			if (glyphNumber > 0) {
				glyph = glyphs + (glyphNumber - 1);
				lastWasCarriageReturn = false;
			} else {
				float specialAdvance;
				fnt__SpecialAction action = fnt__ResolveSpecialCodePoint(&setup, codePoint, &lastWasCarriageReturn, &specialAdvance, &glyph);
				if (action != fnt__SpecialAction_Glyph) {
					if (action == fnt__SpecialAction_NewLine) {
						maxLineWidth = FNT__MAX(maxLineWidth, penX);
						penX = 0.0f;
						++lineCount;
					} else {
						penX += specialAdvance;
					}
					previousGlyph = NULL;
					continue;
				}
			}

			float kerning = 0.0f;
			if (useKerning && previousGlyph != NULL) {
				kerning = fnt__GetKerningValue(atlas, previousGlyph, glyph);
			}

			float glyphAdvance = glyph->advance;
			if (advanceByWidth && !(glyph->flags & fntGlyphFlags_Empty)) {
				glyphAdvance = glyph->size.w;
			}
			penX += kerning + glyphAdvance;
			previousGlyph = glyph;
		}

		maxLineWidth = FNT__MAX(maxLineWidth, penX);

		const bool isCartesian = (flags & fntComputeQuadsFlags_Cartesian) != 0;
		const float ySign = isCartesian ? -1.0f : 1.0f;
		result.totalWidth = maxLineWidth * charScale;
		result.totalHeight = (float)(lineCount - 1) * setup.lineAdvance + (setup.ascent - setup.descent);
		result.baselineOffset = setup.firstBaseline * ySign;
		result.lineCount = lineCount;
		return(result);
	}

	//
	// Misc
	//

	typedef struct {
		FNT_FILE_HANDLE handle;
	} fnt__SaveBitmapFileContext;

	static void fnt__SaveBitmapDataFunc(void *context, void *data, int size) {
		fnt__SaveBitmapFileContext *fileContext = (fnt__SaveBitmapFileContext *)context;
		FNT_WRITE_TO_FILE(fileContext->handle, data, size);
	}

	fnt_api bool fntSaveBitmapToFile(const fntBitmap *bitmap, const char *filePath) {
		if (bitmap == NULL || bitmap->pixels == NULL || filePath == NULL) {
			return(false);
		}
		fnt__SaveBitmapFileContext context = FNT__ZERO_INIT;
		context.handle = FNT_CREATE_BINARY_FILE(filePath, &context.handle);
		if (!context.handle) {
			return(false);
		}

		const int alphaComponentCount = 1;
		const int rgbComponentCount = 3;
		int components = bitmap->format == fntFontBitmapFormat_Alpha8 ? alphaComponentCount : rgbComponentCount;
		stbi_write_bmp_to_func(fnt__SaveBitmapDataFunc, &context, bitmap->width, bitmap->height, components, bitmap->pixels);

		FNT_CLOSE_FILE(context.handle);
		return(true);
	}

	fnt_api fntFontSize fntCreateFontSize(const float size) {
		fntFontSize result;
		result.value = size;
		result.inverse = (size > 0) ? 1.0f / size : 0.0f;
		return(result);
	}

	fnt_api bool fntGetFontMetrics(const fntFontAtlas *atlas, const uint32_t fontIndex, const float charScale, fntFontMetrics *outMetrics) {
		if (!fnt__IsValidFontAtlas(atlas) || !fnt__IsValidFontIndex(atlas, fontIndex) || outMetrics == NULL) {
			return(false);
		}

		const fntFont *font = atlas->fonts + fontIndex;

		const float scale = font->size.inverse * charScale;

		fntFontMetrics newMetrics;
		newMetrics.ascent = font->metrics.ascent * scale;
		newMetrics.descent = font->metrics.descent * scale;
		newMetrics.lineGap = font->metrics.lineGap * scale;
		newMetrics.spaceAdvance = font->metrics.spaceAdvance * scale;

		*outMetrics = newMetrics;
		return(true);
	}

#ifdef __cplusplus
}
#endif

#endif // FNT_IMPLEMENTATION
