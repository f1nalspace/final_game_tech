#define FPL_IMPLEMENTATION
#define FPL_NO_VIDEO_VULKAN
#include <final_platform_layer.h>

#define FGL_IMPLEMENTATION
#include <final_dynamic_opengl.h>

#define FNT_IMPLEMENTATION
#include <final_font.h>

#include "font_avril_sans_regular.h"
#include "font_sulfur_point_regular.h"
#include "font_kleeone_regular.h"

static GLuint CreateAlphaTexture(const uint8_t *alphaPixels, const uint32_t width, const uint32_t height) {
	GLuint result = 0;
	glGenTextures(1, &result);
	glBindTexture(GL_TEXTURE_2D, result);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA8, width, height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alphaPixels);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D, 0);
	return(result);
}

typedef struct FontRange {
	const char *name;
	fntCodePoint from;
	fntCodePoint to;
	fntCodePointFlags flags;
} FontRange;

typedef struct FontDataTable {
	fntFontData *datas;
	uint32_t count;
} FontDataTable;

static void AddFontData(FontDataTable *table, const fntFontData *data) {
	uint32_t oldCount = table->count;
	uint32_t newCount = oldCount + 1;

	fntFontData *datas = realloc(table->datas, sizeof(fntFontData) * newCount);
	datas[oldCount] = *data;

	table->datas = datas;
	table->count = newCount;
}

static void AddFontFile(FontDataTable *table, const char *name, const char *filePath) {
	fplFileHandle file;
	if (fplFileOpenBinary(filePath, &file)) {
		size_t len = fplFileGetSizeFromHandle(&file);
		uint8_t *contents = (uint8_t *)malloc(len);
		fplFileReadBlock(&file, len, contents, len);
		fplFileClose(&file);

		fntFontData data = fplZeroInit;
		data.name = name;
		data.index = 0;
		data.data = contents;
		data.size = len;
		AddFontData(table, &data);
	}
}

static const fntFontData *FindFontData(const FontDataTable *table, const char *name) {
	for (uint32_t tableIndex = 0; tableIndex < table->count; ++tableIndex) {
		if (fplIsStringEqual(name, table->datas[tableIndex].name)) {
			return &table->datas[tableIndex];
		}
	}
	return fpl_null;
}

const char *arialUnicodeFontName = "Arial Unicode";
const char *arialFontName = "Arial";

const int MinAtlasSize = 512;
const int MaxAtlasSize = 2048;

#define MaxQuadCount 256

typedef struct TestString {
	const char *text;
	size_t len;
} TestString;

#define helloWorldText "Hello World!"
#define fiveWaxText "Five Wax Quacking Zephyrs"
#define brownFoxText "The quick brown fox jumps over the lazy dog"
const char japAnimeText[] = { 0xe3, 0x82, 0xa2, 0xe3, 0x83, 0x8b, 0xe3, 0x83, 0xa1, 0 }; // A ni me, 3 characters
const char japAnimeAndKanaText[] = { 0xe3, 0x82, 0xa2, 0xe3, 0x83, 0x8b, 0xe3, 0x83, 0xa1, 0x20, 0x61, 0x6e, 0x69, 0x6d, 0x65, 0 }; // A ni me anime, 9 characters
#define japKanjiText "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\xE5\xAD\x97" // Nihongo no moji, 6 characters, kanji from further bitmaps
#define multiLineText "First line\nGr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln\n\xE4\xB8\x89\xE8\xA1\x8C\xE7\x9B\xAE" // Third line in kanji, 3 lines
#define malformedText "Bad \xC0\xAF UTF-8 \xF0\x9F\x98" // Malformed sequences and a truncated emoji

static TestString TestStrings[] = {
	{ helloWorldText, 12 },
	{ fiveWaxText, 25 },
	{ brownFoxText, 43 },
	{ japAnimeText, 3 },
	{ japAnimeAndKanaText, 9 },
	{ japKanjiText, 6 },
	{ multiLineText, 29 },
	{ malformedText, 14 },
};

