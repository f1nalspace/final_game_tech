/*
-------------------------------------------------------------------------------
Name:
	FNT-Demo | Text Renderer

Description:
	Renders english, german and japanese text with final_font.h through plain OpenGL without shaders.

	Noto Sans covers latin, german, typographic punctuation, currency signs and arrows,
	Klee One covers the japanese kana, kanji, CJK punctuation and full-width forms.
	Both fonts go into one atlas, the code points the first font lacks are taken from the second.
	The 7910 kanji of Klee One need many textures, the atlas view shows them one by one.

	Keys:
		1-5         Switch the sample text
		Tab         Text view / atlas view
		Up/Down     Text size (mouse wheel too)
		Left/Right  Previous/next atlas texture
		K           Kerning on/off
		B           Glyph boxes, baselines and bounds on/off

Requirements:
	- C99 Compiler
	- Final Platform Layer
	- Final Dynamic OpenGL
	- Final Font

Author:
	Torsten Spaete

Changelog:
	## 2026-12-18
	- Initial version

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#define FPL_IMPLEMENTATION
#define FPL_LOGGING
#define FPL_NO_VIDEO_VULKAN
#include <final_platform_layer.h>

#define FGL_IMPLEMENTATION
#include <final_dynamic_opengl.h>

#define FNT_IMPLEMENTATION
#include <final_font.h>

#include <final_fonts.h> // Noto Sans
#include <font_kleeone_regular.h> // Klee One

//
// Settings
//

//! Pixel height the text atlas is rendered at, larger text gets blurry, smaller text is scaled down
static const float TextBakeHeight = 48.0f;
//! Width and height of every texture of the text atlas
static const uint32_t TextBitmapSize = 1024;
//! Pixel height of the status lines, drawn at exactly this height so they stay sharp
static const float StatusBakeHeight = 18.0f;
//! Width and height of every texture of the status atlas
static const uint32_t StatusBitmapSize = 512;

static const float DefaultTextHeight = 32.0f;
static const float MinTextHeight = 8.0f;
static const float MaxTextHeight = 160.0f;
static const float TextHeightStep = 4.0f;

//! Distance to the window border and between the blocks
static const float Margin = 16.0f;

//! Smoothing of the displayed layout time, the share of the newest sample
static const double LayoutTimeSmoothing = 0.05;

#define MaxQuadCount 4096

static const char *NotoSansName = "Noto Sans";
static const char *KleeOneName = "Klee One";

typedef struct FontColor {
	float r;
	float g;
	float b;
	float a;
} FontColor;

static const FontColor BackgroundColor = { 0.11f, 0.12f, 0.15f, 1.0f };
static const FontColor TextColor = { 0.95f, 0.95f, 0.92f, 1.0f };
static const FontColor StatusColor = { 0.60f, 0.78f, 1.00f, 1.0f };
static const FontColor HelpColor = { 0.62f, 0.64f, 0.68f, 1.0f };
static const FontColor QuadBoxColor = { 1.0f, 0.2f, 1.0f, 0.6f };
static const FontColor InkBoundsColor = { 0.2f, 1.0f, 0.3f, 0.9f };
static const FontColor BaselineColor = { 1.0f, 0.3f, 0.3f, 0.8f };
static const FontColor AscentColor = { 0.3f, 0.6f, 1.0f, 0.5f };
static const FontColor AtlasBackgroundColor = { 0.0f, 0.0f, 0.0f, 1.0f };
static const FontColor AtlasBorderColor = { 0.5f, 0.5f, 0.5f, 1.0f };
static const FontColor GlyphRectColor = { 0.2f, 1.0f, 0.3f, 0.5f };

//
// Fonts and ranges
//

typedef struct EmbeddedFont {
	const char *name;
	const uint8_t *data;
	size_t size;
} EmbeddedFont;

typedef struct FontRange {
	const char *fontName;
	fntCodePoint first;
	fntCodePoint last;
	fntCodePointFlags flags;
} FontRange;

// Order matters: a code point goes to the first range whose font has it
static const FontRange TextRanges[] = {
	{ "Noto Sans", 0x0020, 0x007E, fntCodePointFlags_Kerning }, // Basic Latin
	{ "Noto Sans", 0x00A0, 0x017F, fntCodePointFlags_Kerning }, // Latin-1 Supplement, Latin Extended-A
	{ "Noto Sans", 0x1E00, 0x1EFF, fntCodePointFlags_None }, // Latin Extended Additional (capital sharp s)
	{ "Noto Sans", 0x2000, 0x206F, fntCodePointFlags_None }, // General Punctuation
	{ "Noto Sans", 0x20A0, 0x20BF, fntCodePointFlags_None }, // Currency Symbols
	{ "Noto Sans", 0x2100, 0x214F, fntCodePointFlags_None }, // Letterlike Symbols
	{ "Noto Sans", 0x2190, 0x21FF, fntCodePointFlags_None }, // Arrows
	{ "Noto Sans", 0xFFFD, 0xFFFD, fntCodePointFlags_None }, // Replacement Character
	{ "Klee One", 0x25A0, 0x25FF, fntCodePointFlags_None }, // Geometric Shapes
	{ "Klee One", 0x3000, 0x303F, fntCodePointFlags_None }, // CJK Symbols and Punctuation
	{ "Klee One", 0x3040, 0x309F, fntCodePointFlags_None }, // Hiragana
	{ "Klee One", 0x30A0, 0x30FF, fntCodePointFlags_None }, // Katakana
	{ "Klee One", 0x4E00, 0x9FFF, fntCodePointFlags_None }, // CJK Unified Ideographs
	{ "Klee One", 0xFF00, 0xFFEF, fntCodePointFlags_None }, // Halfwidth and Fullwidth Forms
};

static const FontRange StatusRanges[] = {
	{ "Noto Sans", 0x0020, 0x007E, fntCodePointFlags_Kerning }, // Basic Latin
	{ "Noto Sans", 0x00A0, 0x00FF, fntCodePointFlags_Kerning }, // Latin-1 Supplement
	{ "Noto Sans", 0x2000, 0x206F, fntCodePointFlags_None }, // General Punctuation
	{ "Noto Sans", 0x2190, 0x21FF, fntCodePointFlags_None }, // Arrows
};

//
// Sample texts, UTF-8 as escapes so every compiler reads them the same, the readable text is above each line
//

static const char *SampleNames[] = { "Mixed", "English", "Deutsch", "Japanese", "Fallback" };

static const char *SampleTexts[] = {
	// Mixed
	// Final Font – Unicode text rendering
	"Final Font \xE2\x80\x93 Unicode text rendering\n"
	// English: The quick brown fox jumps over the lazy dog.
	"English: The quick brown fox jumps over the lazy dog.\n"
	// Deutsch: Zwölf Boxkämpfer jagen Viktor quer über den großen Sylter Deich.
	"Deutsch: Zw\xC3\xB6lf Boxk\xC3\xA4mpfer jagen Viktor quer \xC3\xBC" "ber den gro\xC3\x9F" "en Sylter Deich.\n"
	// 日本語：いろはにほへと　ちりぬるを　わかよたれそ　つねならむ
	"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xEF\xBC\x9A\xE3\x81\x84\xE3\x82\x8D\xE3\x81\xAF\xE3\x81\xAB\xE3\x81\xBB\xE3\x81\xB8\xE3\x81\xA8\xE3\x80\x80\xE3\x81\xA1\xE3\x82\x8A\xE3\x81\xAC\xE3\x82\x8B\xE3\x82\x92\xE3\x80\x80\xE3\x82\x8F\xE3\x81\x8B\xE3\x82\x88\xE3\x81\x9F\xE3\x82\x8C\xE3\x81\x9D\xE3\x80\x80\xE3\x81\xA4\xE3\x81\xAD\xE3\x81\xAA\xE3\x82\x89\xE3\x82\x80\n"
	// Mixed: „Grüße“ aus 東京 – “Hello” from ベルリン! 3½ € · 100 ¥ … ™
	"Mixed: \xE2\x80\x9EGr\xC3\xBC\xC3\x9F" "e\xE2\x80\x9C aus \xE6\x9D\xB1\xE4\xBA\xAC \xE2\x80\x93 \xE2\x80\x9CHello\xE2\x80\x9D from \xE3\x83\x99\xE3\x83\xAB\xE3\x83\xAA\xE3\x83\xB3! 3\xC2\xBD \xE2\x82\xAC \xC2\xB7 100 \xC2\xA5 \xE2\x80\xA6 \xE2\x84\xA2"
	,
	// English
	// Sphinx of black quartz, judge my vow!
	"Sphinx of black quartz, judge my vow!\n"
	// Pack my box with five dozen liquor jugs.
	"Pack my box with five dozen liquor jugs.\n"
	// Kerning: AVATAR, Wavy Toast, LT, To, Yo, Te, P.
	"Kerning: AVATAR, Wavy Toast, LT, To, Yo, Te, P.\n"
	// “Typography” – it’s all about the details…
	"\xE2\x80\x9CTypography\xE2\x80\x9D \xE2\x80\x93 it\xE2\x80\x99s all about the details\xE2\x80\xA6"
	,
	// Deutsch
	// Falsches Üben von Xylophonmusik quält jeden größeren Zwerg.
	"Falsches \xC3\x9C" "ben von Xylophonmusik qu\xC3\xA4lt jeden gr\xC3\xB6\xC3\x9F" "eren Zwerg.\n"
	// Fünf große Ölgemälde für Ärzte & Übersetzer: 1.234,56 €
	"F\xC3\xBCnf gro\xC3\x9F" "e \xC3\x96lgem\xC3\xA4lde f\xC3\xBCr \xC3\x84rzte & \xC3\x9C" "bersetzer: 1.234,56 \xE2\x82\xAC\n"
	// „Anführungszeichen“, ‚einfache‘ und »Guillemets«
	"\xE2\x80\x9E" "Anf\xC3\xBChrungszeichen\xE2\x80\x9C, \xE2\x80\x9A" "einfache\xE2\x80\x98 und \xC2\xBBGuillemets\xC2\xAB\n"
	// Straße, Maßkrug, weiß – ß und ẞ
	"Stra\xC3\x9F" "e, Ma\xC3\x9Fkrug, wei\xC3\x9F \xE2\x80\x93 \xC3\x9F und \xE1\xBA\x9E"
	,
	// Japanese
	// 吾輩は猫である。名前はまだ無い。
	"\xE5\x90\xBE\xE8\xBC\xA9\xE3\x81\xAF\xE7\x8C\xAB\xE3\x81\xA7\xE3\x81\x82\xE3\x82\x8B\xE3\x80\x82\xE5\x90\x8D\xE5\x89\x8D\xE3\x81\xAF\xE3\x81\xBE\xE3\x81\xA0\xE7\x84\xA1\xE3\x81\x84\xE3\x80\x82\n"
	// どこで生れたかとんと見当がつかぬ。
	"\xE3\x81\xA9\xE3\x81\x93\xE3\x81\xA7\xE7\x94\x9F\xE3\x82\x8C\xE3\x81\x9F\xE3\x81\x8B\xE3\x81\xA8\xE3\x82\x93\xE3\x81\xA8\xE8\xA6\x8B\xE5\xBD\x93\xE3\x81\x8C\xE3\x81\xA4\xE3\x81\x8B\xE3\x81\xAC\xE3\x80\x82\n"
	// カタカナ：アイウエオ・カキクケコ・サシスセソ
	"\xE3\x82\xAB\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A\xEF\xBC\x9A\xE3\x82\xA2\xE3\x82\xA4\xE3\x82\xA6\xE3\x82\xA8\xE3\x82\xAA\xE3\x83\xBB\xE3\x82\xAB\xE3\x82\xAD\xE3\x82\xAF\xE3\x82\xB1\xE3\x82\xB3\xE3\x83\xBB\xE3\x82\xB5\xE3\x82\xB7\xE3\x82\xB9\xE3\x82\xBB\xE3\x82\xBD\n"
	// 全角：ＡＢＣ　１２３　「かぎかっこ」　▶　●　■
	"\xE5\x85\xA8\xE8\xA7\x92\xEF\xBC\x9A\xEF\xBC\xA1\xEF\xBC\xA2\xEF\xBC\xA3\xE3\x80\x80\xEF\xBC\x91\xEF\xBC\x92\xEF\xBC\x93\xE3\x80\x80\xE3\x80\x8C\xE3\x81\x8B\xE3\x81\x8E\xE3\x81\x8B\xE3\x81\xA3\xE3\x81\x93\xE3\x80\x8D\xE3\x80\x80\xE2\x96\xB6\xE3\x80\x80\xE2\x97\x8F\xE3\x80\x80\xE2\x96\xA0"
	,
	// Fallback
	// Missing glyphs become U+FFFD: 🙂 한국어 ⚽
	"Missing glyphs become U+FFFD: \xF0\x9F\x99\x82 \xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4 \xE2\x9A\xBD\n"
	// Broken UTF-8 becomes U+FFFD too: @BROKEN@
	"Broken UTF-8 becomes U+FFFD too: \xC0\xAF \xED\xA0\x80 \xF0\x9F\x98\n"
	// Tabs:<tab>one<tab>two<tab>three
	"Tabs:\tone\ttwo\tthree\n"
	// Zero width space between A<ZWSP>B, line separator next<LS>and done.
	"Zero width space between A\xE2\x80\x8B" "B, line separator next\xE2\x80\xA8" "and done."
	,
};

fplStaticAssert(fplArrayCount(SampleNames) == fplArrayCount(SampleTexts));

//
// App
//

typedef struct TextAtlas {
	fntFontAtlas atlas;
	GLuint *textures;
	const char *name;
	double bakeMilliseconds;
} TextAtlas;

typedef struct AtlasTextureRef {
	const TextAtlas *textAtlas;
	uint32_t bitmapIndex;
} AtlasTextureRef;

typedef enum ViewMode {
	ViewMode_Text = 0,
	ViewMode_Atlas,
} ViewMode;

typedef struct AppState {
	EmbeddedFont fonts[2];
	TextAtlas textAtlas;
	TextAtlas statusAtlas;
	AtlasTextureRef *atlasTextures;
	uint32_t atlasTextureCount;
	fntFontQuad *quads;
	double layoutMicroseconds;
	float textHeight;
	ViewMode viewMode;
	uint32_t sampleIndex;
	uint32_t atlasTextureIndex;
	bool withKerning;
	bool showBoxes;
} AppState;

static const EmbeddedFont *FindEmbeddedFont(const AppState *app, const char *name) {
	for (uint32_t fontIndex = 0; fontIndex < fplArrayCount(app->fonts); ++fontIndex) {
		const EmbeddedFont *font = app->fonts + fontIndex;
		if (fplIsStringEqual(font->name, name)) {
			return font;
		}
	}
	return fpl_null;
}

static GLuint CreateAlphaTexture(const fntBitmap *bitmap) {
	GLuint result = 0;
	glGenTextures(1, &result);
	glBindTexture(GL_TEXTURE_2D, result);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA8, bitmap->width, bitmap->height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, bitmap->pixels);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D, 0);
	return result;
}

static bool BuildTextAtlas(const AppState *app, const char *name, const FontRange *ranges, const uint32_t rangeCount, const float bakeHeight, const uint32_t bitmapSize, TextAtlas *outAtlas) {
	fplClearStruct(outAtlas);
	outAtlas->name = name;
	if (!fntInitFontAtlas(&outAtlas->atlas)) {
		return false;
	}

	fplTimestamp startTime = fplTimestampQuery();

	fntFontContext *context = fntCreateFontContext(bitmapSize);
	if (context == fpl_null) {
		return false;
	}
	const fntFontSize fontSize = fntCreateFontSize(bakeHeight);
	bool result = true;
	for (uint32_t rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex) {
		const FontRange *range = ranges + rangeIndex;
		uint32_t fontIndex = fntGetFontIndex(&outAtlas->atlas, range->fontName, fontSize);
		if (fontIndex == UINT32_MAX) {
			const EmbeddedFont *embeddedFont = FindEmbeddedFont(app, range->fontName);
			if (embeddedFont == fpl_null) {
				result = false;
				break;
			}
			fntFontData fontData = fplZeroInit;
			fontData.data = embeddedFont->data;
			fontData.size = embeddedFont->size;
			fontData.name = embeddedFont->name;
			fontIndex = fntAddFont(&outAtlas->atlas, &fontData, fontSize);
		}
		if (fontIndex == UINT32_MAX || !fntAddCodePoints(context, &outAtlas->atlas, fontIndex, range->first, range->last, range->flags)) {
			result = false;
			break;
		}
	}
	fntReleaseFontContext(context);

	fplTimestamp endTime = fplTimestampQuery();
	fplSeconds bakeSeconds = fplTimestampElapsed(startTime, endTime);
	outAtlas->bakeMilliseconds = bakeSeconds * 1000.0;

	if (!result) {
		return false;
	}

	uint32_t textureCount = fplMax(1, outAtlas->atlas.bitmapCount);
	outAtlas->textures = (GLuint *)fplMemoryAllocate(sizeof(GLuint) * textureCount);
	for (uint32_t bitmapIndex = 0; bitmapIndex < outAtlas->atlas.bitmapCount; ++bitmapIndex) {
		const fntBitmap *bitmap = outAtlas->atlas.bitmaps + bitmapIndex;
		outAtlas->textures[bitmapIndex] = CreateAlphaTexture(bitmap);
	}

	fplConsoleFormatOut("Atlas '%s': %u glyphs from %u pages in %u textures of %ux%u, baked in %.1f ms\n", name, outAtlas->atlas.glyphCount, outAtlas->atlas.pageCount, outAtlas->atlas.bitmapCount, bitmapSize, bitmapSize, outAtlas->bakeMilliseconds);
	return true;
}

static void ReleaseTextAtlas(TextAtlas *textAtlas) {
	if (textAtlas->textures != fpl_null) {
		glDeleteTextures((GLsizei)textAtlas->atlas.bitmapCount, textAtlas->textures);
		fplMemoryFree(textAtlas->textures);
	}
	fntFreeFontAtlas(&textAtlas->atlas);
	fplClearStruct(textAtlas);
}

static bool InitApp(AppState *app) {
	app->fonts[0].name = NotoSansName;
	app->fonts[0].data = ptr_fontNotoSansRegular;
	app->fonts[0].size = sizeOf_fontNotoSansRegular;
	app->fonts[1].name = KleeOneName;
	app->fonts[1].data = (const uint8_t *)fontKleeOneRegularData;
	app->fonts[1].size = fontKleeOneRegularSize;

	app->textHeight = DefaultTextHeight;
	app->withKerning = true;
	app->viewMode = ViewMode_Text;

	app->quads = (fntFontQuad *)fplMemoryAllocate(sizeof(fntFontQuad) * MaxQuadCount);
	if (app->quads == fpl_null) {
		return false;
	}

	GLint maxTextureSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
	if (maxTextureSize < (GLint)TextBitmapSize) {
		fplConsoleFormatError("Textures of %u pixels needed, the driver supports %d only\n", TextBitmapSize, maxTextureSize);
		return false;
	}

	if (!BuildTextAtlas(app, "Text", TextRanges, fplArrayCount(TextRanges), TextBakeHeight, TextBitmapSize, &app->textAtlas)) {
		fplConsoleError("Failed building the text atlas\n");
		return false;
	}
	if (!BuildTextAtlas(app, "Status", StatusRanges, fplArrayCount(StatusRanges), StatusBakeHeight, StatusBitmapSize, &app->statusAtlas)) {
		fplConsoleError("Failed building the status atlas\n");
		return false;
	}

	// The atlas view walks through the textures of both atlases
	app->atlasTextureCount = app->textAtlas.atlas.bitmapCount + app->statusAtlas.atlas.bitmapCount;
	app->atlasTextures = (AtlasTextureRef *)fplMemoryAllocate(sizeof(AtlasTextureRef) * fplMax(1, app->atlasTextureCount));
	uint32_t refIndex = 0;
	const TextAtlas *atlases[] = { &app->textAtlas, &app->statusAtlas };
	for (uint32_t atlasIndex = 0; atlasIndex < fplArrayCount(atlases); ++atlasIndex) {
		const TextAtlas *textAtlas = atlases[atlasIndex];
		for (uint32_t bitmapIndex = 0; bitmapIndex < textAtlas->atlas.bitmapCount; ++bitmapIndex) {
			app->atlasTextures[refIndex].textAtlas = textAtlas;
			app->atlasTextures[refIndex].bitmapIndex = bitmapIndex;
			++refIndex;
		}
	}

	return true;
}

static void ReleaseApp(AppState *app) {
	ReleaseTextAtlas(&app->statusAtlas);
	ReleaseTextAtlas(&app->textAtlas);
	if (app->atlasTextures != fpl_null) {
		fplMemoryFree(app->atlasTextures);
	}
	if (app->quads != fpl_null) {
		fplMemoryFree(app->quads);
	}
}

//
// Drawing
//

static void SetColor(const FontColor color) {
	glColor4f(color.r, color.g, color.b, color.a);
}

static void DrawRectangle(const float left, const float top, const float right, const float bottom, const bool isFilled) {
	glBegin(isFilled ? GL_QUADS : GL_LINE_LOOP);
	glVertex2f(right, top);
	glVertex2f(left, top);
	glVertex2f(left, bottom);
	glVertex2f(right, bottom);
	glEnd();
}

static void DrawHorizontalLine(const float left, const float right, const float y) {
	glBegin(GL_LINES);
	glVertex2f(left, y);
	glVertex2f(right, y);
	glEnd();
}

// Draws the quads, one glBegin/glEnd per run of quads that share a texture
static void DrawQuads(const TextAtlas *textAtlas, const fntFontQuad *quads, const uint32_t quadCount, const float x, const float y, const FontColor color) {
	glEnable(GL_TEXTURE_2D);
	SetColor(color);
	uint32_t boundBitmapIndex = UINT32_MAX;
	for (uint32_t quadIndex = 0; quadIndex < quadCount; ++quadIndex) {
		const fntFontQuad *quad = quads + quadIndex;
		if (quad->bitmapIndex != boundBitmapIndex) {
			if (boundBitmapIndex != UINT32_MAX) {
				glEnd();
			}
			boundBitmapIndex = quad->bitmapIndex;
			glBindTexture(GL_TEXTURE_2D, textAtlas->textures[boundBitmapIndex]);
			glBegin(GL_QUADS);
		}
		float x0 = x + quad->coords[0].x;
		float y0 = y + quad->coords[0].y;
		float x1 = x + quad->coords[1].x;
		float y1 = y + quad->coords[1].y;
		glTexCoord2f(quad->uv[1].u, quad->uv[0].v); glVertex2f(x1, y0);
		glTexCoord2f(quad->uv[0].u, quad->uv[0].v); glVertex2f(x0, y0);
		glTexCoord2f(quad->uv[0].u, quad->uv[1].v); glVertex2f(x0, y1);
		glTexCoord2f(quad->uv[1].u, quad->uv[1].v); glVertex2f(x1, y1);
	}
	if (boundBitmapIndex != UINT32_MAX) {
		glEnd();
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);
}

// Lays out and draws UTF-8 text with its line box top-left at x, y in a Y-down projection
static fntTextLayout DrawText(AppState *app, const TextAtlas *textAtlas, const char *text, const float x, const float y, const float charHeight, const fntComputeQuadsFlags flags, const FontColor color) {
	fntTextLayout layout = fplZeroInit;
	size_t textLength = fplGetStringLength(text);
	fntComputeQuadsFromUTF8(&textAtlas->atlas, text, textLength, charHeight, flags, MaxQuadCount, app->quads, &layout);
	uint32_t drawCount = fplMin(layout.quadCount, (uint32_t)MaxQuadCount);
	DrawQuads(textAtlas, app->quads, drawCount, x, y, color);
	return layout;
}

static void DrawLayoutBoxes(const AppState *app, const fntTextLayout *layout, const float x, const float y, const float charHeight) {
	fntFontMetrics metrics = fplZeroInit;
	fntGetFontMetrics(&app->textAtlas.atlas, 0, charHeight, &metrics);
	float lineAdvance = metrics.ascent - metrics.descent + metrics.lineGap;
	float right = x + layout->width;

	for (uint32_t lineIndex = 0; lineIndex < layout->lineCount; ++lineIndex) {
		float baseline = y + layout->baselineOffset + lineAdvance * (float)lineIndex;
		SetColor(AscentColor);
		DrawHorizontalLine(x, right, baseline - metrics.ascent);
		SetColor(BaselineColor);
		DrawHorizontalLine(x, right, baseline);
	}

	SetColor(QuadBoxColor);
	uint32_t drawCount = fplMin(layout->quadCount, (uint32_t)MaxQuadCount);
	for (uint32_t quadIndex = 0; quadIndex < drawCount; ++quadIndex) {
		const fntFontQuad *quad = app->quads + quadIndex;
		DrawRectangle(x + quad->coords[0].x, y + quad->coords[0].y, x + quad->coords[1].x, y + quad->coords[1].y, false);
	}

	SetColor(InkBoundsColor);
	DrawRectangle(x + layout->bounds.left, y + layout->bounds.top, x + layout->bounds.right, y + layout->bounds.bottom, false);
}

static float GetStatusLineAdvance(const AppState *app) {
	fntFontMetrics metrics = fplZeroInit;
	fntGetFontMetrics(&app->statusAtlas.atlas, 0, StatusBakeHeight, &metrics);
	float result = metrics.ascent - metrics.descent + metrics.lineGap;
	return result;
}

static void RenderTextView(AppState *app, const float width, const float height) {
	const char *text = SampleTexts[app->sampleIndex];
	size_t textLength = fplGetStringLength(text);
	float statusLineAdvance = GetStatusLineAdvance(app);

	fntComputeQuadsFlags flags = fntComputeQuadsFlags_None;
	if (!app->withKerning) {
		flags |= fntComputeQuadsFlags_WithoutKerning;
	}

	// Layout once on its own to time it, the quads are drawn right after
	fntTextLayout layout = fplZeroInit;
	fplTimestamp layoutStart = fplTimestampQuery();
	fntComputeQuadsFromUTF8(&app->textAtlas.atlas, text, textLength, app->textHeight, flags, MaxQuadCount, app->quads, &layout);
	fplTimestamp layoutEnd = fplTimestampQuery();
	const double microsecondsPerSecond = 1000000.0;
	double layoutMicroseconds = fplTimestampElapsed(layoutStart, layoutEnd) * microsecondsPerSecond;
	app->layoutMicroseconds = app->layoutMicroseconds * (1.0 - LayoutTimeSmoothing) + layoutMicroseconds * LayoutTimeSmoothing;

	float textX = Margin;
	float textY = Margin * 2.0f + statusLineAdvance;
	uint32_t drawCount = fplMin(layout.quadCount, (uint32_t)MaxQuadCount);
	DrawQuads(&app->textAtlas, app->quads, drawCount, textX, textY, TextColor);
	if (app->showBoxes) {
		DrawLayoutBoxes(app, &layout, textX, textY, app->textHeight);
	}

	char status[256];
	fplStringFormat(status, fplArrayCount(status), "Text %u/%u \xE2\x80\x93 %s \xC2\xB7 %.0f px \xC2\xB7 Kerning %s \xC2\xB7 %u code points, %u quads, %u lines \xC2\xB7 Layout %.1f \xC2\xB5s", app->sampleIndex + 1, (uint32_t)fplArrayCount(SampleTexts), SampleNames[app->sampleIndex], app->textHeight, app->withKerning ? "on" : "off", layout.codePointCount, layout.quadCount, layout.lineCount, app->layoutMicroseconds);
	DrawText(app, &app->statusAtlas, status, Margin, Margin, StatusBakeHeight, fntComputeQuadsFlags_None, StatusColor);

	const char *help = "1\xE2\x80\x93" "5 Text \xC2\xB7 \xE2\x86\x91\xE2\x86\x93 Size \xC2\xB7 K Kerning \xC2\xB7 B Boxes \xC2\xB7 Tab Atlas textures";
	DrawText(app, &app->statusAtlas, help, Margin, height - Margin - statusLineAdvance, StatusBakeHeight, fntComputeQuadsFlags_None, HelpColor);
	(void)width;
}

static void RenderAtlasView(AppState *app, const float width, const float height) {
	float statusLineAdvance = GetStatusLineAdvance(app);
	if (app->atlasTextureCount == 0) {
		DrawText(app, &app->statusAtlas, "No atlas textures", Margin, Margin, StatusBakeHeight, fntComputeQuadsFlags_None, StatusColor);
		return;
	}

	const AtlasTextureRef *textureRef = app->atlasTextures + app->atlasTextureIndex;
	const TextAtlas *textAtlas = textureRef->textAtlas;
	const fntFontAtlas *atlas = &textAtlas->atlas;
	const uint32_t bitmapIndex = textureRef->bitmapIndex;
	const fntBitmap *bitmap = atlas->bitmaps + bitmapIndex;

	// Glyphs of this texture per page, wrapped into lines that fit the window
	const char *pageSeparator = " \xC2\xB7 ";
	const float maxLineWidth = width - Margin * 2.0f;
	uint32_t textureGlyphCount = 0;
	uint32_t pageInfoLineCount = 1;
	char pageInfo[1024] = fplZeroInit;
	size_t pageInfoLength = 0;
	size_t lineStart = 0;
	for (uint32_t pageIndex = 0; pageIndex < atlas->pageCount; ++pageIndex) {
		const fntFontPage *page = atlas->pages + pageIndex;
		uint32_t pageGlyphCount = 0;
		for (uint32_t glyphOffset = 0; glyphOffset < page->glyphCount; ++glyphOffset) {
			const fntFontGlyph *glyph = atlas->glyphs + page->firstGlyphIndex + glyphOffset;
			if (!(glyph->flags & fntGlyphFlags_Empty) && glyph->bitmapIndex == bitmapIndex) {
				++pageGlyphCount;
			}
		}
		if (pageGlyphCount > 0) {
			const fntFont *font = fntGetFont(atlas, page->fontIndex);
			char entry[96];
			fplStringFormat(entry, fplArrayCount(entry), "U+%04X\xE2\x80\x93U+%04X %s (%u)", page->firstCodePoint, page->lastCodePoint, font->name, pageGlyphCount);

			// Measure the line with the entry, start a new line when it gets too wide
			char candidate[256];
			const char *separator = (pageInfoLength > lineStart) ? pageSeparator : "";
			fplStringFormat(candidate, fplArrayCount(candidate), "%s%s%s", pageInfo + lineStart, separator, entry);
			size_t candidateLength = fplGetStringLength(candidate);
			fntTextSize candidateSize = fntComputeTextSizeFromUTF8(&app->statusAtlas.atlas, candidate, candidateLength, StatusBakeHeight, fntComputeQuadsFlags_None);
			if (pageInfoLength > lineStart && candidateSize.totalWidth > maxLineWidth) {
				separator = "\n";
				lineStart = pageInfoLength + 1;
				++pageInfoLineCount;
			}

			char separatedEntry[128];
			fplStringFormat(separatedEntry, fplArrayCount(separatedEntry), "%s%s", separator, entry);
			size_t separatedLength = fplGetStringLength(separatedEntry);
			if (pageInfoLength + separatedLength + 1 < fplArrayCount(pageInfo)) {
				fplCopyString(separatedEntry, pageInfo + pageInfoLength, fplArrayCount(pageInfo) - pageInfoLength);
				pageInfoLength += separatedLength;
			}
			textureGlyphCount += pageGlyphCount;
		}
	}

	char status[256];
	fplStringFormat(status, fplArrayCount(status), "Atlas '%s' \xC2\xB7 Texture %u/%u \xC2\xB7 %ux%u \xC2\xB7 %u glyphs \xC2\xB7 Atlas baked in %.1f ms", textAtlas->name, app->atlasTextureIndex + 1, app->atlasTextureCount, bitmap->width, bitmap->height, textureGlyphCount, textAtlas->bakeMilliseconds);
	DrawText(app, &app->statusAtlas, status, Margin, Margin, StatusBakeHeight, fntComputeQuadsFlags_None, StatusColor);
	DrawText(app, &app->statusAtlas, pageInfo, Margin, Margin + statusLineAdvance, StatusBakeHeight, fntComputeQuadsFlags_None, HelpColor);

	const char *help = "\xE2\x86\x90\xE2\x86\x92 Texture \xC2\xB7 B Glyph rects \xC2\xB7 Tab Text view";
	DrawText(app, &app->statusAtlas, help, Margin, height - Margin - statusLineAdvance, StatusBakeHeight, fntComputeQuadsFlags_None, HelpColor);

	// The texture as large as it fits between the status lines, never larger than 1:1
	float areaTop = Margin * 2.0f + statusLineAdvance * (float)(1 + pageInfoLineCount);
	float areaBottom = height - Margin * 2.0f - statusLineAdvance;
	float areaWidth = width - Margin * 2.0f;
	float areaHeight = areaBottom - areaTop;
	float fitScale = fplMin(areaWidth / (float)bitmap->width, areaHeight / (float)bitmap->height);
	float scale = fplMin(fitScale, 1.0f);
	float drawWidth = (float)bitmap->width * scale;
	float drawHeight = (float)bitmap->height * scale;
	float left = (width - drawWidth) * 0.5f;
	float top = areaTop + (areaHeight - drawHeight) * 0.5f;
	float right = left + drawWidth;
	float bottom = top + drawHeight;

	SetColor(AtlasBackgroundColor);
	DrawRectangle(left, top, right, bottom, true);

	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, textAtlas->textures[bitmapIndex]);
	SetColor(TextColor);
	glBegin(GL_QUADS);
	glTexCoord2f(1.0f, 0.0f); glVertex2f(right, top);
	glTexCoord2f(0.0f, 0.0f); glVertex2f(left, top);
	glTexCoord2f(0.0f, 1.0f); glVertex2f(left, bottom);
	glTexCoord2f(1.0f, 1.0f); glVertex2f(right, bottom);
	glEnd();
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);

	if (app->showBoxes) {
		SetColor(GlyphRectColor);
		for (uint32_t glyphIndex = 0; glyphIndex < atlas->glyphCount; ++glyphIndex) {
			const fntFontGlyph *glyph = atlas->glyphs + glyphIndex;
			if ((glyph->flags & fntGlyphFlags_Empty) || glyph->bitmapIndex != bitmapIndex) {
				continue;
			}
			const fntBitmapRect *rect = &glyph->bitmapRect;
			float rectLeft = left + (float)rect->x * scale;
			float rectTop = top + (float)rect->y * scale;
			float rectRight = rectLeft + (float)rect->width * scale;
			float rectBottom = rectTop + (float)rect->height * scale;
			DrawRectangle(rectLeft, rectTop, rectRight, rectBottom, false);
		}
	}

	SetColor(AtlasBorderColor);
	DrawRectangle(left, top, right, bottom, false);
}

static void RenderApp(AppState *app, const uint32_t windowWidth, const uint32_t windowHeight) {
	float width = (float)windowWidth;
	float height = (float)windowHeight;

	glViewport(0, 0, windowWidth, windowHeight);
	glClearColor(BackgroundColor.r, BackgroundColor.g, BackgroundColor.b, BackgroundColor.a);
	glClear(GL_COLOR_BUFFER_BIT);

	// Y-down, the default of final_font.h
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0.0f, width, height, 0.0f, -1.0f, 1.0f);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	if (app->viewMode == ViewMode_Atlas) {
		RenderAtlasView(app, width, height);
	} else {
		RenderTextView(app, width, height);
	}

	glDisable(GL_BLEND);
}

//
// Input
//

static void ChangeTextHeight(AppState *app, const float delta) {
	float newHeight = app->textHeight + delta;
	app->textHeight = fplMax(MinTextHeight, fplMin(newHeight, MaxTextHeight));
}

static void ChangeAtlasTexture(AppState *app, const int direction) {
	if (app->atlasTextureCount == 0) {
		return;
	}
	int count = (int)app->atlasTextureCount;
	int index = ((int)app->atlasTextureIndex + direction + count) % count;
	app->atlasTextureIndex = (uint32_t)index;
}

static void HandleKeyDown(AppState *app, const fplKey key) {
	switch (key) {
		case fplKey_Up:
			ChangeTextHeight(app, TextHeightStep);
			break;
		case fplKey_Down:
			ChangeTextHeight(app, -TextHeightStep);
			break;
		case fplKey_Left:
		case fplKey_PageUp:
			ChangeAtlasTexture(app, -1);
			break;
		case fplKey_Right:
		case fplKey_PageDown:
			ChangeAtlasTexture(app, 1);
			break;
		default:
			break;
	}
}

static void HandleKeyPressed(AppState *app, const fplKey key) {
	if (key >= fplKey_1 && key <= fplKey_9) {
		uint32_t sampleIndex = (uint32_t)(key - fplKey_1);
		if (sampleIndex < fplArrayCount(SampleTexts)) {
			app->sampleIndex = sampleIndex;
			app->viewMode = ViewMode_Text;
		}
		return;
	}
	switch (key) {
		case fplKey_Tab:
			app->viewMode = (app->viewMode == ViewMode_Text) ? ViewMode_Atlas : ViewMode_Text;
			break;
		case fplKey_K:
			app->withKerning = !app->withKerning;
			break;
		case fplKey_B:
			app->showBoxes = !app->showBoxes;
			break;
		default:
			break;
	}
}

int main(int argc, char **argv) {
	(void)argc;
	(void)argv;
	AppState *app = (AppState *)fplMemoryAllocate(sizeof(AppState));
	if (app == fpl_null) {
		return -1;
	}

	fplSettings settings = fplMakeDefaultSettings();
	fplCopyString("FNT Demo | Text Renderer", settings.window.title, fplArrayCount(settings.window.title));
	settings.video.isVSync = true;

	int retCode = 0;
	if (fplPlatformInit(fplInitFlags_All, &settings)) {
		if (fglLoadOpenGL(true)) {
			if (InitApp(app)) {
				while (fplWindowUpdate()) {
					fplEvent ev;
					while (fplPollEvent(&ev)) {
						if (ev.type == fplEventType_Keyboard && ev.keyboard.type == fplKeyboardEventType_Button) {
							if (ev.keyboard.buttonState == fplButtonState_Release) {
								HandleKeyPressed(app, ev.keyboard.mappedKey);
							} else if (ev.keyboard.buttonState >= fplButtonState_Press) {
								HandleKeyDown(app, ev.keyboard.mappedKey);
							}
						} else if (ev.type == fplEventType_Mouse && ev.mouse.type == fplMouseEventType_Wheel) {
							float wheelStep = ev.mouse.wheelDelta > 0.0f ? TextHeightStep : -TextHeightStep;
							ChangeTextHeight(app, wheelStep);
						}
					}

					fplWindowSize windowSize = fplZeroInit;
					fplGetWindowSize(&windowSize);
					RenderApp(app, windowSize.width, windowSize.height);
					fplVideoFlip();
				}
			} else {
				retCode = -1;
			}
			ReleaseApp(app);
			fglUnloadOpenGL();
		} else {
			retCode = -1;
		}
		fplPlatformRelease();
	} else {
		retCode = -1;
	}
	fplMemoryFree(app);
	return retCode;
}