static void DrawHorizontalLine(const float left, const float right, const float y) {
	glBegin(GL_LINES);
	glVertex2f(right, y);
	glVertex2f(left, y);
	glEnd();
}

static void DrawRect(const float left, const float top, const float right, const float bottom) {
	glBegin(GL_LINE_LOOP);
	glVertex2f(right, top);
	glVertex2f(left, top);
	glVertex2f(left, bottom);
	glVertex2f(right, bottom);
	glEnd();
}

static void SaveBitmaps(const fntFontAtlas *atlas) {
	char homePath[FPL_MAX_PATH_LENGTH];
	fplGetHomePath(homePath, sizeof(homePath));

	char bitmapFilePath[FPL_MAX_PATH_LENGTH];
	char bitmapFilename[100];
	for (uint32_t bitmapIndex = 0; bitmapIndex < atlas->bitmapCount; ++bitmapIndex) {
		const fntBitmap *bitmap = atlas->bitmaps + bitmapIndex;
		fplStringFormat(bitmapFilename, sizeof(bitmapFilename), "font_bitmap%u.bmp", bitmapIndex);
		fplPathCombine(bitmapFilePath, sizeof(bitmapFilePath), 3, homePath, "Downloads", bitmapFilename);
		fntSaveBitmapToFile(bitmap, bitmapFilePath);
	}
	fplConsoleFormatOut("Saved %u bitmaps to %s/Downloads\n", atlas->bitmapCount, homePath);
}

int main(int argc, char **argv) {
	int exitCode = 0;

	// https://stackoverflow.com/a/30200250
	// http://www.localizingjapan.com/blog/2012/01/20/regular-expressions-for-japanese-text/
	FontRange fontRanges[] = {
		{fontSulphurPointRegularName, 0x20, 0x7E, fntCodePointFlags_Kerning},		// ASCII
		{fontSulphurPointRegularName, 0xA0, 0xFF, fntCodePointFlags_Kerning},		// Latin-1
		{fontKleeOneRegularName, 0x3000, 0x303f, fntCodePointFlags_None},	// Japanese-style punctuation
		{fontKleeOneRegularName, 0x3040, 0x309f, fntCodePointFlags_None},	// Hiragana
		{fontKleeOneRegularName, 0x30a0, 0x30ff, fntCodePointFlags_None},	// Katakana
		{fontKleeOneRegularName, 0xff00, 0xffef, fntCodePointFlags_None},	// Full-width roman characters and half-width katakana
		{fontKleeOneRegularName, 0x4e00, 0x9faf, fntCodePointFlags_None},	// CJK unifed ideographs - Common and uncommon kanji
	};

	const fntFontSize fontSize = fntCreateFontSize(128.0f);

	FontDataTable fontTable = fplZeroInit;

	fplSettings settings = fplMakeDefaultSettings();
	fplCopyString("Final Demo - Fonts", settings.window.title, sizeof(settings.window.title));
	if (fplPlatformInit(fplInitFlags_All, &settings)) {
		if (fglLoadOpenGL(true)) {

			// Query max texture size
			int maxTextureSize = 0;
			glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
			if (maxTextureSize < MinAtlasSize) {
				// Insufficient max texture size
				fplConsoleFormatError("Insufficient texture size! Expect at least '%d', but got '%d'.\n", MinAtlasSize, maxTextureSize);
				exitCode = -1;
				goto freeOpenGL;
			}

			uint32_t maxAtlasSize = fplMax(MinAtlasSize, fplMin(MaxAtlasSize, maxTextureSize));

			//
			// Load all required fonts
			//
#if 0

			// Load unicode font from downloads folders (Due to legal limitations, the font is not included)
			{
				size_t len = fplGetHomePath(fpl_null, 0) + 1;
				char *homePath = fplStackAllocate(sizeof(char) * len);
				fplGetHomePath(homePath, len);

				len = fplPathCombine(fpl_null, 0, 3, homePath, "Downloads", "arial-unicode-ms.ttf") + 1;
				char *fontFilePath = fplStackAllocate(sizeof(char) * len);
				fplPathCombine(fontFilePath, len, 3, homePath, "Downloads", "arial-unicode-ms.ttf");

				AddFontFile(&fontTable, arialUnicodeFontName, fontFilePath);
			}
#endif

#if 0
#if defined(FPL_PLATFORM_WINDOWS)
			// Load arial font windows folder
			{
				size_t len = GetWindowsDirectoryA(fpl_null, 0) + 1;
				char *winPath = fplStackAllocate(sizeof(char) * len);
				GetWindowsDirectoryA(winPath, len);

				len = fplPathCombine(fpl_null, 0, 3, winPath, "fonts", "arial.ttf") + 1;
				char *fontFilePath = fplStackAllocate(sizeof(char) * len);
				fplPathCombine(fontFilePath, len, 3, winPath, "fonts", "arial.ttf");

				AddFontFile(&fontTable, arialFontName, fontFilePath);
			}
#endif
#endif

#if 1
			// Use Sulphur Point Regular font
			{
				fntFontData fontData = fplZeroInit;
				fontData.size = fontSulphurPointRegularSize;
				fontData.data = (const uint8_t *)fontSulphurPointRegularData;
				fontData.name = fontSulphurPointRegularName;
				fontData.index = 0;
				AddFontData(&fontTable, &fontData);
			}
#endif

#if 1
			// Use Avril Sans Regular font
			{
				fntFontData fontData = fplZeroInit;
				fontData.size = fontAvrilSansRegularLength;
				fontData.data = (const uint8_t *)fontAvrilSansRegularData;
				fontData.name = fontAvrilSansRegularName;
				fontData.index = 0;
				AddFontData(&fontTable, &fontData);
			}
#endif

#if 1
			// Use Klee One Regular font
			{
				fntFontData fontData = fplZeroInit;
				fontData.size = fontKleeOneRegularSize;
				fontData.data = (const uint8_t *)fontKleeOneRegularData;
				fontData.name = fontKleeOneRegularName;
				fontData.index = 0;
				AddFontData(&fontTable, &fontData);
			}
#endif

			fntFontAtlas atlas = fplZeroInit;
			if (fntInitFontAtlas(&atlas)) {
				fplTimestamp bakeStart = fplTimestampQuery();
				fntFontContext *ctx = fntCreateFontContext(maxAtlasSize);
				if (ctx != fpl_null) {
					for (uint32_t i = 0; i < fplArrayCount(fontRanges); ++i) {
						const char *fontName = fontRanges[i].name;

						uint32_t fontIndex = fntGetFontIndex(&atlas, fontName, fontSize);
						if (fontIndex == UINT32_MAX) {
							// Add font when we found data
							const fntFontData *foundData = FindFontData(&fontTable, fontName);
							if (foundData != fpl_null) {
								fontIndex = fntAddFont(&atlas, foundData, fontSize);
							}
						}
						if (fontIndex != UINT32_MAX) {
							fntAddCodePoints(ctx, &atlas, fontIndex, fontRanges[i].from, fontRanges[i].to, fontRanges[i].flags);
						}
					}
					fntReleaseFontContext(ctx);
				}
				fplTimestamp bakeEnd = fplTimestampQuery();
				fplSeconds bakeSeconds = fplTimestampElapsed(bakeStart, bakeEnd);
				fplConsoleFormatOut("Baked %u glyphs of %u pages into %u bitmaps of %ux%u in %.1f ms\n", atlas.glyphCount, atlas.pageCount, atlas.bitmapCount, maxAtlasSize, maxAtlasSize, bakeSeconds * 1000.0);
				fplConsoleOut("Keys: 1-8 = Text, Space = Top-down/Cartesian, K = Kerning, B = Bounds, S = Save bitmaps to Downloads\n");

				fntFontQuad fontQuads[MaxQuadCount];
				fntTextLayout layout;

				// Validate character count for test strings
				for (int testStringIndex = 0; testStringIndex < fplArrayCount(TestStrings); ++testStringIndex) {
					TestString s = TestStrings[testStringIndex];
					size_t textLength = fplGetStringLength(s.text);
					size_t quadCount = fntGetQuadCountFromUTF8(s.text, textLength);
					fplAssert(quadCount == s.len);
					bool r = fntComputeQuadsFromUTF8(&atlas, s.text, textLength, 20.0f, fntComputeQuadsFlags_None, fplArrayCount(fontQuads), fontQuads, &layout);
					fplAssert(r == true);
				}

				GLuint *fontTextures = (GLuint *)malloc(sizeof(GLuint) * fplMax(1, atlas.bitmapCount));
				for (uint32_t bitmapIndex = 0; bitmapIndex < atlas.bitmapCount; ++bitmapIndex) {
					fontTextures[bitmapIndex] = CreateAlphaTexture(atlas.bitmaps[bitmapIndex].pixels, atlas.bitmaps[bitmapIndex].width, atlas.bitmaps[bitmapIndex].height);
				}

				glClearColor(0.3f, 0.5f, 0.7f, 1.0f);
				glMatrixMode(GL_MODELVIEW);
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

				bool topDown = false;
				bool withKerning = true;
				bool drawBounds = true;
				int activeTestStringIndex = 0;

				while (fplWindowUpdate()) {
					fplEvent ev;
					while (fplPollEvent(&ev)) {
						switch (ev.type) {
							case fplEventType_Keyboard:
							{
								switch (ev.keyboard.type) {
									case fplKeyboardEventType_Button:
									{
										if (ev.keyboard.buttonState == fplButtonState_Release) {
											if (ev.keyboard.mappedKey == fplKey_Space) {
												topDown = !topDown;
											} else if (ev.keyboard.mappedKey == fplKey_K) {
												withKerning = !withKerning;
											} else if (ev.keyboard.mappedKey == fplKey_B) {
												drawBounds = !drawBounds;
											} else if (ev.keyboard.mappedKey == fplKey_S) {
												SaveBitmaps(&atlas);
											} else if (ev.keyboard.mappedKey >= fplKey_1 && ev.keyboard.mappedKey <= fplKey_9) {
												int testStringIndex = ev.keyboard.mappedKey - fplKey_1;
												if (testStringIndex < fplArrayCount(TestStrings)) {
													activeTestStringIndex = testStringIndex;
												}
											}
										}
									} break;
								}
							} break;
						}
					}

					fplWindowSize winSize;
					fplGetWindowSize(&winSize);

					glViewport(0, 0, winSize.width, winSize.height);

					float w = (float)winSize.width * 0.5f;
					float h = (float)winSize.height * 0.5f;

					glLoadIdentity();
					if (topDown) {
						glOrtho(-w, w, h, -h, -1.0f, 1.0f);
					} else {
						glOrtho(-w, w, -h, h, -1.0f, 1.0f);
					}

					glClear(GL_COLOR_BUFFER_BIT);

					glColor3f(1.0f, 1.0f, 1.0f);
					glBegin(GL_LINES);
					glVertex2f(-w, 0.0f);
					glVertex2f(w, 0.0f);
					glVertex2f(0.0f, -h);
					glVertex2f(0.0f, h);
					glEnd();

					TestString activeTestString = TestStrings[activeTestStringIndex];

					const char *text = activeTestString.text;
					size_t textLength = fplGetStringLength(text);

					fntComputeQuadsFlags flags = fntComputeQuadsFlags_None;
					if (!topDown) {
						flags |= fntComputeQuadsFlags_Cartesian;
					}
					if (!withKerning) {
						flags |= fntComputeQuadsFlags_WithoutKerning;
					}

					// Line metrics come from the first font, like the layout itself
					fntFontMetrics metrics = fplZeroInit;
					fntGetFontMetrics(&atlas, 0, fontSize.value, &metrics);
					float lineAdvance = metrics.ascent - metrics.descent + metrics.lineGap;
					float ySign = topDown ? 1.0f : -1.0f;

					if (fntComputeQuadsFromUTF8(&atlas, text, textLength, fontSize.value, flags, fplArrayCount(fontQuads), fontQuads, &layout)) {
						const fntBounds *quadsBounds = &layout.bounds;

						// Center the line boxes
						float textX = -layout.width * 0.5f;
						float textY = -ySign * layout.height * 0.5f;

						float lineLeft = textX - layout.width * 0.1f;
						float lineRight = textX + layout.width * 1.1f;

						if (drawBounds) {
							// Line boxes
							glColor3f(0.0f, 0.0f, 1.0f);
							DrawRect(textX, textY, textX + layout.width, textY + ySign * layout.height);

							glLineWidth(2.0f);
							for (uint32_t lineIndex = 0; lineIndex < layout.lineCount; ++lineIndex) {
								float baseline = textY + layout.baselineOffset + ySign * lineAdvance * (float)lineIndex;

								// Ascent
								glColor3f(0.0f, 1.0f, 0.0f);
								DrawHorizontalLine(lineLeft, lineRight, baseline - ySign * metrics.ascent);

								// Baseline
								glColor3f(1.0f, 0.0f, 0.0f);
								DrawHorizontalLine(lineLeft, lineRight, baseline);

								// Descent
								glColor3f(0.0f, 0.0f, 1.0f);
								DrawHorizontalLine(lineLeft, lineRight, baseline - ySign * metrics.descent);
							}
							glLineWidth(1.0f);

							// Ink bounds
							glColor3f(0.0f, 1.0f, 0.0f);
							DrawRect(textX + quadsBounds->left, textY + quadsBounds->top, textX + quadsBounds->right, textY + quadsBounds->bottom);
						}

						glEnable(GL_TEXTURE_2D);
						glEnable(GL_BLEND);
						for (uint32_t quadIndex = 0; quadIndex < layout.quadCount; ++quadIndex) {
							fntFontQuad *fontQuad = fontQuads + quadIndex;

							float u0 = fontQuad->uv[0].u;
							float v0 = fontQuad->uv[0].v;
							float u1 = fontQuad->uv[1].u;
							float v1 = fontQuad->uv[1].v;

							float x0 = textX + fontQuad->coords[0].x;
							float y0 = textY + fontQuad->coords[0].y;
							float x1 = textX + fontQuad->coords[1].x;
							float y1 = textY + fontQuad->coords[1].y;

							GLuint textureId = fontTextures[fontQuad->bitmapIndex];
							glBindTexture(GL_TEXTURE_2D, textureId);
							glColor3f(1.0f, 1.0f, 1.0f);
							glBegin(GL_QUADS);
							glTexCoord2f(u1, v1); glVertex2f(x1, y1);
							glTexCoord2f(u0, v1); glVertex2f(x0, y1);
							glTexCoord2f(u0, v0); glVertex2f(x0, y0);
							glTexCoord2f(u1, v0); glVertex2f(x1, y0);
							glEnd();
						}
						glBindTexture(GL_TEXTURE_2D, 0);
						glDisable(GL_BLEND);
						glDisable(GL_TEXTURE_2D);

						if (drawBounds) {
							glColor3f(1.0f, 0.0f, 1.0f);
							for (uint32_t quadIndex = 0; quadIndex < layout.quadCount; ++quadIndex) {
								fntFontQuad *fontQuad = fontQuads + quadIndex;
								float x0 = textX + fontQuad->coords[0].x;
								float y0 = textY + fontQuad->coords[0].y;
								float x1 = textX + fontQuad->coords[1].x;
								float y1 = textY + fontQuad->coords[1].y;
								DrawRect(x0, y0, x1, y1);
							}
						}
					}

					fplVideoFlip();
				}

				for (uint32_t bitmapIndex = 0; bitmapIndex < atlas.bitmapCount; ++bitmapIndex) {
					glDeleteTextures(1, &fontTextures[bitmapIndex]);
				}
				free(fontTextures);

				fntFreeFontAtlas(&atlas);
			}

freeOpenGL:
			fglUnloadOpenGL();
		}
		fplPlatformRelease();
	}
	free(fontTable.datas);
	return exitCode;
}
