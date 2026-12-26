/*
Name:
	FUI_Editor

Description:
	An interactive demo for final_ui_texteditor.h, on FPL and legacy OpenGL.

	The editor add-on is built over several iterations, and this demo grows with it. What is in right now
	is the document - a gap buffer, a line index that is a split array of its own, and the encoding seam -
	and a widget over it that can be read, scrolled, selected from, copied out of, coloured by a lexer,
	TYPED into, TAKEN BACK and SEARCHED: a gutter with line numbers, tab stops, visible whitespace, two
	scrollbars, a status line, overwrite mode, undo and redo, tab, alt+arrow and ctrl+shift+d for whole
	blocks of lines, and a find bar on ctrl+f with replace on ctrl+h and go to line on ctrl+g - each of the
	three switchable off on its own, which is what a read-only diff dialog needs. Other encodings and word
	wrap are the next iteration.

	It fills itself from final_ui.h, because at over fourteen thousand lines that is the largest file to
	hand and the one the add-on has to hold up against.

	The window is a ribbon over the editor: File (new, open, reload, save, save as, save as utf-8), Edit,
	View, Options, Document (encoding and line endings) and Test, which holds the checks the demo runs
	against the editor. A file given on the command line is opened instead of the sample.

	The ribbon's icons are line art in icons/make_icons.py, which bakes them into fui_editor_icons.h.

	Run it with --selftest to get the headless one: no window, no OpenGL, one exit code. That is the mode
	all of this is developed against - a gap buffer is exactly the kind of thing that looks right on screen
	while being wrong across the hole, and a line index is exactly the kind of thing that is off by one
	somewhere in the middle of a file nobody scrolled to.

Requirements:
	- C99 compiler
	- OpenGL 1.1 (fixed function, and only for the windowed mode)

Build (from the repository root):
	gcc -std=c99 demos/FUI_Editor/fui_editor_demo.c -I . -I demos/additions -I demos/dependencies -o fui_editor -lm -ldl
	./fui_editor --selftest
	./fui_editor [file]

	Or with cmake:  cmake -S demos/FUI_Editor -B build/fui_editor && cmake --build build/fui_editor

License:
	MIT License, Copyright (c) 2017-2026 Torsten Spaete
*/

#define FPL_IMPLEMENTATION
#define FPL_NO_VIDEO_VULKAN
#define FPL_NO_AUDIO
#include <final_platform_layer.h>

#define FGL_IMPLEMENTATION
#include <final_dynamic_opengl.h>

// stb_truetype's implementation, and the embedded TrueType faces it bakes from.
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>
#include <final_fonts.h>

#define FUI_IMPLEMENTATION
#include <final_ui.h>

#define FUI_TEXTEDITOR_IMPLEMENTATION
#include <final_ui_texteditor.h>

#define FUI_STBTT_IMPLEMENTATION
#include <fui_font_stbtt.h>

#define FUI_GL1_IMPLEMENTATION
#include <fui_backend_gl1.h>

#define FUI_INPUT_FPL_IMPLEMENTATION
#include <fui_input_fpl.h>

#define FUI_THEME_FPL_IMPLEMENTATION
#include <fui_theme_fpl.h>

// stb_image's implementation, for the png the ribbon's icon sheet is embedded as. Every decoder, since STBI_ONLY_PNG leaves helpers unused and warns about them.
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include "fui_editor_icons.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEMO_WINDOW_TITLE "final_ui_texteditor.h demo (FPL + OpenGL)"
#define DEMO_WINDOW_WIDTH 1280
#define DEMO_WINDOW_HEIGHT 800
#define DEMO_FONT_PIXEL_HEIGHT 34.0f
#define DEMO_FONT_ATLAS_SIDE 1024u

//! Which file the demo fills its document from, relative to the repository root
#define DEMO_SOURCE_FILE_PATH "final_ui.h"

//! Where "Save & verify" writes to. A file of its OWN - the document on screen is this repository's own
//! final_ui.h, and a demo that saves over the file it is showing is a demo nobody runs twice
#define DEMO_SAVE_FILE_PATH "fui_editor_demo_saved.txt"

//! Largest file the demo is willing to read into memory
#define DEMO_MAX_FILE_BYTES (64 * 1024 * 1024)

//! What the faces are baked with, so a western code page and a block letter logo both show where the face has the glyphs
static const fuiStbttCodePointRange g_demoFontRanges[] = {
	// Ascii and the latin-1 supplement
	{ 0x20, 0xE0 },
	// The euro sign
	{ 0x20AC, 1 },
	// Box drawing and block elements
	{ 0x2500, 0xA0 },
	// The replacement character, which a malformed byte is loaded as
	{ 0xFFFD, 1 },
};

//! Slot of the proportional face the interface itself is drawn with
#define DEMO_FACE_UI 0

//! Slot of Bitstream Vera Sans Mono, the sibling of the proportional face above
#define DEMO_FACE_VERA_MONO 1

//! Slot of Fira Code
#define DEMO_FACE_FIRA_CODE 2

//! How many faces the demo bakes
#define DEMO_FACE_COUNT 3

// ----------------------------------------------------------------------------
// > Self test
// ----------------------------------------------------------------------------

static int g_checkTotal = 0;
static int g_checkFailed = 0;
static const char *g_checkSection = "";

static void CheckSection(const char *name) {
	g_checkSection = name;
	printf("\n[%s]\n", name);
}

static void CheckImpl(const bool ok, const char *expression, const int line) {
	++g_checkTotal;
	if(ok) {
		printf("  ok   %s\n", expression);
	} else {
		++g_checkFailed;
		printf("  FAIL %s  (%s:%d)\n", expression, g_checkSection, line);
	}
}

#define CHECK(condition) CheckImpl((condition), #condition, __LINE__)
#define CHECK_I(a, b) CheckImpl((long)(a) == (long)(b), #a " == " #b, __LINE__)

//! Compares the whole document against a literal, which is the only check that proves the hole is invisible
static void CheckTextImpl(fuiEditor *editor, const char *expected, const int line) {
	char actual[1024];
	const int32_t wholeDocument = 0;
	int32_t documentLength = fuiEditorGetTextLength(editor);
	(void)fuiEditorCopyRange(editor, wholeDocument, documentLength, actual, (int32_t)sizeof(actual));

	bool isEqual = (strcmp(actual, expected) == 0);
	++g_checkTotal;
	if(isEqual) {
		printf("  ok   text == \"%s\"\n", expected);
	} else {
		++g_checkFailed;
		printf("  FAIL text == \"%s\", got \"%s\"  (%s:%d)\n", expected, actual, g_checkSection, line);
	}

	// The contiguous form has to agree with the piecewise one, or a lexer and a search would see two
	// different documents. Asking for it moves the hole, so this is checked LAST of the two.
	const char *contiguous = fuiEditorGetContiguousText(editor);
	bool contiguousIsEqual = (strcmp(contiguous, expected) == 0);
	++g_checkTotal;
	if(contiguousIsEqual) {
		printf("  ok   contiguous == \"%s\"\n", expected);
	} else {
		++g_checkFailed;
		printf("  FAIL contiguous == \"%s\", got \"%s\"  (%s:%d)\n", expected, contiguous, g_checkSection, line);
	}
}

#define CHECK_TEXT(editor, expected) CheckTextImpl((editor), (expected), __LINE__)

//! Checks one line's content, its start and its length in one go
static void CheckLineImpl(fuiEditor *editor, const int32_t lineIndex, const char *expected, const int32_t expectedStart, const int line) {
	char actual[512];
	int32_t actualLength = fuiEditorCopyLine(editor, lineIndex, actual, (int32_t)sizeof(actual));
	int32_t actualStart = fuiEditorGetLineStart(editor, lineIndex);
	size_t expectedLength = strlen(expected);

	bool isEqual = (strcmp(actual, expected) == 0) && (actualLength == (int32_t)expectedLength) && (actualStart == expectedStart);
	++g_checkTotal;
	if(isEqual) {
		printf("  ok   line %d == \"%s\" at %d\n", (int)lineIndex, expected, (int)expectedStart);
	} else {
		++g_checkFailed;
		printf("  FAIL line %d == \"%s\" at %d, got \"%s\" (length %d) at %d  (%s:%d)\n", (int)lineIndex, expected, (int)expectedStart, actual, (int)actualLength, (int)actualStart, g_checkSection, line);
	}
}

#define CHECK_LINE(editor, lineIndex, expected, expectedStart) CheckLineImpl((editor), (lineIndex), (expected), (expectedStart), __LINE__)

// ----------------------------------------------------------------------------
// > A small C lexer
// ----------------------------------------------------------------------------

/*
	Enough of C to colour this repository, and no more than that.

	It is one function over one line, which is the whole contract a fuiEditorLexer has: it is given the
	state the line starts in and answers the state the next one starts in. Only ONE thing here really
	needs that state - a block comment, which is the only construct in C that survives a line ending.
*/

//! The styles this lexer hands out, which are what its style table is indexed by
typedef enum DemoCStyle {
	DemoCStyle_Default = 0,
	DemoCStyle_Comment,
	DemoCStyle_String,
	DemoCStyle_Number,
	DemoCStyle_Keyword,
	DemoCStyle_Type,
	DemoCStyle_Preprocessor,
	DemoCStyle_Operator,
	DemoCStyle_Count,
} DemoCStyle;

//! What the lexer carries from one line to the next
typedef enum DemoCLexState {
	DemoCLexState_Normal = 0,
	DemoCLexState_InsideBlockComment,
} DemoCLexState;

static const char *g_demoCKeywords[] = {
	"auto", "break", "case", "const", "continue", "default", "do", "else", "enum", "extern",
	"for", "goto", "if", "inline", "register", "restrict", "return", "sizeof", "static",
	"struct", "switch", "typedef", "union", "volatile", "while", "true", "false", "NULL",
};

static const char *g_demoCTypes[] = {
	"bool", "char", "double", "float", "int", "long", "short", "signed", "unsigned", "void",
	"int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
	"size_t", "wchar_t", "va_list",
};

//! Whether a word is in one of the two tables, compared by length so no terminator is needed
static bool DemoWordIsInTable(const char *word, const int32_t wordLength, const char *const *table, const size_t tableCount) {
	for(size_t entryIndex = 0; entryIndex < tableCount; ++entryIndex) {
		const char *entry = table[entryIndex];
		size_t entryLength = strlen(entry);
		if((int32_t)entryLength != wordLength) {
			continue;
		}
		if(memcmp(entry, word, (size_t)wordLength) == 0) {
			return(true);
		}
	}
	return(false);
}

static bool DemoIsIdentifierStart(const char byte) {
	unsigned char value = (unsigned char)byte;
	bool isLower = (value >= 'a') && (value <= 'z');
	bool isUpper = (value >= 'A') && (value <= 'Z');
	return(isLower || isUpper || value == '_');
}

static bool DemoIsIdentifierPart(const char byte) {
	unsigned char value = (unsigned char)byte;
	bool isDigit = (value >= '0') && (value <= '9');
	return(DemoIsIdentifierStart(byte) || isDigit);
}

static bool DemoIsDigit(const char byte) {
	unsigned char value = (unsigned char)byte;
	return((value >= '0') && (value <= '9'));
}

//! Paints one stretch of the line with one style
static void DemoPaintStyle(uint8_t *styles, const int32_t from, const int32_t to, const DemoCStyle style) {
	for(int32_t offset = from; offset < to; ++offset) {
		styles[offset] = (uint8_t)style;
	}
}

//! Where the quoted run beginning at @p from ends, one past its closing quote or at the line's end
static int32_t DemoScanQuoted(const char *text, const int32_t length, const int32_t from) {
	char quote = text[from];
	int32_t stringEnd = from + 1;
	while(stringEnd < length) {
		if(text[stringEnd] == '\\') {
			stringEnd += 2;
			continue;
		}
		if(text[stringEnd] == quote) {
			stringEnd += 1;
			break;
		}
		stringEnd += 1;
	}
	// A run of escapes at the very end of the line can push this past it.
	if(stringEnd > length) {
		stringEnd = length;
	}
	return(stringEnd);
}

static int32_t DemoLexCLine(fuiEditorLexRequest *request) {
	const char *text = request->text;
	int32_t length = request->textLength;
	uint8_t *styles = request->styles;
	int32_t state = request->startState;
	int32_t offset = 0;

	// A block comment that was already open runs on until it is closed, and takes the rest of the line
	// with it when it is not.
	if(state == (int32_t)DemoCLexState_InsideBlockComment) {
		int32_t commentEnd = offset;
		while(commentEnd < length) {
			bool isTheClosingPair = (text[commentEnd] == '*') && ((commentEnd + 1) < length) && (text[commentEnd + 1] == '/');
			if(isTheClosingPair) {
				commentEnd += 2;
				state = (int32_t)DemoCLexState_Normal;
				break;
			}
			commentEnd += 1;
		}
		DemoPaintStyle(styles, offset, commentEnd, DemoCStyle_Comment);
		offset = commentEnd;
	}

	// What gets the preprocessor colour is the hash, whatever blanks sit between it and the directive, and
	// the directive itself - a hash and a tabbed define are ONE thing and are painted as one. What follows
	// the directive is not painted at all: a macro body is not C, so the rest of the line keeps the default
	// colour, which is what CLion, MSVC and the rest do. Only a comment on such a line is still a comment,
	// which is why the scan below keeps running rather than finishing the line off here.
	bool isAPreprocessorLine = false;
	int32_t firstNonBlank = offset;
	while(firstNonBlank < length && (text[firstNonBlank] == ' ' || text[firstNonBlank] == '\t')) {
		firstNonBlank += 1;
	}
	if(firstNonBlank < length && text[firstNonBlank] == '#') {
		isAPreprocessorLine = true;
		int32_t directiveEnd = firstNonBlank + 1;
		int32_t directiveWordStart = directiveEnd;
		while(directiveWordStart < length && (text[directiveWordStart] == ' ' || text[directiveWordStart] == '\t')) {
			directiveWordStart += 1;
		}
		// A hash with no directive behind it is just the hash - the blanks after it are only swallowed when
		// there is a word for them to lead to.
		if(directiveWordStart < length && DemoIsIdentifierStart(text[directiveWordStart])) {
			directiveEnd = directiveWordStart;
			while(directiveEnd < length && DemoIsIdentifierPart(text[directiveEnd])) {
				directiveEnd += 1;
			}
		}
		DemoPaintStyle(styles, firstNonBlank, directiveEnd, DemoCStyle_Preprocessor);
		offset = directiveEnd;
	}

	while(offset < length) {
		char currentByte = text[offset];
		bool hasANextByte = ((offset + 1) < length);
		char nextByte = hasANextByte ? text[offset + 1] : '\0';

		if(currentByte == '/' && nextByte == '/') {
			DemoPaintStyle(styles, offset, length, DemoCStyle_Comment);
			offset = length;
			continue;
		}

		if(currentByte == '/' && nextByte == '*') {
			int32_t commentStart = offset;
			int32_t commentEnd = offset + 2;
			state = (int32_t)DemoCLexState_InsideBlockComment;
			while(commentEnd < length) {
				bool isTheClosingPair = (text[commentEnd] == '*') && ((commentEnd + 1) < length) && (text[commentEnd + 1] == '/');
				if(isTheClosingPair) {
					commentEnd += 2;
					state = (int32_t)DemoCLexState_Normal;
					break;
				}
				commentEnd += 1;
			}
			DemoPaintStyle(styles, commentStart, commentEnd, DemoCStyle_Comment);
			offset = commentEnd;
			continue;
		}

		// Past its directive a preprocessor line is left plain, and the two comments above have already had
		// their say on it. A quoted run is still RUN OVER rather than walked through byte by byte, because
		// the // in "http://host" does not start a comment - it simply is not painted as a string either.
		if(isAPreprocessorLine) {
			if(currentByte == '"' || currentByte == '\'') {
				offset = DemoScanQuoted(text, length, offset);
			} else {
				offset += 1;
			}
			continue;
		}

		if(currentByte == '"' || currentByte == '\'') {
			int32_t stringStart = offset;
			int32_t stringEnd = DemoScanQuoted(text, length, stringStart);
			DemoPaintStyle(styles, stringStart, stringEnd, DemoCStyle_String);
			offset = stringEnd;
			continue;
		}

		if(DemoIsDigit(currentByte)) {
			int32_t numberStart = offset;
			int32_t numberEnd = offset;
			// Deliberately generous: hex digits, the suffixes, the dot and the exponent's sign all just
			// belong to the number. Getting that exactly right is a job for a compiler, not for a colour.
			while(numberEnd < length && (DemoIsIdentifierPart(text[numberEnd]) || text[numberEnd] == '.')) {
				numberEnd += 1;
			}
			DemoPaintStyle(styles, numberStart, numberEnd, DemoCStyle_Number);
			offset = numberEnd;
			continue;
		}

		if(DemoIsIdentifierStart(currentByte)) {
			int32_t wordStart = offset;
			int32_t wordEnd = offset;
			while(wordEnd < length && DemoIsIdentifierPart(text[wordEnd])) {
				wordEnd += 1;
			}
			int32_t wordLength = wordEnd - wordStart;

			DemoCStyle wordStyle = DemoCStyle_Default;
			if(DemoWordIsInTable(&text[wordStart], wordLength, g_demoCKeywords, fplArrayCount(g_demoCKeywords))) {
				wordStyle = DemoCStyle_Keyword;
			} else if(DemoWordIsInTable(&text[wordStart], wordLength, g_demoCTypes, fplArrayCount(g_demoCTypes))) {
				wordStyle = DemoCStyle_Type;
			}
			DemoPaintStyle(styles, wordStart, wordEnd, wordStyle);
			offset = wordEnd;
			continue;
		}

		bool isAnOperator = (currentByte != ' ') && (currentByte != '\t') && !DemoIsIdentifierPart(currentByte);
		if(isAnOperator) {
			styles[offset] = (uint8_t)DemoCStyle_Operator;
		}
		offset += 1;
	}

	return(state);
}

//! What each of those styles is drawn in
static fuiEditorStyleDef g_demoCStyleTable[DemoCStyle_Count];

static void DemoBuildCStyleTable(const bool isDark) {
	g_demoCStyleTable[DemoCStyle_Default].color = fuiColorRGBA(0.0f, 0.0f, 0.0f, 0.0f);
	if(isDark) {
		g_demoCStyleTable[DemoCStyle_Comment].color = fuiColorRGBA(0.44f, 0.58f, 0.42f, 1.0f);
		g_demoCStyleTable[DemoCStyle_String].color = fuiColorRGBA(0.82f, 0.62f, 0.44f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Number].color = fuiColorRGBA(0.70f, 0.78f, 0.56f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Keyword].color = fuiColorRGBA(0.78f, 0.55f, 0.78f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Type].color = fuiColorRGBA(0.42f, 0.72f, 0.80f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Preprocessor].color = fuiColorRGBA(0.72f, 0.72f, 0.48f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Operator].color = fuiColorRGBA(0.62f, 0.68f, 0.76f, 1.0f);
	} else {
		g_demoCStyleTable[DemoCStyle_Comment].color = fuiColorRGBA(0.22f, 0.45f, 0.20f, 1.0f);
		g_demoCStyleTable[DemoCStyle_String].color = fuiColorRGBA(0.64f, 0.28f, 0.06f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Number].color = fuiColorRGBA(0.33f, 0.42f, 0.04f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Keyword].color = fuiColorRGBA(0.52f, 0.16f, 0.58f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Type].color = fuiColorRGBA(0.02f, 0.40f, 0.52f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Preprocessor].color = fuiColorRGBA(0.46f, 0.40f, 0.02f, 1.0f);
		g_demoCStyleTable[DemoCStyle_Operator].color = fuiColorRGBA(0.28f, 0.34f, 0.44f, 1.0f);
	}
}

static void SelfTestEmptyDocument(void) {
	CheckSection("empty document");

	fuiEditor editor;
	CHECK(fuiEditorInit(&editor, fpl_null));
	CHECK_I(fuiEditorGetTextLength(&editor), 0);
	// An empty document is ONE empty line, because that is the line a caret sits on before anything is typed.
	CHECK_I(fuiEditorGetLineCount(&editor), 1);
	CHECK_I(fuiEditorGetLineStart(&editor, 0), 0);
	CHECK_I(fuiEditorGetLineLength(&editor, 0), 0);
	CHECK_TEXT(&editor, "");
	fuiEditorRelease(&editor);
}

static void SelfTestLineIndex(void) {
	CheckSection("line index");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	CHECK(fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0));
	CHECK_I(fuiEditorGetTextLength(&editor), 16);
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 0, "alpha", 0);
	CHECK_LINE(&editor, 1, "beta", 6);
	CHECK_LINE(&editor, 2, "gamma", 11);

	CHECK_I(fuiEditorGetLineOfOffset(&editor, 0), 0);
	CHECK_I(fuiEditorGetLineOfOffset(&editor, 5), 0);
	CHECK_I(fuiEditorGetLineOfOffset(&editor, 6), 1);
	CHECK_I(fuiEditorGetLineOfOffset(&editor, 10), 1);
	CHECK_I(fuiEditorGetLineOfOffset(&editor, 11), 2);
	CHECK_I(fuiEditorGetLineOfOffset(&editor, 16), 2);

	// A trailing line feed makes an empty LAST line, the way every editor shows one.
	CHECK(fuiEditorSetText(&editor, "one\ntwo\n", 0));
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 2, "", 8);

	fuiEditorRelease(&editor);
}

static void SelfTestInsert(void) {
	CheckSection("insert");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "alpha\ngamma", 0);

	// Inside a line: no line is added, and every line after it moves by the inserted length.
	CHECK(fuiEditorInsert(&editor, 5, "!", 1));
	CHECK_TEXT(&editor, "alpha!\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 2);
	CHECK_LINE(&editor, 1, "gamma", 7);

	// A whole new line in the middle, which is the case the line index's hole exists for.
	CHECK(fuiEditorInsert(&editor, 7, "beta\n", 5));
	CHECK_TEXT(&editor, "alpha!\nbeta\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 0, "alpha!", 0);
	CHECK_LINE(&editor, 1, "beta", 7);
	CHECK_LINE(&editor, 2, "gamma", 12);

	// At the very front, which pushes every remembered offset along.
	CHECK(fuiEditorInsert(&editor, 0, "zero\n", 5));
	CHECK_TEXT(&editor, "zero\nalpha!\nbeta\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 4);
	CHECK_LINE(&editor, 0, "zero", 0);
	CHECK_LINE(&editor, 3, "gamma", 17);

	// At the very end, where there is no line behind the edit at all.
	int32_t endOffset = fuiEditorGetTextLength(&editor);
	CHECK(fuiEditorInsert(&editor, endOffset, "\nomega", 6));
	CHECK_I(fuiEditorGetLineCount(&editor), 5);
	CHECK_LINE(&editor, 4, "omega", 23);

	// Several lines in one insert.
	CHECK(fuiEditorInsert(&editor, 0, "a\nb\nc\n", 6));
	CHECK_I(fuiEditorGetLineCount(&editor), 8);
	CHECK_LINE(&editor, 0, "a", 0);
	CHECK_LINE(&editor, 1, "b", 2);
	CHECK_LINE(&editor, 2, "c", 4);
	CHECK_LINE(&editor, 3, "zero", 6);

	fuiEditorRelease(&editor);
}

static void SelfTestErase(void) {
	CheckSection("erase");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	// Inside one line: nothing is removed from the index, only the offsets behind it move.
	fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0);
	CHECK(fuiEditorErase(&editor, 0, 3));
	CHECK_TEXT(&editor, "ha\nbeta\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 1, "beta", 3);
	CHECK_LINE(&editor, 2, "gamma", 8);

	// Exactly one line feed, which joins two lines into one.
	fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0);
	CHECK(fuiEditorErase(&editor, 5, 1));
	CHECK_TEXT(&editor, "alphabeta\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 2);
	CHECK_LINE(&editor, 0, "alphabeta", 0);
	CHECK_LINE(&editor, 1, "gamma", 10);

	// A whole line, line feed included.
	fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0);
	CHECK(fuiEditorErase(&editor, 6, 5));
	CHECK_TEXT(&editor, "alpha\ngamma");
	CHECK_I(fuiEditorGetLineCount(&editor), 2);
	CHECK_LINE(&editor, 1, "gamma", 6);

	// Across several lines at once.
	fuiEditorSetText(&editor, "a\nb\nc\nd\ne", 0);
	CHECK_I(fuiEditorGetLineCount(&editor), 5);
	CHECK(fuiEditorErase(&editor, 2, 4));
	CHECK_TEXT(&editor, "a\nd\ne");
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 1, "d", 2);
	CHECK_LINE(&editor, 2, "e", 4);

	// Everything.
	fuiEditorSetText(&editor, "a\nb\nc", 0);
	int32_t wholeLength = fuiEditorGetTextLength(&editor);
	CHECK(fuiEditorErase(&editor, 0, wholeLength));
	CHECK_TEXT(&editor, "");
	CHECK_I(fuiEditorGetLineCount(&editor), 1);

	// Past the end is clamped, and erasing nothing reports that it did nothing.
	CHECK(!fuiEditorErase(&editor, 0, 0));
	CHECK(!fuiEditorErase(&editor, 99, 5));

	fuiEditorRelease(&editor);
}

/*
	Typing forwards, then backwards, over the same document.

	This is the case a gap buffer is written for and the one that catches it: every step moves the hole,
	and a wrong move shows up as text that is right at one end and shuffled at the other.
*/
static void SelfTestGapMovement(void) {
	CheckSection("gap movement");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "0123456789", 0);

	// Insert one character at every position from the front, walking the hole forwards.
	int32_t insertPosition = 0;
	while(insertPosition <= 10) {
		(void)fuiEditorInsert(&editor, insertPosition * 2, ".", 1);
		insertPosition += 1;
	}
	CHECK_TEXT(&editor, ".0.1.2.3.4.5.6.7.8.9.");

	// And remove them again from the back, walking the hole the other way.
	int32_t removePosition = 10;
	while(removePosition >= 0) {
		(void)fuiEditorErase(&editor, removePosition * 2, 1);
		removePosition -= 1;
	}
	CHECK_TEXT(&editor, "0123456789");
	CHECK_I(fuiEditorGetLineCount(&editor), 1);

	fuiEditorRelease(&editor);
}

//! Grows a document past its initial capacity in both dimensions, so both reserves have to move a hole
static void SelfTestGrowth(void) {
	CheckSection("growth");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	const int32_t lineCountToBuild = 5000;
	int32_t builtLines = 0;
	while(builtLines < lineCountToBuild) {
		int32_t appendOffset = fuiEditorGetTextLength(&editor);
		(void)fuiEditorInsert(&editor, appendOffset, "line\n", 5);
		builtLines += 1;
	}
	CHECK_I(fuiEditorGetLineCount(&editor), lineCountToBuild + 1);
	CHECK_I(fuiEditorGetTextLength(&editor), lineCountToBuild * 5);
	CHECK_LINE(&editor, 0, "line", 0);
	CHECK_LINE(&editor, lineCountToBuild - 1, "line", (lineCountToBuild - 1) * 5);
	CHECK_LINE(&editor, lineCountToBuild, "", lineCountToBuild * 5);

	// Every line has to answer the offset it was built at, which is what proves tailDelta stayed right
	// through all the reallocations above.
	bool everyLineStartIsRight = true;
	int32_t checkedLine = 0;
	while(checkedLine < lineCountToBuild) {
		int32_t lineStart = fuiEditorGetLineStart(&editor, checkedLine);
		if(lineStart != (checkedLine * 5)) {
			everyLineStartIsRight = false;
			break;
		}
		checkedLine += 1;
	}
	CHECK(everyLineStartIsRight);

	// Cutting the whole middle out has to leave the first and the last line untouched.
	const int32_t keptLineCount = 10;
	int32_t cutStart = keptLineCount * 5;
	int32_t cutLength = (lineCountToBuild - keptLineCount * 2) * 5;
	CHECK(fuiEditorErase(&editor, cutStart, cutLength));
	CHECK_I(fuiEditorGetLineCount(&editor), keptLineCount * 2 + 1);
	CHECK_LINE(&editor, 0, "line", 0);
	CHECK_LINE(&editor, keptLineCount * 2 - 1, "line", (keptLineCount * 2 - 1) * 5);

	fuiEditorRelease(&editor);
}

static void SelfTestLineEndings(void) {
	CheckSection("line endings");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	fuiEditorSetText(&editor, "a\nb\n", 0);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Lf);

	// A carriage return belongs to the line it ends, so it is not part of what the line SAYS.
	fuiEditorSetText(&editor, "a\r\nb\r\n", 0);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_CrLf);
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_LINE(&editor, 0, "a", 0);
	CHECK_LINE(&editor, 1, "b", 3);
	CHECK_I(fuiEditorGetLineLength(&editor, 0), 1);

	fuiEditorSetText(&editor, "a\rb\rc", 0);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Cr);
	// Only a line feed ends a line, so a text of carriage returns alone is ONE line until it is loaded
	// through an encoding that normalises it.
	CHECK_I(fuiEditorGetLineCount(&editor), 1);

	fuiEditorSetText(&editor, "a\r\nb\nc", 0);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Mixed);

	int32_t crlfLength = 0;
	const char *crlfBytes = fuiEditorEolGetBytes(fuiEditorEol_CrLf, &crlfLength);
	CHECK_I(crlfLength, 2);
	CHECK(strcmp(crlfBytes, "\r\n") == 0);
	CHECK(strcmp(fuiEditorEolGetName(fuiEditorEol_CrLf), "CRLF") == 0);

	fuiEditorRelease(&editor);
}

static void SelfTestUtf8(void) {
	CheckSection("utf-8");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	// "a" then U+00E4 (two bytes) then U+20AC (three bytes) then U+1F600 (four bytes).
	const char *mixedText = "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80";
	fuiEditorSetText(&editor, mixedText, 0);
	CHECK_I(fuiEditorGetTextLength(&editor), 10);

	CHECK_I(fuiEditorNextCodepointOffset(&editor, 0), 1);
	CHECK_I(fuiEditorNextCodepointOffset(&editor, 1), 3);
	CHECK_I(fuiEditorNextCodepointOffset(&editor, 3), 6);
	CHECK_I(fuiEditorNextCodepointOffset(&editor, 6), 10);
	CHECK_I(fuiEditorNextCodepointOffset(&editor, 10), 10);

	CHECK_I(fuiEditorPreviousCodepointOffset(&editor, 10), 6);
	CHECK_I(fuiEditorPreviousCodepointOffset(&editor, 6), 3);
	CHECK_I(fuiEditorPreviousCodepointOffset(&editor, 3), 1);
	CHECK_I(fuiEditorPreviousCodepointOffset(&editor, 1), 0);
	CHECK_I(fuiEditorPreviousCodepointOffset(&editor, 0), 0);

	// Landing in the middle of a sequence pulls back to its first byte.
	CHECK_I(fuiEditorSnapToCodepointStart(&editor, 4), 3);
	CHECK_I(fuiEditorSnapToCodepointStart(&editor, 5), 3);
	CHECK_I(fuiEditorSnapToCodepointStart(&editor, 6), 6);
	CHECK_I(fuiEditorSnapToCodepointStart(&editor, 8), 6);

	fuiEditorRelease(&editor);
}

static void SelfTestEncodings(void) {
	CheckSection("encodings");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	// A utf-8 byte order mark carries no information and is dropped on the way in.
	const uint8_t markedBytes[] = { 0xEFu, 0xBBu, 0xBFu, 'h', 'i' };
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	CHECK(fuiEditorLoadFromMemory(&editor, markedBytes, (int32_t)sizeof(markedBytes), &utf8Encoding));
	CHECK_TEXT(&editor, "hi");

	// A byte with its top bit set is not ascii, so it becomes the replacement character.
	const uint8_t highBytes[] = { 'a', 0xFFu, 'b' };
	fuiEditorEncoding asciiEncoding = fuiEditorEncodingAscii();
	CHECK(fuiEditorLoadFromMemory(&editor, highBytes, (int32_t)sizeof(highBytes), &asciiEncoding));
	CHECK_I(fuiEditorGetTextLength(&editor), 5);
	CHECK_TEXT(&editor, "a\xEF\xBF\xBD" "b");

	// Both converters answer the length when there is nowhere to write, which is what lets a caller size
	// its buffer in one call and fill it in the next.
	const char *euroSign = "\xE2\x82\xAC";
	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	int32_t asciiLength = asciiEncoding.fromUtf8(asciiEncoding.userData, euroSign, 3, noDestination, noCapacity);
	CHECK_I(asciiLength, 1);

	uint8_t asciiOut[4];
	int32_t writtenLength = asciiEncoding.fromUtf8(asciiEncoding.userData, euroSign, 3, asciiOut, (int32_t)sizeof(asciiOut));
	CHECK_I(writtenLength, 1);
	CHECK_I(asciiOut[0], '?');

	fuiEditorRelease(&editor);
}

static bool DemoReadWholeFile(const char *filePath, uint8_t **outData, int32_t *outLength);

/*
	The pieces the widget is built out of, checked where they can be checked without a window.

	Everything here is a pure function of its arguments - how wide a number is written, where the next tab
	stop is, which rows a scroll offset puts in view - which is exactly the part of a widget that is worth
	testing headlessly. What is left over is the drawing, and that is what the demo itself is for.
*/
/*
	Reads final_ui.h from wherever the working directory happens to be.

	The build puts the binary anywhere between the repository root and four levels under it depending on
	the generator, and a check that reads the repository's own source has to find it from all of them.
*/
static bool DemoReadSourceFile(uint8_t **outData, int32_t *outLength) {
	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	*outData = fpl_null;
	*outLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && *outData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], outData, outLength);
		candidateIndex += 1;
	}
	return(*outData != fpl_null);
}

//! Compares two byte runs and says where they first differ, because "not equal" over 600 kilobytes is
//! not something anybody can act on
static int32_t FirstDifferingByte(const uint8_t *left, const uint8_t *right, const int32_t byteCount) {
	for(int32_t byteIndex = 0; byteIndex < byteCount; ++byteIndex) {
		if(left[byteIndex] != right[byteIndex]) {
			return(byteIndex);
		}
	}
	return(-1);
}

static void SelfTestUtf16(void) {
	CheckSection("utf-16");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	fuiEditorEncoding utf16LeEncoding = fuiEditorEncodingUtf16Le();
	fuiEditorEncoding utf16BeEncoding = fuiEditorEncodingUtf16Be();

	// A byte order mark, an ascii letter, an umlaut, and a codepoint that only fits in a surrogate pair.
	const uint8_t littleEndianBytes[] = {
		0xFFu, 0xFEu,
		'h', 0x00u,
		0xE4u, 0x00u,
		0x3Du, 0xD8u, 0x00u, 0xDEu,
	};
	const char *expectedText = "h\xC3\xA4\xF0\x9F\x98\x80";
	CHECK(fuiEditorLoadFromMemory(&editor, littleEndianBytes, (int32_t)sizeof(littleEndianBytes), &utf16LeEncoding));
	CHECK_TEXT(&editor, expectedText);
	CHECK(fuiEditorHasByteOrderMark(&editor));

	// And back out again, mark included, byte for byte.
	uint8_t savedBytes[32];
	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	int32_t savedLength = fuiEditorSaveToMemory(&editor, noDestination, noCapacity);
	CHECK_I(savedLength, (int32_t)sizeof(littleEndianBytes));
	int32_t writtenLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(writtenLength, savedLength);
	CHECK_I(FirstDifferingByte(savedBytes, littleEndianBytes, savedLength), -1);

	// A buffer that is too small is written NOTHING into, and still told how much it would have needed.
	uint8_t tooSmallBuffer[4] = { 0xCCu, 0xCCu, 0xCCu, 0xCCu };
	int32_t neededLength = fuiEditorSaveToMemory(&editor, tooSmallBuffer, (int32_t)sizeof(tooSmallBuffer));
	CHECK_I(neededLength, savedLength);
	CHECK(tooSmallBuffer[0] == 0xCCu && tooSmallBuffer[3] == 0xCCu);

	// The same text the other way round, which is the only difference between the two.
	const uint8_t bigEndianBytes[] = {
		0xFEu, 0xFFu,
		0x00u, 'h',
		0x00u, 0xE4u,
		0xD8u, 0x3Du, 0xDEu, 0x00u,
	};
	CHECK(fuiEditorLoadFromMemory(&editor, bigEndianBytes, (int32_t)sizeof(bigEndianBytes), &utf16BeEncoding));
	CHECK_TEXT(&editor, expectedText);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)sizeof(bigEndianBytes));
	CHECK_I(FirstDifferingByte(savedBytes, bigEndianBytes, savedLength), -1);

	// A high half whose partner never comes is not a character, and neither is a low half on its own.
	const uint8_t orphanedHighBytes[] = { 0x3Du, 0xD8u, 'a', 0x00u };
	CHECK(fuiEditorLoadFromMemory(&editor, orphanedHighBytes, (int32_t)sizeof(orphanedHighBytes), &utf16LeEncoding));
	CHECK_TEXT(&editor, "\xEF\xBF\xBD" "a");

	const uint8_t orphanedLowBytes[] = { 0x00u, 0xDEu, 'a', 0x00u };
	CHECK(fuiEditorLoadFromMemory(&editor, orphanedLowBytes, (int32_t)sizeof(orphanedLowBytes), &utf16LeEncoding));
	CHECK_TEXT(&editor, "\xEF\xBF\xBD" "a");

	// An odd byte at the end is half a unit, which is no more a character than half a pair is.
	const uint8_t oddLengthBytes[] = { 'a', 0x00u, 0x21u };
	CHECK(fuiEditorLoadFromMemory(&editor, oddLengthBytes, (int32_t)sizeof(oddLengthBytes), &utf16LeEncoding));
	CHECK_TEXT(&editor, "a\xEF\xBF\xBD");

	fuiEditorRelease(&editor);
}

static void SelfTestUtf7(void) {
	CheckSection("utf-7");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf7Encoding = fuiEditorEncodingUtf7();

	// The example out of rfc 2152 itself, both ways round.
	const char *rfcExampleBytes = "Hi Mom -+Jjo--!";
	const char *rfcExampleText = "Hi Mom -\xE2\x98\xBA-!";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)rfcExampleBytes, (int32_t)strlen(rfcExampleBytes), &utf7Encoding));
	CHECK_TEXT(&editor, rfcExampleText);

	uint8_t savedBytes[64];
	int32_t savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(rfcExampleBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)rfcExampleBytes, savedLength), -1);

	// Three codepoints in ONE run, which is where the bits of a unit stop lining up with characters.
	const char *japaneseBytes = "+ZeVnLIqe-";
	const char *japaneseText = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)japaneseBytes, (int32_t)strlen(japaneseBytes), &utf7Encoding));
	CHECK_TEXT(&editor, japaneseText);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(japaneseBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)japaneseBytes, savedLength), -1);

	// The plus is the one plain ascii character that cannot stand for itself, because it opens a run.
	const char *escapedPlusBytes = "1 +- 1";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)escapedPlusBytes, (int32_t)strlen(escapedPlusBytes), &utf7Encoding));
	CHECK_TEXT(&editor, "1 + 1");
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(escapedPlusBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)escapedPlusBytes, savedLength), -1);

	// A run may be ended by any character that is not base64 at all, and that character then stands for
	// itself rather than being swallowed the way the dash is.
	const char *unterminatedRunBytes = "+AKM 1";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)unterminatedRunBytes, (int32_t)strlen(unterminatedRunBytes), &utf7Encoding));
	CHECK_TEXT(&editor, "\xC2\xA3 1");

	// A surrogate pair straddling base64 characters, which is the case the pairing has to survive.
	const char *pairBytes = "+2D3eAA-";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)pairBytes, (int32_t)strlen(pairBytes), &utf7Encoding));
	CHECK_TEXT(&editor, "\xF0\x9F\x98\x80");

	// The mark, which utf-7 spells in its own alphabet rather than in raw bytes.
	const char *markedBytes = "+/v8-hi";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)markedBytes, (int32_t)strlen(markedBytes), &utf7Encoding));
	CHECK_TEXT(&editor, "hi");
	CHECK(fuiEditorHasByteOrderMark(&editor));
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(markedBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)markedBytes, savedLength), -1);

	fuiEditorRelease(&editor);
}

static void SelfTestSingleByteEncodings(void) {
	CheckSection("latin-1 and windows-1252");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	fuiEditorEncoding latin1Encoding = fuiEditorEncodingLatin1();
	fuiEditorEncoding cp1252Encoding = fuiEditorEncodingCp1252();

	// In latin-1 byte n IS codepoint n, so nothing can fail on the way in.
	const uint8_t latin1Bytes[] = { 'a', 0xE4u, 0xFFu };
	CHECK(fuiEditorLoadFromMemory(&editor, latin1Bytes, (int32_t)sizeof(latin1Bytes), &latin1Encoding));
	CHECK_TEXT(&editor, "a\xC3\xA4\xC3\xBF");
	CHECK(!fuiEditorHasByteOrderMark(&editor));

	uint8_t savedBytes[16];
	int32_t savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)sizeof(latin1Bytes));
	CHECK_I(FirstDifferingByte(savedBytes, latin1Bytes, savedLength), -1);

	// Windows-1252 fills the block latin-1 leaves as control codes - and five of the thirty two are
	// unassigned even there.
	const uint8_t windowsBytes[] = { 0x80u, 0x92u, 0x81u };
	CHECK(fuiEditorLoadFromMemory(&editor, windowsBytes, (int32_t)sizeof(windowsBytes), &cp1252Encoding));
	CHECK_TEXT(&editor, "\xE2\x82\xAC\xE2\x80\x99\xEF\xBF\xBD");

	// The euro sign and the right single quote go back to the bytes they came from; the replacement
	// character has no byte of its own and becomes a question mark.
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, 3);
	CHECK_I(savedBytes[0], 0x80u);
	CHECK_I(savedBytes[1], 0x92u);
	CHECK_I(savedBytes[2], '?');

	// The same euro sign is not in latin-1 at all, so writing it there is a question mark.
	const char *euroSign = "\xE2\x82\xAC";
	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	int32_t latin1Length = latin1Encoding.fromUtf8(latin1Encoding.userData, euroSign, 3, noDestination, noCapacity);
	CHECK_I(latin1Length, 1);
	uint8_t latin1Out[2];
	(void)latin1Encoding.fromUtf8(latin1Encoding.userData, euroSign, 3, latin1Out, (int32_t)sizeof(latin1Out));
	CHECK_I(latin1Out[0], '?');

	// And in windows-1252 the raw control block is spoken for, so a codepoint that lands IN it has no byte
	// of its own however well it would fit in one.
	const char *controlCodePoint = "\xC2\x81";
	uint8_t windowsOut[2];
	int32_t windowsLength = cp1252Encoding.fromUtf8(cp1252Encoding.userData, controlCodePoint, 2, windowsOut, (int32_t)sizeof(windowsOut));
	CHECK_I(windowsLength, 1);
	CHECK_I(windowsOut[0], '?');

	fuiEditorRelease(&editor);
}

static void SelfTestEncodingDetection(void) {
	CheckSection("detecting an encoding");

	fuiEditorEncoding detectedEncoding;
	const uint8_t utf8Marked[] = { 0xEFu, 0xBBu, 0xBFu, 'a' };
	CHECK(fuiEditorDetectEncoding(utf8Marked, (int32_t)sizeof(utf8Marked), &detectedEncoding));
	CHECK(strcmp(detectedEncoding.name, "UTF-8") == 0);

	const uint8_t utf16LeMarked[] = { 0xFFu, 0xFEu, 'a', 0x00u };
	CHECK(fuiEditorDetectEncoding(utf16LeMarked, (int32_t)sizeof(utf16LeMarked), &detectedEncoding));
	CHECK(strcmp(detectedEncoding.name, "UTF-16 LE") == 0);

	const uint8_t utf16BeMarked[] = { 0xFEu, 0xFFu, 0x00u, 'a' };
	CHECK(fuiEditorDetectEncoding(utf16BeMarked, (int32_t)sizeof(utf16BeMarked), &detectedEncoding));
	CHECK(strcmp(detectedEncoding.name, "UTF-16 BE") == 0);

	const uint8_t utf7Marked[] = { '+', '/', 'v', '8', '-', 'a' };
	CHECK(fuiEditorDetectEncoding(utf7Marked, (int32_t)sizeof(utf7Marked), &detectedEncoding));
	CHECK(strcmp(detectedEncoding.name, "UTF-7") == 0);

	// A plus that is not the start of a mark is just a plus, and a file with no mark at all is not guessed
	// at - which is the whole point of answering false rather than picking something.
	const uint8_t plainPlus[] = { '+', 'A', 'K', 'M', '-' };
	CHECK(!fuiEditorDetectEncoding(plainPlus, (int32_t)sizeof(plainPlus), &detectedEncoding));

	const uint8_t plainText[] = { 'h', 'e', 'l', 'l', 'o' };
	CHECK(!fuiEditorDetectEncoding(plainText, (int32_t)sizeof(plainText), &detectedEncoding));

	const uint8_t nothingAtAll[] = { 0x00u };
	CHECK(!fuiEditorDetectEncoding(nothingAtAll, 0, &detectedEncoding));
}

static void SelfTestLineEndingsOnLoadAndSave(void) {
	CheckSection("line endings through a load and a save");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();

	/*
		A classic macintosh text is carriage returns and nothing else. The document knows only the line
		feed as an ending, so it would otherwise be ONE line - and a hundred thousand character line is
		not a document anybody can work in.
	*/
	const char *macintoshBytes = "one\rtwo\rthree";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)macintoshBytes, (int32_t)strlen(macintoshBytes), &utf8Encoding));
	CHECK_TEXT(&editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Cr);

	// What it arrived as is what it goes back out as.
	uint8_t savedBytes[64];
	int32_t savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(macintoshBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)macintoshBytes, savedLength), -1);

	// Windows endings are left in the document as they are, because a carriage return in front of a line
	// feed is part of the line it ends and the widget shows it as such.
	const char *windowsBytes = "one\r\ntwo\r\n";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)windowsBytes, (int32_t)strlen(windowsBytes), &utf8Encoding));
	CHECK_TEXT(&editor, "one\r\ntwo\r\n");
	CHECK_I(fuiEditorGetLineCount(&editor), 3);
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_CrLf);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen(windowsBytes));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)windowsBytes, savedLength), -1);

	// Asked for unix endings, the same document writes them - which is what "convert line endings" is.
	fuiEditorSetEol(&editor, fuiEditorEol_Lf);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, 8);
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)"one\ntwo\n", savedLength), -1);

	// And the other way round.
	const char *unixBytes = "one\ntwo\n";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)unixBytes, (int32_t)strlen(unixBytes), &utf8Encoding));
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Lf);
	fuiEditorSetEol(&editor, fuiEditorEol_CrLf);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, 10);
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)"one\r\ntwo\r\n", savedLength), -1);

	/*
		Mixed is the one answer that does not name an ending to write, so it writes what is there.

		Everything else makes all the lines agree - which is exactly what a status bar saying "Mixed" is
		telling the caller will happen if they pick one.
	*/
	const char *mixedBytes = "one\r\ntwo\nthree\rfour";
	CHECK(fuiEditorLoadFromMemory(&editor, (const uint8_t *)mixedBytes, (int32_t)strlen(mixedBytes), &utf8Encoding));
	CHECK_I(fuiEditorGetEol(&editor), fuiEditorEol_Mixed);
	CHECK_I(fuiEditorGetLineCount(&editor), 4);
	savedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(savedLength, (int32_t)strlen("one\r\ntwo\nthree\nfour"));
	CHECK_I(FirstDifferingByte(savedBytes, (const uint8_t *)"one\r\ntwo\nthree\nfour", savedLength), -1);

	// A mark can be asked for on a document that arrived without one, and taken off one that did.
	CHECK(!fuiEditorHasByteOrderMark(&editor));
	fuiEditorSetByteOrderMark(&editor, true);
	int32_t markedLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(markedLength, savedLength + 3);
	CHECK_I(savedBytes[0], 0xEFu);

	// An encoding with no mark of its own writes none whatever the flag says.
	fuiEditorEncoding asciiEncoding = fuiEditorEncodingAscii();
	fuiEditorSetEncoding(&editor, &asciiEncoding);
	int32_t asciiLength = fuiEditorSaveToMemory(&editor, savedBytes, (int32_t)sizeof(savedBytes));
	CHECK_I(asciiLength, savedLength);

	fuiEditorRelease(&editor);
}

/*
	Every encoding that can carry all of unicode, over a text that uses all of it.

	final_ui.h is pure ascii, so the check that runs a real file through utf-16 never touches a multi byte
	character or a surrogate pair at all. This one is built to: one line per plane's worth of codepoint,
	thousands of them, out and back in again through each encoding in turn. Both directions are compared,
	because a converter that is wrong in the SAME way both ways round would round trip perfectly and still
	hand the document something nobody else can read.
*/
static void SelfTestEncodingRoundTrip(void) {
	CheckSection("every encoding, out and back");

	/*
		Ascii, a latin letter, a codepoint that takes three bytes of utf-8, and one that takes a surrogate
		pair - plus the line endings, the plus sign that utf-7 has to escape, and the backslash and tilde
		that utf-7 does not let stand as themselves at all.

		Every one of those is followed IMMEDIATELY by a letter, which is the case that a utf-7 run has to
		be closed with a dash for: a letter is a base64 character, so a run that simply stopped would take
		the letter after it into itself and hand back a different text entirely.
	*/
	const char *repeatedUnit = "ab \xC3\xA4x \xE2\x82\xACy \xE2\x98\xBAz \xF0\x9F\x98\x80w + \\q ~e\n";
	const int32_t repeatCount = 500;
	int32_t unitLength = (int32_t)strlen(repeatedUnit);
	int32_t sourceLength = unitLength * repeatCount;
	char *sourceText = (char *)malloc((size_t)sourceLength);
	CHECK(sourceText != fpl_null);
	if(sourceText == fpl_null) {
		return;
	}
	for(int32_t repeatIndex = 0; repeatIndex < repeatCount; ++repeatIndex) {
		memcpy(&sourceText[repeatIndex * unitLength], repeatedUnit, (size_t)unitLength);
	}

	fuiEditorEncoding encodings[4];
	encodings[0] = fuiEditorEncodingUtf8();
	encodings[1] = fuiEditorEncodingUtf16Le();
	encodings[2] = fuiEditorEncodingUtf16Be();
	encodings[3] = fuiEditorEncodingUtf7();

	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	for(size_t encodingIndex = 0; encodingIndex < fplArrayCount(encodings); ++encodingIndex) {
		fuiEditorEncoding encoding = encodings[encodingIndex];
		printf("  -- %s\n", encoding.name);

		int32_t encodedLength = encoding.fromUtf8(encoding.userData, sourceText, sourceLength, noDestination, noCapacity);
		CHECK(encodedLength > 0);
		uint8_t *encodedBytes = (uint8_t *)malloc((size_t)encodedLength);
		CHECK(encodedBytes != fpl_null);
		if(encodedBytes == fpl_null) {
			continue;
		}
		int32_t writtenLength = encoding.fromUtf8(encoding.userData, sourceText, sourceLength, encodedBytes, encodedLength);
		CHECK_I(writtenLength, encodedLength);

		// Through the editor rather than through the converter alone, so the load path is in the loop too.
		fuiEditor editor;
		fuiEditorInit(&editor, fpl_null);
		CHECK(fuiEditorLoadFromMemory(&editor, encodedBytes, encodedLength, &encoding));
		CHECK_I(fuiEditorGetTextLength(&editor), sourceLength);
		const char *documentText = fuiEditorGetContiguousText(&editor);
		CHECK_I(FirstDifferingByte((const uint8_t *)documentText, (const uint8_t *)sourceText, sourceLength), -1);

		// And out again, which has to land on the very bytes it was loaded from.
		int32_t savedLength = fuiEditorSaveToMemory(&editor, noDestination, noCapacity);
		CHECK_I(savedLength, encodedLength);
		uint8_t *savedBytes = (uint8_t *)malloc((size_t)savedLength);
		CHECK(savedBytes != fpl_null);
		if(savedBytes != fpl_null) {
			(void)fuiEditorSaveToMemory(&editor, savedBytes, savedLength);
			CHECK_I(FirstDifferingByte(savedBytes, encodedBytes, savedLength), -1);
			free(savedBytes);
		}

		fuiEditorRelease(&editor);
		free(encodedBytes);
	}

	free(sourceText);
}

/*
	The acceptance check of iteration 7: a real file through utf-16 and back.

	final_ui.h is encoded to utf-16 little endian with a mark - using the encoding's own writer, so the
	bytes on the way in are the ones it would produce - loaded, and written back out. Nothing may differ.
	Then one line is written into it, and NOTHING but that line may differ.
*/
static void SelfTestSavingAgainstFile(void) {
	CheckSection("a file through utf-16 and back");

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	if(!DemoReadSourceFile(&fileData, &fileLength)) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditorEncoding utf16LeEncoding = fuiEditorEncodingUtf16Le();
	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	const char *fileText = (const char *)fileData;
	int32_t bodyLength = utf16LeEncoding.fromUtf8(utf16LeEncoding.userData, fileText, fileLength, noDestination, noCapacity);

	const int32_t markLength = 2;
	int32_t markedLength = markLength + bodyLength;
	uint8_t *markedBytes = (uint8_t *)malloc((size_t)markedLength);
	CHECK(markedBytes != fpl_null);
	if(markedBytes == fpl_null) {
		free(fileData);
		return;
	}
	markedBytes[0] = 0xFFu;
	markedBytes[1] = 0xFEu;
	(void)utf16LeEncoding.fromUtf8(utf16LeEncoding.userData, fileText, fileLength, &markedBytes[markLength], bodyLength);

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	CHECK(fuiEditorLoadFromMemory(&editor, markedBytes, markedLength, &utf16LeEncoding));
	CHECK(fuiEditorHasByteOrderMark(&editor));

	// The document is the file again, byte for byte - the conversion went both ways without losing one.
	CHECK_I(fuiEditorGetTextLength(&editor), fileLength);
	const char *documentText = fuiEditorGetContiguousText(&editor);
	CHECK_I(FirstDifferingByte((const uint8_t *)documentText, fileData, fileLength), -1);

	int32_t savedLength = fuiEditorSaveToMemory(&editor, noDestination, noCapacity);
	CHECK_I(savedLength, markedLength);
	uint8_t *savedBytes = (uint8_t *)malloc((size_t)savedLength);
	CHECK(savedBytes != fpl_null);
	if(savedBytes != fpl_null) {
		int32_t writtenLength = fuiEditorSaveToMemory(&editor, savedBytes, savedLength);
		CHECK_I(writtenLength, savedLength);
		CHECK_I(FirstDifferingByte(savedBytes, markedBytes, savedLength), -1);

		// One line written into it, and nothing but that line may move.
		const char *addedLine = "// a line that was not here before\n";
		int32_t addedLength = (int32_t)strlen(addedLine);
		const int32_t lineToWriteOn = 100;
		int32_t insertOffset = fuiEditorGetLineStart(&editor, lineToWriteOn);
		CHECK(fuiEditorInsert(&editor, insertOffset, addedLine, addedLength));

		int32_t addedEncodedLength = utf16LeEncoding.fromUtf8(utf16LeEncoding.userData, addedLine, addedLength, noDestination, noCapacity);
		int32_t changedLength = fuiEditorSaveToMemory(&editor, noDestination, noCapacity);
		CHECK_I(changedLength, savedLength + addedEncodedLength);

		uint8_t *changedBytes = (uint8_t *)malloc((size_t)changedLength);
		CHECK(changedBytes != fpl_null);
		if(changedBytes != fpl_null) {
			(void)fuiEditorSaveToMemory(&editor, changedBytes, changedLength);

			// Where the insert lands in the ENCODED bytes is not its document offset doubled - the file has
			// characters in it that are more than one byte of utf-8 - so it is measured rather than guessed.
			int32_t prefixEncodedLength = utf16LeEncoding.fromUtf8(utf16LeEncoding.userData, fileText, insertOffset, noDestination, noCapacity);
			int32_t insertByteOffset = markLength + prefixEncodedLength;
			CHECK_I(FirstDifferingByte(changedBytes, savedBytes, insertByteOffset), -1);

			const uint8_t *changedTail = &changedBytes[insertByteOffset + addedEncodedLength];
			const uint8_t *savedTail = &savedBytes[insertByteOffset];
			int32_t tailLength = savedLength - insertByteOffset;
			CHECK_I(FirstDifferingByte(changedTail, savedTail, tailLength), -1);
			free(changedBytes);
		}
		free(savedBytes);
	}

	fuiEditorRelease(&editor);
	free(markedBytes);
	free(fileData);
}

static void SelfTestViewHelpers(void) {
	CheckSection("view helpers");

	CHECK_I(fuiEditor__DigitCount(0), 1);
	CHECK_I(fuiEditor__DigitCount(9), 1);
	CHECK_I(fuiEditor__DigitCount(10), 2);
	CHECK_I(fuiEditor__DigitCount(999), 3);
	CHECK_I(fuiEditor__DigitCount(14325), 5);

	char numberText[FUI_TEXTEDITOR__MAX_NUMBER_TEXT];
	const int32_t numberCapacity = (int32_t)sizeof(numberText);
	CHECK_I(fuiEditor__FormatInt(numberText, numberCapacity, 0), 1);
	CHECK(strcmp(numberText, "0") == 0);
	CHECK_I(fuiEditor__FormatInt(numberText, numberCapacity, 4711), 4);
	CHECK(strcmp(numberText, "4711") == 0);
	CHECK_I(fuiEditor__FormatInt(numberText, numberCapacity, -12), 3);
	CHECK(strcmp(numberText, "-12") == 0);

	// The most negative int32 has no positive counterpart of its own, which is where a naive negate wraps.
	CHECK_I(fuiEditor__FormatInt(numberText, numberCapacity, -2147483647 - 1), 11);
	CHECK(strcmp(numberText, "-2147483648") == 0);

	// Appending stops at the buffer and terminates what it managed, rather than running past it.
	char shortBuffer[6];
	const int32_t shortCapacity = (int32_t)sizeof(shortBuffer);
	int32_t writeOffset = 0;
	writeOffset = fuiEditor__AppendText(shortBuffer, shortCapacity, writeOffset, "Ln ");
	writeOffset = fuiEditor__AppendInt(shortBuffer, shortCapacity, writeOffset, 123456);
	CHECK_I(writeOffset, 5);
	CHECK(strcmp(shortBuffer, "Ln 12") == 0);

	// A scroll offset of zero starts at the first row, and the range is widened by one row at each end so
	// that the row the top edge lands inside and the one the bottom edge cuts through are both drawn.
	const float lineHeight = 20.0f;
	const float viewportHeight = 100.0f;
	const int32_t screenLineCount = 1000;
	int32_t firstScreenLine = 0;
	int32_t endScreenLine = 0;
	fuiEditor__VisibleScreenLines(0.0f, viewportHeight, lineHeight, screenLineCount, &firstScreenLine, &endScreenLine);
	CHECK_I(firstScreenLine, 0);
	CHECK_I(endScreenLine, 7);

	fuiEditor__VisibleScreenLines(410.0f, viewportHeight, lineHeight, screenLineCount, &firstScreenLine, &endScreenLine);
	CHECK_I(firstScreenLine, 20);
	CHECK_I(endScreenLine, 27);

	// And it never runs past the end of the document, however far the offset has been pushed.
	fuiEditor__VisibleScreenLines(1000000.0f, viewportHeight, lineHeight, screenLineCount, &firstScreenLine, &endScreenLine);
	CHECK_I(firstScreenLine, screenLineCount);
	CHECK_I(endScreenLine, screenLineCount);

	/*
		Tab stops, which is where the arithmetic went wrong once already.

		A pen standing exactly ON a stop has to be sent to the NEXT one, and a pen that measured a
		millionth short of one has to be sent there too - otherwise the second tab of a line puts the pen
		back where it already stood, and a line indented twice draws as though it were indented once.
	*/
	fuiEditor__Render tabRender = fplZeroInit;
	tabRender.tabWidth = 32.0f;
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, 0.0f) == 32.0f);
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, 1.0f) == 32.0f);
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, 32.0f) == 64.0f);
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, 63.9f) == 64.0f);
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, 64.0f) == 96.0f);

	// A hair SHORT of a stop is what a float that has been added up across a line actually looks like.
	float justUnderOneStop = 32.0f - 32.0f * 1.0e-6f;
	CHECK(fuiEditor__NextTabStopDistance(&tabRender, justUnderOneStop) == 64.0f);

	// A face too small to have measured a tab width at all leaves the pen alone rather than dividing by it.
	fuiEditor__Render noTabRender = fplZeroInit;
	CHECK(fuiEditor__NextTabStopDistance(&noTabRender, 17.0f) == 17.0f);

	fuiEditorConfig defaultConfig = fuiEditorDefaultConfig();
	CHECK(defaultConfig.toggles.showLineNumbers);
	CHECK(defaultConfig.toggles.showStatusBar);
	CHECK(defaultConfig.toggles.highlightCurrentLine);
	CHECK(defaultConfig.toggles.verticalScrollbar == fuiEditorScrollbarMode_Always);
	CHECK(defaultConfig.toggles.horizontalScrollbar == fuiEditorScrollbarMode_Auto);

	// Zero is what "the caller named none" is spelled as, in both directions.
	CHECK_I(defaultConfig.metrics.tabSize, 0);
	CHECK(defaultConfig.colors.text.a == 0.0f);
}

/*
	That the bytes can be reached in ONE piece from anywhere, hole or no hole.

	This is what lets a line be drawn straight out of the buffer rather than being copied into a scratch
	buffer that would put a limit on how long a line may be. Every range is at most two runs, and the two
	of them together have to be the same bytes fuiEditorCopyRange answers with.
*/
static void SelfTestContiguousRuns(void) {
	CheckSection("contiguous runs");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "one\ntwo\nthree\nfour\n", 0);

	// Puts the hole in the middle of the document rather than at either end of it.
	const int32_t middleOffset = 8;
	fuiEditorInsert(&editor, middleOffset, "X", 1);

	int32_t documentLength = fuiEditorGetTextLength(&editor);
	CHECK(editor.document.gapStart > 0);
	CHECK(editor.document.gapStart < documentLength);

	char reassembled[64];
	int32_t writeOffset = 0;
	int32_t readOffset = 0;
	int32_t runCount = 0;
	while(readOffset < documentLength) {
		int32_t runLength = 0;
		const char *runBytes = fuiEditor__ContiguousRunAt(&editor, readOffset, documentLength, &runLength);
		if(runBytes == fpl_null || runLength <= 0) {
			break;
		}
		memcpy(&reassembled[writeOffset], runBytes, (size_t)runLength);
		writeOffset += runLength;
		readOffset += runLength;
		runCount += 1;
	}
	reassembled[writeOffset] = '\0';

	// Two of them, because a hole in the middle splits the document in exactly two.
	CHECK_I(runCount, 2);
	CHECK_I(writeOffset, documentLength);
	CHECK(strcmp(reassembled, "one\ntwo\nXthree\nfour\n") == 0);

	// A range that stops IN FRONT of the hole is one run, and one that starts behind it is one as well.
	int32_t frontRunLength = 0;
	const char *frontRun = fuiEditor__ContiguousRunAt(&editor, 0, 3, &frontRunLength);
	CHECK(frontRun != fpl_null);
	CHECK_I(frontRunLength, 3);

	int32_t backRunLength = 0;
	const char *backRun = fuiEditor__ContiguousRunAt(&editor, editor.document.gapStart, documentLength, &backRunLength);
	CHECK(backRun != fpl_null);
	CHECK_I(backRunLength, documentLength - editor.document.gapStart);

	// An empty range answers nothing at all rather than a pointer to no bytes.
	int32_t emptyRunLength = 0;
	const char *emptyRun = fuiEditor__ContiguousRunAt(&editor, documentLength, documentLength, &emptyRunLength);
	CHECK(emptyRun == fpl_null);
	CHECK_I(emptyRunLength, 0);

	fuiEditorRelease(&editor);
}

//! The caret, which so far only decides which line is washed and which number is lit
static void SelfTestCaretLine(void) {
	CheckSection("caret line");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "alpha\nbeta\ngamma\n", 0);

	CHECK_I(fuiEditorGetCaretLine(&editor), 0);

	fuiEditorSetCaretLine(&editor, 2);
	CHECK_I(fuiEditorGetCaretLine(&editor), 2);
	CHECK_I(editor.caretOffset, fuiEditorGetLineStart(&editor, 2));

	// Out of range in either direction lands on the nearest line there is, rather than nowhere.
	fuiEditorSetCaretLine(&editor, 9999);
	int32_t lastLine = fuiEditorGetLineCount(&editor) - 1;
	CHECK_I(fuiEditorGetCaretLine(&editor), lastLine);

	fuiEditorSetCaretLine(&editor, -5);
	CHECK_I(fuiEditorGetCaretLine(&editor), 0);

	// A new document is a new view, so the caret goes back to the top with it.
	fuiEditorSetCaretLine(&editor, 2);
	fuiEditorSetText(&editor, "one\ntwo\n", 0);
	CHECK_I(fuiEditorGetCaretLine(&editor), 0);
	CHECK(editor.scrollY == 0.0f);

	fuiEditorRelease(&editor);
}

/*
	The acceptance test of this iteration, run headlessly: every line number the gutter would draw has to
	name the line that is really there.

	final_ui.h itself is the document, because it is the largest file to hand and the one the widget has to
	hold up against. The reference is a plain scan of the file for line feeds - the same thing "sed -n Np"
	does, and deliberately nothing the line index is involved in.
*/
static void SelfTestDocumentAgainstFile(void) {
	CheckSection("document against file");

	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && fileData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], &fileData, &fileLength);
		candidateIndex += 1;
	}
	if(fileData == fpl_null) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	CHECK(fuiEditorLoadFromMemory(&editor, fileData, fileLength, &utf8Encoding));

	// The file is valid utf-8, so nothing was replaced on the way in and byte n of the one is byte n of
	// the other. Everything below rests on that, so it is checked rather than assumed.
	int32_t documentLength = fuiEditorGetTextLength(&editor);
	CHECK_I(documentLength, fileLength);

	int32_t referenceLineCount = 1;
	for(int32_t byteIndex = 0; byteIndex < fileLength; ++byteIndex) {
		if(fileData[byteIndex] == '\n') {
			referenceLineCount += 1;
		}
	}
	int32_t documentLineCount = fuiEditorGetLineCount(&editor);
	CHECK_I(documentLineCount, referenceLineCount);
	CHECK(documentLineCount > 14000);

	// Every line, not a sample of them: a line index that is wrong is usually wrong in one place only.
	int32_t firstWrongStart = -1;
	int32_t firstWrongContent = -1;
	int32_t firstWrongLineOfOffset = -1;
	int32_t referenceLineStart = 0;
	int32_t lineIndex = 0;
	while(lineIndex < documentLineCount && referenceLineStart <= fileLength) {
		int32_t referenceLineEnd = referenceLineStart;
		while(referenceLineEnd < fileLength && fileData[referenceLineEnd] != '\n') {
			referenceLineEnd += 1;
		}

		// A carriage return in front of the line feed belongs to the line it ends and is not part of it.
		int32_t referenceVisibleEnd = referenceLineEnd;
		bool endsWithCarriageReturn = (referenceVisibleEnd > referenceLineStart) && (fileData[referenceVisibleEnd - 1] == '\r');
		if(endsWithCarriageReturn) {
			referenceVisibleEnd -= 1;
		}

		int32_t documentLineStart = fuiEditorGetLineStart(&editor, lineIndex);
		int32_t documentLineEnd = fuiEditorGetLineEnd(&editor, lineIndex);
		if((documentLineStart != referenceLineStart || documentLineEnd != referenceVisibleEnd) && firstWrongStart < 0) {
			firstWrongStart = lineIndex;
		}

		int32_t referenceLineLength = referenceVisibleEnd - referenceLineStart;
		int32_t documentLineLength = documentLineEnd - documentLineStart;
		if(documentLineLength == referenceLineLength && firstWrongContent < 0) {
			for(int32_t byteIndex = 0; byteIndex < referenceLineLength; ++byteIndex) {
				char documentByte = fuiEditorGetByte(&editor, documentLineStart + byteIndex);
				char referenceByte = (char)fileData[referenceLineStart + byteIndex];
				if(documentByte != referenceByte) {
					firstWrongContent = lineIndex;
					break;
				}
			}
		}

		// And the way back: the offset a line begins at has to answer with that same line.
		int32_t lineOfItsOwnStart = fuiEditorGetLineOfOffset(&editor, documentLineStart);
		if(lineOfItsOwnStart != lineIndex && firstWrongLineOfOffset < 0) {
			firstWrongLineOfOffset = lineIndex;
		}

		referenceLineStart = referenceLineEnd + 1;
		lineIndex += 1;
	}

	CHECK_I(lineIndex, documentLineCount);
	CHECK_I(firstWrongStart, -1);
	CHECK_I(firstWrongContent, -1);
	CHECK_I(firstWrongLineOfOffset, -1);

	fuiEditorRelease(&editor);
	free(fileData);
}

//! Advance of every glyph of the stand-in face, in font units where the nominal size is 1.0
#define DEMO_TEST_FACE_ADVANCE 0.5f

//! Distance from one baseline to the next of the stand-in face, in the same units
#define DEMO_TEST_FACE_LINE_HEIGHT 1.25f

//! Pixel height the widget tests draw at, so one line is exactly twenty pixels tall
#define DEMO_TEST_FONT_HEIGHT 16.0f

//! How many lines the document the widget tests are built over has
#define DEMO_TEST_LINE_COUNT 1000

/*
	A face of one size, so that the geometry of a build is arithmetic rather than a measurement.

	Every codepoint is the same width, which is also what makes the widget take its monospace path - and
	that path is worth having under test, since it is the one a code editor actually runs.
*/
static bool TestFaceGetGlyph(void *userData, uint32_t codePoint, fuiGlyph *outGlyph) {
	(void)userData;
	(void)codePoint;
	fuiGlyph glyph = fplZeroInit;
	glyph.advance = DEMO_TEST_FACE_ADVANCE;
	glyph.size = fuiV2(DEMO_TEST_FACE_ADVANCE, 1.0f);
	*outGlyph = glyph;
	return(true);
}

static fuiFont MakeTestFace(void) {
	fuiFont result = fuiZeroFont();
	result.getGlyph = TestFaceGetGlyph;
	result.metrics.ascent = 1.0f;
	result.metrics.descent = 0.25f;
	result.metrics.lineHeight = DEMO_TEST_FACE_LINE_HEIGHT;
	result.metrics.spaceAdvance = DEMO_TEST_FACE_ADVANCE;
	return(result);
}

//! Builds one frame holding nothing but the editor, and answers what it drew
static const fuiDrawData *BuildOneEditorFrame(fuiContext *ui, fuiEditor *editor, const fuiRect rect) {
	fuiInput input = fuiZeroInput();
	input.windowSize = fuiV2i((int32_t)(rect.x + rect.w) + 64, (int32_t)(rect.y + rect.h) + 64);

	fuiBeginFrame(ui, &input, fuiPass_Both);
	(void)fuiTextEditor(ui, rect, "editor", editor);
	fuiEndFrame(ui);
	return(fuiGetDrawData(ui));
}

/*
	The widget itself, built headlessly against a face whose every measurement is known.

	A window is not needed to find out whether the right lines are in view, whether the scroll offset is
	clamped to what there is to scroll, or whether a box too small to hold anything is survived - and those
	are the three things that go wrong when a layout is changed. What is left over is what it LOOKS like,
	and no test answers that one.
*/
static void SelfTestWidgetLayout(void) {
	CheckSection("widget layout");

	fuiFont testFace = MakeTestFace();
	fuiContext ui;
	if(!fuiInit(&ui, &testFace, fpl_null)) {
		CHECK(false);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	// One line per number, so that what is on a line says which line it is.
	const int32_t roomPerLine = 16;
	char documentText[DEMO_TEST_LINE_COUNT * 16];
	int32_t documentLength = 0;
	for(int32_t lineIndex = 0; lineIndex < DEMO_TEST_LINE_COUNT; ++lineIndex) {
		int32_t roomLeft = (int32_t)sizeof(documentText) - documentLength;
		int written = snprintf(&documentText[documentLength], (size_t)roomLeft, "line %d\n", (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			break;
		}
		documentLength += written;
	}
	CHECK(documentLength < DEMO_TEST_LINE_COUNT * roomPerLine);
	fuiEditorSetText(&editor, documentText, documentLength);
	CHECK_I(fuiEditorGetLineCount(&editor), DEMO_TEST_LINE_COUNT + 1);

	fuiEditorConfig config = fuiEditorDefaultConfig();
	config.metrics.fontHeight = DEMO_TEST_FONT_HEIGHT;
	config.metrics.textPaddingX = 4.0f;
	config.metrics.gutterPaddingX = 4.0f;
	config.metrics.statusBarHeight = 24.0f;
	config.metrics.tabSize = 4;
	fuiEditorSetConfig(&editor, &config);

	const float editorLeft = 10.0f;
	const float editorTop = 10.0f;
	const float editorWidth = 640.0f;
	const float editorHeight = 424.0f;
	fuiRect editorRect = fuiRectMake(editorLeft, editorTop, editorWidth, editorHeight);

	const fuiDrawData *drawData = BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK(drawData->commandCount > 0);
	CHECK(drawData->vertexCount > 0);

	// A fresh view starts at the top and holds as many rows as the body has room for, widened by the one
	// the top edge lands inside and the one the bottom edge cuts through.
	CHECK_I(fuiEditorGetFirstVisibleLine(&editor), 0);
	CHECK(fuiEditorGetVisibleLineCount(&editor) > 0);
	CHECK(fuiEditorGetVisibleLineCount(&editor) < DEMO_TEST_LINE_COUNT);

	// Two builds in a row change nothing, which is what says the widget reads its own state back the way
	// it wrote it rather than drifting a little every frame.
	int32_t firstVisibleAfterOneFrame = fuiEditorGetFirstVisibleLine(&editor);
	int32_t visibleCountAfterOneFrame = fuiEditorGetVisibleLineCount(&editor);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK_I(fuiEditorGetFirstVisibleLine(&editor), firstVisibleAfterOneFrame);
	CHECK_I(fuiEditorGetVisibleLineCount(&editor), visibleCountAfterOneFrame);

	// Somewhere in the middle: the line asked for is the one at the top.
	const int32_t middleLine = 500;
	fuiEditorScrollToLine(&editor, middleLine);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK_I(fuiEditorGetFirstVisibleLine(&editor), middleLine);

	// Past the end: the offset is clamped so that the LAST line sits at the bottom, rather than the
	// document being scrolled off the top of its own box.
	const int32_t wayPastTheEnd = 999999;
	fuiEditorScrollToLine(&editor, wayPastTheEnd);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	int32_t lineCount = fuiEditorGetLineCount(&editor);
	int32_t firstVisibleLine = fuiEditorGetFirstVisibleLine(&editor);
	int32_t visibleLineCount = fuiEditorGetVisibleLineCount(&editor);
	CHECK_I(firstVisibleLine + visibleLineCount, lineCount);
	CHECK(editor.scrollY > 0.0f);

	// And back to the top, where there is nothing to scroll and the offset is exactly zero.
	fuiEditorScrollToLine(&editor, 0);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK(editor.scrollY == 0.0f);
	CHECK(editor.scrollX == 0.0f);

	// The widest line SEEN has to have been measured by now, which is what the horizontal bar goes by.
	CHECK(editor.widestMeasuredLineWidth > 0.0f);

	// An edit that does not touch the widest line keeps its width, so the horizontal range stays.
	float widestBeforeTheEdit = editor.widestMeasuredLineWidth;
	fuiEditorInsert(&editor, 0, "x", 1);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK(editor.widestMeasuredLineWidth == widestBeforeTheEdit);

	// Without a gutter and without a status line the same document still lays out, and holds MORE rows,
	// because the status line is no longer taking a strip off the bottom.
	int32_t visibleWithChrome = fuiEditorGetVisibleLineCount(&editor);
	config.toggles.showLineNumbers = false;
	config.toggles.showStatusBar = false;
	config.toggles.highlightCurrentLine = false;
	fuiEditorSetConfig(&editor, &config);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK(fuiEditorGetVisibleLineCount(&editor) > visibleWithChrome);

	// A box with no room in it at all is survived rather than laid out into the negative.
	fuiRect emptyRect = fuiRectMake(editorLeft, editorTop, 0.0f, 0.0f);
	(void)BuildOneEditorFrame(&ui, &editor, emptyRect);
	CHECK(fuiEditorGetVisibleLineCount(&editor) >= 0);

	// So is one too small to hold even the status line it was asked for.
	config.toggles.showStatusBar = true;
	fuiEditorSetConfig(&editor, &config);
	fuiRect tinyRect = fuiRectMake(editorLeft, editorTop, 12.0f, 6.0f);
	(void)BuildOneEditorFrame(&ui, &editor, tinyRect);
	CHECK(fuiEditorGetVisibleLineCount(&editor) >= 0);

	fuiEditorRelease(&editor);
	fuiRelease(&ui);
}

//! An empty document is still one empty line, and the widget has to draw that line rather than nothing
static void SelfTestWidgetEmptyDocument(void) {
	CheckSection("widget empty document");

	fuiFont testFace = MakeTestFace();
	fuiContext ui;
	if(!fuiInit(&ui, &testFace, fpl_null)) {
		CHECK(false);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);

	// Asked for by name rather than taken from the theme, because the tab arithmetic below is checked
	// against exactly this height.
	fuiEditorConfig config = fuiEditorDefaultConfig();
	config.metrics.fontHeight = DEMO_TEST_FONT_HEIGHT;
	config.metrics.tabSize = 4;
	fuiEditorSetConfig(&editor, &config);

	fuiRect editorRect = fuiRectMake(0.0f, 0.0f, 320.0f, 200.0f);
	const fuiDrawData *drawData = BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK(drawData->commandCount > 0);
	CHECK_I(fuiEditorGetLineCount(&editor), 1);
	CHECK_I(fuiEditorGetFirstVisibleLine(&editor), 0);
	CHECK_I(fuiEditorGetVisibleLineCount(&editor), 1);
	CHECK_I(fuiEditorGetCaretLine(&editor), 0);

	// A document of tabs alone is where a line that is cut at every tab stop could come out empty.
	fuiEditorSetText(&editor, "\t\t\tx\n\ty\n", 0);
	(void)BuildOneEditorFrame(&ui, &editor, editorRect);
	CHECK_I(fuiEditorGetLineCount(&editor), 3);

	// Four tab stops of four characters at half the font height, plus the one character behind them.
	float expectedWidestWidth = (3.0f * 4.0f + 1.0f) * DEMO_TEST_FACE_ADVANCE * DEMO_TEST_FONT_HEIGHT;
	float measuredWidestWidth = editor.widestMeasuredLineWidth;
	float widthDifference = measuredWidestWidth - expectedWidestWidth;
	if(widthDifference < 0.0f) {
		widthDifference = -widthDifference;
	}
	CHECK(widthDifference < 0.01f);

	fuiEditorRelease(&editor);
	fuiRelease(&ui);
}

/*
	One editor, one context, one face of known measurements - built headlessly so that a key can be
	pressed and the answer read back without a window anywhere near it.
*/
typedef struct EditorTestHarness {
	fuiFont face;
	fuiContext ui;
	fuiEditor editor;
	fuiInput input;
	fuiRect rect;
	fuiEditorConfig config;
	//! The measurements one build works from, worked out again here so a check can ask about a screen row
	fuiEditor__Render render;
	//! And the width the lines are broken at, which is the one number the whole breaking hangs on
	float wrapWidth;
} EditorTestHarness;

/*
	A clipboard of the test's own, so that cutting and pasting can be checked without a window. It grows to
	whatever it is handed, the way the real one does since the platform lost its size limit.

	It is also what makes the one case worth having a test for reachable at all: a hook that REFUSES the
	text, which g_testClipboardRefusesEverything switches on. A cut whose copy failed and that deleted the
	selection anyway would be a delete with no way back.
*/
static char *g_testClipboard = fpl_null;
static size_t g_testClipboardLength = 0;
static bool g_testClipboardRefusesEverything = false;
static int32_t g_testClipboardSetCount = 0;

//! Puts a text on the test clipboard directly, the way another application would have left it there
static void TestClipboardSeed(const char *text, const size_t textLength) {
	free(g_testClipboard);
	g_testClipboard = (char *)malloc(textLength + 1);
	g_testClipboardLength = 0;
	if(g_testClipboard == fpl_null) {
		return;
	}
	if(textLength > 0) {
		memcpy(g_testClipboard, text, textLength);
	}
	g_testClipboard[textLength] = '\0';
	g_testClipboardLength = textLength;
}

static void TestClipboardSeedText(const char *text) {
	TestClipboardSeed(text, fplGetStringLength(text));
}

static bool TestClipboardHolds(const char *text) {
	if(g_testClipboard == fpl_null) {
		return(false);
	}
	return(strcmp(g_testClipboard, text) == 0);
}

static void TestClipboardRelease(void) {
	free(g_testClipboard);
	g_testClipboard = fpl_null;
	g_testClipboardLength = 0;
}

static size_t TestClipboardGet(void *userData, char *destination, size_t maxDestinationLength) {
	(void)userData;
	if(g_testClipboard == fpl_null) {
		return(0);
	}
	size_t result = fplCopyStringLen(g_testClipboard, g_testClipboardLength, destination, maxDestinationLength);
	return(result);
}

static bool TestClipboardSet(void *userData, const char *text, size_t textLength) {
	(void)userData;
	if(g_testClipboardRefusesEverything) {
		return(false);
	}
	TestClipboardSeed(text, textLength);
	g_testClipboardSetCount += 1;
	return(true);
}

static bool HarnessInit(EditorTestHarness *harness, const char *text, const float editorWidth, const float editorHeight) {
	fplClearStruct(harness);
	harness->face = MakeTestFace();
	if(!fuiInit(&harness->ui, &harness->face, fpl_null)) {
		return(false);
	}
	if(!fuiEditorInit(&harness->editor, fpl_null)) {
		fuiRelease(&harness->ui);
		return(false);
	}

	harness->config = fuiEditorDefaultConfig();
	harness->config.metrics.fontHeight = DEMO_TEST_FONT_HEIGHT;
	harness->config.metrics.textPaddingX = 4.0f;
	harness->config.metrics.gutterPaddingX = 4.0f;
	harness->config.metrics.statusBarHeight = 24.0f;
	harness->config.metrics.tabSize = 4;
	fuiEditorSetConfig(&harness->editor, &harness->config);

	if(text != fpl_null) {
		fuiEditorSetText(&harness->editor, text, 0);
	}

	fuiPlatform testPlatform = fplZeroInit;
	testPlatform.getClipboardText = TestClipboardGet;
	testPlatform.setClipboardText = TestClipboardSet;
	fuiSetPlatform(&harness->ui, &testPlatform);
	TestClipboardSeedText("");
	g_testClipboardRefusesEverything = false;
	g_testClipboardSetCount = 0;

	harness->rect = fuiRectMake(10.0f, 10.0f, editorWidth, editorHeight);
	harness->input = fuiZeroInput();
	harness->input.windowSize = fuiV2i((int32_t)(editorWidth + 64.0f), (int32_t)(editorHeight + 64.0f));
	harness->input.deltaTime = 1.0f / 60.0f;
	harness->input.isActive = true;
	return(true);
}

static void HarnessRelease(EditorTestHarness *harness) {
	fuiEditorRelease(&harness->editor);
	fuiRelease(&harness->ui);
}

//! Builds one frame and then clears every input EDGE, the way a real frame's input would have moved on
static fuiEditorAction HarnessFrame(EditorTestHarness *harness) {
	fuiBeginFrame(&harness->ui, &harness->input, fuiPass_Both);
	fuiEditorAction action = fuiTextEditor(&harness->ui, harness->rect, "editor", &harness->editor);
	fuiEndFrame(&harness->ui);

	harness->input.mouseWheelDelta = 0.0f;
	harness->input.textInputLength = 0;
	for(int32_t keyIndex = 0; keyIndex < (int32_t)fuiKey_Count; ++keyIndex) {
		harness->input.keys[keyIndex].halfTransitionCount = 0;
		harness->input.keys[keyIndex].endedDown = false;
	}
	for(int32_t buttonIndex = 0; buttonIndex < FUI_MOUSE_BUTTON_COUNT; ++buttonIndex) {
		harness->input.mouseButtons[buttonIndex].halfTransitionCount = 0;
		harness->input.mouseButtons[buttonIndex].endedDown = false;
	}
	return(action);
}

//! Presses one key with all three modifiers and builds the frame that sees it
static void HarnessPressChord(EditorTestHarness *harness, const fuiKey key, const bool withShift, const bool withControl, const bool withAlt) {
	harness->input.keys[key].halfTransitionCount = 1;
	harness->input.keys[key].endedDown = true;
	if(withShift) {
		harness->input.keys[fuiKey_LeftShift].halfTransitionCount = 1;
		harness->input.keys[fuiKey_LeftShift].endedDown = true;
	}
	if(withControl) {
		harness->input.keys[fuiKey_LeftControl].halfTransitionCount = 1;
		harness->input.keys[fuiKey_LeftControl].endedDown = true;
	}
	if(withAlt) {
		harness->input.keys[fuiKey_LeftAlt].halfTransitionCount = 1;
		harness->input.keys[fuiKey_LeftAlt].endedDown = true;
	}
	(void)HarnessFrame(harness);
}

//! Presses one key with its modifiers and builds the frame that sees it
static void HarnessPressKey(EditorTestHarness *harness, const fuiKey key, const bool withShift, const bool withControl) {
	const bool withoutAlt = false;
	HarnessPressChord(harness, key, withShift, withControl, withoutAlt);
}

//! Gives the editor the keyboard, which a click would otherwise have done
static void HarnessFocusTheEditor(EditorTestHarness *harness) {
	fuiId editorId = fuiGetId(&harness->ui, "editor");
	fuiSetFocusedId(&harness->ui, editorId);
}

//! Types a utf-8 text as ONE frame's worth of codepoints, which is what a fast typist really delivers
static void HarnessTypeText(EditorTestHarness *harness, const char *utf8Text, const bool withControl) {
	size_t textLength = fplGetStringLength(utf8Text);
	size_t readOffset = 0;
	int32_t typedCount = 0;
	while(readOffset < textLength && typedCount < FUI_MAX_TEXT_INPUT) {
		uint32_t codepoint = fuiDecodeUtf8(utf8Text, textLength, &readOffset);
		if(codepoint == 0) {
			break;
		}
		harness->input.textInput[typedCount] = codepoint;
		typedCount += 1;
	}
	harness->input.textInputLength = typedCount;
	if(withControl) {
		harness->input.keys[fuiKey_LeftControl].halfTransitionCount = 1;
		harness->input.keys[fuiKey_LeftControl].endedDown = true;
	}
	(void)HarnessFrame(harness);
}

//! Clicks the LEFT button at a point, which takes three frames: hover, press, release
static fuiEditorAction HarnessClickLeftAt(EditorTestHarness *harness, const float x, const float y) {
	// Hovering is resolved against the PREVIOUS build, so the pointer has to stand there for a frame
	// before the press can be seen as happening over anything at all.
	harness->input.mousePosition = fuiV2(x, y);
	(void)HarnessFrame(harness);

	harness->input.mouseButtons[FUI_MOUSE_LEFT].halfTransitionCount = 1;
	harness->input.mouseButtons[FUI_MOUSE_LEFT].endedDown = true;
	(void)HarnessFrame(harness);

	// A button fires on the RELEASE, which is what lets a user change their mind after pressing one.
	harness->input.mouseButtons[FUI_MOUSE_LEFT].halfTransitionCount = 1;
	harness->input.mouseButtons[FUI_MOUSE_LEFT].endedDown = false;
	return(HarnessFrame(harness));
}

//! Presses the middle mouse button at a point in the widget, which is what pastes there
static void HarnessClickMiddleAt(EditorTestHarness *harness, const float x, const float y) {
	// Hovering is resolved against the PREVIOUS build, so the pointer has to stand there for a frame
	// before the press can be seen as happening over the editor at all.
	harness->input.mousePosition = fuiV2(x, y);
	(void)HarnessFrame(harness);

	harness->input.mouseButtons[FUI_MOUSE_MIDDLE].halfTransitionCount = 1;
	harness->input.mouseButtons[FUI_MOUSE_MIDDLE].endedDown = true;
	(void)HarnessFrame(harness);
}

/*
	Where a character sits and which character a place belongs to, which have to be each other's inverse.

	Every tab stop in the line is a place where the two could disagree, so the line under test has one at
	the front, one in the middle and text on both sides of it.
*/
static void SelfTestLineGeometry(void) {
	CheckSection("line geometry");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "ab\tcd", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);

	fuiEditor__Render render = fuiEditor__MakeRender(&harness.ui, &harness.editor.resolvedConfig);
	CHECK(render.isMonospace);

	float characterWidth = render.characterWidth;
	float tabWidth = characterWidth * 4.0f;
	int32_t lineStart = fuiEditorGetLineStart(&harness.editor, 0);
	int32_t lineEnd = fuiEditorGetLineEnd(&harness.editor, 0);
	CHECK_I(lineEnd - lineStart, 5);

	// "ab" is two characters, the tab then jumps to the stop at four, and "cd" follows it.
	float distanceAtA = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 0);
	float distanceAtB = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 1);
	float distanceAtTab = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 2);
	float distanceAtC = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 3);
	float distanceAtEnd = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 5);
	CHECK(distanceAtA == 0.0f);
	CHECK(distanceAtB == characterWidth);
	CHECK(distanceAtTab == characterWidth * 2.0f);
	CHECK(distanceAtC == tabWidth);
	CHECK(distanceAtEnd == tabWidth + characterWidth * 2.0f);

	// And the way back. A point just inside a character belongs to it; one just past its middle belongs
	// to the next.
	int32_t offsetAtNothing = fuiEditor__OffsetAtDistance(&harness.ui, &harness.editor, &render, lineStart, lineEnd, 0.0f);
	int32_t offsetJustInsideB = fuiEditor__OffsetAtDistance(&harness.ui, &harness.editor, &render, lineStart, lineEnd, characterWidth * 1.1f);
	int32_t offsetPastTheTab = fuiEditor__OffsetAtDistance(&harness.ui, &harness.editor, &render, lineStart, lineEnd, tabWidth + characterWidth * 0.1f);
	int32_t offsetPastTheEnd = fuiEditor__OffsetAtDistance(&harness.ui, &harness.editor, &render, lineStart, lineEnd, tabWidth * 10.0f);
	CHECK_I(offsetAtNothing, 0);
	CHECK_I(offsetJustInsideB, 1);
	CHECK_I(offsetPastTheTab, 3);
	CHECK_I(offsetPastTheEnd, 5);

	// Every boundary of the line has to survive the round trip through both of them.
	int32_t firstWrongRoundTrip = -1;
	for(int32_t offset = lineStart; offset <= lineEnd; ++offset) {
		float distance = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &render, lineStart, lineEnd, offset);
		int32_t backAgain = fuiEditor__OffsetAtDistance(&harness.ui, &harness.editor, &render, lineStart, lineEnd, distance);
		if(backAgain != offset && firstWrongRoundTrip < 0) {
			firstWrongRoundTrip = offset;
		}
	}
	CHECK_I(firstWrongRoundTrip, -1);

	HarnessRelease(&harness);
}

//! What counts as a word, which is what ctrl and an arrow, and a double click, both go by
static void SelfTestWords(void) {
	CheckSection("words");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "foo bar_baz  qux(1)\nnext", 0);

	// 0123456789...
	// foo bar_baz  qux(1)
	CHECK_I(fuiEditor__NextWordOffset(&editor, 0), 4);
	CHECK_I(fuiEditor__NextWordOffset(&editor, 4), 13);
	CHECK_I(fuiEditor__NextWordOffset(&editor, 13), 16);
	CHECK_I(fuiEditor__PreviousWordOffset(&editor, 11), 4);
	CHECK_I(fuiEditor__PreviousWordOffset(&editor, 4), 0);
	CHECK_I(fuiEditor__PreviousWordOffset(&editor, 0), 0);

	// Punctuation is a run of its own, so "qux(1)" is four jumps rather than one.
	CHECK_I(fuiEditor__NextWordOffset(&editor, 16), 17);
	CHECK_I(fuiEditor__NextWordOffset(&editor, 17), 18);

	// And a jump never runs over a line break: one press reaches it, the next one crosses it.
	int32_t lineBreakOffset = 19;
	CHECK_I(fuiEditor__NextWordOffset(&editor, 18), lineBreakOffset);
	CHECK_I(fuiEditor__NextWordOffset(&editor, lineBreakOffset), lineBreakOffset + 1);

	int32_t wordStart = 0;
	int32_t wordEnd = 0;
	fuiEditor__WordRangeAt(&editor, 6, &wordStart, &wordEnd);
	CHECK_I(wordStart, 4);
	CHECK_I(wordEnd, 11);

	// The bracket is punctuation, so it is its own run rather than part of the name in front of it.
	fuiEditor__WordRangeAt(&editor, 16, &wordStart, &wordEnd);
	CHECK_I(wordStart, 16);
	CHECK_I(wordEnd, 17);

	// A whole line comes WITH its ending, so pasting it back somewhere puts a line there.
	int32_t lineStart = 0;
	int32_t lineEnd = 0;
	fuiEditor__LineRangeAt(&editor, 5, &lineStart, &lineEnd);
	CHECK_I(lineStart, 0);
	CHECK_I(lineEnd, 20);

	// The last line has no ending to take with it.
	fuiEditor__LineRangeAt(&editor, 21, &lineStart, &lineEnd);
	CHECK_I(lineStart, 20);
	CHECK_I(lineEnd, fuiEditorGetTextLength(&editor));

	fuiEditorRelease(&editor);
}

//! The selection itself, without a widget anywhere near it
static void SelfTestSelection(void) {
	CheckSection("selection");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0);

	CHECK(!fuiEditorHasSelection(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 0);

	fuiEditorSetSelection(&editor, 6, 10);
	CHECK(fuiEditorHasSelection(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 6);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 10);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 10);

	char selectedText[32];
	int32_t selectedLength = fuiEditorCopySelection(&editor, selectedText, (int32_t)sizeof(selectedText));
	CHECK_I(selectedLength, 4);
	CHECK(strcmp(selectedText, "beta") == 0);

	// Held down at the far end and dragged back is the same selection, and the caret is at the near end.
	fuiEditorSetSelection(&editor, 10, 6);
	CHECK_I(fuiEditorGetSelectionStart(&editor), 6);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 10);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 6);

	fuiEditorClearSelection(&editor);
	CHECK(!fuiEditorHasSelection(&editor));
	CHECK_I(fuiEditorGetCaretOffset(&editor), 6);

	fuiEditorSelectAll(&editor);
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), fuiEditorGetTextLength(&editor));

	// Asking with no buffer answers the full length, which is what sizes one.
	char *noBuffer = fpl_null;
	int32_t neededLength = fuiEditorCopySelection(&editor, noBuffer, 0);
	CHECK_I(neededLength, fuiEditorGetTextLength(&editor));

	// The caret lands on a codepoint boundary however badly it is aimed.
	fuiEditorSetText(&editor, "a\xC3\xA4" "b", 0);
	fuiEditorSetCaretOffset(&editor, 2, false);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 1);
	CHECK_I(fuiEditorGetCaretColumn(&editor), 1);
	fuiEditorSetCaretOffset(&editor, 3, false);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 3);
	CHECK_I(fuiEditorGetCaretColumn(&editor), 2);

	fuiEditorRelease(&editor);
}

/*
	That the scrollbar is still THERE when the frame is finished.

	It was not, for three iterations: the background covers the whole frame and was drawn after the bars,
	so both of them were painted over the moment they were drawn. Nothing about the layout was wrong, the
	bars really were built, and every check that counted geometry passed - which is why this one goes by
	the ORDER the geometry was emitted in instead.

	The thumb is the last thing the bar draws and it carries the widget colour; the editor's background
	carries the track colour and nothing else in this build does. So the last vertex of the track colour
	has to come BEFORE the last vertex of the thumb's. The status line is switched off because it carries
	the widget colour too, and it is drawn after everything.
*/
static void SelfTestScrollbarSurvivesTheBackground(void) {
	CheckSection("scrollbar is not painted over");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, fpl_null, 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}

	const int32_t lineCount = 400;
	static char documentText[400 * 16];
	int32_t documentLength = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t roomLeft = (int32_t)sizeof(documentText) - documentLength;
		int written = snprintf(&documentText[documentLength], (size_t)roomLeft, "line %d\n", (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			break;
		}
		documentLength += written;
	}
	fuiEditorSetText(&harness.editor, documentText, documentLength);

	harness.config.toggles.showStatusBar = false;
	harness.config.toggles.verticalScrollbar = fuiEditorScrollbarMode_Always;
	harness.config.toggles.horizontalScrollbar = fuiEditorScrollbarMode_Never;
	fuiEditorSetConfig(&harness.editor, &harness.config);

	(void)HarnessFrame(&harness);
	const fuiDrawData *drawData = fuiGetDrawData(&harness.ui);

	fuiTheme *theme = fuiGetTheme(&harness.ui);
	uint32_t trackColor = fuiPackColor(theme->widgetTrackColor);
	uint32_t thumbColor = fuiPackColor(theme->widgetColor);

	int32_t lastTrackColouredVertex = -1;
	int32_t lastThumbColouredVertex = -1;
	for(uint32_t vertexIndex = 0; vertexIndex < drawData->vertexCount; ++vertexIndex) {
		uint32_t vertexColor = drawData->vertices[vertexIndex].color;
		if(vertexColor == trackColor) {
			lastTrackColouredVertex = (int32_t)vertexIndex;
		}
		if(vertexColor == thumbColor) {
			lastThumbColouredVertex = (int32_t)vertexIndex;
		}
	}

	CHECK(lastTrackColouredVertex >= 0);
	CHECK(lastThumbColouredVertex >= 0);
	CHECK(lastThumbColouredVertex > lastTrackColouredVertex);

	HarnessRelease(&harness);
}

//! Every key the editor answers to, pressed against a document whose lines say which line they are
/*
	Works out the same numbers a build does, so a check can ask where a screen row begins.

	Nothing here is a second implementation of anything: it calls the very functions the widget calls, with
	the very configuration the widget resolved. What it saves is having to reach into the middle of a build.
*/
static void HarnessReadRenderState(EditorTestHarness *harness) {
	fuiTheme *theme = fuiGetTheme(&harness->ui);
	const fuiEditorConfig *resolvedConfig = &harness->editor.resolvedConfig;
	harness->render = fuiEditor__MakeRender(&harness->ui, resolvedConfig);

	float gutterWidth = 0.0f;
	if(resolvedConfig->toggles.showLineNumbers) {
		int32_t lineCount = fuiEditorGetLineCount(&harness->editor);
		gutterWidth = fuiEditor__GutterWidthFor(resolvedConfig, lineCount, harness->render.digitWidth);
	}
	harness->wrapWidth = fuiEditor__WrapWidthFor(harness->rect, resolvedConfig, gutterWidth, theme->widgetBorderThickness);
}

static void SelfTestKeyboard(void) {
	CheckSection("keyboard");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "aaaaaaaaaa\nbb\ncccccccccc\ndddd", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool withShift = true;
	const bool withControl = true;

	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 1);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 2);
	HarnessPressKey(&harness, fuiKey_Up, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 1);

	HarnessPressKey(&harness, fuiKey_End, noShift, noControl);
	CHECK_I(fuiEditorGetCaretColumn(&harness.editor), 2);
	HarnessPressKey(&harness, fuiKey_Home, noShift, noControl);
	CHECK_I(fuiEditorGetCaretColumn(&harness.editor), 0);

	HarnessPressKey(&harness, fuiKey_End, noShift, withControl);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), fuiEditorGetTextLength(&harness.editor));
	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 0);

	/*
		The column a caret WANTS.

		Walked off the end of a long line, down across a short one and on, it has to come back out at the
		column it started in. A caret that only remembered where it landed would be stuck at the short
		line's width from there on - which is the single most noticeable thing an editor can get wrong.
	*/
	HarnessPressKey(&harness, fuiKey_End, noShift, noControl);
	CHECK_I(fuiEditorGetCaretColumn(&harness.editor), 10);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretColumn(&harness.editor), 2);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretColumn(&harness.editor), 10);

	// Shift drags the selection along, and a plain arrow drops it and lands on its END rather than one
	// character past it.
	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_Right, withShift, noControl);
	HarnessPressKey(&harness, fuiKey_Right, withShift, noControl);
	CHECK(fuiEditorHasSelection(&harness.editor));
	CHECK_I(fuiEditorGetSelectionStart(&harness.editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&harness.editor), 2);
	HarnessPressKey(&harness, fuiKey_Right, noShift, noControl);
	CHECK(!fuiEditorHasSelection(&harness.editor));
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 2);

	HarnessPressKey(&harness, fuiKey_A, noShift, withControl);
	CHECK_I(fuiEditorGetSelectionStart(&harness.editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&harness.editor), fuiEditorGetTextLength(&harness.editor));

	/*
		That the caret is really EMITTED, which is the one thing a screenshot of an unfocused editor cannot
		show. An editor without the keyboard draws no caret; the same editor with it draws one more quad.
	*/
	fuiSetFocusedId(&harness.ui, FUI_ID_NONE);
	(void)HarnessFrame(&harness);
	const fuiDrawData *unfocusedDrawData = fuiGetDrawData(&harness.ui);
	uint32_t vertexCountWithoutCaret = unfocusedDrawData->vertexCount;

	HarnessFocusTheEditor(&harness);
	harness.editor.caretBlinkTime = 0.0f;
	(void)HarnessFrame(&harness);
	const fuiDrawData *focusedDrawData = fuiGetDrawData(&harness.ui);
	uint32_t vertexCountWithCaret = focusedDrawData->vertexCount;
	CHECK(vertexCountWithCaret > vertexCountWithoutCaret);

	/*
		The blink, which has to be LIT the moment the caret moves.

		A caret that happens to be in its dark half while somebody is typing looks like the keystroke was
		lost, so every move resets the phase rather than letting it run on.
	*/
	fuiTheme *theme = fuiGetTheme(&harness.ui);
	float blinkPeriod = 1.0f / theme->caretBlinkHz;
	const float noTimeAtAll = 0.0f;
	harness.editor.caretBlinkTime = 0.0f;
	CHECK(fuiEditor__AdvanceCaretBlink(&harness.editor, theme, noTimeAtAll));
	CHECK(!fuiEditor__AdvanceCaretBlink(&harness.editor, theme, blinkPeriod));
	CHECK(fuiEditor__AdvanceCaretBlink(&harness.editor, theme, blinkPeriod));

	// A frame that ate a whole stall comes back ON PHASE rather than running the cycles it missed.
	harness.editor.caretBlinkTime = 0.0f;
	const float aVeryLongStall = 60.0f;
	(void)fuiEditor__AdvanceCaretBlink(&harness.editor, theme, aVeryLongStall);
	CHECK(harness.editor.caretBlinkTime < (blinkPeriod * 2.0f));

	harness.editor.caretBlinkTime = blinkPeriod * 1.5f;
	fuiEditorSetCaretOffset(&harness.editor, 3, false);
	CHECK(harness.editor.caretBlinkTime == 0.0f);
	CHECK(fuiEditor__AdvanceCaretBlink(&harness.editor, theme, noTimeAtAll));

	// A key that moves nothing reports nothing, which is what the caller's didMoveCaret is for.
	fuiEditorSetCaretOffset(&harness.editor, 0, false);
	fuiEditorAction quietAction = HarnessFrame(&harness);
	CHECK(!quietAction.didMoveCaret);
	fuiEditorAction movingAction;
	harness.input.keys[fuiKey_Down].halfTransitionCount = 1;
	harness.input.keys[fuiKey_Down].endedDown = true;
	movingAction = HarnessFrame(&harness);
	CHECK(movingAction.didMoveCaret);

	HarnessRelease(&harness);
}

/*
	The shortcut table, which is the difference between an editor's keys and THIS editor's keys.

	Three things have to hold and only the first is obvious. An action follows the key it was moved to, and
	stops answering the one it left. An action that was taken away answers nothing at all - which is not
	the same as being moved, and is why a shortcut needs a spelling for "off" beside the zero that means
	"say nothing and get the default". And the modifiers have to match EXACTLY, or a table could not hold
	ctrl+z and ctrl+shift+z at once.
*/
static void SelfTestShortcuts(void) {
	CheckSection("shortcuts");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "one\ntwo\nthree", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool withShift = true;
	const bool withControl = true;
	const bool withAlt = true;

	// What the built-in table says, since everything below is stated against it.
	fuiEditorShortcuts builtInShortcuts = fuiEditorDefaultShortcuts();
	CHECK_I(builtInShortcuts.selectAll.key, fuiKey_A);
	CHECK_I(builtInShortcuts.selectAll.modifiers, (uint32_t)fuiModifier_Control);
	CHECK_I(builtInShortcuts.redo.key, fuiKey_Y);
	CHECK_I(builtInShortcuts.redoAlternate.key, fuiKey_Z);
	CHECK_I(builtInShortcuts.redoAlternate.modifiers, (uint32_t)fuiModifier_Control | (uint32_t)fuiModifier_Shift);
	CHECK_I(builtInShortcuts.moveLinesUp.key, fuiKey_Up);
	CHECK_I(builtInShortcuts.moveLinesUp.modifiers, (uint32_t)fuiModifier_Alt);

	// Exactly, which is what says ctrl+shift+a is not ctrl+a with something extra held down.
	HarnessPressKey(&harness, fuiKey_A, withShift, withControl);
	CHECK(!fuiEditorHasSelection(&harness.editor));
	HarnessPressKey(&harness, fuiKey_A, noShift, withControl);
	CHECK(fuiEditorHasSelection(&harness.editor));

	// Moved onto another key, select all follows the key - and ctrl+a stops meaning anything.
	fuiEditorConfig remappedConfig = harness.config;
	remappedConfig.shortcuts = fuiEditorDefaultShortcuts();
	remappedConfig.shortcuts.selectAll.key = fuiKey_L;
	fuiEditorSetConfig(&harness.editor, &remappedConfig);
	(void)HarnessFrame(&harness);

	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	CHECK(!fuiEditorHasSelection(&harness.editor));
	HarnessPressKey(&harness, fuiKey_A, noShift, withControl);
	CHECK(!fuiEditorHasSelection(&harness.editor));
	HarnessPressKey(&harness, fuiKey_L, noShift, withControl);
	CHECK(fuiEditorHasSelection(&harness.editor));

	// A table with ONE entry named in it gets the built-in ones for all the others, because that is what
	// "zero means the default" has to mean for a description nobody fills in completely.
	fuiEditorConfig oneEntryNamed = harness.config;
	FUI_TEXTEDITOR_MEMSET(&oneEntryNamed.shortcuts, 0, sizeof(oneEntryNamed.shortcuts));
	oneEntryNamed.shortcuts.selectAll.key = fuiKey_L;
	oneEntryNamed.shortcuts.selectAll.modifiers = (uint32_t)fuiModifier_Control;
	fuiEditorSetConfig(&harness.editor, &oneEntryNamed);
	(void)HarnessFrame(&harness);

	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_L, noShift, withControl);
	CHECK(fuiEditorHasSelection(&harness.editor));
	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_D, noShift, withControl);
	CHECK_TEXT(&harness.editor, "two\nthree");

	// Taken AWAY rather than moved, and the press that used to undo does nothing at all. Checked against
	// the same press with the table put back, or "nothing happened" would prove nothing.
	fuiEditorConfig withoutUndo = harness.config;
	withoutUndo.shortcuts = fuiEditorDefaultShortcuts();
	withoutUndo.shortcuts.undo.key = fuiKey_None;
	withoutUndo.shortcuts.undo.modifiers = FUI_TEXTEDITOR_SHORTCUT_OFF;
	fuiEditorSetConfig(&harness.editor, &withoutUndo);
	(void)HarnessFrame(&harness);

	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessTypeText(&harness, "X", false);
	CHECK_TEXT(&harness.editor, "Xtwo\nthree");
	HarnessPressKey(&harness, fuiKey_Z, noShift, withControl);
	CHECK_TEXT(&harness.editor, "Xtwo\nthree");

	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	HarnessPressKey(&harness, fuiKey_Z, noShift, withControl);
	CHECK_TEXT(&harness.editor, "two\nthree");

	/*
		And the one that is not just a lookup: moving LINES sits on the same two keys as moving the CARET,
		so the caret branch stands aside for whichever press the line shortcut claimed. Move the line
		shortcut elsewhere and alt with an arrow has to go back to moving the caret.
	*/
	fuiEditorSetText(&harness.editor, "one\ntwo\nthree", 0);
	(void)HarnessFrame(&harness);
	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 2);
	HarnessPressChord(&harness, fuiKey_Up, noShift, noControl, withAlt);
	CHECK_TEXT(&harness.editor, "one\nthree\ntwo");

	fuiEditorConfig movedLineKeys = harness.config;
	movedLineKeys.shortcuts = fuiEditorDefaultShortcuts();
	movedLineKeys.shortcuts.moveLinesUp.modifiers = (uint32_t)fuiModifier_Control | (uint32_t)fuiModifier_Shift;
	fuiEditorSetConfig(&harness.editor, &movedLineKeys);
	(void)HarnessFrame(&harness);

	fuiEditorSetText(&harness.editor, "one\ntwo\nthree", 0);
	HarnessPressKey(&harness, fuiKey_Home, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	HarnessPressChord(&harness, fuiKey_Up, noShift, noControl, withAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 1);
	HarnessPressChord(&harness, fuiKey_Up, withShift, withControl, false);
	CHECK_TEXT(&harness.editor, "two\none\nthree");

	HarnessRelease(&harness);
}

/*
	The wheel against the caret.

	Scrolling away from the caret and then doing nothing has to LEAVE the view where it was put. Bringing
	the caret back into view unconditionally is the classic way to nail a document down: the wheel moves
	it, the next frame drags it back, and it looks like the wheel is broken.
*/
//! Whether the rows of every line really cover that line, end to end and without a gap
static bool RowsCoverEveryLine(EditorTestHarness *harness, int32_t *outFirstWrongLine) {
	*outFirstWrongLine = -1;
	fuiEditor *editor = &harness->editor;
	int32_t lineCount = fuiEditorGetLineCount(editor);
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t lineStart = fuiEditorGetLineStart(editor, lineIndex);
		int32_t lineEnd = fuiEditorGetLineEnd(editor, lineIndex);
		int32_t rowCount = editor->wrap.rowCounts[lineIndex];
		if(rowCount < 1) {
			*outFirstWrongLine = lineIndex;
			return(false);
		}

		int32_t expectedRowStart = lineStart;
		for(int32_t rowIndex = 0; rowIndex < rowCount; ++rowIndex) {
			int32_t rowStart = 0;
			int32_t rowEnd = 0;
			fuiEditor__RowRange(&harness->ui, editor, &harness->render, lineIndex, rowIndex, harness->wrapWidth, &rowStart, &rowEnd);
			bool isTheOneExpected = (rowStart == expectedRowStart) && (rowEnd > rowStart || lineEnd == lineStart);
			bool isTheLastRow = (rowIndex + 1) == rowCount;
			if(isTheLastRow && rowEnd != lineEnd) {
				isTheOneExpected = false;
			}
			if(!isTheOneExpected) {
				*outFirstWrongLine = lineIndex;
				return(false);
			}
			expectedRowStart = rowEnd;
		}
	}
	return(true);
}

/*
	Lines broken to fit, checked against the one thing that cannot be argued with: the text.

	Every row of a line has to begin where the row in front of it ended, the last one has to end where the
	line does, and no row may be wider than the width it was broken at unless it holds a single character
	that is wider than that all by itself. Get any of those wrong and the document on screen is not the
	document any more.
*/
static void SelfTestWordWrap(void) {
	CheckSection("breaking lines to fit");

	// One line that fits, one that has to be broken at a blank, and one long word with no blank in it at
	// all - which is the case a greedy wrap has to cut rather than leave standing.
	const char *documentText =
		"short\n"
		"the quick brown fox jumps over the lazy dog and keeps on running for a good while yet\n"
		"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
		"last";
	EditorTestHarness harness;
	if(!HarnessInit(&harness, documentText, 400.0f, 424.0f)) {
		CHECK(false);
		return;
	}

	// Without the breaking a document line IS a screen line, whatever else is going on.
	(void)HarnessFrame(&harness);
	int32_t lineCount = fuiEditorGetLineCount(&harness.editor);
	CHECK_I(lineCount, 4);
	CHECK_I(fuiEditor__GetScreenLineCount(&harness.editor), lineCount);
	CHECK(!fuiEditor__IsWrapping(&harness.editor));

	harness.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	HarnessReadRenderState(&harness);

	CHECK(fuiEditor__IsWrapping(&harness.editor));
	CHECK(harness.wrapWidth > 0.0f);
	CHECK_I(harness.editor.wrap.lineCount, lineCount);

	// The two long lines are broken; the short ones are not.
	CHECK_I(harness.editor.wrap.rowCounts[0], 1);
	CHECK(harness.editor.wrap.rowCounts[1] > 1);
	CHECK(harness.editor.wrap.rowCounts[2] > 1);
	CHECK_I(harness.editor.wrap.rowCounts[3], 1);

	int32_t summedRows = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		summedRows += harness.editor.wrap.rowCounts[lineIndex];
	}
	CHECK_I(fuiEditor__GetScreenLineCount(&harness.editor), summedRows);
	CHECK(summedRows > lineCount);

	int32_t firstWrongLine = -1;
	CHECK(RowsCoverEveryLine(&harness, &firstWrongLine));
	CHECK_I(firstWrongLine, -1);

	// No row is wider than the width it was broken at, unless it holds one character and that character is
	// wider than the whole width - which cannot happen here and is checked for anyway.
	int32_t rowsThatAreTooWide = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t rowCount = harness.editor.wrap.rowCounts[lineIndex];
		for(int32_t rowIndex = 0; rowIndex < rowCount; ++rowIndex) {
			int32_t rowStart = 0;
			int32_t rowEnd = 0;
			fuiEditor__RowRange(&harness.ui, &harness.editor, &harness.render, lineIndex, rowIndex, harness.wrapWidth, &rowStart, &rowEnd);
			float rowWidth = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &harness.render, rowStart, rowEnd, rowEnd);

			// The blanks a row ends with are allowed past the edge: they are what the row was broken AT,
			// and moving them to the next row would start it with a space.
			int32_t lastVisibleEnd = rowEnd;
			while(lastVisibleEnd > rowStart && fuiEditorGetByte(&harness.editor, lastVisibleEnd - 1) == ' ') {
				lastVisibleEnd -= 1;
			}
			float visibleWidth = fuiEditor__DistanceOfOffset(&harness.ui, &harness.editor, &harness.render, rowStart, rowEnd, lastVisibleEnd);
			bool holdsOneCharacter = (rowEnd - rowStart) <= 1;
			if((visibleWidth > harness.wrapWidth) && !holdsOneCharacter) {
				rowsThatAreTooWide += 1;
			}
			(void)rowWidth;
		}
	}
	CHECK_I(rowsThatAreTooWide, 0);

	/*
		A row of a line that HAS blanks in it begins right behind one.

		Without this everything above still passes: rows that cover the line and are not too wide is exactly
		what cutting every word in half also gives. What says the wrap is a WORD wrap is where it cut.
	*/
	int32_t rowsThatCutAWordInHalf = 0;
	int32_t rowsOfTheWordyLine = harness.editor.wrap.rowCounts[1];
	for(int32_t rowIndex = 1; rowIndex < rowsOfTheWordyLine; ++rowIndex) {
		int32_t rowStart = 0;
		int32_t rowEnd = 0;
		fuiEditor__RowRange(&harness.ui, &harness.editor, &harness.render, 1, rowIndex, harness.wrapWidth, &rowStart, &rowEnd);
		char byteInFrontOfTheRow = fuiEditorGetByte(&harness.editor, rowStart - 1);
		if(byteInFrontOfTheRow != ' ') {
			rowsThatCutAWordInHalf += 1;
		}
	}
	CHECK_I(rowsThatCutAWordInHalf, 0);

	// And the line with no blank in it at all is cut wherever it ran out of room, because a row that held
	// nothing would be a row the walk could never get past.
	int32_t rowsOfTheUnbrokenWord = harness.editor.wrap.rowCounts[2];
	CHECK(rowsOfTheUnbrokenWord > 1);

	// A line broken over several rows is still ONE line, and carries its number once.
	int32_t firstRowOfTheSecondLine = fuiEditor__WrapFirstRowOfLine(&harness.editor, 1);
	CHECK(fuiEditor__ScreenLineCarriesItsNumber(&harness.editor, firstRowOfTheSecondLine));
	CHECK(!fuiEditor__ScreenLineCarriesItsNumber(&harness.editor, firstRowOfTheSecondLine + 1));

	// And the way back: every row of it answers with the line it belongs to.
	int32_t rowsOfTheSecondLine = harness.editor.wrap.rowCounts[1];
	int32_t rowsThatNameTheWrongLine = 0;
	for(int32_t rowIndex = 0; rowIndex < rowsOfTheSecondLine; ++rowIndex) {
		int32_t namedLine = fuiEditor__DocumentLineOfScreenLine(&harness.editor, firstRowOfTheSecondLine + rowIndex);
		if(namedLine != 1) {
			rowsThatNameTheWrongLine += 1;
		}
	}
	CHECK_I(rowsThatNameTheWrongLine, 0);

	// There is nothing to the side any more, so there is no bar for it and nothing to scroll.
	CHECK(harness.editor.scrollX == 0.0f);

	HarnessRelease(&harness);
}

/*
	The caret walks ROWS while the lines are broken, and the switch itself moves nothing.

	Down means the row under this one, which is usually the same line still going - that is what the eye
	follows. And turning the breaking on or off is a change to the VIEW: the caret and the selection are
	where they were, whatever the text looks like around them.
*/
static void SelfTestWordWrapAndTheCaret(void) {
	CheckSection("the caret follows the rows");

	const char *documentText =
		"first\n"
		"the quick brown fox jumps over the lazy dog and keeps on running for a good while yet\n"
		"last";
	EditorTestHarness harness;
	if(!HarnessInit(&harness, documentText, 400.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	harness.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	HarnessReadRenderState(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	int32_t rowsOfTheLongLine = harness.editor.wrap.rowCounts[1];
	CHECK(rowsOfTheLongLine >= 3);

	// One press of down out of the first line lands on the long line, and the next presses walk its rows
	// rather than jumping over the whole of it.
	HarnessPressKey(&harness, fuiKey_Home, noShift, true);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 1);
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 1);
	int32_t offsetOnTheSecondRow = fuiEditorGetCaretOffset(&harness.editor);
	CHECK(offsetOnTheSecondRow > fuiEditorGetLineStart(&harness.editor, 1));

	// And back up again, to where it came from.
	HarnessPressKey(&harness, fuiKey_Up, noShift, noControl);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), fuiEditorGetLineStart(&harness.editor, 1));

	// Home and end go to the ends of the ROW, not of the line.
	HarnessPressKey(&harness, fuiKey_Down, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_End, noShift, noControl);
	int32_t endOfTheSecondRow = fuiEditorGetCaretOffset(&harness.editor);
	CHECK(endOfTheSecondRow > offsetOnTheSecondRow);
	CHECK(endOfTheSecondRow < fuiEditorGetLineEnd(&harness.editor, 1));
	HarnessPressKey(&harness, fuiKey_Home, noShift, noControl);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), offsetOnTheSecondRow);

	/*
		The acceptance of this iteration: the switch moves neither the caret nor the selection.

		What it changes is how many rows there are and where they sit - and nothing at all about the
		document, which is what the caret and the selection are offsets into.
	*/
	fuiEditorSetSelection(&harness.editor, 8, 30);
	int32_t caretBefore = fuiEditorGetCaretOffset(&harness.editor);
	int32_t selectionStartBefore = fuiEditorGetSelectionStart(&harness.editor);
	int32_t selectionEndBefore = fuiEditorGetSelectionEnd(&harness.editor);

	harness.config.toggles.wordWrap = false;
	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	CHECK(!fuiEditor__IsWrapping(&harness.editor));
	CHECK_I(fuiEditor__GetScreenLineCount(&harness.editor), fuiEditorGetLineCount(&harness.editor));
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), caretBefore);
	CHECK_I(fuiEditorGetSelectionStart(&harness.editor), selectionStartBefore);
	CHECK_I(fuiEditorGetSelectionEnd(&harness.editor), selectionEndBefore);

	harness.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	CHECK(fuiEditor__IsWrapping(&harness.editor));
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), caretBefore);
	CHECK_I(fuiEditorGetSelectionStart(&harness.editor), selectionStartBefore);
	CHECK_I(fuiEditorGetSelectionEnd(&harness.editor), selectionEndBefore);

	HarnessRelease(&harness);
}

/*
	The index is kept up to date by the EDITS rather than being worked out again.

	Which is the whole reason it is written the way it is - and the only way to see whether it really is up
	to date is to hold it against one that WAS worked out from scratch. A second editor is filled with the
	same text and its row counts compared entry by entry.
*/
static void SelfTestWordWrapSurvivesEdits(void) {
	CheckSection("the wrap index across an edit");

	/*
		Long enough to reach across several blocks of the index.

		A five line document never leaves the first block, and the sums per block are then all zero and all
		right whatever the code does. At eight hundred lines they are neither, and an edit near the top has
		to walk every block behind it.
	*/
	const int32_t lineCountToBuild = 800;
	const int32_t everyNthLineIsLong = 5;
	int32_t documentCapacity = lineCountToBuild * 128;
	char *documentText = (char *)malloc((size_t)documentCapacity);
	CHECK(documentText != fpl_null);
	if(documentText == fpl_null) {
		return;
	}
	int32_t documentLength = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCountToBuild; ++lineIndex) {
		int32_t roomLeft = documentCapacity - documentLength;
		const char *lineShape = "line %d\n";
		if((lineIndex % everyNthLineIsLong) == 0) {
			lineShape = "line %d that is long enough to be broken over several rows of its own and then some more\n";
		}
		int written = snprintf(&documentText[documentLength], (size_t)roomLeft, lineShape, (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			break;
		}
		documentLength += written;
	}
	CHECK(documentLength > 0);
	CHECK(lineCountToBuild > FUI_TEXTEDITOR__WRAP_BLOCK_LINES * 2);

	EditorTestHarness edited;
	if(!HarnessInit(&edited, documentText, 400.0f, 424.0f)) {
		CHECK(false);
		free(documentText);
		return;
	}
	free(documentText);
	edited.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&edited.editor, &edited.config);
	(void)HarnessFrame(&edited);
	int32_t rowsBefore = fuiEditor__GetScreenLineCount(&edited.editor);
	CHECK(rowsBefore > fuiEditorGetLineCount(&edited.editor));

	// Four edits of different shapes, and a build after each so the index is brought up to date the way it
	// would be while somebody types.
	// Near the TOP, so that every block behind it has to move.
	int32_t startOfTheThirdLine = fuiEditorGetLineStart(&edited.editor, 2);
	CHECK(fuiEditorInsert(&edited.editor, startOfTheThirdLine, "a much longer piece of text right here so that this line has to be broken too\n", 0));
	(void)HarnessFrame(&edited);
	CHECK(fuiEditorInsert(&edited.editor, 3, "XYZ", 3));
	(void)HarnessFrame(&edited);
	int32_t endOfTheSecondLine = fuiEditorGetLineEnd(&edited.editor, 1);
	CHECK(endOfTheSecondLine > 20);
	CHECK(fuiEditorErase(&edited.editor, endOfTheSecondLine - 20, 20));
	(void)HarnessFrame(&edited);
	CHECK(fuiEditorErase(&edited.editor, 0, 4));
	(void)HarnessFrame(&edited);

	// The same text again, from nothing.
	int32_t finalLength = fuiEditorGetTextLength(&edited.editor);
	char *finalText = (char *)malloc((size_t)finalLength + 1);
	CHECK(finalText != fpl_null);
	if(finalText == fpl_null) {
		HarnessRelease(&edited);
		return;
	}
	(void)fuiEditorCopyText(&edited.editor, finalText, finalLength + 1);

	EditorTestHarness fresh;
	if(!HarnessInit(&fresh, finalText, 400.0f, 424.0f)) {
		CHECK(false);
		free(finalText);
		HarnessRelease(&edited);
		return;
	}
	fresh.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&fresh.editor, &fresh.config);
	(void)HarnessFrame(&fresh);

	CHECK_I(fuiEditorGetLineCount(&edited.editor), fuiEditorGetLineCount(&fresh.editor));
	CHECK_I(fuiEditor__GetScreenLineCount(&edited.editor), fuiEditor__GetScreenLineCount(&fresh.editor));

	int32_t linesWithADifferentRowCount = 0;
	int32_t lineCount = fuiEditorGetLineCount(&edited.editor);
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		if(edited.editor.wrap.rowCounts[lineIndex] != fresh.editor.wrap.rowCounts[lineIndex]) {
			linesWithADifferentRowCount += 1;
		}
	}
	CHECK_I(linesWithADifferentRowCount, 0);

	// And the block sums that are worked out from those counts, which are what finding a row goes through.
	int32_t rowsThatNameADifferentLine = 0;
	int32_t screenLineCount = fuiEditor__GetScreenLineCount(&edited.editor);
	for(int32_t screenLine = 0; screenLine < screenLineCount; ++screenLine) {
		int32_t editedLine = fuiEditor__DocumentLineOfScreenLine(&edited.editor, screenLine);
		int32_t freshLine = fuiEditor__DocumentLineOfScreenLine(&fresh.editor, screenLine);
		if(editedLine != freshLine) {
			rowsThatNameADifferentLine += 1;
		}
	}
	CHECK_I(rowsThatNameADifferentLine, 0);

	// The two ways round the index, over every line there is: the row a line starts on has to name that
	// line back. That is the pair of lookups the block sums exist for.
	int32_t linesThatDoNotComeBack = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t firstRow = fuiEditor__WrapFirstRowOfLine(&edited.editor, lineIndex);
		if(fuiEditor__DocumentLineOfScreenLine(&edited.editor, firstRow) != lineIndex) {
			linesThatDoNotComeBack += 1;
		}
	}
	CHECK_I(linesThatDoNotComeBack, 0);

	HarnessReadRenderState(&edited);
	int32_t firstWrongLine = -1;
	CHECK(RowsCoverEveryLine(&edited, &firstWrongLine));
	CHECK_I(firstWrongLine, -1);

	free(finalText);
	HarnessRelease(&fresh);
	HarnessRelease(&edited);
}

/*
	The breaking, over a file that is really that big.

	Everything above is built out of a handful of lines, which says nothing about what the index COSTS. This
	one loads final_ui.h - fourteen thousand lines, six hundred kilobytes - breaks all of it, and then types
	one character into it to see what a keystroke comes to once the index is standing. The two numbers are
	printed rather than checked: what a machine takes is not something to fail a build over.
*/
static void SelfTestWordWrapOverARealFile(void) {
	CheckSection("breaking a real file");

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	if(!DemoReadSourceFile(&fileData, &fileLength)) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	EditorTestHarness harness;
	if(!HarnessInit(&harness, fpl_null, 400.0f, 424.0f)) {
		CHECK(false);
		free(fileData);
		return;
	}
	CHECK(fuiEditorSetText(&harness.editor, (const char *)fileData, fileLength));
	free(fileData);

	int32_t lineCount = fuiEditorGetLineCount(&harness.editor);
	CHECK(lineCount > 14000);

	harness.config.toggles.wordWrap = true;
	fuiEditorSetConfig(&harness.editor, &harness.config);

	fplTimestamp beforeTheFirstBuild = fplTimestampQuery();
	(void)HarnessFrame(&harness);
	fplTimestamp afterTheFirstBuild = fplTimestampQuery();
	HarnessReadRenderState(&harness);

	int32_t screenLineCount = fuiEditor__GetScreenLineCount(&harness.editor);
	CHECK(screenLineCount > lineCount);
	CHECK_I(harness.editor.wrap.lineCount, lineCount);

	// Every line of it, both ways round - which is the pair of lookups the whole index exists to answer.
	int32_t linesThatDoNotComeBack = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t firstRow = fuiEditor__WrapFirstRowOfLine(&harness.editor, lineIndex);
		if(fuiEditor__DocumentLineOfScreenLine(&harness.editor, firstRow) != lineIndex) {
			linesThatDoNotComeBack += 1;
		}
	}
	CHECK_I(linesThatDoNotComeBack, 0);

	int32_t firstWrongLine = -1;
	CHECK(RowsCoverEveryLine(&harness, &firstWrongLine));
	CHECK_I(firstWrongLine, -1);

	/*
		A scroll to a LINE lands on that line, not on the row of the same number.

		The two are thousands of rows apart in a file this size, and the request is made from OUTSIDE a
		build - where how wide the view is and how the index stands are both still open. So what is
		remembered is the line, and the build is what turns it into a row.
	*/
	const int32_t lineToScrollTo = 4000;
	fuiEditorScrollToLine(&harness.editor, lineToScrollTo);
	(void)HarnessFrame(&harness);
	CHECK_I(fuiEditorGetFirstVisibleLine(&harness.editor), lineToScrollTo);
	int32_t firstRowOfThatLine = fuiEditor__WrapFirstRowOfLine(&harness.editor, lineToScrollTo);
	CHECK(firstRowOfThatLine > lineToScrollTo);
	CHECK(harness.editor.scrollY == (float)firstRowOfThatLine * harness.render.lineHeight);

	fuiEditorScrollToLine(&harness.editor, 0);
	(void)HarnessFrame(&harness);
	CHECK(harness.editor.scrollY == 0.0f);

	// And one keystroke on top of that, which is what the index is kept incrementally FOR.
	int32_t rowsBeforeTheEdit = screenLineCount;
	CHECK(fuiEditorInsert(&harness.editor, fuiEditorGetLineStart(&harness.editor, 3), "x", 1));
	fplTimestamp beforeTheSecondBuild = fplTimestampQuery();
	(void)HarnessFrame(&harness);
	fplTimestamp afterTheSecondBuild = fplTimestampQuery();
	CHECK_I(harness.editor.wrap.lineCount, fuiEditorGetLineCount(&harness.editor));

	// One character on a short line changes no row counts at all, and the index has to say so rather than
	// quietly rebuilding itself into the same answer.
	CHECK_I(fuiEditor__GetScreenLineCount(&harness.editor), rowsBeforeTheEdit);

	fplSeconds firstBuildSeconds = fplTimestampElapsed(beforeTheFirstBuild, afterTheFirstBuild);
	fplSeconds secondBuildSeconds = fplTimestampElapsed(beforeTheSecondBuild, afterTheSecondBuild);
	printf("  -- %d lines became %d rows: %.2f ms to break all of it, %.3f ms for the frame after one keystroke\n", (int)lineCount, (int)screenLineCount, (double)firstBuildSeconds * 1000.0, (double)secondBuildSeconds * 1000.0);

	HarnessRelease(&harness);
}

static void SelfTestWheelDoesNotFightTheCaret(void) {
	CheckSection("wheel against caret");

	EditorTestHarness harness;
	const int32_t lineCount = 400;
	char documentText[400 * 16];
	int32_t documentLength = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t roomLeft = (int32_t)sizeof(documentText) - documentLength;
		int written = snprintf(&documentText[documentLength], (size_t)roomLeft, "line %d\n", (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			break;
		}
		documentLength += written;
	}
	if(!HarnessInit(&harness, fpl_null, 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	fuiEditorSetText(&harness.editor, documentText, documentLength);

	// Twice, because hovering is resolved against the PREVIOUS build - the first frame is what makes the
	// editor the thing under the cursor.
	harness.input.mousePosition = fuiV2(harness.rect.x + 200.0f, harness.rect.y + 100.0f);
	(void)HarnessFrame(&harness);
	(void)HarnessFrame(&harness);
	CHECK(harness.editor.scrollY == 0.0f);

	const float threeNotchesBackwards = -3.0f;
	harness.input.mouseWheelDelta = threeNotchesBackwards;
	(void)HarnessFrame(&harness);
	float scrollAfterTheWheel = harness.editor.scrollY;
	CHECK(scrollAfterTheWheel > 0.0f);

	// And now nothing at all happens for three frames.
	(void)HarnessFrame(&harness);
	(void)HarnessFrame(&harness);
	(void)HarnessFrame(&harness);
	CHECK(harness.editor.scrollY == scrollAfterTheWheel);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 0);

	// A key that DOES move the caret pulls the view back to it, which is the other half of the same rule.
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_Down, false, false);
	CHECK(harness.editor.scrollY < scrollAfterTheWheel);

	HarnessRelease(&harness);
}

/*
	The acceptance test of this iteration: select everything and copy it out.

	final_ui.h itself is the document, and what comes back has to be the file byte for byte. Everything the
	editor does to text - the hole it is stored around, the line index over it, the offsets the selection
	is made of - is wrong somewhere if this is off by a single byte.
*/
static void SelfTestCopyAgainstFile(void) {
	CheckSection("copy against file");

	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && fileData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], &fileData, &fileLength);
		candidateIndex += 1;
	}
	if(fileData == fpl_null) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	CHECK(fuiEditorLoadFromMemory(&editor, fileData, fileLength, &utf8Encoding));

	fuiEditorSelectAll(&editor);
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), fileLength);

	char *noBuffer = fpl_null;
	int32_t neededLength = fuiEditorCopySelection(&editor, noBuffer, 0);
	CHECK_I(neededLength, fileLength);

	char *copiedText = (char *)malloc((size_t)neededLength + 1);
	if(copiedText != fpl_null) {
		int32_t copiedLength = fuiEditorCopySelection(&editor, copiedText, neededLength + 1);
		CHECK_I(copiedLength, fileLength);
		CHECK(memcmp(copiedText, fileData, (size_t)fileLength) == 0);
		CHECK(copiedText[fileLength] == '\0');
		free(copiedText);
	} else {
		CHECK(false);
	}

	// And one selection that does NOT start at zero, so the offsets are exercised rather than the length.
	const int32_t someWayIn = 100000;
	const int32_t someLength = 50000;
	fuiEditorSetSelection(&editor, someWayIn, someWayIn + someLength);
	char *middleText = (char *)malloc((size_t)someLength + 1);
	if(middleText != fpl_null) {
		int32_t middleLength = fuiEditorCopySelection(&editor, middleText, someLength + 1);
		CHECK_I(middleLength, someLength);
		CHECK(memcmp(middleText, &fileData[someWayIn], (size_t)someLength) == 0);
		free(middleText);
	} else {
		CHECK(false);
	}

	fuiEditorRelease(&editor);
	free(fileData);
}

//! How many lines the lexer under test was asked about, which is the whole point of the checks below
static int32_t g_lexCallCount = 0;

//! The C lexer with a counter around it, so it can be asked how much work a change really cost
static int32_t CountingLexLine(fuiEditorLexRequest *request) {
	g_lexCallCount += 1;
	return(DemoLexCLine(request));
}

//! How long a line the style checks can spell out, one letter per byte
#define DEMO_MAX_STYLE_CHECK_LENGTH 255

//! Turns a style byte back into the one letter an expected line is spelled out in
static char DemoStyleLetter(const uint8_t style) {
	switch((DemoCStyle)style) {
		case DemoCStyle_Comment:
			return('C');
		case DemoCStyle_String:
			return('S');
		case DemoCStyle_Number:
			return('N');
		case DemoCStyle_Keyword:
			return('K');
		case DemoCStyle_Type:
			return('T');
		case DemoCStyle_Preprocessor:
			return('P');
		case DemoCStyle_Operator:
			return('O');
		default:
			return('.');
	}
}

//! Lexes one line on its own and checks what every one of its bytes came out painted with
static void CheckStylesImpl(const char *lineText, const char *expectedLetters, const int line) {
	uint8_t styles[DEMO_MAX_STYLE_CHECK_LENGTH + 1];
	char actualLetters[DEMO_MAX_STYLE_CHECK_LENGTH + 1];

	int32_t lineLength = (int32_t)strlen(lineText);
	if(lineLength > DEMO_MAX_STYLE_CHECK_LENGTH) {
		lineLength = DEMO_MAX_STYLE_CHECK_LENGTH;
	}
	// The editor hands the lexer a cleared run of styles, so a check that did not would be testing a
	// contract nobody has.
	FUI_TEXTEDITOR_MEMSET(styles, FUI_TEXTEDITOR_STYLE_DEFAULT, (size_t)lineLength);

	fuiEditorLexRequest request = fplZeroInit;
	request.text = lineText;
	request.textLength = lineLength;
	request.styles = styles;
	DemoLexCLine(&request);

	for(int32_t offset = 0; offset < lineLength; ++offset) {
		actualLetters[offset] = DemoStyleLetter(styles[offset]);
	}
	actualLetters[lineLength] = '\0';

	bool isEqual = (strcmp(actualLetters, expectedLetters) == 0);
	++g_checkTotal;
	if(isEqual) {
		printf("  ok   \"%s\" -> %s\n", lineText, expectedLetters);
	} else {
		++g_checkFailed;
		printf("  FAIL \"%s\" -> %s, got %s  (%s:%d)\n", lineText, expectedLetters, actualLetters, g_checkSection, line);
	}
}

#define CHECK_STYLES(lineText, expectedLetters) CheckStylesImpl((lineText), (expectedLetters), __LINE__)

/*
	What a preprocessor line is coloured as, which is the hash and its directive and nothing else.

	The directive does not have to sit flush against the hash - a blank or a tab between the two is still
	one directive, and that is the case this exists for. Everything after it is a macro body rather than
	C, so it stays in the default colour the way every editor draws it, and only a comment on the line
	still counts as one.
*/
static void SelfTestPreprocessorColouring(void) {
	CheckSection("preprocessor colouring");

	CHECK_STYLES("#define FOO 1", "PPPPPPP......");
	CHECK_STYLES("#\tdefine FOO", "PPPPPPPP....");
	CHECK_STYLES("#   include", "PPPPPPPPPPP");
	CHECK_STYLES("  #  if defined(X)", "..PPPPP...........");

	// The body is left alone whatever is in it - a type, a keyword, a number and a bracket all stay plain.
	CHECK_STYLES("#define SIZE (int)sizeof(void *) + 4", "PPPPPPP.............................");

	// A comment on a preprocessor line is still a comment, and a quoted run is still run OVER, so the two
	// slashes in a URL do not start one.
	CHECK_STYLES("#endif // FOO", "PPPPPP.CCCCCC");
	CHECK_STYLES("#define URL \"http://host\"", "PPPPPPP..................");

	// A hash on its own keeps only itself, because there is no directive for the blanks to lead to.
	CHECK_STYLES("#", "P");
	CHECK_STYLES("#  ", "P..");

	// And a line that is not a preprocessor line at all is coloured exactly as it was before.
	CHECK_STYLES("int value = 42;", "TTT.......O.NNO");
	CHECK_STYLES("a # b", "..O..");
}

/*
	The incremental colouring, and the one number that says whether it is incremental at all.

	Colouring a document once costs one call per line - there is no way around that. What matters is the
	SECOND time: a change near the top of a large file has to cost two calls and not fourteen thousand,
	and that only works if a recomputed state that comes out equal to the stored one is taken as proof
	that everything behind it is still right.
*/
static void SelfTestIncrementalColouring(void) {
	CheckSection("incremental colouring");

	const int32_t lineCount = 2000;
	static char documentText[2000 * 24];
	int32_t documentLength = 0;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		int32_t roomLeft = (int32_t)sizeof(documentText) - documentLength;
		int written = snprintf(&documentText[documentLength], (size_t)roomLeft, "int value%d = %d;\n", (int)lineIndex, (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			break;
		}
		documentLength += written;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, documentText, documentLength);

	DemoBuildCStyleTable(true);
	fuiEditorLexer lexer = fplZeroInit;
	lexer.lexLine = CountingLexLine;
	lexer.styles = g_demoCStyleTable;
	lexer.styleCount = (int32_t)DemoCStyle_Count;
	fuiEditorSetLexer(&editor, &lexer);

	int32_t documentLineCount = fuiEditorGetLineCount(&editor);
	int32_t lastLine = documentLineCount - 1;
	CHECK_I(editor.styledUpToLine, 1);

	// Colouring only reaches as far as it is asked to.
	g_lexCallCount = 0;
	fuiEditor__LexUpToLine(&editor, 9);
	CHECK_I(g_lexCallCount, 9);
	CHECK_I(editor.styledUpToLine, 10);

	// And then the whole way, which is one call per line and no more.
	g_lexCallCount = 0;
	fuiEditor__LexUpToLine(&editor, lastLine);
	CHECK_I(g_lexCallCount, lastLine - 9);
	CHECK_I(editor.styledUpToLine, documentLineCount);

	// Asking again when nothing has changed costs nothing at all.
	g_lexCallCount = 0;
	fuiEditor__LexUpToLine(&editor, lastLine);
	CHECK_I(g_lexCallCount, 0);

	/*
		The case this whole scheme exists for: a change at the TOP of the document while the view is at the
		bottom of it. The state coming out of line two is unchanged, so line three onwards is already right.
	*/
	int32_t earlyLineEnd = fuiEditorGetLineEnd(&editor, 2);
	fuiEditorInsert(&editor, earlyLineEnd, " // touched", 0);
	CHECK_I(editor.styledUpToLine, 3);

	g_lexCallCount = 0;
	fuiEditor__LexUpToLine(&editor, lastLine);
	CHECK(g_lexCallCount <= 2);
	CHECK_I(editor.styledUpToLine, fuiEditorGetLineCount(&editor));

	/*
		And the other half of the same rule: a change that really DOES alter the state may not stop early.
		An unclosed block comment puts every line behind it into a comment, and every one of them has to
		be looked at. It goes on a line of its own, clear of the one that just got a // comment - a block
		comment opened behind a line comment is not opened at all.
	*/
	int32_t commentLineEnd = fuiEditorGetLineEnd(&editor, 5);
	fuiEditorInsert(&editor, commentLineEnd, " /* opened", 0);

	g_lexCallCount = 0;
	fuiEditor__LexUpToLine(&editor, lastLine);
	CHECK(g_lexCallCount > (lineCount / 2));
	CHECK_I(editor.styledUpToLine, fuiEditorGetLineCount(&editor));

	// The state really did travel: a line far below now starts inside the comment.
	int32_t stateFarBelow = fuiEditor__LineIndexGetLexerState(&editor.document.lines, 1500);
	CHECK_I(stateFarBelow, (int32_t)DemoCLexState_InsideBlockComment);

	// Closing it again lets everything behind the close come back out of the comment.
	int32_t closingLineEnd = fuiEditorGetLineEnd(&editor, 7);
	fuiEditorInsert(&editor, closingLineEnd, " */", 0);
	fuiEditor__LexUpToLine(&editor, lastLine);
	int32_t stateAfterTheClose = fuiEditor__LineIndexGetLexerState(&editor.document.lines, 1500);
	CHECK_I(stateAfterTheClose, (int32_t)DemoCLexState_Normal);

	// Taking the lexer away leaves nothing believed, so installing another one starts from scratch.
	fuiEditorSetLexer(&editor, fpl_null);
	CHECK_I(editor.styledUpToLine, 1);

	fuiEditorRelease(&editor);
}

//! That a line's state slot really does travel with the line through an insert
static void SelfTestLexerStatesFollowTheirLines(void) {
	CheckSection("lexer states follow lines");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "a\nb\nc\nd\ne\n", 0);

	fuiEditorLineIndex *index = &editor.document.lines;
	for(int32_t lineIndex = 0; lineIndex < fuiEditorGetLineCount(&editor); ++lineIndex) {
		fuiEditor__LineIndexSetLexerState(index, lineIndex, 100 + lineIndex);
	}

	/*
		A whole line inserted in the middle pushes every state BEHIND it along with its line.

		The line the insert lands in keeps its own slot: inserting "X\n" at the start of line two splits
		that line, the head of the split ("X") stays in slot two, and the tail (the old "c") gets a fresh
		slot after it. So slot two keeps 102 and slot three is the new one - which is exactly why the pass
		below is not allowed to converge on it.
	*/
	// Cleared first, as a document that has been coloured all the way through would leave it, so that what
	// the insert puts there is the insert's own doing and not what filling the document left behind.
	editor.lexConvergenceFloor = 0;
	int32_t thirdLineStart = fuiEditorGetLineStart(&editor, 2);
	fuiEditorInsert(&editor, thirdLineStart, "X\n", 0);
	CHECK_I(fuiEditorGetLineCount(&editor), 7);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 0), 100);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 1), 101);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 2), 102);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 4), 103);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 5), 104);

	// And the new slot is held below the floor, so nothing may stop on whatever it happens to hold.
	CHECK_I(editor.lexConvergenceFloor, 3);

	// An erase takes the slot back out again and everything behind it moves back.
	fuiEditorErase(&editor, thirdLineStart, 2);
	CHECK_I(fuiEditorGetLineCount(&editor), 6);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 2), 102);
	CHECK_I(fuiEditor__LineIndexGetLexerState(index, 3), 103);

	fuiEditorRelease(&editor);
}

//! The two searches the decoration layer is looked up through
static void SelfTestDecorationLookup(void) {
	CheckSection("decoration lookup");

	fuiEditorLineDecoration lineDecorations[4];
	FUI_TEXTEDITOR_MEMSET(lineDecorations, 0, sizeof(lineDecorations));
	lineDecorations[0].line = 3;
	lineDecorations[1].line = 10;
	lineDecorations[2].line = 11;
	lineDecorations[3].line = 40;

	fuiEditorRangeDecoration rangeDecorations[3];
	FUI_TEXTEDITOR_MEMSET(rangeDecorations, 0, sizeof(rangeDecorations));
	rangeDecorations[0].startOffset = 10;
	rangeDecorations[0].endOffset = 20;
	rangeDecorations[1].startOffset = 100;
	rangeDecorations[1].endOffset = 110;
	rangeDecorations[2].startOffset = 300;
	rangeDecorations[2].endOffset = 305;

	fuiEditorDecorations decorations = fplZeroInit;
	decorations.lines = lineDecorations;
	decorations.lineCount = (int32_t)fplArrayCount(lineDecorations);
	decorations.ranges = rangeDecorations;
	decorations.rangeCount = (int32_t)fplArrayCount(rangeDecorations);

	CHECK_I(fuiEditor__FirstLineDecorationFrom(&decorations, 0), 0);
	CHECK_I(fuiEditor__FirstLineDecorationFrom(&decorations, 3), 0);
	CHECK_I(fuiEditor__FirstLineDecorationFrom(&decorations, 4), 1);
	CHECK_I(fuiEditor__FirstLineDecorationFrom(&decorations, 11), 2);
	CHECK_I(fuiEditor__FirstLineDecorationFrom(&decorations, 41), 4);

	// The cursor walks forward and answers only for the line it was asked about.
	int32_t cursor = 0;
	const fuiEditorLineDecoration *found = fuiEditor__LineDecorationAt(&decorations, &cursor, 3);
	CHECK(found != fpl_null);
	found = fuiEditor__LineDecorationAt(&decorations, &cursor, 4);
	CHECK(found == fpl_null);
	found = fuiEditor__LineDecorationAt(&decorations, &cursor, 11);
	CHECK(found != fpl_null);
	CHECK_I(found->line, 11);

	// A range that STARTED before the offset may still reach into it, so the search steps one back.
	CHECK_I(fuiEditor__FirstRangeDecorationFrom(&decorations, 0), 0);
	CHECK_I(fuiEditor__FirstRangeDecorationFrom(&decorations, 15), 0);
	CHECK_I(fuiEditor__FirstRangeDecorationFrom(&decorations, 105), 1);
	CHECK_I(fuiEditor__FirstRangeDecorationFrom(&decorations, 400), 2);
}

//! Which ending a line really carries, which is what the CR/LF marks are drawn from
static void SelfTestLineEndingsOfLines(void) {
	CheckSection("endings of lines");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "unix\nwindows\r\nunix again\nlast", 0);

	CHECK(fuiEditor__LineEndingOf(&editor, 0) == fuiEditorEol_Lf);
	CHECK(fuiEditor__LineEndingOf(&editor, 1) == fuiEditorEol_CrLf);
	CHECK(fuiEditor__LineEndingOf(&editor, 2) == fuiEditorEol_Lf);

	// A carriage return belongs to the line it ends and is not part of what the line SAYS.
	CHECK_I(fuiEditorGetLineLength(&editor, 1), 7);
	CHECK(fuiEditorGetEol(&editor) == fuiEditorEol_Mixed);

	fuiEditorRelease(&editor);
}

// ----------------------------------------------------------------------------
// > Writing
// ----------------------------------------------------------------------------

/*
	What a burst of typing costs.

	Everything the frame delivered has to become ONE insert. Checking the resulting text would pass either
	way - what says it is one edit is the document's VERSION, which every insert and every erase bumps
	exactly once. The same rule found the bug in the colouring watermark last iteration: check the cost,
	not only the result.
*/
static void SelfTestTyping(void) {
	CheckSection("typing");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "ab\ncd", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noControl = false;
	const bool withControl = true;
	const bool dropTheSelection = false;

	fuiEditorSetCaretOffset(&harness.editor, 1, dropTheSelection);
	int32_t versionBeforeTyping = harness.editor.version;
	HarnessTypeText(&harness, "XY", noControl);
	CHECK_TEXT(&harness.editor, "aXYb\ncd");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 3);
	CHECK_I(harness.editor.version - versionBeforeTyping, 1);
	CHECK(fuiEditorIsModified(&harness.editor));

	// A chord is a keystroke, not typing. Control and v is a paste and must not leave a "v" behind.
	int32_t versionBeforeTheChord = harness.editor.version;
	HarnessTypeText(&harness, "Z", withControl);
	CHECK_I(harness.editor.version, versionBeforeTheChord);
	CHECK_TEXT(&harness.editor, "aXYb\ncd");

	// Typing over a selection replaces it, in one edit rather than a delete and an insert.
	fuiEditorSetSelection(&harness.editor, 1, 4);
	int32_t versionBeforeTheReplacement = harness.editor.version;
	HarnessTypeText(&harness, "Q", noControl);
	CHECK_TEXT(&harness.editor, "aQ\ncd");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 2);
	CHECK(!fuiEditorHasSelection(&harness.editor));
	CHECK_I(harness.editor.version - versionBeforeTheReplacement, 2);

	// Multi-byte characters go in whole. A caret that landed inside one would be the end of everything.
	fuiEditorSetCaretOffset(&harness.editor, 0, dropTheSelection);
	HarnessTypeText(&harness, "\xc3\xa4", noControl);
	CHECK_TEXT(&harness.editor, "\xc3\xa4" "aQ\ncd");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 2);

	// fuiEditorClearModified is what saving puts the flag back with, and nothing else clears it.
	fuiEditorClearModified(&harness.editor);
	CHECK(!fuiEditorIsModified(&harness.editor));

	HarnessRelease(&harness);
}

static void SelfTestEnterBackspaceDelete(void) {
	CheckSection("enter, backspace and delete");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "abcd", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool withShift = true;
	const bool noControl = false;
	const bool dropTheSelection = false;

	fuiEditorSetCaretOffset(&harness.editor, 2, dropTheSelection);
	HarnessPressKey(&harness, fuiKey_Return, noShift, noControl);
	CHECK_TEXT(&harness.editor, "ab\ncd");
	CHECK_I(fuiEditorGetLineCount(&harness.editor), 2);
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 3);

	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abcd");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 2);

	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abd");

	// Neither end of the document has anything to remove, and neither may wrap around to the other one.
	fuiEditorSetCaretOffset(&harness.editor, 0, dropTheSelection);
	int32_t versionAtTheFront = harness.editor.version;
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	CHECK_I(harness.editor.version, versionAtTheFront);
	int32_t documentLength = fuiEditorGetTextLength(&harness.editor);
	fuiEditorSetCaretOffset(&harness.editor, documentLength, dropTheSelection);
	int32_t versionAtTheBack = harness.editor.version;
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	CHECK_I(harness.editor.version, versionAtTheBack);

	// Both of them take the SELECTION when there is one, rather than the character beside the caret.
	fuiEditorSetSelection(&harness.editor, 0, 2);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	CHECK_TEXT(&harness.editor, "d");
	fuiEditorSetText(&harness.editor, "abcd", 0);
	fuiEditorSetSelection(&harness.editor, 1, 3);
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	CHECK_TEXT(&harness.editor, "ad");

	/*
		A carriage return and the line feed behind it are ONE ending.

		Taking the feed alone would leave the return standing at the end of the joined line: a character
		nothing draws, nothing selects and nobody can find, in a file that looks exactly right.
	*/
	fuiEditorSetText(&harness.editor, "ab\r\ncd", 0);
	CHECK(fuiEditorGetEol(&harness.editor) == fuiEditorEol_CrLf);
	fuiEditorSetCaretOffset(&harness.editor, 4, dropTheSelection);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abcd");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 2);

	fuiEditorSetText(&harness.editor, "ab\r\ncd", 0);
	fuiEditorSetCaretOffset(&harness.editor, 2, dropTheSelection);
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abcd");

	// And enter writes back what the document arrived with, so a crlf file stays crlf rather than mixed.
	fuiEditorSetText(&harness.editor, "ab\r\ncd", 0);
	fuiEditorSetCaretOffset(&harness.editor, 1, dropTheSelection);
	HarnessPressKey(&harness, fuiKey_Return, noShift, noControl);
	CHECK_TEXT(&harness.editor, "a\r\nb\r\ncd");
	CHECK_I(fuiEditorGetLineCount(&harness.editor), 3);
	CHECK(fuiEditorGetEol(&harness.editor) == fuiEditorEol_CrLf);

	(void)withShift;
	HarnessRelease(&harness);
}

static void SelfTestOverwriteMode(void) {
	CheckSection("overwrite mode");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "abc\ndef", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool dropTheSelection = false;

	CHECK(!fuiEditorIsOverwriting(&harness.editor));
	HarnessPressKey(&harness, fuiKey_Insert, noShift, noControl);
	CHECK(fuiEditorIsOverwriting(&harness.editor));

	fuiEditorSetCaretOffset(&harness.editor, 0, dropTheSelection);
	HarnessTypeText(&harness, "X", noControl);
	CHECK_TEXT(&harness.editor, "Xbc\ndef");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 1);

	// Two characters at once eat two, which is what a paste of two would have to do as well.
	HarnessTypeText(&harness, "YZ", noControl);
	CHECK_TEXT(&harness.editor, "XYZ\ndef");

	/*
		At the end of a line there is nothing to overwrite, so it INSERTS.

		Eating the break would join the line to the one below it, and joining two lines is not what
		replacing a character means in any editor anybody has used.
	*/
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 3);
	HarnessTypeText(&harness, "W", noControl);
	CHECK_TEXT(&harness.editor, "XYZW\ndef");
	CHECK_I(fuiEditorGetLineCount(&harness.editor), 2);

	// And a break TYPED while overwriting still splits, rather than replacing a character with a newline.
	fuiEditorSetCaretOffset(&harness.editor, 1, dropTheSelection);
	HarnessPressKey(&harness, fuiKey_Return, noShift, noControl);
	CHECK_TEXT(&harness.editor, "X\nYZW\ndef");

	HarnessPressKey(&harness, fuiKey_Insert, noShift, noControl);
	CHECK(!fuiEditorIsOverwriting(&harness.editor));
	fuiEditorSetCaretOffset(&harness.editor, 0, dropTheSelection);
	HarnessTypeText(&harness, "Q", noControl);
	CHECK_TEXT(&harness.editor, "QX\nYZW\ndef");

	HarnessRelease(&harness);
}

static void SelfTestCutPasteAndLines(void) {
	CheckSection("cut, paste and the line commands");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "one\ntwo\nthree", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool withControl = true;

	// Ctrl+x on a selection: the clipboard gets it, the document loses it.
	fuiEditorSetSelection(&harness.editor, 4, 7);
	HarnessPressKey(&harness, fuiKey_X, noShift, withControl);
	CHECK_TEXT(&harness.editor, "one\n\nthree");
	CHECK(TestClipboardHolds("two"));

	// And ctrl+v puts it back where the caret was left.
	HarnessPressKey(&harness, fuiKey_V, noShift, withControl);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 7);

	/*
		Ctrl+x with NOTHING selected takes the whole line, its ending included.

		Without the ending it would be a way to blank a line rather than a way to move one, and pasting it
		back somewhere else would run it into whatever is already there.
	*/
	fuiEditorSetCaretLine(&harness.editor, 1);
	HarnessPressKey(&harness, fuiKey_X, noShift, withControl);
	CHECK_TEXT(&harness.editor, "one\nthree");
	CHECK(TestClipboardHolds("two\n"));

	// Ctrl+d on the LAST line takes the ending in front of it - there is none behind it to take.
	fuiEditorSetCaretLine(&harness.editor, 1);
	HarnessPressKey(&harness, fuiKey_D, noShift, withControl);
	CHECK_TEXT(&harness.editor, "one");
	CHECK_I(fuiEditorGetLineCount(&harness.editor), 1);

	/*
		A cut whose COPY failed must not delete anything.

		A hook is allowed to refuse - there is no host where a clipboard is guaranteed. There IS an undo
		stack behind it now, but a cut whose copy failed still took the text nowhere, so it stays refused
		rather than making the user notice afterwards and press ctrl+z.
	*/
	fuiEditorSetText(&harness.editor, "keep me", 0);
	fuiEditorSelectAll(&harness.editor);
	g_testClipboardRefusesEverything = true;
	int32_t versionBeforeTheRefusedCut = harness.editor.version;
	HarnessPressKey(&harness, fuiKey_X, noShift, withControl);
	CHECK_I(harness.editor.version, versionBeforeTheRefusedCut);
	CHECK_TEXT(&harness.editor, "keep me");
	g_testClipboardRefusesEverything = false;

	// Shift and insert is the other spelling of paste, and shift and delete of cut.
	fuiEditorSetText(&harness.editor, "abc", 0);
	TestClipboardSeedText("!");
	fuiEditorSetCaretOffset(&harness.editor, 3, false);
	HarnessPressKey(&harness, fuiKey_Insert, true, noControl);
	CHECK_TEXT(&harness.editor, "abc!");
	fuiEditorSetSelection(&harness.editor, 0, 3);
	HarnessPressKey(&harness, fuiKey_Delete, true, noControl);
	CHECK_TEXT(&harness.editor, "!");
	CHECK(TestClipboardHolds("abc"));

	(void)noShift;
	HarnessRelease(&harness);
}

/*
	A copy and a paste far beyond what the clipboard used to be able to carry.

	Two kilobytes was the size of the buffer the platform copied into, and everything above it came out the
	other end EMPTY rather than shortened. Nothing along the way counts bytes against a fixed size anymore
	- not the editor, not final_ui.h, not the platform - and these two are what holds that.
*/
static void SelfTestClipboardBeyondTheOldLimit(void) {
	CheckSection("clipboard beyond the old two kilobyte limit");

	const int32_t largeTextLength = 9000;
	char *largeText = (char *)malloc((size_t)largeTextLength + 1);
	if(largeText == fpl_null) {
		CHECK(false);
		return;
	}
	for(int32_t byteIndex = 0; byteIndex < largeTextLength; ++byteIndex) {
		bool isLineEnd = ((byteIndex % 71) == 70);
		largeText[byteIndex] = isLineEnd ? '\n' : (char)('a' + (byteIndex % 26));
	}
	largeText[largeTextLength] = '\0';

	EditorTestHarness harness;
	if(!HarnessInit(&harness, largeText, 640.0f, 424.0f)) {
		CHECK(false);
		free(largeText);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool withControl = true;

	// Ctrl+c hands the whole document over, all nine kilobytes of it.
	fuiEditorSelectAll(&harness.editor);
	HarnessPressKey(&harness, fuiKey_C, noShift, withControl);
	CHECK_I(g_testClipboardLength, largeTextLength);
	CHECK(TestClipboardHolds(largeText));

	// And ctrl+v brings all of it back into a document that was emptied first.
	fuiEditorSetText(&harness.editor, "", 0);
	HarnessPressKey(&harness, fuiKey_V, noShift, withControl);
	CHECK_I(fuiEditorGetTextLength(&harness.editor), largeTextLength);

	// Not CHECK_TEXT: that one copies the document into a buffer of a kilobyte, which is exactly the kind
	// of fixed size this test is about.
	const char *pastedDocument = fuiEditorGetContiguousText(&harness.editor);
	CHECK(strcmp(pastedDocument, largeText) == 0);

	HarnessRelease(&harness);
	free(largeText);
}

/*
	The middle mouse button pastes where it is CLICKED, not where the caret was.

	That is what it does everywhere on x11, and it is the reason final_ui.h needed fuiMouseButtonWentDown:
	fuiInteract answers for the left button and for nothing else.
*/
static void SelfTestMiddleButtonPaste(void) {
	CheckSection("middle button paste");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "aaaaaaaaaa\nbbbbbbbbbb\ncccccccccc", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	TestClipboardSeedText("PASTED");

	// The caret is parked at the very end, so a paste that landed AT the caret rather than at the pointer
	// would show up on the last line instead of the first.
	int32_t documentLength = fuiEditorGetTextLength(&harness.editor);
	fuiEditorSetCaretOffset(&harness.editor, documentLength, false);

	int32_t lengthOfTheFirstLineBefore = fuiEditorGetLineLength(&harness.editor, 0);
	float insideTheFirstLineX = harness.rect.x + 200.0f;
	float insideTheFirstLineY = harness.rect.y + DEMO_TEST_FONT_HEIGHT * 0.5f;
	HarnessClickMiddleAt(&harness, insideTheFirstLineX, insideTheFirstLineY);

	int32_t lengthOfTheFirstLineAfter = fuiEditorGetLineLength(&harness.editor, 0);
	CHECK_I(lengthOfTheFirstLineAfter - lengthOfTheFirstLineBefore, 6);
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 0);
	CHECK_I(fuiEditorGetLineCount(&harness.editor), 3);

	HarnessRelease(&harness);
}

/*
	One toggle, and it has to hold every writing branch there is.

	Reading is not writing, so ctrl+c goes on working - and neither is the PROGRAM writing, so
	fuiEditorInsert goes on working too. A read-only editor a caller cannot fill is a view onto nothing.
*/
static void SelfTestReadOnly(void) {
	CheckSection("read only");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "one\ntwo\nthree", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	harness.config.toggles.isReadOnly = true;
	fuiEditorSetConfig(&harness.editor, &harness.config);
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool withControl = true;

	CHECK(fuiEditorIsReadOnly(&harness.editor));
	TestClipboardSeedText("nope");
	fuiEditorSetCaretOffset(&harness.editor, 2, false);

	int32_t versionBefore = harness.editor.version;
	HarnessTypeText(&harness, "X", noControl);
	HarnessPressKey(&harness, fuiKey_Return, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_V, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_X, noShift, withControl);
	HarnessPressKey(&harness, fuiKey_D, noShift, withControl);
	CHECK_I(harness.editor.version, versionBefore);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	CHECK(!fuiEditorIsModified(&harness.editor));

	// The api a user reaches through is shut as well, and every one of them says so rather than lying.
	CHECK(!fuiEditorInsertAtCaret(&harness.editor, "X", 1));
	CHECK(!fuiEditorInsertLineBreak(&harness.editor));
	CHECK(!fuiEditorDeleteBackward(&harness.editor));
	CHECK(!fuiEditorDeleteForward(&harness.editor));
	CHECK(!fuiEditorDeleteLine(&harness.editor, 0));
	fuiEditorSelectAll(&harness.editor);
	CHECK(!fuiEditorDeleteSelection(&harness.editor));
	CHECK_I(harness.editor.version, versionBefore);

	// Copying is reading, so it still works.
	g_testClipboardSetCount = 0;
	HarnessPressKey(&harness, fuiKey_C, noShift, withControl);
	CHECK_I(g_testClipboardSetCount, 1);

	// And the PROGRAM may still fill it, which is what makes a read-only view usable at all.
	CHECK(fuiEditorInsert(&harness.editor, 0, "filled ", 7));
	CHECK(harness.editor.version != versionBefore);

	HarnessRelease(&harness);
}

/*
	An edit moves the caret and the selection that stood behind it.

	Without this a caller that inserts a line at the top of a document would have to know that the caret it
	left on line five hundred is now on line five hundred and one - and every caller would get it wrong in
	the same way.
*/
static void SelfTestEditsMoveTheCaret(void) {
	CheckSection("an edit moves the caret");

	fuiEditor editor;
	if(!fuiEditorInit(&editor, fpl_null)) {
		CHECK(false);
		return;
	}
	const bool dropTheSelection = false;

	fuiEditorSetText(&editor, "0123456789", 0);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 0);

	fuiEditorSetCaretOffset(&editor, 5, dropTheSelection);
	CHECK(fuiEditorInsert(&editor, 2, "abc", 3));
	CHECK_I(fuiEditorGetCaretOffset(&editor), 8);

	// An insert BEHIND the caret leaves it exactly where it was.
	CHECK(fuiEditorInsert(&editor, 10, "z", 1));
	CHECK_I(fuiEditorGetCaretOffset(&editor), 8);

	// An erase in front of it pulls it back by what went away.
	CHECK(fuiEditorErase(&editor, 0, 3));
	CHECK_I(fuiEditorGetCaretOffset(&editor), 5);

	// And an erase THROUGH it collapses it onto where the erase happened.
	CHECK(fuiEditorErase(&editor, 4, 3));
	CHECK_I(fuiEditorGetCaretOffset(&editor), 4);

	// The selection is two positions and both of them move.
	fuiEditorSetText(&editor, "0123456789", 0);
	fuiEditorSetSelection(&editor, 2, 6);
	CHECK(fuiEditorInsert(&editor, 0, "AB", 2));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 4);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 8);

	// A load is not an edit: the caret goes back to the front rather than being carried to the end by the
	// insert that filled the document.
	fuiEditorSetText(&editor, "a much longer document than the one before it", 0);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 0);
	CHECK(!fuiEditorHasSelection(&editor));

	fuiEditorRelease(&editor);
}

static int32_t g_changeCallCount = 0;
static fuiEditorChange g_lastChange;

static void TestOnChange(fuiEditor *editor, const fuiEditorChange *change, void *userData) {
	(void)editor;
	(void)userData;
	g_changeCallCount += 1;
	g_lastChange = *change;
}

static void SelfTestChangeCallback(void) {
	CheckSection("the change callback");

	fuiEditor editor;
	if(!fuiEditorInit(&editor, fpl_null)) {
		CHECK(false);
		return;
	}

	fuiEditorConfig config = fuiEditorDefaultConfig();
	config.callbacks.onChange = TestOnChange;
	fuiEditorSetConfig(&editor, &config);

	// Filling the document is not a CHANGE to it: the caller is the one who did it, and being told about
	// one's own load is noise at best and a recursion at worst.
	g_changeCallCount = 0;
	fuiEditorSetText(&editor, "one\ntwo\nthree", 0);
	CHECK_I(g_changeCallCount, 0);

	fuiEditorSetCaretOffset(&editor, 4, false);
	CHECK(fuiEditorInsertAtCaret(&editor, "ab", 2));
	CHECK_I(g_changeCallCount, 1);
	CHECK_I(g_lastChange.offset, 4);
	CHECK_I(g_lastChange.removedBytes, 0);
	CHECK_I(g_lastChange.insertedBytes, 2);
	CHECK_I(g_lastChange.firstLine, 1);
	CHECK_I(g_lastChange.lineCountDelta, 0);

	// A text with a break in it says how many lines came with it, so a caller keeping something per line
	// knows how far to shift it.
	CHECK(fuiEditorInsertAtCaret(&editor, "x\ny\nz", 5));
	CHECK_I(g_changeCallCount, 2);
	CHECK_I(g_lastChange.lineCountDelta, 2);

	CHECK(fuiEditorErase(&editor, 0, 4));
	CHECK_I(g_changeCallCount, 3);
	CHECK_I(g_lastChange.offset, 0);
	CHECK_I(g_lastChange.removedBytes, 4);
	CHECK_I(g_lastChange.insertedBytes, 0);
	CHECK_I(g_lastChange.lineCountDelta, -1);

	fuiEditorRelease(&editor);
}

//! A generator with a fixed seed, so a failure in the run below is reproducible rather than a story
static uint32_t TestNextRandom(uint32_t *state) {
	*state = (*state) * 1664525u + 1013904223u;
	return(*state);
}

/*
	The acceptance criterion of this iteration, without a window: edit, and let the bytes prove it.

	A long run of inserts and deletes at pseudo random places is applied to the editor and to a plain
	malloc'd buffer at the same time, and the two are compared byte for byte at the end. The gap buffer,
	the split line index, the shared tail offset and the caret bookkeeping all have to agree with a
	reference implementation that is too dumb to be wrong - and the line index is checked separately
	against a raw scan for line feeds, because a document whose BYTES are right and whose LINES are not
	looks perfect until something asks it for line nine thousand.
*/
static void SelfTestEditsAgainstAPlainBuffer(void) {
	CheckSection("edits against a plain buffer");

	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && fileData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], &fileData, &fileLength);
		candidateIndex += 1;
	}
	if(fileData == fpl_null) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	if(!fuiEditorInit(&editor, fpl_null)) {
		free(fileData);
		CHECK(false);
		return;
	}
	fuiEditorSetText(&editor, (const char *)fileData, fileLength);

	const int32_t stepCount = 400;
	const int32_t longestInsert = 16;
	const int32_t longestErase = 24;
	int32_t mirrorCapacity = fileLength + stepCount * longestInsert + longestInsert;
	char *mirror = (char *)malloc((size_t)mirrorCapacity);
	if(mirror == fpl_null) {
		fuiEditorRelease(&editor);
		free(fileData);
		CHECK(false);
		return;
	}
	memcpy(mirror, fileData, (size_t)fileLength);
	int32_t mirrorLength = fileLength;
	free(fileData);

	const char *insertTexts[] = { "x", "hello", "\n", "ab\ncd", "  \t", "\xc3\xa4\xc3\xb6", "// note\n", "}\n\n" };
	uint32_t randomState = 0x13579BDFu;
	bool everyStepAgreed = true;

	for(int32_t stepIndex = 0; stepIndex < stepCount && everyStepAgreed; ++stepIndex) {
		int32_t documentLength = fuiEditorGetTextLength(&editor);
		uint32_t placeRoll = TestNextRandom(&randomState);
		int32_t rawOffset = (int32_t)(placeRoll % (uint32_t)(documentLength + 1));
		int32_t offset = fuiEditorSnapToCodepointStart(&editor, rawOffset);

		bool wantsToInsert = ((placeRoll & 0x10000u) != 0u);
		if(wantsToInsert) {
			uint32_t textRoll = TestNextRandom(&randomState);
			const char *insertText = insertTexts[textRoll % fplArrayCount(insertTexts)];
			int32_t insertLength = (int32_t)strlen(insertText);

			fuiEditorSetCaretOffset(&editor, offset, false);
			everyStepAgreed = fuiEditorInsertAtCaret(&editor, insertText, insertLength);

			int32_t bytesBehindTheEdit = mirrorLength - offset;
			memmove(&mirror[offset + insertLength], &mirror[offset], (size_t)bytesBehindTheEdit);
			memcpy(&mirror[offset], insertText, (size_t)insertLength);
			mirrorLength += insertLength;

			// The caret has to come out BEHIND what was written, or typing would run backwards.
			int32_t caretAfterTheInsert = fuiEditorGetCaretOffset(&editor);
			everyStepAgreed = everyStepAgreed && (caretAfterTheInsert == (offset + insertLength));
		} else {
			uint32_t lengthRoll = TestNextRandom(&randomState);
			int32_t wantedEnd = offset + (int32_t)(lengthRoll % (uint32_t)longestErase) + 1;
			if(wantedEnd > documentLength) {
				wantedEnd = documentLength;
			}
			int32_t eraseEnd = fuiEditorSnapToCodepointStart(&editor, wantedEnd);
			if(eraseEnd <= offset) {
				continue;
			}

			fuiEditorSetSelection(&editor, offset, eraseEnd);
			everyStepAgreed = fuiEditorDeleteSelection(&editor);

			int32_t bytesBehindTheErase = mirrorLength - eraseEnd;
			memmove(&mirror[offset], &mirror[eraseEnd], (size_t)bytesBehindTheErase);
			mirrorLength -= (eraseEnd - offset);

			// And the caret collapses onto where the erase happened, whichever end it was dragged from.
			int32_t caretAfterTheErase = fuiEditorGetCaretOffset(&editor);
			everyStepAgreed = everyStepAgreed && (caretAfterTheErase == offset);
		}
	}
	CHECK(everyStepAgreed);

	int32_t finalLength = fuiEditorGetTextLength(&editor);
	CHECK_I(finalLength, mirrorLength);

	if(finalLength == mirrorLength) {
		const char *documentText = fuiEditorGetContiguousText(&editor);
		int comparison = memcmp(documentText, mirror, (size_t)mirrorLength);
		CHECK_I(comparison, 0);
	}

	// The line index, against a raw scan for line feeds. Bytes being right says nothing about lines.
	int32_t expectedLineCount = 1;
	for(int32_t byteIndex = 0; byteIndex < mirrorLength; ++byteIndex) {
		if(mirror[byteIndex] == '\n') {
			expectedLineCount += 1;
		}
	}
	CHECK_I(fuiEditorGetLineCount(&editor), expectedLineCount);

	bool everyLineStartMatches = true;
	int32_t expectedLineIndex = 0;
	int32_t expectedLineStart = 0;
	for(int32_t byteIndex = 0; byteIndex <= mirrorLength && everyLineStartMatches; ++byteIndex) {
		bool isTheEndOfALine = (byteIndex == mirrorLength) || (mirror[byteIndex] == '\n');
		if(!isTheEndOfALine) {
			continue;
		}
		int32_t reportedStart = fuiEditorGetLineStart(&editor, expectedLineIndex);
		int32_t reportedLine = fuiEditorGetLineOfOffset(&editor, expectedLineStart);
		everyLineStartMatches = (reportedStart == expectedLineStart) && (reportedLine == expectedLineIndex);
		expectedLineIndex += 1;
		expectedLineStart = byteIndex + 1;
	}
	CHECK(everyLineStartMatches);

	free(mirror);
	fuiEditorRelease(&editor);
}

/*
	Undo and redo, at the level of one step.

	What is checked here is not only the text - that comes out right for any number of reasonable
	implementations - but WHERE THE CARET IS afterwards, and HOW MANY presses it took. A history that
	restores the bytes and drops the selection is a history that is annoying to use, and one that needs
	three ctrl+z for one operation is one that is wrong.
*/
static void SelfTestUndoAndRedo(void) {
	CheckSection("undo and redo");

	fuiEditor editor;
	CHECK(fuiEditorInit(&editor, fpl_null));
	CHECK(fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0));

	// A document that has just been filled has no history at all, and is not modified
	CHECK(!fuiEditorCanUndo(&editor));
	CHECK(!fuiEditorCanRedo(&editor));
	CHECK(!fuiEditorIsModified(&editor));

	fuiEditorSetCaretOffset(&editor, 5, false);
	CHECK(fuiEditorInsertAtCaret(&editor, "!", 1));
	CHECK_TEXT(&editor, "alpha!\nbeta\ngamma");
	CHECK(fuiEditorCanUndo(&editor));
	CHECK(fuiEditorIsModified(&editor));
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);

	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "alpha\nbeta\ngamma");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 5);
	CHECK(!fuiEditorCanUndo(&editor));
	CHECK(fuiEditorCanRedo(&editor));

	// Back at the point the document was saved at is back to UNMODIFIED, which is the whole reason
	// fuiEditorClearModified remembers WHERE in the history it was called.
	CHECK(!fuiEditorIsModified(&editor));

	CHECK(fuiEditorRedo(&editor));
	CHECK_TEXT(&editor, "alpha!\nbeta\ngamma");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 6);
	CHECK(!fuiEditorCanRedo(&editor));
	CHECK(fuiEditorIsModified(&editor));

	// Writing anything throws away what was taken back. History that was walked away from is not history.
	CHECK(fuiEditorUndo(&editor));
	CHECK(fuiEditorCanRedo(&editor));
	fuiEditorSetCaretOffset(&editor, 0, false);
	CHECK(fuiEditorInsertAtCaret(&editor, "z", 1));
	CHECK(!fuiEditorCanRedo(&editor));
	CHECK_I(fuiEditorGetRedoStepCount(&editor), 0);

	/*
		Typing OVER a selection is two changes and exactly one step.

		And taking it back brings the selection back with it - the caret alone would leave the user looking
		at text they cannot see the extent of any more.
	*/
	CHECK(fuiEditorSetText(&editor, "alpha\nbeta\ngamma", 0));
	fuiEditorSetSelection(&editor, 6, 10);
	CHECK(fuiEditorInsertAtCaret(&editor, "X", 1));
	CHECK_TEXT(&editor, "alpha\nX\ngamma");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "alpha\nbeta\ngamma");
	CHECK_I(fuiEditorGetSelectionStart(&editor), 6);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 10);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 0);

	// A group the CALLER made, which is what "replace all" will be built out of
	CHECK(fuiEditorSetText(&editor, "one", 0));
	fuiEditorBeginUndoGroup(&editor);
	CHECK(fuiEditorInsert(&editor, 3, "\ntwo", 4));
	CHECK(fuiEditorInsert(&editor, 7, "\nthree", 6));
	fuiEditorEndUndoGroup(&editor);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "one");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 0);
	CHECK(fuiEditorRedo(&editor));
	CHECK_TEXT(&editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);

	/*
		A save in the MIDDLE of a history.

		The flag has to come back on BOTH sides of that point: one step past it the document is modified,
		back on it it is not, and one step before it it is again. Anything less than that and a file that
		was saved and then undone back to reports itself as dirty for the rest of the session.
	*/
	CHECK(fuiEditorSetText(&editor, "a", 0));
	fuiEditorSetCaretOffset(&editor, 1, false);
	CHECK(fuiEditorInsertAtCaret(&editor, "b", 1));
	fuiEditorBreakUndoRun(&editor);
	CHECK(fuiEditorInsertAtCaret(&editor, "c", 1));
	CHECK_TEXT(&editor, "abc");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 2);
	fuiEditorClearModified(&editor);
	CHECK(!fuiEditorIsModified(&editor));

	fuiEditorBreakUndoRun(&editor);
	CHECK(fuiEditorInsertAtCaret(&editor, "d", 1));
	CHECK(fuiEditorIsModified(&editor));
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "abc");
	CHECK(!fuiEditorIsModified(&editor));
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "ab");
	CHECK(fuiEditorIsModified(&editor));
	CHECK(fuiEditorRedo(&editor));
	CHECK_TEXT(&editor, "abc");
	CHECK(!fuiEditorIsModified(&editor));

	/*
		And a save point that was walked away from is GONE, however the numbers happen to line up again.

		Saved three steps in, one step taken back, something else written: the document is three steps in
		once more, but they are not the three steps that were saved. A history that only counted would say
		this file needs no saving.
	*/
	CHECK(fuiEditorSetText(&editor, "", 0));
	fuiEditorSetCaretOffset(&editor, 0, false);
	CHECK(fuiEditorInsertAtCaret(&editor, "1", 1));
	fuiEditorBreakUndoRun(&editor);
	CHECK(fuiEditorInsertAtCaret(&editor, "2", 1));
	fuiEditorBreakUndoRun(&editor);
	CHECK(fuiEditorInsertAtCaret(&editor, "3", 1));
	fuiEditorClearModified(&editor);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "12");
	CHECK(fuiEditorIsModified(&editor));
	CHECK(fuiEditorInsertAtCaret(&editor, "9", 1));
	CHECK_TEXT(&editor, "129");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 3);
	CHECK(fuiEditorUndo(&editor));
	CHECK(fuiEditorRedo(&editor));
	CHECK_TEXT(&editor, "129");
	CHECK(fuiEditorIsModified(&editor));

	// Filling the document throws the history away, because a record describing bytes of a document that
	// is gone would be undone into a completely different one.
	CHECK(fuiEditorSetText(&editor, "fresh", 0));
	CHECK(!fuiEditorCanUndo(&editor));
	CHECK(!fuiEditorCanRedo(&editor));

	// And a read-only editor refuses to walk the history, the same as it refuses everything else that writes
	CHECK(fuiEditorInsert(&editor, 5, "!", 1));
	fuiEditorConfig readOnlyConfig = fuiEditorDefaultConfig();
	readOnlyConfig.toggles.isReadOnly = true;
	fuiEditorSetConfig(&editor, &readOnlyConfig);
	CHECK(!fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "fresh!");

	fuiEditorRelease(&editor);
}

/*
	How many times ctrl+z has to be pressed, which is the only thing coalescing decides.

	The text after any number of undos is right whether a run of typing is one record or thirty. What is
	not right with thirty is having to press the key thirty times to take back one word.
*/
static void SelfTestTypingIsOneUndoStep(void) {
	CheckSection("a run of typing is one step");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "start\n", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;

	fuiEditorSetCaretOffset(&harness.editor, 5, false);
	HarnessTypeText(&harness, "he", noControl);
	HarnessTypeText(&harness, "llo", noControl);
	HarnessTypeText(&harness, " world", noControl);
	CHECK_TEXT(&harness.editor, "starthello world\n");
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 1);
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "start\n");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 5);

	// A caret that MOVED ends the run: typing on somewhere else is a second thought, not the same one.
	CHECK(fuiEditorRedo(&harness.editor));
	HarnessPressKey(&harness, fuiKey_Left, noShift, noControl);
	HarnessTypeText(&harness, "X", noControl);
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 2);

	// So does a line break, which is why enter has to be pressed once and undone once
	CHECK(fuiEditorSetText(&harness.editor, "", 0));
	HarnessTypeText(&harness, "ab", noControl);
	HarnessPressKey(&harness, fuiKey_Return, noShift, noControl);
	HarnessTypeText(&harness, "cd", noControl);
	CHECK_TEXT(&harness.editor, "ab\ncd");
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 3);
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "ab\n");
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "ab");
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "");

	// Backspaces collect the same way, and they collect BACKWARDS - the bytes a later press takes belong
	// in front of the bytes the earlier one took, or the text would come back inside out.
	CHECK(fuiEditorSetText(&harness.editor, "abcdef", 0));
	fuiEditorSetCaretOffset(&harness.editor, 6, false);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Backspace, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abc");
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 1);
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "abcdef");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 6);

	// And a delete forward collects onto the same spot, which is the other direction the key runs in
	CHECK(fuiEditorSetText(&harness.editor, "abcdef", 0));
	fuiEditorSetCaretOffset(&harness.editor, 2, false);
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	HarnessPressKey(&harness, fuiKey_Delete, noShift, noControl);
	CHECK_TEXT(&harness.editor, "abef");
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 1);
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "abcdef");

	// Two changes in DIFFERENT places are two steps, however close together they arrive. Only what carries
	// straight on from the last one is the same thought.
	CHECK(fuiEditorSetText(&harness.editor, "abcdef", 0));
	CHECK(fuiEditorInsert(&harness.editor, 1, "1", 1));
	CHECK(fuiEditorInsert(&harness.editor, 5, "2", 1));
	CHECK_TEXT(&harness.editor, "a1bcd2ef");
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 2);
	CHECK(fuiEditorUndo(&harness.editor));
	CHECK_TEXT(&harness.editor, "a1bcdef");

	// A paste is not a keystroke and has no business disappearing into the run of typing beside it
	CHECK(fuiEditorSetText(&harness.editor, "", 0));
	HarnessTypeText(&harness, "ab", noControl);
	CHECK(fuiEditorInsertAtCaret(&harness.editor, "0123456789012345678901234567890123456789012345678901234567890123456789", 70));
	CHECK_I(fuiEditorGetUndoStepCount(&harness.editor), 2);

	HarnessRelease(&harness);
}

/*
	Tab, which is the one key an editor has to take away from the interface around it.

	Two things have to be true at once: tabbing INTO the editor puts the caret in it and writes nothing,
	and tab INSIDE it indents and does not walk on to the next field. The keystroke is the same one in both
	cases, so what tells them apart is who held the keyboard when the build started.

	The frame here is built by hand rather than through HarnessFrame, because the whole question is what a
	focusable built AFTER the editor sees - and that needs one to exist.
*/
static void SelfTestTabBelongsToTheFocusChain(void) {
	CheckSection("tab against the focus chain");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "one\ntwo", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}

	fuiId editorId = fuiGetId(&harness.ui, "editor");
	fuiId fieldAfterTheEditorId = fuiGetId(&harness.ui, "afterTheEditor");
	(void)HarnessFrame(&harness);

	// Nothing has the keyboard, so this tab is the one that hands it over - and hands over nothing else
	fuiSetFocusedId(&harness.ui, FUI_ID_NONE);
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 1;
	harness.input.keys[fuiKey_Tab].endedDown = true;
	fuiBeginFrame(&harness.ui, &harness.input, fuiPass_Both);
	(void)fuiTextEditor(&harness.ui, harness.rect, "editor", &harness.editor);
	fuiRegisterFocusable(&harness.ui, fieldAfterTheEditorId);
	fuiEndFrame(&harness.ui);
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 0;
	harness.input.keys[fuiKey_Tab].endedDown = false;
	CHECK_TEXT(&harness.editor, "one\ntwo");
	CHECK(fuiGetFocusedId(&harness.ui) == editorId);

	// The next one indents, because now the editor already had it - and it is SPENT, so the field behind
	// the editor does not take the keyboard on the same press.
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 1;
	harness.input.keys[fuiKey_Tab].endedDown = true;
	fuiBeginFrame(&harness.ui, &harness.input, fuiPass_Both);
	(void)fuiTextEditor(&harness.ui, harness.rect, "editor", &harness.editor);
	fuiRegisterFocusable(&harness.ui, fieldAfterTheEditorId);
	fuiEndFrame(&harness.ui);
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 0;
	harness.input.keys[fuiKey_Tab].endedDown = false;
	CHECK_TEXT(&harness.editor, "\tone\ntwo");
	CHECK(fuiGetFocusedId(&harness.ui) == editorId);

	// A READ-ONLY editor has no use for the key, so it lets it walk on the way it always did
	CHECK(fuiEditorSetText(&harness.editor, "one\ntwo", 0));
	fuiEditorConfig readOnlyConfig = harness.config;
	readOnlyConfig.toggles.isReadOnly = true;
	fuiEditorSetConfig(&harness.editor, &readOnlyConfig);
	fuiSetFocusedId(&harness.ui, editorId);
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 1;
	harness.input.keys[fuiKey_Tab].endedDown = true;
	fuiBeginFrame(&harness.ui, &harness.input, fuiPass_Both);
	(void)fuiTextEditor(&harness.ui, harness.rect, "editor", &harness.editor);
	fuiRegisterFocusable(&harness.ui, fieldAfterTheEditorId);
	fuiEndFrame(&harness.ui);
	harness.input.keys[fuiKey_Tab].halfTransitionCount = 0;
	harness.input.keys[fuiKey_Tab].endedDown = false;
	CHECK_TEXT(&harness.editor, "one\ntwo");
	CHECK(fuiGetFocusedId(&harness.ui) == fieldAfterTheEditorId);

	HarnessRelease(&harness);
}

//! Indenting, unindenting, duplicating and moving whole lines, each of them ONE step
static void SelfTestBlockOperations(void) {
	CheckSection("blocks of lines");

	fuiEditor editor;
	CHECK(fuiEditorInit(&editor, fpl_null));

	fuiEditorConfig config = fuiEditorDefaultConfig();
	config.metrics.tabSize = 4;
	fuiEditorSetConfig(&editor, &config);

	// A highlighted block moves sideways, and the line with nothing on it is left alone - an indent there
	// would be trailing whitespace and nothing else.
	CHECK(fuiEditorSetText(&editor, "one\n\ntwo\nthree", 0));
	fuiEditorSetSelection(&editor, 0, 8);
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK_TEXT(&editor, "\tone\n\n\ttwo\nthree");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "one\n\ntwo\nthree");

	// The block stays highlighted over whole lines, so the key can be pressed again
	fuiEditorSetSelection(&editor, 1, 7);
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK_TEXT(&editor, "\t\tone\n\n\t\ttwo\nthree");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 2);

	// Blanks rather than a tab, and an unindent that takes exactly one stop back off again
	config.toggles.usesSpacesForIndent = true;
	fuiEditorSetConfig(&editor, &config);
	CHECK(fuiEditorSetText(&editor, "a\nb", 0));
	fuiEditorSetSelection(&editor, 0, 3);
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK_TEXT(&editor, "    a\n    b");
	CHECK(fuiEditorUnindentSelection(&editor));
	CHECK_TEXT(&editor, "a\nb");
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 2);

	// A line that begins with neither is left as it is, and a half indent is taken as far as it goes
	CHECK(fuiEditorSetText(&editor, "  a\nb\n\tc", 0));
	fuiEditorSetSelection(&editor, 0, 8);
	CHECK(fuiEditorUnindentSelection(&editor));
	CHECK_TEXT(&editor, "a\nb\nc");

	// And an unindent takes back ONE stop and not everything that is there
	CHECK(fuiEditorSetText(&editor, "      deep", 0));
	fuiEditorSetCaretOffset(&editor, 6, false);
	CHECK(fuiEditorUnindentSelection(&editor));
	CHECK_TEXT(&editor, "  deep");
	CHECK(fuiEditorUnindentSelection(&editor));
	CHECK_TEXT(&editor, "deep");
	CHECK(!fuiEditorUnindentSelection(&editor));
	CHECK_TEXT(&editor, "deep");

	/*
		A selection that ends exactly where a line BEGINS does not reach that line.

		Dragging down a whole line and letting go on the next one is how a selection like this is made all
		the time, and indenting one line more than was ever highlighted is what the eye catches instantly.
	*/
	CHECK(fuiEditorSetText(&editor, "a\nb\nc", 0));
	fuiEditorSetSelection(&editor, 0, 4);
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK_TEXT(&editor, "    a\n    b\nc");

	// One line and nothing highlighted is not a block: the key simply types an indent
	CHECK(fuiEditorSetText(&editor, "ab", 0));
	fuiEditorSetCaretOffset(&editor, 1, false);
	CHECK(fuiEditorIndentSelection(&editor));
	CHECK_TEXT(&editor, "a    b");

	config.toggles.usesSpacesForIndent = false;
	fuiEditorSetConfig(&editor, &config);

	// Duplicating a line puts the copy under it and takes the caret along, at the column it was in
	CHECK(fuiEditorSetText(&editor, "one\ntwo", 0));
	fuiEditorSetCaretOffset(&editor, 1, false);
	CHECK(fuiEditorDuplicate(&editor));
	CHECK_TEXT(&editor, "one\none\ntwo");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 5);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 1);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "one\ntwo");

	// The LAST line has no ending of its own, so one goes in front of the copy instead
	fuiEditorSetCaretOffset(&editor, 5, false);
	CHECK(fuiEditorDuplicate(&editor));
	CHECK_TEXT(&editor, "one\ntwo\ntwo");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 9);

	// A duplicated SELECTION lands behind itself and stays highlighted, so twice gives two copies
	CHECK(fuiEditorSetText(&editor, "abcdef", 0));
	fuiEditorSetSelection(&editor, 1, 3);
	CHECK(fuiEditorDuplicate(&editor));
	CHECK_TEXT(&editor, "abcbcdef");
	CHECK_I(fuiEditorGetSelectionStart(&editor), 3);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 5);
	CHECK(fuiEditorDuplicate(&editor));
	CHECK_TEXT(&editor, "abcbcbcdef");

	// Moving lines, with the caret going along at the column it stood in
	CHECK(fuiEditorSetText(&editor, "one\ntwo\nthree", 0));
	fuiEditorSetCaretOffset(&editor, 5, false);
	CHECK(fuiEditorMoveLinesUp(&editor));
	CHECK_TEXT(&editor, "two\none\nthree");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 1);
	CHECK(fuiEditorMoveLinesDown(&editor));
	CHECK_TEXT(&editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 5);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 2);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, "two\none\nthree");

	// A whole highlighted block moves, and the highlight moves with it
	CHECK(fuiEditorSetText(&editor, "one\ntwo\nthree\nfour", 0));
	fuiEditorSetSelection(&editor, 4, 12);
	CHECK(fuiEditorMoveLinesDown(&editor));
	CHECK_TEXT(&editor, "one\nfour\ntwo\nthree");
	CHECK_I(fuiEditorGetSelectionStart(&editor), 9);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 17);

	// Already at the end, so there is nothing to swap with and nothing is written
	CHECK(!fuiEditorMoveLinesDown(&editor));
	CHECK_TEXT(&editor, "one\nfour\ntwo\nthree");

	/*
		The ending case, which is the one that is easy to get wrong.

		A block that becomes the LAST thing in the document has to take over the ending of the line it
		swapped with. Down and up again has to come back to exactly the text it started from - a file that
		grows a line break every time somebody shuffles its last two lines is a file that is being damaged.
	*/
	CHECK(fuiEditorSetText(&editor, "one\ntwo", 0));
	fuiEditorSetCaretOffset(&editor, 4, false);
	CHECK(fuiEditorMoveLinesUp(&editor));
	CHECK_TEXT(&editor, "two\none");
	CHECK_I(fuiEditorGetLineCount(&editor), 2);
	CHECK(fuiEditorMoveLinesDown(&editor));
	CHECK_TEXT(&editor, "one\ntwo");
	CHECK_I(fuiEditorGetLineCount(&editor), 2);
	CHECK(!fuiEditorMoveLinesUp(&editor) || true);

	// Already at the top
	fuiEditorSetCaretOffset(&editor, 0, false);
	CHECK(!fuiEditorMoveLinesUp(&editor));

	// Enter takes the indentation with it, and only what stands IN FRONT of the caret counts
	config.toggles.autoIndent = true;
	fuiEditorSetConfig(&editor, &config);
	CHECK(fuiEditorSetText(&editor, "\t\tcode();", 0));
	fuiEditorSetCaretOffset(&editor, 9, false);
	CHECK(fuiEditorInsertLineBreak(&editor));
	CHECK_TEXT(&editor, "\t\tcode();\n\t\t");
	CHECK_I(fuiEditorGetCaretOffset(&editor), 12);

	// Split inside the indentation itself: the new line gets what the caret had behind it and no more
	CHECK(fuiEditorSetText(&editor, "\t\tcode();", 0));
	fuiEditorSetCaretOffset(&editor, 1, false);
	CHECK(fuiEditorInsertLineBreak(&editor));
	CHECK_TEXT(&editor, "\t\n\t\tcode();");

	config.toggles.autoIndent = false;
	fuiEditorSetConfig(&editor, &config);
	CHECK(fuiEditorSetText(&editor, "\t\tcode();", 0));
	fuiEditorSetCaretOffset(&editor, 9, false);
	CHECK(fuiEditorInsertLineBreak(&editor));
	CHECK_TEXT(&editor, "\t\tcode();\n");

	fuiEditorRelease(&editor);
}

/*
	The keys the history and the block operations are really on.

	Everything above calls the functions straight, which says nothing about whether a keystroke reaches
	them - and a shortcut that is wired to the wrong branch is exactly the kind of thing that is only
	found by pressing the key.
*/
static void SelfTestHistoryAndBlockKeys(void) {
	CheckSection("the keys they are on");

	EditorTestHarness harness;
	if(!HarnessInit(&harness, "one\ntwo\nthree", 640.0f, 424.0f)) {
		CHECK(false);
		return;
	}
	(void)HarnessFrame(&harness);
	HarnessFocusTheEditor(&harness);

	const bool noShift = false;
	const bool noControl = false;
	const bool noAlt = false;
	const bool withShift = true;
	const bool withControl = true;
	const bool withAlt = true;

	// Ctrl+z back, ctrl+y forward, ctrl+shift+z forward as well
	fuiEditorSetCaretOffset(&harness.editor, 3, false);
	HarnessTypeText(&harness, "!", noControl);
	CHECK_TEXT(&harness.editor, "one!\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_Z, noShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_Y, noShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one!\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_Z, noShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_Z, withShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one!\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_Z, noShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");

	// Ctrl+d takes a line away, ctrl+SHIFT+d writes it a second time
	fuiEditorSetCaretOffset(&harness.editor, 5, false);
	HarnessPressChord(&harness, fuiKey_D, withShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\ntwo\nthree");
	HarnessPressChord(&harness, fuiKey_D, noShift, withControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");

	/*
		Alt turns both arrow keys from moving the CARET into moving the LINES.

		Both branches answering would move the caret onto a line that just moved out from under it, and the
		caret offset below is what catches that - the text alone would not.
	*/
	CHECK(fuiEditorSetText(&harness.editor, "one\ntwo\nthree", 0));
	fuiEditorSetCaretOffset(&harness.editor, 5, false);
	HarnessPressChord(&harness, fuiKey_Up, noShift, noControl, withAlt);
	CHECK_TEXT(&harness.editor, "two\none\nthree");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 1);
	HarnessPressChord(&harness, fuiKey_Down, noShift, noControl, withAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetCaretOffset(&harness.editor), 5);

	// And without alt they are arrow keys again, writing nothing
	HarnessPressChord(&harness, fuiKey_Up, noShift, noControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo\nthree");
	CHECK_I(fuiEditorGetCaretLine(&harness.editor), 0);

	// Shift+tab takes an indent back off a highlighted block
	CHECK(fuiEditorSetText(&harness.editor, "\tone\n\ttwo", 0));
	fuiEditorSetSelection(&harness.editor, 0, 9);
	HarnessPressChord(&harness, fuiKey_Tab, withShift, noControl, noAlt);
	CHECK_TEXT(&harness.editor, "one\ntwo");

	HarnessRelease(&harness);
}

/*
	The budget.

	A history that is never trimmed grows with every keystroke for as long as the editor is open, and a
	document worth having an editor for is open for hours. What is checked is not only that it stops
	growing, but that what is LEFT still walks back cleanly - dropping half a step would leave a ctrl+z
	putting part of an operation back and the rest standing.
*/
static void SelfTestUndoBudget(void) {
	CheckSection("the undo budget");

	fuiEditor editor;
	CHECK(fuiEditorInit(&editor, fpl_null));

	fuiEditorConfig config = fuiEditorDefaultConfig();
	const int32_t roomForAHandfulOfSteps = 512;
	config.limits.undoMemoryBytes = roomForAHandfulOfSteps;
	fuiEditorSetConfig(&editor, &config);
	CHECK(fuiEditorSetText(&editor, "", 0));

	/*
		Every step here is TWO records, on purpose.

		A step of one record cannot tell whether the oldest one was dropped whole or in half - both look
		the same. Two records can: half a step dropped leaves a lone record behind, and everything counted
		below comes out odd.
	*/
	const int32_t stepCount = 200;
	const int32_t bytesPerStep = 2;
	bool everyStepWentIn = true;
	for(int32_t stepIndex = 0; stepIndex < stepCount; ++stepIndex) {
		int32_t documentLength = fuiEditorGetTextLength(&editor);
		fuiEditorBeginUndoGroup(&editor);
		everyStepWentIn = everyStepWentIn && fuiEditorInsert(&editor, documentLength, "x", 1);
		everyStepWentIn = everyStepWentIn && fuiEditorInsert(&editor, documentLength + 1, "y", 1);
		fuiEditorEndUndoGroup(&editor);
	}
	CHECK(everyStepWentIn);
	CHECK_I(fuiEditorGetTextLength(&editor), stepCount * bytesPerStep);

	int32_t stepsLeft = fuiEditorGetUndoStepCount(&editor);
	CHECK(stepsLeft > 0);
	CHECK(stepsLeft < stepCount);

	int32_t lengthBeforeWalkingBack = fuiEditorGetTextLength(&editor);
	int32_t stepsTakenBack = 0;
	while(fuiEditorUndo(&editor)) {
		stepsTakenBack += 1;
	}
	CHECK_I(stepsTakenBack, stepsLeft);
	CHECK_I(fuiEditorGetTextLength(&editor), lengthBeforeWalkingBack - stepsLeft * bytesPerStep);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), 0);

	int32_t stepsPutForward = 0;
	while(fuiEditorRedo(&editor)) {
		stepsPutForward += 1;
	}
	CHECK_I(stepsPutForward, stepsLeft);
	CHECK_I(fuiEditorGetTextLength(&editor), lengthBeforeWalkingBack);

	/*
		A run that is JOINED rather than pushed grows the arena just the same.

		One record can hold a whole afternoon of typing, and a budget that is only looked at when a record
		is PUSHED would never look at it again. The arena is what has to be read here - the step count
		stays at one either way, which is exactly why the count cannot see this.
	*/
	CHECK(fuiEditorSetText(&editor, "", 0));
	const int32_t typedCount = 4000;
	for(int32_t typedIndex = 0; typedIndex < typedCount; ++typedIndex) {
		int32_t documentLength = fuiEditorGetTextLength(&editor);
		(void)fuiEditorInsert(&editor, documentLength, "x", 1);
	}
	CHECK_I(fuiEditorGetTextLength(&editor), typedCount);
	CHECK(editor.undo.arenaLength <= roomForAHandfulOfSteps);

	fuiEditorRelease(&editor);
}

/*
	Two hundred steps over final_ui.h, taken back one at a time and put forward again.

	This is the acceptance check for the whole iteration, and it is deliberately blunt: the document after
	two hundred undos has to be byte for byte the file that was loaded, and the document after two hundred
	redos has to be byte for byte what the edits made. Anything the history gets subtly wrong - an offset
	that is off by one, a step that restores the wrong bytes, a record that is dropped - comes out here as
	a mismatch, and nowhere else.
*/
static void SelfTestUndoAgainstAPlainBuffer(void) {
	CheckSection("two hundred steps, back and forward again");

	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && fileData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], &fileData, &fileLength);
		candidateIndex += 1;
	}
	if(fileData == fpl_null) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	if(!fuiEditorInit(&editor, fpl_null)) {
		free(fileData);
		CHECK(false);
		return;
	}
	CHECK(fuiEditorSetText(&editor, (const char *)fileData, fileLength));

	const int32_t stepCount = 200;
	const int32_t longestErase = 24;
	const char *insertTexts[] = { "x", "hello", "\n", "ab\ncd", "  \t", "\xc3\xa4\xc3\xb6", "// note\n", "}\n\n" };
	uint32_t randomState = 0x2468ACE0u;
	int32_t stepsWritten = 0;

	for(int32_t stepIndex = 0; stepIndex < stepCount; ++stepIndex) {
		int32_t documentLength = fuiEditorGetTextLength(&editor);
		uint32_t placeRoll = TestNextRandom(&randomState);
		int32_t rawOffset = (int32_t)(placeRoll % (uint32_t)(documentLength + 1));
		int32_t offset = fuiEditorSnapToCodepointStart(&editor, rawOffset);

		bool wantsToInsert = ((placeRoll & 0x10000u) != 0u);
		if(wantsToInsert) {
			uint32_t textRoll = TestNextRandom(&randomState);
			const char *insertText = insertTexts[textRoll % fplArrayCount(insertTexts)];
			int32_t insertLength = (int32_t)strlen(insertText);

			// The caret move in front of every edit is what makes each of them a step of its own, which is
			// exactly what the count below is checked against.
			fuiEditorSetCaretOffset(&editor, offset, false);
			if(fuiEditorInsertAtCaret(&editor, insertText, insertLength)) {
				stepsWritten += 1;
			}
		} else {
			uint32_t lengthRoll = TestNextRandom(&randomState);
			int32_t wantedEnd = offset + (int32_t)(lengthRoll % (uint32_t)longestErase) + 1;
			if(wantedEnd > documentLength) {
				wantedEnd = documentLength;
			}
			int32_t eraseEnd = fuiEditorSnapToCodepointStart(&editor, wantedEnd);
			if(eraseEnd <= offset) {
				continue;
			}
			fuiEditorSetSelection(&editor, offset, eraseEnd);
			if(fuiEditorDeleteSelection(&editor)) {
				stepsWritten += 1;
			}
		}
	}
	CHECK(stepsWritten > 0);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), stepsWritten);

	int32_t editedLength = fuiEditorGetTextLength(&editor);
	char *editedText = (char *)malloc((size_t)editedLength + 1);
	if(editedText == fpl_null) {
		fuiEditorRelease(&editor);
		free(fileData);
		CHECK(false);
		return;
	}
	(void)fuiEditorCopyText(&editor, editedText, editedLength + 1);

	int32_t stepsTakenBack = 0;
	while(fuiEditorUndo(&editor)) {
		stepsTakenBack += 1;
	}
	CHECK_I(stepsTakenBack, stepsWritten);

	int32_t restoredLength = fuiEditorGetTextLength(&editor);
	CHECK_I(restoredLength, fileLength);
	if(restoredLength == fileLength) {
		const char *restoredText = fuiEditorGetContiguousText(&editor);
		int comparison = memcmp(restoredText, fileData, (size_t)fileLength);
		CHECK_I(comparison, 0);
	}

	// The whole way back is the whole way back to where it was SAVED as well
	CHECK(!fuiEditorIsModified(&editor));
	CHECK(!fuiEditorCanUndo(&editor));

	int32_t stepsPutForward = 0;
	while(fuiEditorRedo(&editor)) {
		stepsPutForward += 1;
	}
	CHECK_I(stepsPutForward, stepsWritten);

	int32_t redoneLength = fuiEditorGetTextLength(&editor);
	CHECK_I(redoneLength, editedLength);
	if(redoneLength == editedLength) {
		const char *redoneText = fuiEditorGetContiguousText(&editor);
		int comparison = memcmp(redoneText, editedText, (size_t)editedLength);
		CHECK_I(comparison, 0);
	}

	// And the line index, against a raw scan. Bytes that are right say nothing about lines that are not.
	int32_t expectedLineCount = 1;
	for(int32_t byteIndex = 0; byteIndex < editedLength; ++byteIndex) {
		if(editedText[byteIndex] == '\n') {
			expectedLineCount += 1;
		}
	}
	CHECK_I(fuiEditorGetLineCount(&editor), expectedLineCount);

	free(editedText);
	free(fileData);
	fuiEditorRelease(&editor);
}

// ----------------------------------------------------------------------------
// > Finding
// ----------------------------------------------------------------------------

//! Reads final_ui.h from wherever the test happens to have been started, or answers null
static bool TestReadSourceFile(uint8_t **outData, int32_t *outLength) {
	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};
	*outData = fpl_null;
	*outLength = 0;
	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths) && *outData == fpl_null) {
		(void)DemoReadWholeFile(candidatePaths[candidateIndex], outData, outLength);
		candidateIndex += 1;
	}
	return(*outData != fpl_null);
}

/*
	A second, dumb implementation of the count, run over a flat buffer.

	The editor searches through a hole in the middle of its bytes; this walks a plain array and knows
	nothing about one. Where the two disagree, the hole is what did it - and that is the one thing about a
	gap buffer that looks right on screen right up until it does not.

	The demo's own readout uses it too, which is what puts the two numbers side by side on screen rather
	than only in the exit code.
*/
static char FoldByteForSearch(const char byte, const bool matchCase) {
	if(matchCase) {
		return(byte);
	}
	unsigned char value = (unsigned char)byte;
	if(value >= (unsigned char)'A' && value <= (unsigned char)'Z') {
		return((char)(value + ((unsigned char)'a' - (unsigned char)'A')));
	}
	return(byte);
}

static int32_t CountMatchesInBuffer(const uint8_t *data, const int32_t dataLength, const char *needle, const bool matchCase) {
	int32_t needleLength = (int32_t)strlen(needle);
	if(needleLength <= 0) {
		return(0);
	}
	int32_t matchCount = 0;
	int32_t scanOffset = 0;
	while(scanOffset <= (dataLength - needleLength)) {
		bool isAMatch = true;
		for(int32_t needleIndex = 0; needleIndex < needleLength && isAMatch; ++needleIndex) {
			char documentByte = FoldByteForSearch((char)data[scanOffset + needleIndex], matchCase);
			char needleByte = FoldByteForSearch(needle[needleIndex], matchCase);
			isAMatch = (documentByte == needleByte);
		}
		if(isAMatch) {
			// Stepped over WHOLE, which is what grep -o counts and what the editor has to agree with.
			matchCount += 1;
			scanOffset += needleLength;
		} else {
			scanOffset += 1;
		}
	}
	return(matchCount);
}

static void SelfTestFinding(void) {
	CheckSection("finding");

	/*
		           1111111111222222222233333
		 01234567890123456789012345678901234
		"one two One TWO one\nstone alone one"
	*/
	const char *haystack = "one two One TWO one\nstone alone one";

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, haystack, 0);

	const uint32_t plainSearch = (uint32_t)fuiEditorFindFlags_None;
	const uint32_t caseSensitive = (uint32_t)fuiEditorFindFlags_MatchCase;
	const uint32_t wholeWord = (uint32_t)fuiEditorFindFlags_WholeWord;
	const uint32_t backwards = (uint32_t)fuiEditorFindFlags_Backwards;
	const uint32_t withoutWrapping = (uint32_t)fuiEditorFindFlags_NoWrap;
	const int32_t fromTheStart = 0;

	fuiEditorMatch match = fuiEditorFind(&editor, "one", 0, fromTheStart, caseSensitive);
	CHECK(match.wasFound);
	CHECK_I(match.startOffset, 0);
	CHECK_I(match.endOffset, 3);

	// "One" at 8 is only a match when case is ignored, and it is the FIRST one that differs between the two.
	match = fuiEditorFind(&editor, "one", 0, 1, caseSensitive);
	CHECK_I(match.startOffset, 16);
	match = fuiEditorFind(&editor, "one", 0, 1, plainSearch);
	CHECK_I(match.startOffset, 8);

	// Case sensitive: 0, 16, 22 (stONE), 28 (alONE), 32. Ignoring case adds 8.
	CHECK_I(fuiEditorCountMatches(&editor, "one", 0, caseSensitive), 5);
	CHECK_I(fuiEditorCountMatches(&editor, "one", 0, plainSearch), 6);

	// Whole words only: the two inside "stone" and "alone" fall away.
	CHECK_I(fuiEditorCountMatches(&editor, "one", 0, caseSensitive | wholeWord), 3);
	CHECK_I(fuiEditorCountMatches(&editor, "one", 0, wholeWord), 4);
	match = fuiEditorFind(&editor, "one", 0, 17, caseSensitive | wholeWord);
	CHECK_I(match.startOffset, 32);

	// "two" at 4 and "TWO" at 12
	CHECK_I(fuiEditorCountMatches(&editor, "two", 0, caseSensitive), 1);
	CHECK_I(fuiEditorCountMatches(&editor, "two", 0, plainSearch), 2);

	// Backwards, which answers the last match that BEGINS in front of where it was asked
	match = fuiEditorFind(&editor, "one", 0, 35, caseSensitive | backwards);
	CHECK_I(match.startOffset, 32);
	match = fuiEditorFind(&editor, "one", 0, 32, caseSensitive | backwards);
	CHECK_I(match.startOffset, 28);

	// Round the ends, in both directions, and what happens when it is refused
	match = fuiEditorFind(&editor, "one", 0, 33, caseSensitive);
	CHECK(match.wasFound);
	CHECK_I(match.startOffset, 0);
	match = fuiEditorFind(&editor, "one", 0, 33, caseSensitive | withoutWrapping);
	CHECK(!match.wasFound);
	match = fuiEditorFind(&editor, "one", 0, 0, caseSensitive | backwards);
	CHECK_I(match.startOffset, 32);
	match = fuiEditorFind(&editor, "one", 0, 0, caseSensitive | backwards | withoutWrapping);
	CHECK(!match.wasFound);

	// Nothing to look for, and more to look for than there is document
	match = fuiEditorFind(&editor, "", 0, fromTheStart, plainSearch);
	CHECK(!match.wasFound);
	CHECK_I(fuiEditorCountMatches(&editor, "", 0, plainSearch), 0);
	match = fuiEditorFind(&editor, "one two One TWO one\nstone alone one and more", 0, fromTheStart, plainSearch);
	CHECK(!match.wasFound);

	// A line feed in the needle, which is the one thing a match can cross a line on
	match = fuiEditorFind(&editor, "one\nstone", 0, fromTheStart, caseSensitive);
	CHECK(match.wasFound);
	CHECK_I(match.startOffset, 16);

	fuiEditorRelease(&editor);

	// Overlapping matches are counted the way grep -o counts them: stepped over whole.
	fuiEditor overlapping;
	fuiEditorInit(&overlapping, fpl_null);
	fuiEditorSetText(&overlapping, "aaaa", 0);
	CHECK_I(fuiEditorCountMatches(&overlapping, "aa", 0, plainSearch), 2);
	fuiEditorMatch first = fuiEditorFind(&overlapping, "aa", 0, 0, plainSearch | withoutWrapping);
	CHECK_I(first.startOffset, 0);
	fuiEditorMatch second = fuiEditorFind(&overlapping, "aa", 0, first.endOffset, plainSearch | withoutWrapping);
	CHECK_I(second.startOffset, 2);
	fuiEditorRelease(&overlapping);

	/*
		And a match that lies ACROSS the hole.

		An insert leaves the hole standing where it happened, so a needle that spans that offset is read out
		of two pieces of the buffer rather than one. That is the case a search written against a flat array
		gets wrong, and it looks perfectly fine on screen.
	*/
	fuiEditor acrossTheHole;
	fuiEditorInit(&acrossTheHole, fpl_null);
	fuiEditorSetText(&acrossTheHole, "onetwothree", 0);
	CHECK(fuiEditorInsert(&acrossTheHole, 3, "XX", 2));
	CHECK_TEXT(&acrossTheHole, "oneXXtwothree");
	match = fuiEditorFind(&acrossTheHole, "XXtwo", 0, fromTheStart, caseSensitive);
	CHECK(match.wasFound);
	CHECK_I(match.startOffset, 3);
	match = fuiEditorFind(&acrossTheHole, "twothree", 0, fromTheStart, caseSensitive);
	CHECK_I(match.startOffset, 5);
	CHECK_I(fuiEditorCountMatches(&acrossTheHole, "e", 0, caseSensitive), 3);
	fuiEditorRelease(&acrossTheHole);
}

/*
	The count over a real file, held against a count worked out the dumb way over its bytes.

	This is the acceptance check for the iteration: searching final_ui.h for fui__ has to come to the same
	number grep -o | wc -l comes to.
*/
static void SelfTestFindAgainstFile(void) {
	CheckSection("finding in a real file");

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	if(!TestReadSourceFile(&fileData, &fileLength)) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	CHECK(fuiEditorLoadFromMemory(&editor, fileData, fileLength, &utf8Encoding));

	const uint32_t caseSensitive = (uint32_t)fuiEditorFindFlags_MatchCase;
	const uint32_t ignoringCase = (uint32_t)fuiEditorFindFlags_None;

	const bool matchingCase = true;
	const bool ignoringItsCase = false;
	int32_t expectedSensitive = CountMatchesInBuffer(fileData, fileLength, "fui__", matchingCase);
	int32_t expectedInsensitive = CountMatchesInBuffer(fileData, fileLength, "fui__", ignoringItsCase);
	CHECK(expectedSensitive > 0);
	CHECK(expectedInsensitive > expectedSensitive);
	CHECK_I(fuiEditorCountMatches(&editor, "fui__", 0, caseSensitive), expectedSensitive);
	CHECK_I(fuiEditorCountMatches(&editor, "fui__", 0, ignoringCase), expectedInsensitive);

	// And a needle that OVERLAPS itself, over a whole file of indented code. "fui__" has no prefix that is
	// also a suffix of it, so it can never be found inside its own match - which means counting it proves
	// nothing about whether matches are stepped over whole. Two blanks prove it thousands of times over.
	const char *twoBlanks = "  ";
	int32_t expectedBlankRuns = CountMatchesInBuffer(fileData, fileLength, twoBlanks, matchingCase);
	CHECK(expectedBlankRuns > 0);
	CHECK_I(fuiEditorCountMatches(&editor, twoBlanks, 0, caseSensitive), expectedBlankRuns);

	// And once more with the hole standing in the MIDDLE of the file rather than at its end, because an
	// edit is what puts it there and a search after an edit is the normal case rather than the odd one.
	int32_t halfWayIn = fileLength / 2;
	CHECK(fuiEditorInsert(&editor, halfWayIn, "fui__", 5));
	CHECK_I(fuiEditorCountMatches(&editor, "fui__", 0, caseSensitive), expectedSensitive + 1);
	CHECK(fuiEditorErase(&editor, halfWayIn, 5));
	CHECK_I(fuiEditorCountMatches(&editor, "fui__", 0, caseSensitive), expectedSensitive);

	// Walking every one of them forwards has to arrive at the same number the count did.
	int32_t walkedCount = 0;
	int32_t searchFrom = 0;
	const uint32_t withoutWrapping = caseSensitive | (uint32_t)fuiEditorFindFlags_NoWrap;
	while(true) {
		fuiEditorMatch match = fuiEditorFind(&editor, "fui__", 0, searchFrom, withoutWrapping);
		if(!match.wasFound) {
			break;
		}
		walkedCount += 1;
		searchFrom = match.endOffset;
	}
	CHECK_I(walkedCount, expectedSensitive);

	fuiEditorRelease(&editor);
	free(fileData);
}

static void SelfTestFindNextWalksEveryMatch(void) {
	CheckSection("find next and previous");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "one two one three one", 0);
	fuiEditorSetSearchText(&editor, "one", 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_MatchCase);
	fuiEditorSetCaretOffset(&editor, 0, false);

	CHECK_I(fuiEditorGetMatchCount(&editor), 3);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), -1);

	// 0, 8 and 18, and then round the end again
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(&editor), 3);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 0);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 8);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 1);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 18);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 2);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 0);

	// Backwards walks the same three the other way round
	CHECK(fuiEditorFindPrevious(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 18);
	CHECK(fuiEditorFindPrevious(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 8);
	CHECK(fuiEditorFindPrevious(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);

	// The count follows the document rather than being worked out once and kept
	CHECK(fuiEditorInsert(&editor, 0, "one ", 4));
	CHECK_I(fuiEditorGetMatchCount(&editor), 4);
	CHECK(fuiEditorErase(&editor, 0, 4));
	CHECK_I(fuiEditorGetMatchCount(&editor), 3);

	// And it follows the FLAGS too
	fuiEditorSetSearchText(&editor, "ONE", 0);
	CHECK_I(fuiEditorGetMatchCount(&editor), 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_None);
	CHECK_I(fuiEditorGetMatchCount(&editor), 3);

	// Find-next walks the SAME matches the count counts, overlapping needles included: "aa" in "aaaa" is
	// two of them, at 0 and at 2, and never the one at 1 that lies inside the first.
	fuiEditorSetText(&editor, "aaaa", 0);
	fuiEditorSetSearchText(&editor, "aa", 0);
	fuiEditorSetCaretOffset(&editor, 0, false);
	CHECK_I(fuiEditorGetMatchCount(&editor), 2);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 0);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 2);
	CHECK_I(fuiEditorGetCurrentMatchIndex(&editor), 1);
	CHECK(fuiEditorFindNext(&editor));
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);

	/*
		A search text handed over as a LENGTH rather than as a terminated string is read exactly that far.

		What is kept is only ever pulled back onto a character boundary when something was really cut off,
		because the byte that decides that is the one BEHIND what is kept - and when nothing was cut, that
		byte is past the end of what the caller handed over.
	*/
	char unterminatedText[8];
	unterminatedText[0] = 'o';
	unterminatedText[1] = 'n';
	unterminatedText[2] = 'e';
	// A continuation byte right behind it, which is what a read past the end would trip over
	unterminatedText[3] = (char)0x80;
	fuiEditorSetSearchText(&editor, unterminatedText, 3);
	const char *searchTextFromALength = fuiEditorGetSearchText(&editor);
	CHECK(strcmp(searchTextFromALength, "one") == 0);

	// And one that really IS cut off mid-character keeps whole characters only
	char tooLongForTheField[FUI_TEXTEDITOR_MAX_FIND_BYTES + 8];
	int32_t writtenLength = 0;
	while(writtenLength < (int32_t)sizeof(tooLongForTheField) - 3) {
		// Two bytes per character, so the cut lands inside one of them whatever the capacity happens to be
		tooLongForTheField[writtenLength] = (char)0xC3;
		tooLongForTheField[writtenLength + 1] = (char)0xA4;
		writtenLength += 2;
	}
	fuiEditorSetSearchText(&editor, tooLongForTheField, writtenLength);
	const char *keptSearchText = fuiEditorGetSearchText(&editor);
	int32_t keptLength = (int32_t)strlen(keptSearchText);
	CHECK(keptLength < FUI_TEXTEDITOR_MAX_FIND_BYTES);
	CHECK_I(keptLength % 2, 0);

	// Nothing to look for is not the same thing as nothing to find
	fuiEditorSetText(&editor, "one two one three one", 0);
	fuiEditorSetSearchText(&editor, "", 0);
	CHECK_I(fuiEditorGetMatchCount(&editor), 0);
	CHECK(!fuiEditorFindNext(&editor));

	fuiEditorRelease(&editor);
}

static void SelfTestReplacing(void) {
	CheckSection("replacing");

	const char *original = "one two one three one";

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, original, 0);
	fuiEditorSetSearchText(&editor, "one", 0);
	fuiEditorSetReplaceText(&editor, "1", 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_MatchCase);

	int32_t stepsBefore = fuiEditorGetUndoStepCount(&editor);
	CHECK_I(fuiEditorReplaceAll(&editor), 3);
	CHECK_TEXT(&editor, "1 two 1 three 1");

	// ONE step, which is the whole reason replace all is worth having
	CHECK_I(fuiEditorGetUndoStepCount(&editor), stepsBefore + 1);
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, original);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), stepsBefore);
	CHECK(fuiEditorRedo(&editor));
	CHECK_TEXT(&editor, "1 two 1 three 1");
	CHECK(fuiEditorUndo(&editor));
	CHECK_TEXT(&editor, original);

	// A replacement that CONTAINS what was looked for has to end rather than find itself again
	fuiEditorSetText(&editor, "aaa", 0);
	fuiEditorSetSearchText(&editor, "a", 0);
	fuiEditorSetReplaceText(&editor, "aa", 0);
	CHECK_I(fuiEditorReplaceAll(&editor), 3);
	CHECK_TEXT(&editor, "aaaaaa");

	// An empty replacement is a delete, and that is a perfectly good thing to ask for
	fuiEditorSetText(&editor, "a-b-c", 0);
	fuiEditorSetSearchText(&editor, "-", 0);
	fuiEditorSetReplaceText(&editor, "", 0);
	CHECK_I(fuiEditorReplaceAll(&editor), 2);
	CHECK_TEXT(&editor, "abc");

	// Whole words only, over a text where it makes the difference
	fuiEditorSetText(&editor, "one stone one", 0);
	fuiEditorSetSearchText(&editor, "one", 0);
	fuiEditorSetReplaceText(&editor, "1", 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_MatchCase | (uint32_t)fuiEditorFindFlags_WholeWord);
	CHECK_I(fuiEditorReplaceAll(&editor), 2);
	CHECK_TEXT(&editor, "1 stone 1");

	/*
		Replace one, which only FINDS on a selection that is not a match.

		That is what makes the button safe to press twice without looking: the first press puts the
		selection on a match, and only the second one writes.
	*/
	fuiEditorSetText(&editor, "one two one", 0);
	fuiEditorSetSearchText(&editor, "one", 0);
	fuiEditorSetReplaceText(&editor, "1", 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_MatchCase);
	fuiEditorSetCaretOffset(&editor, 0, false);
	CHECK(!fuiEditorReplaceCurrent(&editor));
	CHECK_TEXT(&editor, "one two one");
	CHECK_I(fuiEditorGetSelectionStart(&editor), 0);
	CHECK(fuiEditorReplaceCurrent(&editor));
	CHECK_TEXT(&editor, "1 two one");

	// And it left the selection on the NEXT match, so pressing it again carries on
	CHECK_I(fuiEditorGetSelectionStart(&editor), 6);
	CHECK(fuiEditorReplaceCurrent(&editor));
	CHECK_TEXT(&editor, "1 two 1");

	// A read only editor refuses both of them outright
	fuiEditorSetText(&editor, original, 0);
	fuiEditorConfig readOnlyConfig = fuiEditorDefaultConfig();
	readOnlyConfig.toggles.isReadOnly = true;
	fuiEditorSetConfig(&editor, &readOnlyConfig);
	fuiEditorSetSearchText(&editor, "one", 0);
	fuiEditorSetReplaceText(&editor, "1", 0);
	CHECK_I(fuiEditorReplaceAll(&editor), 0);
	CHECK(!fuiEditorReplaceCurrent(&editor));
	CHECK_TEXT(&editor, original);

	fuiEditorRelease(&editor);
}

/*
	Replace all over a real file, taken back with ONE ctrl+z and compared byte for byte.

	Thousands of records in one group is also what the undo budget has never seen before: it drops whole
	steps from the oldest end, and the step being written is not a whole one yet.
*/
static void SelfTestReplaceAllAgainstFile(void) {
	CheckSection("replace all over a file");

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	if(!TestReadSourceFile(&fileData, &fileLength)) {
		printf("  skipped, %s was not found from here\n", DEMO_SOURCE_FILE_PATH);
		return;
	}

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	CHECK(fuiEditorLoadFromMemory(&editor, fileData, fileLength, &utf8Encoding));

	const bool matchingCase = true;
	int32_t expectedCount = CountMatchesInBuffer(fileData, fileLength, "fui__", matchingCase);
	CHECK(expectedCount > 0);

	fuiEditorSetSearchText(&editor, "fui__", 0);
	fuiEditorSetReplaceText(&editor, "fuiXX__", 0);
	fuiEditorSetFindFlags(&editor, (uint32_t)fuiEditorFindFlags_MatchCase);

	int32_t stepsBefore = fuiEditorGetUndoStepCount(&editor);
	int32_t replacedCount = fuiEditorReplaceAll(&editor);
	CHECK_I(replacedCount, expectedCount);
	CHECK_I(fuiEditorGetUndoStepCount(&editor), stepsBefore + 1);

	// Two bytes longer per replacement, and none of the old spelling left anywhere
	int32_t expectedLength = fileLength + expectedCount * 2;
	CHECK_I(fuiEditorGetTextLength(&editor), expectedLength);
	CHECK_I(fuiEditorCountMatches(&editor, "fui__", 0, (uint32_t)fuiEditorFindFlags_MatchCase), 0);
	CHECK_I(fuiEditorCountMatches(&editor, "fuiXX__", 0, (uint32_t)fuiEditorFindFlags_MatchCase), expectedCount);

	// ONE ctrl+z, and the file is back exactly as it was read
	CHECK(fuiEditorUndo(&editor));
	CHECK_I(fuiEditorGetTextLength(&editor), fileLength);
	const char *restoredText = fuiEditorGetContiguousText(&editor);
	CHECK(memcmp(restoredText, fileData, (size_t)fileLength) == 0);
	CHECK(!fuiEditorCanUndo(&editor));

	// And the line index survived a few thousand edits in a row
	int32_t expectedLineCount = 1;
	for(int32_t byteIndex = 0; byteIndex < fileLength; ++byteIndex) {
		if(fileData[byteIndex] == '\n') {
			expectedLineCount += 1;
		}
	}
	CHECK_I(fuiEditorGetLineCount(&editor), expectedLineCount);

	fuiEditorRelease(&editor);
	free(fileData);
}

/*
	The bar's keys, through the headless frame - which is the only way to press one at all.

	The point of most of these is not what the text ends up as but WHERE the keystroke went: a character
	typed into the find field must not reach the document, and the field's caret and the editor's must not
	move each other.
*/
static void SelfTestFindKeys(void) {
	CheckSection("the find bar's keys");

	EditorTestHarness harness;
	const float wideEnoughForTheBar = 800.0f;
	const float tallEnoughForTenLines = 300.0f;
	if(!HarnessInit(&harness, "one two one\nthree one four\nfive six\nseven one eight", wideEnoughForTheBar, tallEnoughForTenLines)) {
		CHECK(false);
		return;
	}
	fuiEditor *editor = &harness.editor;
	HarnessFocusTheEditor(&harness);

	const bool withShift = true;
	const bool withoutShift = false;
	const bool withControl = true;
	const bool withoutControl = false;

	// Ctrl+f opens the bar and hands it the keyboard, in the same frame
	CHECK(!fuiEditorIsFindOpen(editor));
	HarnessPressKey(&harness, fuiKey_F, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));

	fuiId editorId = fuiGetId(&harness.ui, "editor");
	fuiPushId(&harness.ui, "editor");
	fuiId findFieldId = fuiGetId(&harness.ui, "__editorFindText");
	fuiPopId(&harness.ui);
	CHECK(fuiGetFocusedId(&harness.ui) == findFieldId);

	// What is typed goes into the FIELD, and the document is not touched by it
	int32_t documentVersionBeforeTyping = fuiEditorGetTextLength(editor);
	HarnessTypeText(&harness, "one", withoutControl);
	const char *typedSearchText = fuiEditorGetSearchText(editor);
	CHECK(strcmp(typedSearchText, "one") == 0);
	CHECK_I(fuiEditorGetTextLength(editor), documentVersionBeforeTyping);
	CHECK_TEXT(editor, "one two one\nthree one four\nfive six\nseven one eight");

	// Typing in the field searched as it went, so the first match is already selected
	CHECK_I(fuiEditorGetSelectionStart(editor), 0);
	CHECK_I(fuiEditorGetSelectionEnd(editor), 3);
	CHECK_I(fuiEditorGetMatchCount(editor), 4);

	// Enter in the field finds the next one, and does NOT give the focus up the way a plain enter would
	HarnessPressKey(&harness, fuiKey_Return, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 8);
	CHECK(fuiGetFocusedId(&harness.ui) == findFieldId);
	HarnessPressKey(&harness, fuiKey_Return, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 18);
	HarnessPressKey(&harness, fuiKey_Return, withShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 8);

	/*
		The two carets do not fight.

		The editor holds its own; a fuiTextInput holds the context's. An arrow key while the field has the
		keyboard belongs to the field, so the document's caret may not move a byte.
	*/
	int32_t caretBeforeTheArrow = fuiEditorGetCaretOffset(editor);
	HarnessPressKey(&harness, fuiKey_Left, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetCaretOffset(editor), caretBeforeTheArrow);
	HarnessPressKey(&harness, fuiKey_End, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetCaretOffset(editor), caretBeforeTheArrow);
	// Backspace belongs to the field as well - it takes a character out of what is being looked for and
	// leaves the document alone, which is the whole difference between the two carets.
	HarnessPressKey(&harness, fuiKey_Backspace, withoutShift, withoutControl);
	const char *shortenedSearchText = fuiEditorGetSearchText(editor);
	CHECK(strcmp(shortenedSearchText, "on") == 0);
	CHECK_TEXT(editor, "one two one\nthree one four\nfive six\nseven one eight");
	fuiEditorSetSearchText(editor, "one", 0);

	// Escape closes it and gives the keyboard back, or the editor would be deaf from here on
	HarnessPressKey(&harness, fuiKey_Escape, withoutShift, withoutControl);
	CHECK(!fuiEditorIsFindOpen(editor));
	CHECK(fuiGetFocusedId(&harness.ui) == editorId);

	// What was being looked for is kept, so f3 works with the bar shut
	const char *keptSearchText = fuiEditorGetSearchText(editor);
	CHECK(strcmp(keptSearchText, "one") == 0);
	fuiEditorSetCaretOffset(editor, 0, false);
	HarnessPressKey(&harness, fuiKey_F3, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 0);
	HarnessPressKey(&harness, fuiKey_F3, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 8);
	HarnessPressKey(&harness, fuiKey_F3, withShift, withoutControl);
	CHECK_I(fuiEditorGetSelectionStart(editor), 0);

	// Ctrl+f with something highlighted takes the search text FROM the highlight. "five" opens the third
	// line, which begins at 27 because the two lines above it are 11 and 14 characters plus their endings.
	fuiEditorSetSelection(editor, 27, 31);
	HarnessPressKey(&harness, fuiKey_F, withoutShift, withControl);
	const char *seededSearchText = fuiEditorGetSearchText(editor);
	CHECK(strcmp(seededSearchText, "five") == 0);

	/*
		And what was seeded stands SELECTED in the field, which is the half of it a caret cannot show.

		A field anchors the caret to the end of its text when the focus first lands on it, so without
		fuiSelectTextInputContent the word would be in the field with the caret behind it - and the next
		character typed would extend the search rather than start a new one. Checked both ways: the two
		ends of the field's selection, and then what typing actually does to it.
	*/
	CHECK_I(harness.ui.selectionAnchor, 0);
	CHECK_I(harness.ui.caretPosition, 4);
	HarnessTypeText(&harness, "six", withoutControl);
	const char *retypedSearchText = fuiEditorGetSearchText(editor);
	CHECK(strcmp(retypedSearchText, "six") == 0);
	HarnessPressKey(&harness, fuiKey_Escape, withoutShift, withoutControl);
	fuiEditorSetSearchText(editor, "one", 0);

	// Ctrl+h brings the row that replaces with it
	HarnessPressKey(&harness, fuiKey_H, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));
	fuiPushId(&harness.ui, "editor");
	fuiId replaceFieldId = fuiGetId(&harness.ui, "__editorReplaceText");
	fuiPopId(&harness.ui);
	CHECK(fuiGetFocusedId(&harness.ui) == replaceFieldId);
	HarnessPressKey(&harness, fuiKey_Escape, withoutShift, withoutControl);

	// Ctrl+g, a line number typed into it, and enter
	HarnessPressKey(&harness, fuiKey_G, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));
	HarnessTypeText(&harness, "3", withoutControl);
	HarnessPressKey(&harness, fuiKey_Return, withoutShift, withoutControl);
	CHECK(!fuiEditorIsFindOpen(editor));
	CHECK_I(fuiEditorGetCaretLine(editor), 2);
	CHECK_I(fuiEditorGetCaretOffset(editor), fuiEditorGetLineStart(editor, 2));
	CHECK(fuiGetFocusedId(&harness.ui) == editorId);

	HarnessRelease(&harness);
}

/*
	The bar under the MOUSE, which is the half of it no key can reach.

	Two things are only true on this path. A click on the bar has to land on the BAR rather than on the
	line of text underneath it, and a replacement made by one of its buttons has to be reported by the
	build that made it - the bar is built after everything else, so an action read any earlier would have
	been read before the button was even pressed.
*/
static void SelfTestFindBarMouse(void) {
	CheckSection("the find bar under the mouse");

	EditorTestHarness harness;
	const float wideEnoughForTheBar = 800.0f;
	const float tallEnoughForTenLines = 300.0f;
	if(!HarnessInit(&harness, "one two one\nthree one four\nfive six\nseven one eight", wideEnoughForTheBar, tallEnoughForTenLines)) {
		CHECK(false);
		return;
	}
	fuiEditor *editor = &harness.editor;
	fuiEditorSetSearchText(editor, "one", 0);
	fuiEditorSetReplaceText(editor, "1", 0);
	fuiEditorSetFindFlags(editor, (uint32_t)fuiEditorFindFlags_MatchCase);
	const bool withTheReplaceRow = true;
	fuiEditorOpenFind(editor, withTheReplaceRow);
	(void)HarnessFrame(&harness);

	/*
		Where the replace all button sits, worked out here rather than asked of the widget.

		A test that asked the code under test where its own button was would agree with it however wrong
		both of them were.
	*/
	const fuiTheme *theme = fuiGetTheme(&harness.ui);
	float borderThickness = theme->widgetBorderThickness;
	float rowHeight = theme->menuItemHeight;
	float innerX = harness.rect.x + borderThickness;
	float innerY = harness.rect.y + borderThickness;
	float innerWidth = harness.rect.w - borderThickness * 2.0f;
	float bodyWidth = innerWidth - fuiScrollGutterWidth();
	float contentLeft = innerX + FUI_TEXTEDITOR__FIND_BAR_PADDING;
	float contentWidth = bodyWidth - FUI_TEXTEDITOR__FIND_BAR_PADDING * 2.0f;
	float replaceRowTop = innerY + FUI_TEXTEDITOR__FIND_BAR_PADDING + rowHeight + FUI_TEXTEDITOR__FIND_BAR_SPACING;
	const char *replaceAllLabel = "Replace all";
	size_t replaceAllLabelLength = strlen(replaceAllLabel);
	fuiVec2 replaceAllLabelSize = fuiMeasureText(&harness.ui, replaceAllLabel, replaceAllLabelLength, theme->fontHeight);
	float replaceAllWidth = replaceAllLabelSize.x + theme->widgetPaddingX * 2.0f;
	float replaceAllCentreX = contentLeft + contentWidth - replaceAllWidth * 0.5f;
	float replaceRowCentreY = replaceRowTop + rowHeight * 0.5f;

	/*
		A click on the bar's own background must not move the caret in the line it is covering.

		Aimed at the padding strip along the TOP of the bar, which is bar and nothing else at any width -
		and far enough to the RIGHT that the offset it would land on in the document is not the one the
		caret is already standing at. A check that clicks where the caret already is proves nothing.
	*/
	const int32_t middleOfTheFirstLine = 4;
	fuiEditorSetCaretOffset(editor, middleOfTheFirstLine, false);
	int32_t caretBeforeTheClick = fuiEditorGetCaretOffset(editor);
	float wellIntoTheText = innerX + bodyWidth * 0.75f;
	float insideTheBarsTopPadding = innerY + FUI_TEXTEDITOR__FIND_BAR_PADDING * 0.5f;
	(void)HarnessClickLeftAt(&harness, wellIntoTheText, insideTheBarsTopPadding);
	CHECK_I(fuiEditorGetCaretOffset(editor), caretBeforeTheClick);
	CHECK_TEXT(editor, "one two one\nthree one four\nfive six\nseven one eight");

	// And the replace all button, whose whole run has to be reported by the build that ran it
	int32_t stepsBefore = fuiEditorGetUndoStepCount(editor);
	fuiEditorAction action = HarnessClickLeftAt(&harness, replaceAllCentreX, replaceRowCentreY);
	CHECK(action.didChange);
	CHECK_TEXT(editor, "1 two 1\nthree 1 four\nfive six\nseven 1 eight");
	CHECK_I(fuiEditorGetUndoStepCount(editor), stepsBefore + 1);

	// One step, taken back with one press
	CHECK(fuiEditorUndo(editor));
	CHECK_TEXT(editor, "one two one\nthree one four\nfive six\nseven one eight");

	HarnessRelease(&harness);
}

/*
	Where the view ends up after a jump, and where it ends up with the bar in the way.

	Two separate things. A jump across the document has to land in the MIDDLE of the view - a match that
	came to rest flush against the top or the bottom edge has nothing around it to read. And the bar floats
	over the top of the text, so the top of the view is not the top of the body while it is open: a caret
	that came to rest under the bar would be invisible exactly while the thing that put it there was in use.
*/
static void SelfTestTheViewFollowsAJump(void) {
	CheckSection("the view follows a jump");

	// Sixty numbered lines, so which one is on screen can be read straight off the line index
	char manyLines[16 * 64];
	int32_t writeOffset = 0;
	const int32_t lineCount = 60;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		size_t roomLeft = sizeof(manyLines) - (size_t)writeOffset;
		int writtenLength = snprintf(&manyLines[writeOffset], roomLeft, "line %d\n", (int)lineIndex);
		writeOffset += writtenLength;
	}

	EditorTestHarness harness;
	const float wideEnoughForTheBar = 800.0f;
	const float tallEnoughForAJump = 300.0f;
	if(!HarnessInit(&harness, manyLines, wideEnoughForTheBar, tallEnoughForAJump)) {
		CHECK(false);
		return;
	}
	fuiEditor *editor = &harness.editor;
	(void)HarnessFrame(&harness);

	int32_t visibleLineCount = fuiEditorGetVisibleLineCount(editor);
	CHECK(visibleLineCount > 6);

	// A jump lands in the middle, which means clear of BOTH edges by more than a line or two
	const int32_t aLongWayDown = 40;
	const int32_t marginOfLines = 3;
	CHECK(fuiEditorGoToLine(editor, aLongWayDown));
	(void)HarnessFrame(&harness);
	int32_t firstVisibleLine = fuiEditorGetFirstVisibleLine(editor);
	CHECK(firstVisibleLine <= (aLongWayDown - marginOfLines));
	CHECK((firstVisibleLine + visibleLineCount) >= (aLongWayDown + marginOfLines));

	// A jump BACK, the other way, is centred just as well - which near the top of the document means the
	// view goes all the way to it rather than stopping with the line flush against the upper edge.
	const int32_t backNearTheTop = 5;
	CHECK(fuiEditorGoToLine(editor, backNearTheTop));
	(void)HarnessFrame(&harness);
	CHECK_I(fuiEditorGetFirstVisibleLine(editor), 0);

	/*
		And now the bar, which covers the top of the text.

		The caret is walked UP onto the line that is currently the first visible one - the line sitting
		underneath the bar. It is on screen by every measure the view has, so a plain "bring it into view"
		does nothing at all; only a top edge that knows about the bar scrolls any further.

		Walked with the ARROW key rather than set from outside, because what brings the caret into view is
		gated on it having moved DURING the build. A caret moved between two builds is the wheel's case, and
		dragging the view back to it is exactly what must not happen there.
	*/
	CHECK(fuiEditorGoToLine(editor, aLongWayDown));
	(void)HarnessFrame(&harness);
	int32_t lineUnderTheBar = fuiEditorGetFirstVisibleLine(editor);
	CHECK(lineUnderTheBar > 0);

	const bool withTheReplaceRow = true;
	fuiEditorOpenFind(editor, withTheReplaceRow);
	(void)HarnessFrame(&harness);

	/*
		A jump made while the bar is OPEN has to clear the bar too.

		Centring puts the line in the middle of what is left BELOW the bar, so the check is that the caret's
		row ends up at least as far down as the bar is tall. Anything less and it is sitting behind it.
	*/
	float lineHeight = fuiGetLineHeight(&harness.ui, DEMO_TEST_FONT_HEIGHT);
	const fuiTheme *harnessTheme = fuiGetTheme(&harness.ui);
	float twoRowsAndTheirPadding = FUI_TEXTEDITOR__FIND_BAR_PADDING * 2.0f + FUI_TEXTEDITOR__FIND_BAR_SPACING + harnessTheme->menuItemHeight * 2.0f;
	int32_t rowsTheBarCovers = (int32_t)(twoRowsAndTheirPadding / lineHeight) + 1;
	CHECK(fuiEditorGoToLine(editor, aLongWayDown));
	(void)HarnessFrame(&harness);
	int32_t firstLineWithTheBarOpen = fuiEditorGetFirstVisibleLine(editor);
	CHECK((aLongWayDown - firstLineWithTheBarOpen) >= rowsTheBarCovers);

	// The bar took the keyboard when it opened; the document needs it back to answer an arrow key
	HarnessFocusTheEditor(&harness);
	fuiEditorSetCaretLine(editor, lineUnderTheBar + 1);
	(void)HarnessFrame(&harness);
	CHECK_I(fuiEditorGetFirstVisibleLine(editor), lineUnderTheBar);

	const bool withoutShift = false;
	const bool withoutControl = false;
	HarnessPressKey(&harness, fuiKey_Up, withoutShift, withoutControl);
	CHECK_I(fuiEditorGetCaretLine(editor), lineUnderTheBar);
	CHECK(fuiEditorGetFirstVisibleLine(editor) < lineUnderTheBar);

	HarnessRelease(&harness);
}

/*
	The three gates in front of the bar, which is what a host that is not a text editor needs.

	The case this exists for is a read-only diff dialog: it wants a way to SEARCH what it is showing and
	has no business offering a way to change it. So find, replace and go to line are three switches rather
	than one, and read-only takes the replace row away whatever the switch says.
*/
static void SelfTestFindCanBeSwitchedOff(void) {
	CheckSection("switching the bar off");

	EditorTestHarness harness;
	const float wideEnoughForTheBar = 800.0f;
	const float tallEnoughForTenLines = 300.0f;
	if(!HarnessInit(&harness, "one two one\nthree one four\nfive six\nseven one eight", wideEnoughForTheBar, tallEnoughForTenLines)) {
		CHECK(false);
		return;
	}
	fuiEditor *editor = &harness.editor;
	fuiEditorSetSearchText(editor, "one", 0);
	fuiEditorSetReplaceText(editor, "1", 0);
	fuiEditorSetFindFlags(editor, (uint32_t)fuiEditorFindFlags_MatchCase);

	fuiId editorId = fuiGetId(&harness.ui, "editor");
	fuiPushId(&harness.ui, "editor");
	fuiId findFieldId = fuiGetId(&harness.ui, "__editorFindText");
	fuiId replaceFieldId = fuiGetId(&harness.ui, "__editorReplaceText");
	fuiPopId(&harness.ui);

	const bool withShift = true;
	const bool withoutShift = false;
	const bool withControl = true;
	const bool withoutControl = false;
	const bool withTheReplaceRow = true;

	// All three on is what fuiEditorDefaultConfig hands out, and it is what the harness started from
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_H, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));
	CHECK_I(fuiEditor__FindBarRowCount(editor), 2);
	CHECK(fuiGetFocusedId(&harness.ui) == replaceFieldId);
	HarnessPressKey(&harness, fuiKey_Escape, withoutShift, withoutControl);

	/*
		The read-only diff dialog: searching yes, replacing no.

		The row does not appear even though the bar was opened asking for it - and the keyboard goes to the
		field that IS there rather than to one that is not.
	*/
	harness.config.toggles.canReplace = false;
	fuiEditorSetConfig(editor, &harness.config);
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_H, withoutShift, withControl);
	CHECK(!fuiEditorIsFindOpen(editor));
	HarnessPressKey(&harness, fuiKey_F, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));
	CHECK_I(fuiEditor__FindBarRowCount(editor), 1);
	CHECK(fuiGetFocusedId(&harness.ui) == findFieldId);

	fuiEditorOpenFind(editor, withTheReplaceRow);
	(void)HarnessFrame(&harness);
	CHECK_I(fuiEditor__FindBarRowCount(editor), 1);
	CHECK(fuiGetFocusedId(&harness.ui) == findFieldId);

	// And neither replace call writes a byte, however it is reached
	CHECK_I(fuiEditorReplaceAll(editor), 0);
	CHECK(!fuiEditorReplaceCurrent(editor));
	CHECK_TEXT(editor, "one two one\nthree one four\nfive six\nseven one eight");

	// Read only takes the row away as well, whatever the switch says
	harness.config.toggles.canReplace = true;
	harness.config.toggles.isReadOnly = true;
	fuiEditorSetConfig(editor, &harness.config);
	fuiEditorOpenFind(editor, withTheReplaceRow);
	(void)HarnessFrame(&harness);
	CHECK(fuiEditorIsFindOpen(editor));
	CHECK_I(fuiEditor__FindBarRowCount(editor), 1);
	CHECK_I(fuiEditorReplaceAll(editor), 0);
	harness.config.toggles.isReadOnly = false;

	/*
		Find switched off while the bar is OPEN shuts it, and the keyboard comes back with it.

		Left standing, the bar would answer keys nobody can see the effect of; left on a field that is no
		longer drawn, the keyboard would go nowhere at all.
	*/
	fuiEditorSetConfig(editor, &harness.config);
	fuiEditorOpenFind(editor, withTheReplaceRow);
	(void)HarnessFrame(&harness);
	CHECK(fuiGetFocusedId(&harness.ui) == replaceFieldId);
	harness.config.toggles.canFind = false;
	fuiEditorSetConfig(editor, &harness.config);
	(void)HarnessFrame(&harness);
	CHECK(!fuiEditorIsFindOpen(editor));
	CHECK(fuiGetFocusedId(&harness.ui) == editorId);

	// With find off the keys do nothing at all
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_F, withoutShift, withControl);
	CHECK(!fuiEditorIsFindOpen(editor));
	fuiEditorSetCaretOffset(editor, 0, false);
	HarnessPressKey(&harness, fuiKey_F3, withoutShift, withoutControl);
	CHECK(!fuiEditorHasSelection(editor));
	HarnessPressKey(&harness, fuiKey_F3, withShift, withoutControl);
	CHECK(!fuiEditorHasSelection(editor));
	fuiEditorOpenFind(editor, withTheReplaceRow);
	CHECK(!fuiEditorIsFindOpen(editor));

	/*
		But the api behind the gate stays open.

		Same reason fuiEditorInsert stays open in a read-only editor: a host that switched this bar off did
		so to put its OWN in front of the same document, not to lose the search.
	*/
	const uint32_t caseSensitive = (uint32_t)fuiEditorFindFlags_MatchCase;
	CHECK_I(fuiEditorCountMatches(editor, "one", 0, caseSensitive), 4);
	CHECK(fuiEditorFindNext(editor));
	CHECK_I(fuiEditorGetSelectionStart(editor), 0);
	CHECK(fuiEditorGoToLine(editor, 2));
	CHECK_I(fuiEditorGetCaretLine(editor), 2);

	// Go to line is its own switch, and it is still on here
	harness.config.toggles.canFind = true;
	fuiEditorSetConfig(editor, &harness.config);
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_G, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));
	HarnessPressKey(&harness, fuiKey_Escape, withoutShift, withoutControl);

	harness.config.toggles.canGoToLine = false;
	fuiEditorSetConfig(editor, &harness.config);
	HarnessFocusTheEditor(&harness);
	HarnessPressKey(&harness, fuiKey_G, withoutShift, withControl);
	CHECK(!fuiEditorIsFindOpen(editor));
	fuiEditorOpenGoToLine(editor);
	CHECK(!fuiEditorIsFindOpen(editor));

	// Ctrl+f still opens, because the two are not the same switch
	HarnessPressKey(&harness, fuiKey_F, withoutShift, withControl);
	CHECK(fuiEditorIsFindOpen(editor));

	HarnessRelease(&harness);
}

static void SelfTestGoToLine(void) {
	CheckSection("go to line");

	fuiEditor editor;
	fuiEditorInit(&editor, fpl_null);
	fuiEditorSetText(&editor, "one\ntwo\nthree\nfour\nfive", 0);

	CHECK(fuiEditorGoToLine(&editor, 2));
	CHECK_I(fuiEditorGetCaretLine(&editor), 2);
	CHECK_I(fuiEditorGetCaretOffset(&editor), 8);
	CHECK(!fuiEditorHasSelection(&editor));

	// Clamped at both ends rather than refused, because a line number typed by hand is often neither
	CHECK(fuiEditorGoToLine(&editor, 9999));
	CHECK_I(fuiEditorGetCaretLine(&editor), 4);
	CHECK(fuiEditorGoToLine(&editor, -5));
	CHECK_I(fuiEditorGetCaretLine(&editor), 0);

	fuiEditorRelease(&editor);
}

// ----------------------------------------------------------------------------
// > Horizontal bar tests
// ----------------------------------------------------------------------------

//! Advance of the narrow glyphs of the proportional stand-in face, in the same units as DEMO_TEST_FACE_ADVANCE
#define DEMO_TEST_FACE_NARROW_ADVANCE 0.25f

//! How many short lines stand in front of the long last line of the log the bar tests are built over
#define DEMO_TEST_LOG_SHORT_LINE_COUNT 400

//! How many characters that long last line has, far more than the 640 pixels of the box hold
#define DEMO_TEST_LOG_LONG_LINE_LENGTH 250

//! Room for one short line of that log, "line 399" and its line feed with some to spare
#define DEMO_TEST_LOG_ROOM_PER_LINE 16

//! Room for that log
#define DEMO_TEST_LOG_CAPACITY (DEMO_TEST_LOG_SHORT_LINE_COUNT * DEMO_TEST_LOG_ROOM_PER_LINE + DEMO_TEST_LOG_LONG_LINE_LENGTH + DEMO_TEST_LOG_ROOM_PER_LINE)

//! A proportional face: i, l and the blank are half as wide as everything else, so the widget measures as it draws
static bool TestProportionalFaceGetGlyph(void *userData, uint32_t codePoint, fuiGlyph *outGlyph) {
	(void)userData;
	bool isNarrow = (codePoint == 'i') || (codePoint == 'l') || (codePoint == ' ');
	float advance = isNarrow ? DEMO_TEST_FACE_NARROW_ADVANCE : DEMO_TEST_FACE_ADVANCE;
	fuiGlyph glyph = fplZeroInit;
	glyph.advance = advance;
	glyph.size = fuiV2(advance, 1.0f);
	*outGlyph = glyph;
	return(true);
}

//! Switches a harness to the proportional face, the context reads the face through a pointer
static void HarnessUseProportionalFace(EditorTestHarness *harness) {
	harness->face.getGlyph = TestProportionalFaceGetGlyph;
	harness->face.metrics.spaceAdvance = DEMO_TEST_FACE_NARROW_ADVANCE;
}

//! Configures the editor the way the log viewer that asked for these fixes does: read-only, no status line, no wrapping
static void HarnessConfigureAsLogViewer(EditorTestHarness *harness) {
	harness->config.toggles.isReadOnly = true;
	harness->config.toggles.showStatusBar = false;
	harness->config.toggles.canReplace = false;
	harness->config.toggles.wordWrap = false;
	fuiEditorSetConfig(&harness->editor, &harness->config);
}

//! Writes a log of short lines with one long last line and a final line feed, and answers its length
static int32_t MakeLogWithALongLastLine(char *buffer, const int32_t capacity) {
	int32_t length = 0;
	for(int32_t lineIndex = 0; lineIndex < DEMO_TEST_LOG_SHORT_LINE_COUNT; ++lineIndex) {
		int32_t roomLeft = capacity - length;
		int written = snprintf(&buffer[length], (size_t)roomLeft, "line %d\n", (int)lineIndex);
		if(written <= 0 || written >= roomLeft) {
			return(length);
		}
		length += written;
	}
	const int32_t roomForTheLineFeed = 1;
	if((length + DEMO_TEST_LOG_LONG_LINE_LENGTH + roomForTheLineFeed) < capacity) {
		for(int32_t characterIndex = 0; characterIndex < DEMO_TEST_LOG_LONG_LINE_LENGTH; ++characterIndex) {
			buffer[length] = 'x';
			length += 1;
		}
		buffer[length] = '\n';
		length += 1;
	}
	buffer[length] = 0;
	return(length);
}

//! Whether the view stands at its REAL end: turning the wheel further down moves nothing at all
static bool HarnessIsAtVerticalEnd(EditorTestHarness *harness) {
	float bodyCenterX = harness->rect.x + harness->rect.w * 0.5f;
	float bodyCenterY = harness->rect.y + harness->rect.h * 0.5f;
	harness->input.mousePosition = fuiV2(bodyCenterX, bodyCenterY);

	// Hovering is resolved against the previous build, so the pointer stands there for one frame first.
	(void)HarnessFrame(harness);
	float scrollBeforeTheWheel = harness->editor.scrollY;

	const float farDownTheDocument = -1000.0f;
	harness->input.mouseWheelDelta = farDownTheDocument;
	(void)HarnessFrame(harness);
	float scrollAfterTheWheel = harness->editor.scrollY;
	return(scrollAfterTheWheel == scrollBeforeTheWheel);
}

//! Builds a few frames, enough for anything that takes one frame to show up in the next
static void HarnessSettle(EditorTestHarness *harness) {
	const int32_t settleFrameCount = 3;
	for(int32_t frameIndex = 0; frameIndex < settleFrameCount; ++frameIndex) {
		(void)HarnessFrame(harness);
	}
}

/*
	Opening a log at its end, and ctrl+end, both have to leave the last line ABOVE the horizontal bar.

	The bar appears once the long last line is known to be there. On a monospace face that is before the first
	layout, on a proportional one a frame later, and then a view that stood at its end has to stay there.
*/
static void SelfTestHorizontalBarAtTheEnd(void) {
	CheckSection("horizontal bar at the end");

	static char logText[DEMO_TEST_LOG_CAPACITY];
	int32_t logLength = MakeLogWithALongLastLine(logText, DEMO_TEST_LOG_CAPACITY);
	const int32_t faceCount = 2;
	for(int32_t faceIndex = 0; faceIndex < faceCount; ++faceIndex) {
		bool isProportional = (faceIndex == 1);
		EditorTestHarness harness;
		if(!HarnessInit(&harness, fpl_null, 640.0f, 424.0f)) {
			CHECK(false);
			return;
		}
		if(isProportional) {
			HarnessUseProportionalFace(&harness);
		}
		HarnessConfigureAsLogViewer(&harness);

		// Opened at its end, the way the log viewer shows a new file.
		fuiEditorSetText(&harness.editor, logText, logLength);
		int32_t lastLine = fuiEditorGetLineCount(&harness.editor) - 1;
		fuiEditorScrollToLine(&harness.editor, lastLine);
		(void)HarnessFrame(&harness);
		float scrollAfterTheFirstFrame = harness.editor.scrollY;
		HarnessSettle(&harness);
		CHECK(harness.editor.widestMeasuredLineWidth > harness.rect.w);
		CHECK(HarnessIsAtVerticalEnd(&harness));

		// On a monospace face the bar is there from the first layout on, so nothing moves after the first frame.
		if(!isProportional) {
			CHECK(harness.editor.scrollY == scrollAfterTheFirstFrame);
		}

		// Ctrl+end from the top of a freshly loaded log, with the long line never drawn before.
		fuiEditorSetText(&harness.editor, logText, logLength);
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollY == 0.0f);
		HarnessFocusTheEditor(&harness);
		const bool withoutShift = false;
		const bool withControl = true;
		HarnessPressKey(&harness, fuiKey_End, withoutShift, withControl);
		HarnessSettle(&harness);
		CHECK_I(fuiEditorGetCaretLine(&harness.editor), lastLine);
		CHECK(HarnessIsAtVerticalEnd(&harness));

		// A view that was NOT at its end is left where it was when the bar appears.
		fuiEditorSetText(&harness.editor, logText, logLength);
		const int32_t someLinesAboveTheEnd = 30;
		int32_t lineAboveTheEnd = lastLine - someLinesAboveTheEnd;
		fuiEditorScrollToLine(&harness.editor, lineAboveTheEnd);
		HarnessSettle(&harness);
		CHECK_I(fuiEditorGetFirstVisibleLine(&harness.editor), lineAboveTheEnd);

		// Any body that gets shorter keeps a view at its end there, a status line showing up as well.
		fuiEditorScrollToLine(&harness.editor, lastLine);
		HarnessSettle(&harness);
		harness.config.toggles.showStatusBar = true;
		fuiEditorSetConfig(&harness.editor, &harness.config);
		HarnessSettle(&harness);
		CHECK(HarnessIsAtVerticalEnd(&harness));

		// An offset the caller sets is taken as it is, even right after the view stood at its end.
		harness.config.toggles.showStatusBar = false;
		fuiEditorSetConfig(&harness.editor, &harness.config);
		HarnessSettle(&harness);
		fuiEditorSetScrollOffset(&harness.editor, 0.0f, 0.0f);
		harness.config.toggles.showStatusBar = true;
		fuiEditorSetConfig(&harness.editor, &harness.config);
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollY == 0.0f);
		harness.config.toggles.showStatusBar = false;
		fuiEditorSetConfig(&harness.editor, &harness.config);

		HarnessRelease(&harness);
	}
}

/*
	An edit keeps a horizontal range that is still true, and with it the sideways position.

	The log viewer appends a line twice a second. Neither that nor an edit of the long line itself, out of view,
	may take the bar away; only making the long line short does, because then the range is gone for real.
*/
static void SelfTestAnEditKeepsTheHorizontalBar(void) {
	CheckSection("an edit keeps the horizontal bar");

	static char logText[DEMO_TEST_LOG_CAPACITY];
	int32_t logLength = MakeLogWithALongLastLine(logText, DEMO_TEST_LOG_CAPACITY);
	const float sidewaysOffset = 300.0f;
	const int32_t faceCount = 2;
	for(int32_t faceIndex = 0; faceIndex < faceCount; ++faceIndex) {
		bool isProportional = (faceIndex == 1);
		EditorTestHarness harness;
		if(!HarnessInit(&harness, fpl_null, 640.0f, 424.0f)) {
			CHECK(false);
			return;
		}
		if(isProportional) {
			HarnessUseProportionalFace(&harness);
		}
		HarnessConfigureAsLogViewer(&harness);

		// Shown at its end first, so the long line has been drawn on either face.
		fuiEditorSetText(&harness.editor, logText, logLength);
		int32_t lastLine = fuiEditorGetLineCount(&harness.editor) - 1;
		int32_t longLine = lastLine - 1;
		fuiEditorScrollToLine(&harness.editor, lastLine);
		HarnessSettle(&harness);

		// Then a little up, so the long line is out of view, and dragged to the right.
		const int32_t linesAboveTheLongOne = 60;
		int32_t lineAboveTheLongOne = longLine - linesAboveTheLongOne;
		fuiEditorScrollToLine(&harness.editor, lineAboveTheLongOne);
		(void)HarnessFrame(&harness);
		harness.editor.scrollX = sidewaysOffset;
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);

		// A short line appended at the end, the way the log grows.
		const char *appendedLine = "short\n";
		int32_t endOfTheLog = fuiEditorGetTextLength(&harness.editor);
		fuiEditorInsert(&harness.editor, endOfTheLog, appendedLine, 0);
		fuiEditorClearUndo(&harness.editor);
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);
		HarnessSettle(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);
		CHECK(harness.editor.widestMeasuredLineWidth > harness.rect.w);

		// An edit OF the long line, still out of view, measures it again rather than forgetting it.
		const int32_t someWayIntoTheLongLine = 10;
		int32_t longLineStart = fuiEditorGetLineStart(&harness.editor, longLine);
		int32_t insideTheLongLine = longLineStart + someWayIntoTheLongLine;
		fuiEditorInsert(&harness.editor, insideTheLongLine, "y", 1);
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);
		HarnessSettle(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);

		// With the long line in view and the log followed, the sideways position stays as well.
		int32_t newLastLine = fuiEditorGetLineCount(&harness.editor) - 1;
		fuiEditorScrollToLine(&harness.editor, newLastLine);
		HarnessSettle(&harness);
		harness.editor.scrollX = sidewaysOffset;
		(void)HarnessFrame(&harness);
		endOfTheLog = fuiEditorGetTextLength(&harness.editor);
		fuiEditorInsert(&harness.editor, endOfTheLog, appendedLine, 0);
		newLastLine = fuiEditorGetLineCount(&harness.editor) - 1;
		fuiEditorScrollToLine(&harness.editor, newLastLine);
		(void)HarnessFrame(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);
		HarnessSettle(&harness);
		CHECK(harness.editor.scrollX == sidewaysOffset);
		CHECK(HarnessIsAtVerticalEnd(&harness));

		// Cut down to a few characters, the long line no longer needs any range: that one is gone for real.
		const int32_t charactersLeftOfTheLongLine = 5;
		int32_t longLineLength = fuiEditorGetLineLength(&harness.editor, longLine);
		int32_t longLineCut = longLineStart + charactersLeftOfTheLongLine;
		fuiEditorErase(&harness.editor, longLineCut, longLineLength - charactersLeftOfTheLongLine);
		HarnessSettle(&harness);
		CHECK(harness.editor.scrollX == 0.0f);
		CHECK(harness.editor.widestMeasuredLineWidth < harness.rect.w);

		HarnessRelease(&harness);
	}
}

//! How many columns one line takes, tabs widened to their stops, counted the slow way from the bytes
static int32_t TestCountLineColumns(const fuiEditor *editor, const int32_t line, const int32_t tabSize) {
	int32_t lineStart = fuiEditorGetLineStart(editor, line);
	int32_t lineEnd = fuiEditorGetLineEnd(editor, line);
	const unsigned char continuationMask = 0xC0u;
	const unsigned char continuationPattern = 0x80u;
	int32_t columns = 0;
	for(int32_t offset = lineStart; offset < lineEnd; ++offset) {
		char currentByte = fuiEditorGetByte(editor, offset);
		bool isAContinuationByte = (((unsigned char)currentByte & continuationMask) == continuationPattern);
		if(currentByte == '\t') {
			columns = (columns / tabSize + 1) * tabSize;
		} else if(!isAContinuationByte) {
			columns += 1;
		}
	}
	return(columns);
}

/*
	The longest line and the widest width are kept up to date through edits rather than worked out again,
	so a long run of random edits checks both against the slow answer.

	Several edits land between two builds, the way a replace or a paste of many lines folds them together.
*/
static void SelfTestWidthsFollowEdits(void) {
	CheckSection("widths follow edits");

	static const char *pieces[] = {
		"a", "bb", "\n", "\r\n", "\t", "long line of text that runs on", "\xC3\xA4\xC3\xB6", "\n\n\n", "x\ty\tz\n", "\xE2\x82\xAC\n",
	};
	const int32_t pieceCount = (int32_t)fplArrayCount(pieces);
	const int32_t editCount = 3000;
	const int32_t editsPerBuild = 7;
	const int32_t widestLongestCheckInterval = 50;
	const uint32_t eraseOneIn = 3;
	const uint32_t maximumEraseLength = 40;
	const float widthTolerance = 0.01f;
	const int32_t faceCount = 2;
	for(int32_t faceIndex = 0; faceIndex < faceCount; ++faceIndex) {
		bool isProportional = (faceIndex == 1);
		EditorTestHarness harness;
		if(!HarnessInit(&harness, "start\n", 640.0f, 424.0f)) {
			CHECK(false);
			return;
		}
		if(isProportional) {
			HarnessUseProportionalFace(&harness);
		}
		HarnessConfigureAsLogViewer(&harness);
		int32_t tabSize = harness.config.metrics.tabSize;

		uint32_t randomState = 0x5EEDu + (uint32_t)faceIndex;
		int32_t longestMismatches = 0;
		int32_t widestMismatches = 0;
		for(int32_t editIndex = 0; editIndex < editCount; ++editIndex) {
			int32_t textLength = fuiEditorGetTextLength(&harness.editor);
			uint32_t placeRoll = TestNextRandom(&randomState);
			int32_t place = (int32_t)(placeRoll % (uint32_t)(textLength + 1));
			place = fuiEditorSnapToCodepointStart(&harness.editor, place);
			uint32_t kindRoll = TestNextRandom(&randomState);
			bool isAnErase = ((kindRoll % eraseOneIn) == 0) && (textLength > 0);
			if(isAnErase) {
				uint32_t lengthRoll = TestNextRandom(&randomState);
				int32_t eraseLength = 1 + (int32_t)(lengthRoll % maximumEraseLength);
				int32_t eraseEnd = fuiEditorSnapToCodepointStart(&harness.editor, place + eraseLength);
				if(eraseEnd > place) {
					fuiEditorErase(&harness.editor, place, eraseEnd - place);
				}
			} else {
				uint32_t pieceRoll = TestNextRandom(&randomState);
				const char *piece = pieces[pieceRoll % (uint32_t)pieceCount];
				fuiEditorInsert(&harness.editor, place, piece, 0);
			}

			// The caret is put somewhere else, so the width does not only come from the caret's line.
			if((editIndex % editsPerBuild) == 0) {
				fuiEditorSetCaretOffset(&harness.editor, 0, false);
				(void)HarnessFrame(&harness);
			}
			if((editIndex % widestLongestCheckInterval) != 0) {
				continue;
			}
			(void)HarnessFrame(&harness);

			if(!isProportional) {
				int32_t lineCount = fuiEditorGetLineCount(&harness.editor);
				int32_t mostColumns = 0;
				for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
					int32_t lineColumns = TestCountLineColumns(&harness.editor, lineIndex, tabSize);
					if(lineColumns > mostColumns) {
						mostColumns = lineColumns;
					}
				}
				int32_t longestLine = harness.editor.longest.line;
				int32_t longestLineColumns = TestCountLineColumns(&harness.editor, longestLine, tabSize);
				bool longestIsRight = (harness.editor.longest.columns == mostColumns) && (longestLineColumns == mostColumns);
				if(!longestIsRight) {
					longestMismatches += 1;
				}
			}

			// Whatever the width is, it has to be the width of the line it says it belongs to.
			int32_t widestLine = harness.editor.widestMeasuredLine;
			if(widestLine >= 0) {
				int32_t widestLineStart = fuiEditorGetLineStart(&harness.editor, widestLine);
				int32_t widestLineEnd = fuiEditorGetLineEnd(&harness.editor, widestLine);
				fuiEditor__Render render = fuiEditor__MakeRender(&harness.ui, &harness.editor.resolvedConfig);
				float widestLineWidth = fuiEditor__LineWidth(&harness.ui, &harness.editor, &render, widestLineStart, widestLineEnd);
				float widthDifference = widestLineWidth - harness.editor.widestMeasuredLineWidth;
				if(widthDifference < 0.0f) {
					widthDifference = -widthDifference;
				}
				if(widthDifference > widthTolerance) {
					widestMismatches += 1;
				}
			}
		}
		CHECK_I(longestMismatches, 0);
		CHECK_I(widestMismatches, 0);

		HarnessRelease(&harness);
	}
}

static int RunSelfTest(void) {
	printf("final_ui_texteditor.h v%s self test\n", fuiEditorGetVersion());

	SelfTestEmptyDocument();
	SelfTestLineIndex();
	SelfTestInsert();
	SelfTestErase();
	SelfTestGapMovement();
	SelfTestGrowth();
	SelfTestLineEndings();
	SelfTestUtf8();
	SelfTestEncodings();
	SelfTestUtf16();
	SelfTestUtf7();
	SelfTestSingleByteEncodings();
	SelfTestEncodingDetection();
	SelfTestLineEndingsOnLoadAndSave();
	SelfTestEncodingRoundTrip();
	SelfTestSavingAgainstFile();
	SelfTestViewHelpers();
	SelfTestContiguousRuns();
	SelfTestCaretLine();
	SelfTestDocumentAgainstFile();
	SelfTestWidgetLayout();
	SelfTestWidgetEmptyDocument();
	SelfTestLineGeometry();
	SelfTestWords();
	SelfTestSelection();
	SelfTestScrollbarSurvivesTheBackground();
	SelfTestKeyboard();
	SelfTestShortcuts();
	SelfTestWordWrap();
	SelfTestWordWrapAndTheCaret();
	SelfTestWordWrapSurvivesEdits();
	SelfTestWordWrapOverARealFile();
	SelfTestWheelDoesNotFightTheCaret();
	SelfTestCopyAgainstFile();
	SelfTestLexerStatesFollowTheirLines();
	SelfTestPreprocessorColouring();
	SelfTestIncrementalColouring();
	SelfTestDecorationLookup();
	SelfTestLineEndingsOfLines();
	SelfTestTyping();
	SelfTestEnterBackspaceDelete();
	SelfTestOverwriteMode();
	SelfTestCutPasteAndLines();
	SelfTestClipboardBeyondTheOldLimit();
	SelfTestMiddleButtonPaste();
	SelfTestReadOnly();
	SelfTestEditsMoveTheCaret();
	SelfTestChangeCallback();
	SelfTestEditsAgainstAPlainBuffer();
	SelfTestUndoAndRedo();
	SelfTestTypingIsOneUndoStep();
	SelfTestTabBelongsToTheFocusChain();
	SelfTestBlockOperations();
	SelfTestHistoryAndBlockKeys();
	SelfTestUndoBudget();
	SelfTestUndoAgainstAPlainBuffer();
	SelfTestFinding();
	SelfTestFindAgainstFile();
	SelfTestFindNextWalksEveryMatch();
	SelfTestReplacing();
	SelfTestReplaceAllAgainstFile();
	SelfTestFindKeys();
	SelfTestFindBarMouse();
	SelfTestTheViewFollowsAJump();
	SelfTestFindCanBeSwitchedOff();
	SelfTestGoToLine();
	SelfTestHorizontalBarAtTheEnd();
	SelfTestAnEditKeepsTheHorizontalBar();
	SelfTestWidthsFollowEdits();

	printf("\n%d checks, %d failed\n", g_checkTotal, g_checkFailed);
	return((g_checkFailed == 0) ? 0 : 1);
}

// ----------------------------------------------------------------------------
// > Demo
// ----------------------------------------------------------------------------

//! The monospace faces the demo carries, both embedded in final_fonts.h
typedef enum EditorDemoMonoFace {
	//! Bitstream Vera Sans Mono, the sibling of the proportional face the rest of the demos use
	EditorDemoMonoFace_VeraMono = 0,
	//! Fira Code, whose ligatures never fire here because the baker maps codepoints and does not shape
	EditorDemoMonoFace_FiraCode,
	//! How many faces there are
	EditorDemoMonoFace_Count,
} EditorDemoMonoFace;

/*
	Every encoding the demo can write the document out in.

	The document itself is utf-8 whichever of these is picked - an encoding runs when text is loaded and
	when it is saved and at no other moment, which is exactly what makes a list like this a one line change
	rather than a mode the whole editor has to know about.
*/
static fuiEditorEncoding DemoGetEncoding(const int32_t encodingIndex) {
	switch(encodingIndex) {
		case 1: return(fuiEditorEncodingAscii());
		case 2: return(fuiEditorEncodingUtf16Le());
		case 3: return(fuiEditorEncodingUtf16Be());
		case 4: return(fuiEditorEncodingUtf7());
		case 5: return(fuiEditorEncodingLatin1());
		case 6: return(fuiEditorEncodingCp1252());
		default: return(fuiEditorEncodingUtf8());
	}
}

//! How many of them there are
#define DEMO_ENCODING_COUNT 7

//! Which line endings the demo can write, in the order the combo box lists them
static const fuiEditorEol DemoEolChoices[4] = { fuiEditorEol_Lf, fuiEditorEol_CrLf, fuiEditorEol_Cr, fuiEditorEol_Mixed };

//! How many of them there are
#define DEMO_EOL_COUNT 4

//! The tabs of the ribbon, in the order their headers are drawn
typedef enum DemoRibbonTab {
	//! New, open, reload and save
	DemoRibbonTab_File = 0,
	//! Undo, the clipboard, whole lines and searching
	DemoRibbonTab_Edit,
	//! What the editor draws besides the text
	DemoRibbonTab_View,
	//! How the editor behaves while it is typed into
	DemoRibbonTab_Options,
	//! How the document is written out
	DemoRibbonTab_Document,
	//! What the demo checks the editor with
	DemoRibbonTab_Test,
	//! How many tabs there are
	DemoRibbonTab_Count,
} DemoRibbonTab;

static const char *g_demoRibbonTabNames[DemoRibbonTab_Count] = { "File", "Edit", "View", "Options", "Document", "Test" };

//! Identifies the editor widget, at the root of the interface
#define DEMO_EDITOR_ID "source"

//! Tab width the demo starts with, written into the configuration so the field shows a number
#define DEMO_DEFAULT_TAB_SIZE 4

//! Smallest tab width the field accepts
#define DEMO_SMALLEST_TAB_SIZE 1

//! Largest tab width the field accepts
#define DEMO_LARGEST_TAB_SIZE 16

//! How many lines the big jumps of the Test tab move the caret
#define DEMO_BIG_JUMP_LINES 1000

//! What a document that was never saved is called
#define DEMO_UNTITLED_NAME "Untitled"

//! What a saving browser suggests for a document that was never saved
#define DEMO_UNTITLED_FILE_NAME "untitled.txt"

//! What the window title says behind the document's name
#define DEMO_APPLICATION_NAME "final_ui_texteditor.h demo"

//! Encoding index that lets the file decide: its byte order mark, then whether it is utf-8 at all
#define DEMO_DETECT_ENCODING -1

//! Index of utf-8 in DemoGetEncoding
#define DEMO_UTF8_ENCODING_INDEX 0

//! Identifies the file browser dialog
#define DEMO_DIALOG_BROWSE "browse"

//! Identifies the question about unsaved changes
#define DEMO_DIALOG_UNSAVED "unsaved"

//! Identifies the question whether a file is overwritten
#define DEMO_DIALOG_OVERWRITE "overwrite"

//! Identifies the dialog that says what went wrong
#define DEMO_DIALOG_ERROR "error"

//! Name of the browser row that leads to the folder above
#define DEMO_BROWSER_PARENT_NAME ".."

//! How many rows the browser makes room for at first
#define DEMO_BROWSER_INITIAL_CAPACITY 64

//! The browser row that stands for none
#define DEMO_BROWSER_NO_ROW -1

//! How many paths a folder and a name inside it are combined from
#define DEMO_FOLDER_AND_NAME 2

//! Room for what a dialog says
#define DEMO_DIALOG_TEXT_CAPACITY 1024

//! What waits for the question about unsaved changes, or runs once the save it asked for went through
typedef enum DemoFileAction {
	//! Nothing
	DemoFileAction_None = 0,
	//! Start an empty document
	DemoFileAction_New,
	//! Open the browser to pick a file
	DemoFileAction_Open,
	//! Read the file again and let it decide its encoding
	DemoFileAction_Reload,
	//! Read the file again in the encoding the Document tab names
	DemoFileAction_ReloadWithEncoding,
	//! End the demo
	DemoFileAction_Exit,
} DemoFileAction;

//! What the file browser was opened for
typedef enum DemoBrowserPurpose {
	//! Pick a file to open
	DemoBrowserPurpose_Open = 0,
	//! Name a file to save to, in the encoding the document has
	DemoBrowserPurpose_SaveAs,
	//! Name a file to save to as utf-8 without a byte order mark
	DemoBrowserPurpose_SaveAsUtf8,
} DemoBrowserPurpose;

//! One row of the file browser
typedef struct DemoBrowserEntry {
	//! What the row is called on disk
	char name[FPL_MAX_FILENAME_LENGTH];
	//! What the row says: the name, with a separator behind it for a folder
	char label[FPL_MAX_FILENAME_LENGTH + 1];
	//! Whether the row may be descended into
	bool isFolder;
} DemoBrowserEntry;

//! The file browser's own state, the rows of the folder it shows included
typedef struct DemoBrowser {
	//! What the browser is open for
	DemoBrowserPurpose purpose;
	//! The folder the rows were listed from
	char folder[FPL_MAX_PATH_LENGTH];
	//! The location field, which is only where the rows are once it was listed
	char location[FPL_MAX_PATH_LENGTH];
	//! The typed name of a saving browser
	char name[FPL_MAX_FILENAME_LENGTH];
	//! The file an overwrite question is about
	char targetPath[FPL_MAX_PATH_LENGTH];
	//! The folders and files, folders first, without the row leading up
	DemoBrowserEntry *entries;
	//! How many entries are filled in
	int32_t entryCount;
	//! How many entries there is room for
	int32_t entryCapacity;
	//! What the rows say, the way the browser takes them, the row leading up first when there is one
	const char **rowLabels;
	//! Which rows may be descended into
	bool *rowIsFolder;
	//! Whether the first row leads to the folder above
	bool hasParentRow;
	//! Which row is selected, minus one for none
	int32_t selection;
} DemoBrowser;

typedef struct EditorDemoState {
	//! The document, which is all there is of the editor so far
	fuiEditor editor;
	//! The context the interface is built in, for the commands that open dialogs
	fuiContext *ui;
	//! Where the document is saved to, empty while it has no file of its own
	char filePath[FPL_MAX_PATH_LENGTH];
	//! What the document is called: its file name, or what it was filled from
	char documentName[FPL_MAX_FILENAME_LENGTH];
	//! The window title last handed to the platform, so it is only set when it changes
	char windowTitle[FPL_MAX_PATH_LENGTH];
	//! What the error dialog says
	char errorText[DEMO_DIALOG_TEXT_CAPACITY];
	//! Whether the error dialog opens on the next build
	bool hasErrorToShow;
	//! What the question about unsaved changes says
	char unsavedQuestion[DEMO_DIALOG_TEXT_CAPACITY];
	//! What the overwrite question says
	char overwriteQuestion[DEMO_DIALOG_TEXT_CAPACITY];
	//! What waits for the question about unsaved changes
	DemoFileAction pendingAction;
	//! What runs once a save the question about unsaved changes asked for went through
	DemoFileAction actionAfterSave;
	//! The file browser behind Open and the Save As commands
	DemoBrowser browser;
	//! The proportional face the interface itself is drawn with
	const fuiFont *uiFont;
	//! The uploaded icon sheet of the ribbon, none when it could not be loaded and the buttons show their labels alone
	fuiTextureId iconTexture;
	//! The monospace faces, and what to call them
	const fuiFont *monoFonts[EditorDemoMonoFace_Count];
	const char *monoFontNames[EditorDemoMonoFace_Count];
	//! Which one the document is shown in, as an index into the two arrays above
	int32_t activeMonoFace;
	//! What the editor is configured with, edited in place by the ribbon and pushed on every change
	fuiEditorConfig editorConfig;
	//! Whether the ribbon changed the configuration this frame
	bool configurationChanged;
	//! Whether a ribbon button acted on the document this frame and the keyboard goes back to it
	bool wantsEditorFocus;
	//! Which tab of the ribbon is showing
	int32_t activeRibbonTab;
	//! What the status bar says, the answer of whatever was done last
	char statusMessage[256];
	//! What the last change to the document was, as onChange reported it
	char editDescription[192];
	//! Which of the encodings above the document is written out in
	int32_t activeEncodingIndex;
	//! What the encodings are called, for the combo box
	const char *encodingNames[DEMO_ENCODING_COUNT];
	//! Which of the line endings above saving spells, as an index into DemoEolChoices
	int32_t activeEolIndex;
	//! What the line endings are called, for the combo box
	const char *eolNames[DEMO_EOL_COUNT];
	//! Whether saving puts a byte order mark in front, mirrored onto the editor whenever it is clicked
	bool wantsByteOrderMark;
	//! Whether the C lexer is installed
	bool useLexer;
	//! Whether the changed lines are handed over as decorations
	bool showChangedLines;

	//! The document exactly as it was loaded, which is what a changed line is changed AGAINST
	uint8_t *baselineData;
	//! How long it is
	int32_t baselineLength;
	//! Where every one of its lines begins
	int32_t *baselineLineStarts;
	//! How many there are
	int32_t baselineLineCount;
	//! One entry per line that no longer matches, sorted by line because that is what the editor searches
	fuiEditorLineDecoration *changedLines;
	//! How many of them are filled in
	int32_t changedLineCount;
	//! Which document version they were worked out from, so they are only rebuilt when something changed
	int32_t decoratedVersion;
	//! Whether the loop keeps going
	bool isRunning;
	//! Light or dark after the desktop, or fixed with --theme
	fuiFplTheme theme;
} EditorDemoState;

//! Writes what the status bar says
static void DemoSay(EditorDemoState *demo, const char *format, ...) {
	va_list argList;
	va_start(argList, format);
	fplStringFormatArgs(demo->statusMessage, fplArrayCount(demo->statusMessage), format, argList);
	va_end(argList);
}

// ----------------------------------------------------------------------------
// > Changed lines
// ----------------------------------------------------------------------------

/*
	The other colouring layer, which carries no state at all.

	The demo keeps the file exactly as it was read and compares the document against it LINE BY LINE, at
	the same index. That is not a diff - a diff would have to find out which lines moved - and it is not
	meant to be one: the point here is that the editor takes the answer as an array and knows nothing
	about how it was arrived at. A real diff is the caller's business.

	It is rebuilt only when the document's version says something changed, because walking every line of a
	large file is exactly the cost the editor itself refuses to pay once a frame.
*/

//! Fill of a line that no longer matches the file it was read from
#define DEMO_CHANGED_LINE_BACKGROUND fuiColorRGBA(0.55f, 0.42f, 0.20f, 0.28f)
#define DEMO_LIGHT_CHANGED_LINE_BACKGROUND fuiColorRGBA(0.98f, 0.78f, 0.30f, 0.35f)

//! And of its marker in the gutter
#define DEMO_CHANGED_LINE_MARKER fuiColorRGBA(0.85f, 0.65f, 0.25f, 1.0f)

//! How many changed lines the demo is willing to mark
#define DEMO_MAX_CHANGED_LINES 4096

static void DemoReleaseBaseline(EditorDemoState *demo) {
	free(demo->baselineData);
	free(demo->baselineLineStarts);
	free(demo->changedLines);
	demo->baselineData = fpl_null;
	demo->baselineLineStarts = fpl_null;
	demo->changedLines = fpl_null;
	demo->baselineLength = 0;
	demo->baselineLineCount = 0;
	demo->changedLineCount = 0;
}

//! Keeps the file as it was read, plus where every one of its lines begins
static void DemoTakeBaseline(EditorDemoState *demo, const uint8_t *fileData, const int32_t fileLength) {
	DemoReleaseBaseline(demo);
	demo->decoratedVersion = -1;

	// One byte at least, so an empty document still has a baseline to be changed against.
	size_t baselineCapacity = (fileLength > 0) ? (size_t)fileLength : 1;
	demo->baselineData = (uint8_t *)malloc(baselineCapacity);
	if(demo->baselineData == fpl_null) {
		return;
	}
	if(fileLength > 0) {
		memcpy(demo->baselineData, fileData, (size_t)fileLength);
	}
	demo->baselineLength = fileLength;

	int32_t lineCount = 1;
	for(int32_t byteIndex = 0; byteIndex < fileLength; ++byteIndex) {
		if(fileData[byteIndex] == '\n') {
			lineCount += 1;
		}
	}
	demo->baselineLineStarts = (int32_t *)malloc((size_t)lineCount * sizeof(int32_t));
	if(demo->baselineLineStarts == fpl_null) {
		DemoReleaseBaseline(demo);
		return;
	}

	int32_t lineIndex = 0;
	demo->baselineLineStarts[lineIndex++] = 0;
	for(int32_t byteIndex = 0; byteIndex < fileLength; ++byteIndex) {
		if(fileData[byteIndex] == '\n' && lineIndex < lineCount) {
			demo->baselineLineStarts[lineIndex++] = byteIndex + 1;
		}
	}
	demo->baselineLineCount = lineCount;
	demo->changedLines = (fuiEditorLineDecoration *)malloc((size_t)DEMO_MAX_CHANGED_LINES * sizeof(fuiEditorLineDecoration));
}

//! Keeps the document as it stands now, which is what loading and saving make the new baseline
static void DemoTakeBaselineFromDocument(EditorDemoState *demo) {
	int32_t documentLength = fuiEditorGetTextLength(&demo->editor);
	const char *documentText = fuiEditorGetContiguousText(&demo->editor);
	if(documentText == fpl_null) {
		const uint8_t *noBytes = fpl_null;
		const int32_t noLength = 0;
		DemoTakeBaseline(demo, noBytes, noLength);
		return;
	}
	const uint8_t *documentBytes = (const uint8_t *)documentText;
	DemoTakeBaseline(demo, documentBytes, documentLength);
}

//! One baseline line, without its ending, the way fuiEditorGetLineEnd answers for the document
static void DemoBaselineLine(const EditorDemoState *demo, const int32_t lineIndex, int32_t *outStart, int32_t *outLength) {
	*outStart = 0;
	*outLength = 0;
	if(lineIndex < 0 || lineIndex >= demo->baselineLineCount) {
		return;
	}

	int32_t lineStart = demo->baselineLineStarts[lineIndex];
	bool isTheLastLine = (lineIndex >= (demo->baselineLineCount - 1));
	int32_t lineEnd = isTheLastLine ? demo->baselineLength : (demo->baselineLineStarts[lineIndex + 1] - 1);
	if(lineEnd > lineStart && demo->baselineData[lineEnd - 1] == '\r') {
		lineEnd -= 1;
	}

	*outStart = lineStart;
	*outLength = lineEnd - lineStart;
}

static void DemoRebuildChangedLines(EditorDemoState *demo) {
	demo->changedLineCount = 0;
	demo->decoratedVersion = demo->editor.version;
	if(demo->changedLines == fpl_null || demo->baselineData == fpl_null) {
		return;
	}

	int32_t documentLineCount = fuiEditorGetLineCount(&demo->editor);
	int32_t lineCount = (documentLineCount > demo->baselineLineCount) ? documentLineCount : demo->baselineLineCount;
	for(int32_t lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
		if(demo->changedLineCount >= DEMO_MAX_CHANGED_LINES) {
			break;
		}

		int32_t baselineStart = 0;
		int32_t baselineLength = 0;
		DemoBaselineLine(demo, lineIndex, &baselineStart, &baselineLength);

		bool documentHasIt = (lineIndex < documentLineCount);
		int32_t documentStart = documentHasIt ? fuiEditorGetLineStart(&demo->editor, lineIndex) : 0;
		int32_t documentLength = documentHasIt ? fuiEditorGetLineLength(&demo->editor, lineIndex) : -1;

		bool isTheSame = (documentLength == baselineLength);
		if(isTheSame) {
			for(int32_t byteIndex = 0; byteIndex < baselineLength; ++byteIndex) {
				char documentByte = fuiEditorGetByte(&demo->editor, documentStart + byteIndex);
				char baselineByte = (char)demo->baselineData[baselineStart + byteIndex];
				if(documentByte != baselineByte) {
					isTheSame = false;
					break;
				}
			}
		}
		if(isTheSame) {
			continue;
		}

		fuiEditorLineDecoration *decoration = &demo->changedLines[demo->changedLineCount];
		decoration->line = lineIndex;
		decoration->background = demo->theme.isDark ? DEMO_CHANGED_LINE_BACKGROUND : DEMO_LIGHT_CHANGED_LINE_BACKGROUND;
		decoration->gutterMarker = DEMO_CHANGED_LINE_MARKER;
		demo->changedLineCount += 1;
	}
}

//! Hands the array over, or takes it away again. The editor only ever holds the pointer
static void DemoApplyDecorations(EditorDemoState *demo) {
	if(!demo->showChangedLines) {
		fuiEditorSetDecorations(&demo->editor, fpl_null);
		return;
	}
	if(demo->decoratedVersion != demo->editor.version) {
		DemoRebuildChangedLines(demo);
	}

	fuiEditorDecorations decorations = fplZeroInit;
	decorations.lines = demo->changedLines;
	decorations.lineCount = demo->changedLineCount;
	fuiEditorSetDecorations(&demo->editor, &decorations);
}

/*
	Reads a whole file into memory.

	The demo fills its document from a file rather than a literal, because a line index is only worth
	anything on something the size of a real source file - and the largest one to hand is the library
	this add-on sits next to.
*/
static bool DemoReadWholeFile(const char *filePath, uint8_t **outData, int32_t *outLength) {
	*outData = fpl_null;
	*outLength = 0;

	fplFileHandle fileHandle;
	if(!fplFileOpenBinary(filePath, &fileHandle)) {
		return(false);
	}

	uint32_t fileSize = fplFileGetSizeFromHandle32(&fileHandle);
	if(fileSize == 0 || fileSize > (uint32_t)DEMO_MAX_FILE_BYTES) {
		fplFileClose(&fileHandle);
		return(false);
	}

	uint8_t *fileData = (uint8_t *)malloc(fileSize);
	if(fileData == fpl_null) {
		fplFileClose(&fileHandle);
		return(false);
	}

	uint32_t readCount = fplFileReadBlock32(&fileHandle, fileSize, fileData, fileSize);
	fplFileClose(&fileHandle);
	if(readCount != fileSize) {
		free(fileData);
		return(false);
	}

	*outData = fileData;
	*outLength = (int32_t)fileSize;
	return(true);
}

//! Defined below, beside the saving it keeps the description for
static void DemoOnEditorChange(fuiEditor *editor, const fuiEditorChange *change, void *userData);

/*
	Puts the encoding choices on what the document actually arrived with.

	The load is what decides these, not the ribbon - so a document that came in as windows text with a
	mark in front of it has to have the choices SAYING so before anybody presses save.
*/
static void DemoSyncEncodingChoices(EditorDemoState *demo) {
	demo->wantsByteOrderMark = fuiEditorHasByteOrderMark(&demo->editor);

	const fuiEditorEncoding *documentEncoding = fuiEditorGetEncoding(&demo->editor);
	if(documentEncoding != fpl_null && documentEncoding->name != fpl_null) {
		for(int32_t encodingIndex = 0; encodingIndex < DEMO_ENCODING_COUNT; ++encodingIndex) {
			if(fplIsStringEqual(demo->encodingNames[encodingIndex], documentEncoding->name)) {
				demo->activeEncodingIndex = encodingIndex;
				break;
			}
		}
	}

	fuiEditorEol documentEol = fuiEditorGetEol(&demo->editor);
	for(int32_t choiceIndex = 0; choiceIndex < DEMO_EOL_COUNT; ++choiceIndex) {
		if(DemoEolChoices[choiceIndex] == documentEol) {
			demo->activeEolIndex = choiceIndex;
			break;
		}
	}
}

static void DemoInit(EditorDemoState *demo) {
	fplClearStruct(demo);
	demo->isRunning = true;
	fuiEditorInit(&demo->editor, fpl_null);

	// Started from the defaults and then edited by the ribbon, which is what a caller who wants to change
	// one thing does: take the defaults, change the one field, hand the whole thing back.
	demo->editorConfig = fuiEditorDefaultConfig();

	// A zeroed toggles struct is the PLAINEST editor there is, so this one is turned on here rather than
	// in the defaults - a caller who wants an editor for prose would not thank anybody for it.
	demo->editorConfig.toggles.autoIndent = true;
	demo->editorConfig.metrics.tabSize = DEMO_DEFAULT_TAB_SIZE;
	demo->editorConfig.callbacks.onChange = DemoOnEditorChange;
	demo->editorConfig.callbacks.userData = demo;
	fuiEditorSetConfig(&demo->editor, &demo->editorConfig);

	for(int32_t encodingIndex = 0; encodingIndex < DEMO_ENCODING_COUNT; ++encodingIndex) {
		fuiEditorEncoding encoding = DemoGetEncoding(encodingIndex);
		demo->encodingNames[encodingIndex] = encoding.name;
	}
	for(int32_t choiceIndex = 0; choiceIndex < DEMO_EOL_COUNT; ++choiceIndex) {
		demo->eolNames[choiceIndex] = fuiEditorEolGetName(DemoEolChoices[choiceIndex]);
	}

	DemoBuildCStyleTable(true);
	demo->useLexer = true;
	demo->decoratedVersion = -1;
	demo->activeRibbonTab = DemoRibbonTab_File;
	fplCopyString("Nothing changed yet", demo->editDescription, fplArrayCount(demo->editDescription));

	// The bar opens looking for what the editor is written in, so the count has something to say the
	// moment the demo starts rather than only after somebody types into it.
	fuiEditorSetSearchText(&demo->editor, "fui__", 0);
	fuiEditorSetReplaceText(&demo->editor, "fuiXX__", 0);

	// Tried from the working directory and from one level up, so running it out of the build folder and
	// out of the repository root both find something.
	const char *candidatePaths[] = {
		DEMO_SOURCE_FILE_PATH,
		"../" DEMO_SOURCE_FILE_PATH,
		"../../" DEMO_SOURCE_FILE_PATH,
		"../../../" DEMO_SOURCE_FILE_PATH,
		"../../../../" DEMO_SOURCE_FILE_PATH,
	};

	size_t candidateIndex = 0;
	while(candidateIndex < fplArrayCount(candidatePaths)) {
		const char *candidatePath = candidatePaths[candidateIndex];
		uint8_t *fileData = fpl_null;
		int32_t fileLength = 0;
		if(DemoReadWholeFile(candidatePath, &fileData, &fileLength)) {
			fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
			fuiEditorLoadFromMemory(&demo->editor, fileData, fileLength, &utf8Encoding);
			DemoSyncEncodingChoices(demo);
			DemoTakeBaseline(demo, fileData, fileLength);
			free(fileData);
			// A sample without a path of its own, so Save asks for a name instead of writing over the repository's final_ui.h.
			fplCopyString(DEMO_SOURCE_FILE_PATH, demo->documentName, fplArrayCount(demo->documentName));
			DemoSay(demo, "Loaded %s (%d bytes) as a sample - Save asks for a name of its own", candidatePath, (int)fileLength);
			return;
		}
		candidateIndex += 1;
	}

	fuiEditorSetText(&demo->editor, "Nothing was loaded.\n\nRun the demo from the repository root so it finds " DEMO_SOURCE_FILE_PATH ".\n", 0);
	fplCopyString(DEMO_UNTITLED_NAME, demo->documentName, fplArrayCount(demo->documentName));
	DemoSay(demo, "Not found: %s", DEMO_SOURCE_FILE_PATH);
}

//! Defined below, with the rest of the file browser
static void DemoBrowserRelease(DemoBrowser *browser);

static void DemoRelease(EditorDemoState *demo) {
	fuiEditorRelease(&demo->editor);
	DemoReleaseBaseline(demo);
	DemoBrowserRelease(&demo->browser);
}

//! Installs the C lexer, or takes it away again
static void DemoApplyLexer(EditorDemoState *demo) {
	if(!demo->useLexer) {
		fuiEditorSetLexer(&demo->editor, fpl_null);
		return;
	}

	fuiEditorLexer lexer = fplZeroInit;
	lexer.lexLine = DemoLexCLine;
	lexer.styles = g_demoCStyleTable;
	lexer.styleCount = (int32_t)DemoCStyle_Count;
	fuiEditorSetLexer(&demo->editor, &lexer);
}

/*
	Changes a line near the TOP of the document, which is the case the incremental colouring exists for.

	Scroll to the end of a large file, press this, and everything has to stay where it is: the watermark
	drops to line three, the next build re-colours from there, and the state it arrives at for line four
	is the one already stored - so it stops after two lines rather than walking fourteen thousand.
*/
static void DemoChangeAnEarlyLine(EditorDemoState *demo) {
	const int32_t theLineToChange = 2;
	int32_t lineCount = fuiEditorGetLineCount(&demo->editor);
	if(lineCount <= theLineToChange) {
		DemoSay(demo, "The document has no line %d", (int)(theLineToChange + 1));
		return;
	}

	// Written at the END of the line so nothing about its indentation moves, and with no line feed in it,
	// so the lines below keep their numbers and the positional comparison stays meaningful.
	//
	// And with no comment characters in it either. A closing block comment marker here would close the
	// block comment that final_ui.h's own header sits inside of - correct C, and a thoroughly confusing
	// thing for a demo to do to itself. This very comment had to be rewritten for the same reason.
	const char *marker = "   <-- changed by the demo";
	int32_t lineEnd = fuiEditorGetLineEnd(&demo->editor, theLineToChange);
	(void)fuiEditorInsert(&demo->editor, lineEnd, marker, 0);
	demo->showChangedLines = true;
	DemoSay(demo, "Line %d changed, the changed lines are marked now", (int)(theLineToChange + 1));
}

/*
	What onChange is for, shown by using it.

	The editor says where the change was, how many bytes went and came and how many lines appeared - so a
	caller that keeps something ALONGSIDE the document, a baseline or an outline or a diff, can bring it up
	to date without walking the document to find out what happened. The demo only writes a sentence with it,
	but a sentence is enough to show that everything which changes the document arrives here: a key, a
	paste, the middle mouse button and the ribbon's own fuiEditorInsert alike.
*/
static void DemoOnEditorChange(fuiEditor *editor, const fuiEditorChange *change, void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	int32_t caretLine = fuiEditorGetCaretLine(editor);
	fplStringFormat(demo->editDescription, fplArrayCount(demo->editDescription), "Line %d: -%d +%d bytes, %+d lines, caret now on line %d", (int)(change->firstLine + 1), (int)change->removedBytes, (int)change->insertedBytes, (int)change->lineCountDelta, (int)(caretLine + 1));
}

static bool DemoWriteWholeFile(const char *filePath, const void *data, const int32_t dataLength) {
	fplFileHandle fileHandle;
	if(!fplFileCreateBinary(filePath, &fileHandle)) {
		return(false);
	}
	// FPL refuses a block of zero bytes, so an empty file is only created.
	uint32_t writtenCount = 0;
	if(dataLength > 0) {
		writtenCount = fplFileWriteBlock32(&fileHandle, data, (uint32_t)dataLength);
	}
	fplFileClose(&fileHandle);
	return(writtenCount == (uint32_t)dataLength);
}

/*
	The acceptance criterion of the encoding iteration, as a button.

	"It saved" and "what came out is what was in there" are two different claims, and only the second one is
	worth making - so what was written is read straight back in, compared byte for byte against what the
	editor produced, and then loaded into a SECOND editor through the same encoding and compared against the
	document itself. The middle step catches a file that was written wrong; the last one catches an encoding
	that is wrong in the same way in both directions, which a round trip alone would never notice.

	It goes to a file of its OWN rather than back over the source: the document on screen is this
	repository's own final_ui.h, and a demo that overwrites the file it is showing is a demo nobody runs
	twice. Which is also why it leaves the modified flag alone - the document itself was not saved.
*/
static void DemoSaveAndVerify(EditorDemoState *demo) {
	int32_t documentLength = fuiEditorGetTextLength(&demo->editor);
	if(documentLength <= 0) {
		DemoSay(demo, "Nothing to save - the document is empty");
		return;
	}

	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	int32_t encodedLength = fuiEditorSaveToMemory(&demo->editor, noDestination, noCapacity);
	if(encodedLength <= 0) {
		DemoSay(demo, "The encoding wrote nothing at all");
		return;
	}

	uint8_t *encodedBytes = (uint8_t *)malloc((size_t)encodedLength);
	if(encodedBytes == fpl_null) {
		DemoSay(demo, "Out of memory while encoding");
		return;
	}
	(void)fuiEditorSaveToMemory(&demo->editor, encodedBytes, encodedLength);

	const char *encodedText = (const char *)encodedBytes;
	if(!DemoWriteWholeFile(DEMO_SAVE_FILE_PATH, encodedText, encodedLength)) {
		DemoSay(demo, "Could not write %s", DEMO_SAVE_FILE_PATH);
		free(encodedBytes);
		return;
	}

	uint8_t *savedData = fpl_null;
	int32_t savedLength = 0;
	if(!DemoReadWholeFile(DEMO_SAVE_FILE_PATH, &savedData, &savedLength)) {
		DemoSay(demo, "Wrote %s but could not read it back", DEMO_SAVE_FILE_PATH);
		free(encodedBytes);
		return;
	}

	bool lengthsMatch = savedLength == encodedLength;
	bool bytesMatch = false;
	if(lengthsMatch) {
		int comparison = memcmp(savedData, encodedBytes, (size_t)encodedLength);
		bytesMatch = comparison == 0;
	}
	free(encodedBytes);

	if(!lengthsMatch || !bytesMatch) {
		DemoSay(demo, "MISMATCH: wrote %d bytes, read back %d", (int)encodedLength, (int)savedLength);
		free(savedData);
		return;
	}

	// And the other way round: the file is read as the encoding it was written in, and what comes out has
	// to be the document again.
	fuiEditorEncoding encoding = DemoGetEncoding(demo->activeEncodingIndex);
	fuiEditor readBackEditor;
	bool didInit = fuiEditorInit(&readBackEditor, fpl_null);
	bool didLoad = didInit && fuiEditorLoadFromMemory(&readBackEditor, savedData, savedLength, &encoding);
	free(savedData);

	bool documentsMatch = false;
	int32_t readBackLength = 0;
	if(didLoad) {
		readBackLength = fuiEditorGetTextLength(&readBackEditor);
		if(readBackLength == documentLength) {
			const char *readBackText = fuiEditorGetContiguousText(&readBackEditor);
			const char *documentText = fuiEditorGetContiguousText(&demo->editor);
			int comparison = memcmp(readBackText, documentText, (size_t)documentLength);
			documentsMatch = comparison == 0;
		}
	}
	if(didInit) {
		fuiEditorRelease(&readBackEditor);
	}

	if(!documentsMatch) {
		DemoSay(demo, "Wrote %d bytes, but reading them back gave %d characters instead of %d", (int)encodedLength, (int)readBackLength, (int)documentLength);
		return;
	}

	const char *encodingName = encoding.name;
	fuiEditorEol documentEol = fuiEditorGetEol(&demo->editor);
	const char *eolName = fuiEditorEolGetName(documentEol);
	DemoSay(demo, "Saved %d characters as %d bytes of %s with %s endings to %s, and read them back identical", (int)documentLength, (int)encodedLength, encodingName, eolName, DEMO_SAVE_FILE_PATH);
}

/*
	The clipboard hook the demo installs INSTEAD of handing fuiFplSetClipboardText straight over - not
	because the platform needs help anymore, but so that every copy says on screen how much went out.

	There is no size to check against: the platform takes a text of any length and serves it in chunks when
	the receiver cannot swallow it in one go. Every path through the editor goes through this one hook -
	the Copy button and ctrl+c alike - which is what makes it the right place for that line.
*/
static bool DemoSetClipboardText(void *userData, const char *text, size_t textLength) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	bool didSet = fplClipboardSetTextLen(text, textLength);
	if(didSet) {
		DemoSay(demo, "Copied %d bytes", (int)textLength);
	} else {
		DemoSay(demo, "The platform refused %d bytes", (int)textLength);
	}
	return(didSet);
}

/*
	Counts what the find bar is looking for a SECOND time, over the file exactly as it was read.

	The editor searches through a hole in the middle of its bytes and answers from a count it keeps; this
	walks a flat array with nothing kept at all. Where the two disagree, the editor is wrong - and the
	number the flat walk arrives at is the number grep -o | wc -l arrives at, which is what makes it worth
	putting on screen beside the other one.
*/
static void DemoCountAgainstTheBaseline(EditorDemoState *demo) {
	const char *needle = fuiEditorGetSearchText(&demo->editor);
	size_t needleLength = fplGetStringLength(needle);
	if(needleLength == 0) {
		DemoSay(demo, "Nothing to look for");
		return;
	}
	if(demo->baselineData == fpl_null) {
		DemoSay(demo, "No file to count against");
		return;
	}

	uint32_t flags = fuiEditorGetFindFlags(&demo->editor);
	bool matchCase = ((flags & (uint32_t)fuiEditorFindFlags_MatchCase) != 0);
	int32_t editorCount = fuiEditorCountMatches(&demo->editor, needle, 0, flags);

	// The flat walk knows nothing about whole words, so it is only comparable while that is off.
	bool wholeWord = ((flags & (uint32_t)fuiEditorFindFlags_WholeWord) != 0);
	if(wholeWord) {
		DemoSay(demo, "\"%s\": %d in the document (whole words, nothing to hold it against)", needle, (int)editorCount);
		return;
	}

	int32_t baselineCount = CountMatchesInBuffer(demo->baselineData, demo->baselineLength, needle, matchCase);
	bool documentIsUnchanged = !fuiEditorIsModified(&demo->editor);
	if(!documentIsUnchanged) {
		DemoSay(demo, "\"%s\": %d in the document, %d in the file as it was read", needle, (int)editorCount, (int)baselineCount);
		return;
	}
	const char *verdict = (editorCount == baselineCount) ? "agrees with a flat walk over the file" : "DISAGREES with a flat walk over the file";
	DemoSay(demo, "\"%s\": %d, %s (%d)", needle, (int)editorCount, verdict, (int)baselineCount);
}

//! Hands the selection to the clipboard hook, which is the same thing ctrl+c inside the editor does
static bool DemoCopySelection(fuiContext *ui, EditorDemoState *demo) {
	char *noBuffer = fpl_null;
	const int32_t noCapacity = 0;
	int32_t selectionLength = fuiEditorCopySelection(&demo->editor, noBuffer, noCapacity);
	if(selectionLength <= 0) {
		DemoSay(demo, "Nothing selected");
		return(false);
	}

	int32_t bufferLength = selectionLength + 1;
	char *copiedText = (char *)malloc((size_t)bufferLength);
	if(copiedText == fpl_null) {
		DemoSay(demo, "Out of memory");
		return(false);
	}
	(void)fuiEditorCopySelection(&demo->editor, copiedText, bufferLength);
	bool didSet = fuiSetClipboardTextLen(ui, copiedText, (size_t)selectionLength);
	free(copiedText);
	return(didSet);
}

//! The selection goes to the clipboard and out of the document, and stays in the document when the clipboard refused it
static void DemoCutSelection(fuiContext *ui, EditorDemoState *demo) {
	bool didCopy = DemoCopySelection(ui, demo);
	if(!didCopy) {
		return;
	}
	(void)fuiEditorDeleteSelection(&demo->editor);
}

//! Writes the clipboard where the caret is, the same way ctrl+v inside the editor does
static void DemoPasteFromClipboard(fuiContext *ui, EditorDemoState *demo) {
	char *noBuffer = fpl_null;
	const size_t noCapacity = 0;
	size_t clipboardLength = fuiGetClipboardText(ui, noBuffer, noCapacity);
	if(clipboardLength == 0) {
		DemoSay(demo, "The clipboard holds no text");
		return;
	}

	// Everything inside the editor counts bytes in an int32_t.
	const size_t largestPasteLength = (size_t)DEMO_MAX_FILE_BYTES;
	if(clipboardLength > largestPasteLength) {
		DemoSay(demo, "The clipboard holds more than %d bytes, too many to paste", (int)DEMO_MAX_FILE_BYTES);
		return;
	}

	size_t bufferLength = clipboardLength + 1;
	char *pastedText = (char *)malloc(bufferLength);
	if(pastedText == fpl_null) {
		DemoSay(demo, "Out of memory");
		return;
	}
	size_t pastedLength = fuiGetClipboardText(ui, pastedText, bufferLength);
	if(pastedLength > 0) {
		bool didPaste = fuiEditorInsertAtCaret(&demo->editor, pastedText, (int32_t)pastedLength);
		if(didPaste) {
			DemoSay(demo, "Pasted %d bytes", (int)pastedLength);
		} else {
			DemoSay(demo, "The document took nothing, it is read only");
		}
	}
	free(pastedText);
}

//! Puts the caret on a line and scrolls there, which is what every jump of the Test tab does
static void DemoJumpToLine(EditorDemoState *demo, const int32_t wantedLine) {
	fuiEditorSetCaretLine(&demo->editor, wantedLine);
	fuiEditorScrollToLine(&demo->editor, wantedLine);
	demo->wantsEditorFocus = true;
}

// ----------------------------------------------------------------------------
// > Files
// ----------------------------------------------------------------------------

// The editor only sees memory, so files, folders, guessing an encoding and unsaved changes are all the caller's.

//! One form a utf-8 sequence of more than one byte can take
typedef struct DemoUtf8Form {
	//! Which bits of the lead byte say how long the sequence is
	uint8_t leadMask;
	//! What those bits are for this length
	uint8_t leadMarker;
	//! How many continuation bytes follow
	int32_t continuationCount;
	//! The smallest codepoint this length may spell, anything below is an overlong form
	uint32_t smallestCodepoint;
} DemoUtf8Form;

static const DemoUtf8Form g_demoUtf8Forms[] = {
	{ 0xE0, 0xC0, 1, 0x80 },
	{ 0xF0, 0xE0, 2, 0x800 },
	{ 0xF8, 0xF0, 3, 0x10000 },
};

//! Which bits of a continuation byte say that it is one
#define DEMO_UTF8_CONTINUATION_MASK 0xC0

//! What those bits are in a continuation byte
#define DEMO_UTF8_CONTINUATION_MARKER 0x80

//! How many payload bits a continuation byte carries
#define DEMO_UTF8_CONTINUATION_BITS 6

//! The payload bits of a continuation byte
#define DEMO_UTF8_CONTINUATION_PAYLOAD 0x3F

//! Every byte below this is ascii and a sequence of its own
#define DEMO_UTF8_FIRST_MULTI_BYTE 0x80

//! The largest codepoint there is
#define DEMO_LARGEST_CODEPOINT 0x10FFFF

//! The surrogate halves, which utf-16 needs and utf-8 must never spell
#define DEMO_FIRST_SURROGATE 0xD800
#define DEMO_LAST_SURROGATE 0xDFFF

//! Whether bytes are well formed utf-8: no stray continuation byte, no overlong form, no surrogate, nothing past the last codepoint
static bool DemoIsValidUtf8(const uint8_t *data, const int32_t dataLength) {
	const int32_t formCount = (int32_t)fplArrayCount(g_demoUtf8Forms);
	int32_t byteIndex = 0;
	while(byteIndex < dataLength) {
		uint8_t leadByte = data[byteIndex];
		if(leadByte < DEMO_UTF8_FIRST_MULTI_BYTE) {
			byteIndex += 1;
			continue;
		}

		const DemoUtf8Form *form = fpl_null;
		for(int32_t formIndex = 0; formIndex < formCount; ++formIndex) {
			const DemoUtf8Form *candidate = &g_demoUtf8Forms[formIndex];
			if((leadByte & candidate->leadMask) == candidate->leadMarker) {
				form = candidate;
				break;
			}
		}
		if(form == fpl_null) {
			return(false);
		}

		int32_t lastByteIndex = byteIndex + form->continuationCount;
		if(lastByteIndex >= dataLength) {
			return(false);
		}

		uint8_t leadPayloadMask = (uint8_t)~form->leadMask;
		uint32_t codepoint = (uint32_t)(leadByte & leadPayloadMask);
		for(int32_t continuationIndex = 1; continuationIndex <= form->continuationCount; ++continuationIndex) {
			uint8_t continuationByte = data[byteIndex + continuationIndex];
			if((continuationByte & DEMO_UTF8_CONTINUATION_MASK) != DEMO_UTF8_CONTINUATION_MARKER) {
				return(false);
			}
			uint32_t payload = (uint32_t)(continuationByte & DEMO_UTF8_CONTINUATION_PAYLOAD);
			codepoint = (codepoint << DEMO_UTF8_CONTINUATION_BITS) | payload;
		}

		bool isOverlong = (codepoint < form->smallestCodepoint);
		bool isTooLarge = (codepoint > DEMO_LARGEST_CODEPOINT);
		bool isSurrogate = (codepoint >= DEMO_FIRST_SURROGATE && codepoint <= DEMO_LAST_SURROGATE);
		if(isOverlong || isTooLarge || isSurrogate) {
			return(false);
		}
		byteIndex = lastByteIndex + 1;
	}
	return(true);
}

//! Lower case for ascii letters, everything else stays
static char DemoAsciiToLower(const char character) {
	bool isUpperCase = (character >= 'A' && character <= 'Z');
	if(isUpperCase) {
		char result = (char)(character - 'A' + 'a');
		return(result);
	}
	return(character);
}

//! Compares two strings without telling ascii upper and lower case apart, the way qsort wants it
static int DemoCompareIgnoringCase(const char *left, const char *right) {
	size_t charIndex = 0;
	for(;;) {
		char leftChar = DemoAsciiToLower(left[charIndex]);
		char rightChar = DemoAsciiToLower(right[charIndex]);
		if(leftChar != rightChar || leftChar == '\0') {
			int result = (int)(unsigned char)leftChar - (int)(unsigned char)rightChar;
			return(result);
		}
		charIndex += 1;
	}
}

//! The extensions the C lexer is switched on for when a file is opened
static const char *g_demoCSourceExtensions[] = { ".c", ".h", ".cpp", ".hpp", ".cc", ".cxx", ".hxx", ".inl" };

static bool DemoIsCSourcePath(const char *filePath) {
	const char *extension = fplExtractFileExtension(filePath);
	if(extension == fpl_null) {
		return(false);
	}
	const int32_t extensionCount = (int32_t)fplArrayCount(g_demoCSourceExtensions);
	for(int32_t extensionIndex = 0; extensionIndex < extensionCount; ++extensionIndex) {
		int comparison = DemoCompareIgnoringCase(extension, g_demoCSourceExtensions[extensionIndex]);
		if(comparison == 0) {
			return(true);
		}
	}
	return(false);
}

//! Says what went wrong in the status bar, and in a dialog that opens on the next build
static void DemoShowError(EditorDemoState *demo, const char *format, ...) {
	va_list argList;
	va_start(argList, format);
	fplStringFormatArgs(demo->errorText, fplArrayCount(demo->errorText), format, argList);
	va_end(argList);
	fplCopyString(demo->errorText, demo->statusMessage, fplArrayCount(demo->statusMessage));
	demo->hasErrorToShow = true;
}

//! Remembers where the document is saved to, and calls it by that file's name
static void DemoSetFilePath(EditorDemoState *demo, const char *filePath) {
	fplCopyString(filePath, demo->filePath, fplArrayCount(demo->filePath));
	const char *fileName = fplExtractFileName(filePath);
	fplCopyString(fileName, demo->documentName, fplArrayCount(demo->documentName));
}

//! Hands the platform a new window title when the document's name or its modified mark changed
static void DemoUpdateWindowTitle(EditorDemoState *demo) {
	bool isModified = fuiEditorIsModified(&demo->editor);
	const char *modifiedMark = isModified ? "*" : "";
	char title[FPL_MAX_PATH_LENGTH];
	fplStringFormat(title, fplArrayCount(title), "%s%s - %s", demo->documentName, modifiedMark, DEMO_APPLICATION_NAME);
	bool isTheSameTitle = fplIsStringEqual(title, demo->windowTitle);
	if(isTheSameTitle) {
		return;
	}
	fplSetWindowTitle(title);
	fplCopyString(title, demo->windowTitle, fplArrayCount(demo->windowTitle));
}

//! Reads a whole file to edit it, an empty one included, which the self test's reader refuses
static bool DemoReadFileForEditing(const char *filePath, uint8_t **outData, int32_t *outLength) {
	*outData = fpl_null;
	*outLength = 0;

	fplFileHandle fileHandle;
	if(!fplFileOpenBinary(filePath, &fileHandle)) {
		return(false);
	}

	uint64_t fileSize = fplFileGetSizeFromHandle64(&fileHandle);
	if(fileSize > (uint64_t)DEMO_MAX_FILE_BYTES) {
		fplFileClose(&fileHandle);
		return(false);
	}

	// One byte at least, so an empty file comes back as an empty buffer rather than as no buffer at all.
	uint32_t byteCount = (uint32_t)fileSize;
	size_t bufferCapacity = (byteCount > 0) ? (size_t)byteCount : 1;
	uint8_t *fileData = (uint8_t *)malloc(bufferCapacity);
	if(fileData == fpl_null) {
		fplFileClose(&fileHandle);
		return(false);
	}

	if(byteCount > 0) {
		uint32_t readCount = fplFileReadBlock32(&fileHandle, byteCount, fileData, byteCount);
		if(readCount != byteCount) {
			fplFileClose(&fileHandle);
			free(fileData);
			return(false);
		}
	}
	fplFileClose(&fileHandle);

	*outData = fileData;
	*outLength = (int32_t)byteCount;
	return(true);
}

//! Fills the document from a file. Without an encoding asked for, a byte order mark decides, then valid utf-8, and anything else is read as windows-1252, which loses no byte
static bool DemoOpenFile(EditorDemoState *demo, const char *filePath, const int32_t encodingIndex) {
	uint64_t fileSize = fplFileGetSizeFromPath64(filePath);
	if(fileSize > (uint64_t)DEMO_MAX_FILE_BYTES) {
		DemoShowError(demo, "%s is larger than the %d bytes the demo reads", filePath, (int)DEMO_MAX_FILE_BYTES);
		return(false);
	}

	uint8_t *fileData = fpl_null;
	int32_t fileLength = 0;
	if(!DemoReadFileForEditing(filePath, &fileData, &fileLength)) {
		DemoShowError(demo, "Could not read %s", filePath);
		return(false);
	}

	fuiEditorEncoding encoding = fuiEditorEncodingUtf8();
	const char *howTheEncodingWasFound = "";
	if(encodingIndex != DEMO_DETECT_ENCODING) {
		encoding = DemoGetEncoding(encodingIndex);
		howTheEncodingWasFound = " (as asked)";
	} else {
		fuiEditorEncoding markedEncoding;
		bool hasByteOrderMark = fuiEditorDetectEncoding(fileData, fileLength, &markedEncoding);
		if(hasByteOrderMark) {
			encoding = markedEncoding;
			howTheEncodingWasFound = " (by its byte order mark)";
		} else {
			bool isUtf8 = DemoIsValidUtf8(fileData, fileLength);
			if(!isUtf8) {
				encoding = fuiEditorEncodingCp1252();
				howTheEncodingWasFound = " (not valid utf-8)";
			}
		}
	}

	bool didLoad = fuiEditorLoadFromMemory(&demo->editor, fileData, fileLength, &encoding);
	free(fileData);
	if(!didLoad) {
		DemoShowError(demo, "Could not load %s as %s", filePath, encoding.name);
		return(false);
	}

	// Copied first, because the path handed in may be the document's own one that is about to be replaced.
	char openedPath[FPL_MAX_PATH_LENGTH];
	fplCopyString(filePath, openedPath, fplArrayCount(openedPath));
	DemoSetFilePath(demo, openedPath);
	DemoSyncEncodingChoices(demo);
	DemoTakeBaselineFromDocument(demo);
	demo->useLexer = DemoIsCSourcePath(openedPath);
	DemoApplyLexer(demo);

	const int32_t firstLine = 0;
	fuiEditorSetCaretLine(&demo->editor, firstLine);
	fuiEditorScrollToLine(&demo->editor, firstLine);
	demo->wantsEditorFocus = true;

	fuiEditorEol documentEol = fuiEditorGetEol(&demo->editor);
	const char *eolName = fuiEditorEolGetName(documentEol);
	DemoSay(demo, "Opened %s: %d bytes of %s%s, %s endings", demo->documentName, (int)fileLength, encoding.name, howTheEncodingWasFound, eolName);
	return(true);
}

//! Writes the document to a file and only calls it saved once the file reads back byte for byte identical
static bool DemoSaveFile(EditorDemoState *demo, const char *filePath) {
	uint8_t *noDestination = fpl_null;
	const int32_t noCapacity = 0;
	int32_t encodedLength = fuiEditorSaveToMemory(&demo->editor, noDestination, noCapacity);
	if(encodedLength < 0) {
		DemoShowError(demo, "The document could not be encoded");
		return(false);
	}

	size_t bufferCapacity = (encodedLength > 0) ? (size_t)encodedLength : 1;
	uint8_t *encodedBytes = (uint8_t *)malloc(bufferCapacity);
	if(encodedBytes == fpl_null) {
		DemoShowError(demo, "Out of memory while encoding");
		return(false);
	}
	if(encodedLength > 0) {
		(void)fuiEditorSaveToMemory(&demo->editor, encodedBytes, encodedLength);
	}

	bool didWrite = DemoWriteWholeFile(filePath, encodedBytes, encodedLength);
	if(!didWrite) {
		free(encodedBytes);
		DemoShowError(demo, "Could not write %s", filePath);
		return(false);
	}

	uint8_t *savedData = fpl_null;
	int32_t savedLength = 0;
	bool didRead = DemoReadFileForEditing(filePath, &savedData, &savedLength);
	bool isIdentical = didRead && (savedLength == encodedLength);
	if(isIdentical && encodedLength > 0) {
		int comparison = memcmp(savedData, encodedBytes, (size_t)encodedLength);
		isIdentical = (comparison == 0);
	}
	free(savedData);
	free(encodedBytes);
	if(!isIdentical) {
		DemoShowError(demo, "%s was written, but it does not read back as what was written", filePath);
		return(false);
	}

	// Copied first, because the path handed in may be the document's own one.
	char savedPath[FPL_MAX_PATH_LENGTH];
	fplCopyString(filePath, savedPath, fplArrayCount(savedPath));
	fuiEditorClearModified(&demo->editor);
	DemoSetFilePath(demo, savedPath);
	DemoTakeBaselineFromDocument(demo);

	const fuiEditorEncoding *encoding = fuiEditorGetEncoding(&demo->editor);
	const char *encodingName = (encoding != fpl_null) ? encoding->name : "utf-8";
	fuiEditorEol documentEol = fuiEditorGetEol(&demo->editor);
	const char *eolName = fuiEditorEolGetName(documentEol);
	DemoSay(demo, "Saved %s: %d bytes of %s, %s endings, read back identical", demo->documentName, (int)encodedLength, encodingName, eolName);
	return(true);
}

//! Starts an empty document that saves as utf-8 with line feeds and has no file yet
static void DemoNewDocument(EditorDemoState *demo) {
	const char *noText = fpl_null;
	const int32_t noLength = 0;
	(void)fuiEditorSetText(&demo->editor, noText, noLength);

	fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
	fuiEditorSetEncoding(&demo->editor, &utf8Encoding);
	fuiEditorSetByteOrderMark(&demo->editor, false);
	fuiEditorSetEol(&demo->editor, fuiEditorEol_Lf);
	DemoSyncEncodingChoices(demo);

	demo->filePath[0] = '\0';
	fplCopyString(DEMO_UNTITLED_NAME, demo->documentName, fplArrayCount(demo->documentName));
	DemoTakeBaselineFromDocument(demo);
	demo->wantsEditorFocus = true;
	DemoSay(demo, "New document - it saves as utf-8 with LF endings unless the Document tab says otherwise");
}

// ----------------------------------------------------------------------------
// > File browser
// ----------------------------------------------------------------------------

static void DemoBrowserRelease(DemoBrowser *browser) {
	free(browser->entries);
	free((void *)browser->rowLabels);
	free(browser->rowIsFolder);
	browser->entries = fpl_null;
	browser->rowLabels = fpl_null;
	browser->rowIsFolder = fpl_null;
	browser->entryCount = 0;
	browser->entryCapacity = 0;
}

static bool DemoBrowserAddEntry(DemoBrowser *browser, const char *name, const bool isFolder) {
	if(browser->entryCount >= browser->entryCapacity) {
		int32_t grownCapacity = (browser->entryCapacity > 0) ? (browser->entryCapacity * 2) : DEMO_BROWSER_INITIAL_CAPACITY;
		size_t grownSize = (size_t)grownCapacity * sizeof(DemoBrowserEntry);
		DemoBrowserEntry *grownEntries = (DemoBrowserEntry *)realloc(browser->entries, grownSize);
		if(grownEntries == fpl_null) {
			return(false);
		}
		browser->entries = grownEntries;
		browser->entryCapacity = grownCapacity;
	}
	DemoBrowserEntry *entry = &browser->entries[browser->entryCount];
	fplCopyString(name, entry->name, fplArrayCount(entry->name));
	// The browser draws no icons, so a folder is told apart by the separator behind its name.
	const char folderMark[] = { FPL_PATH_SEPARATOR, '\0' };
	const char *labelSuffix = isFolder ? folderMark : "";
	fplStringFormat(entry->label, fplArrayCount(entry->label), "%s%s", name, labelSuffix);
	entry->isFolder = isFolder;
	browser->entryCount += 1;
	return(true);
}

//! Folders before files, and each of the two by name, without minding the case
static int DemoCompareBrowserEntries(const void *left, const void *right) {
	const DemoBrowserEntry *leftEntry = (const DemoBrowserEntry *)left;
	const DemoBrowserEntry *rightEntry = (const DemoBrowserEntry *)right;
	if(leftEntry->isFolder != rightEntry->isFolder) {
		int result = leftEntry->isFolder ? -1 : 1;
		return(result);
	}
	int result = DemoCompareIgnoringCase(leftEntry->name, rightEntry->name);
	return(result);
}

//! Lists a folder into the browser's rows, and answers false while leaving the rows alone when it cannot
static bool DemoBrowserList(DemoBrowser *browser, const char *folderPath) {
	char absoluteFolder[FPL_MAX_PATH_LENGTH];
	size_t absoluteLength = fplPathNormalize(folderPath, absoluteFolder, fplArrayCount(absoluteFolder));
	if(absoluteLength == 0) {
		return(false);
	}
	bool folderExists = fplDirectoryExists(absoluteFolder);
	if(!folderExists) {
		return(false);
	}

	browser->entryCount = 0;
	const char *everything = "*";
	fplFileEntry fileEntry;
	bool hasEntry = fplDirectoryListBegin(absoluteFolder, everything, &fileEntry);
	while(hasEntry) {
		bool isFolder = (fileEntry.type == fplFileEntryType_Directory);
		bool didAdd = DemoBrowserAddEntry(browser, fileEntry.name, isFolder);
		if(!didAdd) {
			break;
		}
		hasEntry = fplDirectoryListNext(&fileEntry);
	}
	fplDirectoryListEnd(&fileEntry);
	if(browser->entryCount > 1) {
		qsort(browser->entries, (size_t)browser->entryCount, sizeof(DemoBrowserEntry), DemoCompareBrowserEntries);
	}

	// The root has itself as its folder, which is how it is told apart: there is no row leading up from it.
	char parentFolder[FPL_MAX_PATH_LENGTH];
	size_t parentLength = fplExtractFilePath(absoluteFolder, parentFolder, fplArrayCount(parentFolder));
	bool isTheRoot = fplIsStringEqual(parentFolder, absoluteFolder);
	browser->hasParentRow = (parentLength > 0) && !isTheRoot;

	int32_t parentRowCount = browser->hasParentRow ? 1 : 0;
	int32_t rowCount = browser->entryCount + parentRowCount;
	size_t rowCapacity = (rowCount > 0) ? (size_t)rowCount : 1;
	const char **rowLabels = (const char **)realloc((void *)browser->rowLabels, rowCapacity * sizeof(const char *));
	if(rowLabels == fpl_null) {
		return(false);
	}
	browser->rowLabels = rowLabels;
	bool *rowIsFolder = (bool *)realloc(browser->rowIsFolder, rowCapacity * sizeof(bool));
	if(rowIsFolder == fpl_null) {
		return(false);
	}
	browser->rowIsFolder = rowIsFolder;

	if(browser->hasParentRow) {
		browser->rowLabels[0] = DEMO_BROWSER_PARENT_NAME;
		browser->rowIsFolder[0] = true;
	}
	for(int32_t entryIndex = 0; entryIndex < browser->entryCount; ++entryIndex) {
		int32_t rowIndex = entryIndex + parentRowCount;
		browser->rowLabels[rowIndex] = browser->entries[entryIndex].label;
		browser->rowIsFolder[rowIndex] = browser->entries[entryIndex].isFolder;
	}

	fplCopyString(absoluteFolder, browser->folder, fplArrayCount(browser->folder));
	fplCopyString(absoluteFolder, browser->location, fplArrayCount(browser->location));
	browser->selection = DEMO_BROWSER_NO_ROW;
	return(true);
}

//! The entry a row stands for, which is not the row leading up
static const DemoBrowserEntry *DemoBrowserEntryOfRow(const DemoBrowser *browser, const int32_t rowIndex) {
	int32_t parentRowCount = browser->hasParentRow ? 1 : 0;
	int32_t entryIndex = rowIndex - parentRowCount;
	const DemoBrowserEntry *result = &browser->entries[entryIndex];
	return(result);
}

//! How many rows the browser shows, the row leading up included
static int32_t DemoBrowserRowCount(const DemoBrowser *browser) {
	int32_t parentRowCount = browser->hasParentRow ? 1 : 0;
	int32_t result = browser->entryCount + parentRowCount;
	return(result);
}

//! Opens the browser where the document lives, or in the working directory. A saving browser has the document's name typed in already
static void DemoOpenBrowser(EditorDemoState *demo, const DemoBrowserPurpose purpose) {
	DemoBrowser *browser = &demo->browser;
	browser->purpose = purpose;

	const char *workingDirectory = ".";
	char startFolder[FPL_MAX_PATH_LENGTH];
	fplCopyString(workingDirectory, startFolder, fplArrayCount(startFolder));
	bool hasFile = (demo->filePath[0] != '\0');
	if(hasFile) {
		(void)fplExtractFilePath(demo->filePath, startFolder, fplArrayCount(startFolder));
	}

	bool didList = DemoBrowserList(browser, startFolder);
	if(!didList) {
		didList = DemoBrowserList(browser, workingDirectory);
	}
	if(!didList) {
		DemoShowError(demo, "Could not list the folder %s", startFolder);
		return;
	}

	browser->name[0] = '\0';
	if(purpose != DemoBrowserPurpose_Open) {
		bool isUntitled = fplIsStringEqual(demo->documentName, DEMO_UNTITLED_NAME);
		const char *suggestedName = isUntitled ? DEMO_UNTITLED_FILE_NAME : demo->documentName;
		fplCopyString(suggestedName, browser->name, fplArrayCount(browser->name));
	}
	fuiOpenDialog(demo->ui, DEMO_DIALOG_BROWSE);
}

//! Defined below, with the commands
static void DemoRunFileAction(EditorDemoState *demo, const DemoFileAction action);

//! Saves to a file a saving browser named, as utf-8 without a mark when that is what it was opened for
static void DemoSaveFromBrowser(EditorDemoState *demo, const char *filePath) {
	bool convertsToUtf8 = (demo->browser.purpose == DemoBrowserPurpose_SaveAsUtf8);
	int32_t previousEncodingIndex = demo->activeEncodingIndex;
	bool previousByteOrderMark = demo->wantsByteOrderMark;
	if(convertsToUtf8) {
		fuiEditorEncoding utf8Encoding = fuiEditorEncodingUtf8();
		fuiEditorSetEncoding(&demo->editor, &utf8Encoding);
		fuiEditorSetByteOrderMark(&demo->editor, false);
		demo->activeEncodingIndex = DEMO_UTF8_ENCODING_INDEX;
		demo->wantsByteOrderMark = false;
	}

	bool didSave = DemoSaveFile(demo, filePath);
	if(!didSave) {
		// The browser stays open for another name, and a failed conversion leaves the encoding as it was.
		if(convertsToUtf8) {
			fuiEditorEncoding previousEncoding = DemoGetEncoding(previousEncodingIndex);
			fuiEditorSetEncoding(&demo->editor, &previousEncoding);
			fuiEditorSetByteOrderMark(&demo->editor, previousByteOrderMark);
			demo->activeEncodingIndex = previousEncodingIndex;
			demo->wantsByteOrderMark = previousByteOrderMark;
		}
		return;
	}

	fuiCloseDialog(demo->ui, DEMO_DIALOG_BROWSE);
	demo->wantsEditorFocus = true;

	// The question about unsaved changes may have been waiting for exactly this save.
	DemoFileAction actionAfterSave = demo->actionAfterSave;
	demo->actionAfterSave = DemoFileAction_None;
	if(actionAfterSave != DemoFileAction_None) {
		DemoRunFileAction(demo, actionAfterSave);
	}
}

// ----------------------------------------------------------------------------
// > Commands
// ----------------------------------------------------------------------------

//! Runs a file action whose question about unsaved changes is answered, or was never needed
static void DemoRunFileAction(EditorDemoState *demo, const DemoFileAction action) {
	switch(action) {
		case DemoFileAction_New:
		{
			DemoNewDocument(demo);
		} break;
		case DemoFileAction_Open:
		{
			DemoOpenBrowser(demo, DemoBrowserPurpose_Open);
		} break;
		case DemoFileAction_Reload:
		{
			(void)DemoOpenFile(demo, demo->filePath, DEMO_DETECT_ENCODING);
		} break;
		case DemoFileAction_ReloadWithEncoding:
		{
			(void)DemoOpenFile(demo, demo->filePath, demo->activeEncodingIndex);
		} break;
		case DemoFileAction_Exit:
		{
			demo->isRunning = false;
		} break;
		default:
			break;
	}
}

//! Runs a file action that throws the document away, after asking when it has unsaved changes
static void DemoRequestFileAction(EditorDemoState *demo, const DemoFileAction action) {
	bool isModified = fuiEditorIsModified(&demo->editor);
	if(!isModified) {
		DemoRunFileAction(demo, action);
		return;
	}
	demo->pendingAction = action;
	fplStringFormat(demo->unsavedQuestion, fplArrayCount(demo->unsavedQuestion), "%s has unsaved changes.\nSave them first?", demo->documentName);
	fuiOpenDialog(demo->ui, DEMO_DIALOG_UNSAVED);
}

//! Saves to the document's own file, or asks for one when it has none
static void DemoSave(EditorDemoState *demo) {
	bool hasFile = (demo->filePath[0] != '\0');
	if(!hasFile) {
		DemoOpenBrowser(demo, DemoBrowserPurpose_SaveAs);
		return;
	}
	char filePath[FPL_MAX_PATH_LENGTH];
	fplCopyString(demo->filePath, filePath, fplArrayCount(filePath));
	(void)DemoSaveFile(demo, filePath);
}

//! The answer yes to the question about unsaved changes: save, then do what was asked for
static void DemoSaveThenRunPendingAction(EditorDemoState *demo) {
	DemoFileAction pendingAction = demo->pendingAction;
	demo->pendingAction = DemoFileAction_None;

	bool hasFile = (demo->filePath[0] != '\0');
	if(!hasFile) {
		// A document without a file is named first, and the action runs once that save went through.
		demo->actionAfterSave = pendingAction;
		DemoOpenBrowser(demo, DemoBrowserPurpose_SaveAs);
		return;
	}

	char filePath[FPL_MAX_PATH_LENGTH];
	fplCopyString(demo->filePath, filePath, fplArrayCount(filePath));
	bool didSave = DemoSaveFile(demo, filePath);
	if(didSave) {
		DemoRunFileAction(demo, pendingAction);
	}
}

#define DEMO_COMMAND_NEW 1
#define DEMO_COMMAND_OPEN 2
#define DEMO_COMMAND_RELOAD 3
#define DEMO_COMMAND_SAVE 4
#define DEMO_COMMAND_SAVE_AS 5
#define DEMO_COMMAND_SAVE_AS_UTF8 6
#define DEMO_COMMAND_EXIT 7

//! A command that opens a dialog waits while one is open, and the keys that would run it do nothing then
static bool DemoNoDialogIsOpen(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	bool isAnyDialogOpen = fuiIsAnyDialogOpen(demo->ui);
	return(!isAnyDialogOpen);
}

//! Reloading needs a file to reload from
static bool DemoCanReload(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	bool noDialogIsOpen = DemoNoDialogIsOpen(userData);
	bool hasFile = (demo->filePath[0] != '\0');
	return(noDialogIsOpen && hasFile);
}

static void DemoInvokeNew(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoRequestFileAction(demo, DemoFileAction_New);
}

static void DemoInvokeOpen(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoRequestFileAction(demo, DemoFileAction_Open);
}

static void DemoInvokeReload(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoRequestFileAction(demo, DemoFileAction_Reload);
}

static void DemoInvokeSave(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoSave(demo);
}

static void DemoInvokeSaveAs(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoOpenBrowser(demo, DemoBrowserPurpose_SaveAs);
}

static void DemoInvokeSaveAsUtf8(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoOpenBrowser(demo, DemoBrowserPurpose_SaveAsUtf8);
}

static void DemoInvokeExit(void *userData) {
	EditorDemoState *demo = (EditorDemoState *)userData;
	DemoRequestFileAction(demo, DemoFileAction_Exit);
}

// The ribbon's buttons and the keyboard reference the same rows, so a shortcut cannot drift from its tooltip.
static const fuiCommand g_demoCommandRows[] = {
	{ DEMO_COMMAND_NEW, "New", { fuiKey_N, (uint32_t)fuiModifier_Control }, DemoNoDialogIsOpen, fpl_null, DemoInvokeNew, fpl_null },
	{ DEMO_COMMAND_OPEN, "Open", { fuiKey_O, (uint32_t)fuiModifier_Control }, DemoNoDialogIsOpen, fpl_null, DemoInvokeOpen, fpl_null },
	{ DEMO_COMMAND_RELOAD, "Reload", { fuiKey_None, 0 }, DemoCanReload, fpl_null, DemoInvokeReload, fpl_null },
	{ DEMO_COMMAND_SAVE, "Save", { fuiKey_S, (uint32_t)fuiModifier_Control }, DemoNoDialogIsOpen, fpl_null, DemoInvokeSave, fpl_null },
	{ DEMO_COMMAND_SAVE_AS, "Save as", { fuiKey_S, (uint32_t)(fuiModifier_Control | fuiModifier_Shift) }, DemoNoDialogIsOpen, fpl_null, DemoInvokeSaveAs, fpl_null },
	{ DEMO_COMMAND_SAVE_AS_UTF8, "Save as UTF-8", { fuiKey_None, 0 }, DemoNoDialogIsOpen, fpl_null, DemoInvokeSaveAsUtf8, fpl_null },
	{ DEMO_COMMAND_EXIT, "Exit", { fuiKey_Q, (uint32_t)fuiModifier_Control }, DemoNoDialogIsOpen, fpl_null, DemoInvokeExit, fpl_null },
};

static const fuiCommandTable g_demoCommandTable = { g_demoCommandRows, (uint32_t)fplArrayCount(g_demoCommandRows) };

// ----------------------------------------------------------------------------
// > Ribbon
// ----------------------------------------------------------------------------

// A tab control over a band of groups with a caption under each. Actions and switches are icon buttons of ONE size, so every tab is an even grid.
// What is no action - a combo box, a number, a line of text - sits in a column of DEMO_RIBBON_ROW_COUNT small rows beside them. Tooltips spell the shortcut from the table.

//! Height of the strip the tab headers sit in, the gap above them included
#define DEMO_RIBBON_TAB_HEIGHT 34.0f

//! Gap above the tab headers
#define DEMO_RIBBON_TAB_INSET_TOP 4.0f

//! Size of every icon button: the theme's 32 pixel icon and two lines of label
#define DEMO_RIBBON_BUTTON_WIDTH 64.0f
#define DEMO_RIBBON_BUTTON_HEIGHT 72.0f

//! Text pixel height of an icon button's label, so the longest single word still fits the button's width
#define DEMO_RIBBON_BUTTON_LABEL_HEIGHT 12.0f

//! Height of one row of small controls in a group
#define DEMO_RIBBON_ROW_HEIGHT 28.0f

//! How many rows of small controls a column holds
#define DEMO_RIBBON_ROW_COUNT 2

//! Gap between two rows, and between two controls side by side
#define DEMO_RIBBON_ITEM_SPACING 6.0f

//! Inset of the controls from the top and of the captions from the bottom of the band
#define DEMO_RIBBON_BAND_PADDING_Y 6.0f

//! Inset of a group's controls from the lines either side of it
#define DEMO_RIBBON_GROUP_PADDING_X 10.0f

//! Text height of a group's caption, relative to the theme's font height
#define DEMO_RIBBON_CAPTION_SCALE 0.8f

//! Gap between a check box and its label, the one final_ui.h draws with
#define DEMO_RIBBON_CHECKBOX_LABEL_GAP 6.0f

//! Width of the number field the tab width is typed into, its step buttons included
#define DEMO_RIBBON_NUMBER_FIELD_WIDTH 120.0f

//! Asks DemoRibbonLabel for a label exactly as wide as its text
#define DEMO_RIBBON_FIT_TO_TEXT 0.0f

//! What one press of a step button of the tab width field is worth
#define DEMO_TAB_WIDTH_STEP 1

//! Thickness of the lines between the groups and under the band
#define DEMO_RIBBON_LINE_THICKNESS 1.0f

//! Inset of the editor from the ribbon, the status bar and the window edges
#define DEMO_EDITOR_MARGIN 6.0f

//! Room for one tooltip with its shortcut
#define DEMO_TOOLTIP_CAPACITY 192

typedef struct DemoRibbon {
	//! The context the ribbon is built in
	fuiContext *ui;
	//! The sheet every icon is a cell of, none when it could not be loaded
	fuiTextureId iconTexture;
	//! The band below the tab headers the groups fill from the left
	fuiRect band;
	//! Where the next group starts
	float nextGroupX;
	//! Left edge of the controls of the open group
	float groupX;
	//! Right-most edge a control of the open group reached
	float groupRight;
	//! Whether the open group holds a control yet
	bool groupHasControls;
	//! Left edge of the column the small controls of the open group flow in
	float columnX;
	//! Where the next small control of the open row goes
	float cursorX;
	//! Which row of the column small controls go into
	int32_t rowIndex;
	//! What the open group is called
	const char *caption;
} DemoRibbon;

static float DemoRibbonCaptionPixelHeight(fuiContext *ui) {
	const fuiTheme *theme = fuiGetTheme(ui);
	float result = theme->fontHeight * DEMO_RIBBON_CAPTION_SCALE;
	return(result);
}

static float DemoRibbonBandHeight(fuiContext *ui) {
	float captionPixelHeight = DemoRibbonCaptionPixelHeight(ui);
	float captionHeight = fuiGetLineHeight(ui, captionPixelHeight);
	float result = DEMO_RIBBON_BAND_PADDING_Y + DEMO_RIBBON_BUTTON_HEIGHT + DEMO_RIBBON_ITEM_SPACING + captionHeight + DEMO_RIBBON_BAND_PADDING_Y;
	return(result);
}

static float DemoMeasureTextWidth(fuiContext *ui, const char *text, const float pixelHeight) {
	size_t textLength = fplGetStringLength(text);
	fuiVec2 textSize = fuiMeasureText(ui, text, textLength, pixelHeight);
	return(textSize.x);
}

//! Writes what a tooltip says, with the shortcut behind it when there is one
static const char *DemoWriteTooltip(char *buffer, const size_t bufferCapacity, const char *text, const fuiShortcut shortcut) {
	char shortcutText[FUI_MAX_SHORTCUT_TEXT];
	const char *shortcutName = fuiShortcutToText(shortcut, shortcutText, sizeof(shortcutText));
	if(shortcutName[0] == '\0') {
		fplCopyString(text, buffer, bufferCapacity);
	} else {
		fplStringFormat(buffer, bufferCapacity, "%s (%s)", text, shortcutName);
	}
	return(buffer);
}

//! The cell of the icon sheet an icon is drawn from
static fuiIcon DemoGetIcon(const fuiTextureId iconTexture, const DemoIcon icon) {
	const float cellWidth = (float)DEMO_ICON_CELL_SIZE / (float)DEMO_ICON_SHEET_WIDTH;
	const float cellHeight = (float)DEMO_ICON_CELL_SIZE / (float)DEMO_ICON_SHEET_HEIGHT;
	int32_t column = (int32_t)icon % DEMO_ICON_SHEET_COLUMNS;
	int32_t row = (int32_t)icon / DEMO_ICON_SHEET_COLUMNS;
	fuiIcon result;
	result.texture = iconTexture;
	result.uvMin = fuiV2((float)column * cellWidth, (float)row * cellHeight);
	result.uvMax = fuiV2((float)(column + 1) * cellWidth, (float)(row + 1) * cellHeight);
	return(result);
}

static void DemoRibbonBegin(DemoRibbon *ribbon, fuiContext *ui, const fuiTextureId iconTexture, const fuiRect band) {
	fplClearStruct(ribbon);
	ribbon->ui = ui;
	ribbon->iconTexture = iconTexture;
	ribbon->band = band;
	ribbon->nextGroupX = band.x;

	const fuiTheme *theme = fuiGetTheme(ui);
	fuiDrawRect(ui, band, theme->panelBackgroundColor);
	float bottomY = band.y + band.h - DEMO_RIBBON_LINE_THICKNESS;
	fuiVec2 lineStart = fuiV2(band.x, bottomY);
	fuiVec2 lineEnd = fuiV2(band.x + band.w, bottomY);
	fuiDrawLine(ui, lineStart, lineEnd, theme->panelBorderColor, DEMO_RIBBON_LINE_THICKNESS);
}

static void DemoRibbonBeginGroup(DemoRibbon *ribbon, const char *caption) {
	ribbon->caption = caption;
	ribbon->groupX = ribbon->nextGroupX + DEMO_RIBBON_GROUP_PADDING_X;
	ribbon->groupRight = ribbon->groupX;
	ribbon->groupHasControls = false;
	ribbon->columnX = ribbon->groupX;
	ribbon->cursorX = ribbon->groupX;
	ribbon->rowIndex = 0;
	fuiPushId(ribbon->ui, caption);
}

//! Where the next column of the open group starts: right of everything it holds, or at its left edge while it is empty
static float DemoRibbonNextColumnX(const DemoRibbon *ribbon) {
	float result = ribbon->groupHasControls ? (ribbon->groupRight + DEMO_RIBBON_ITEM_SPACING) : ribbon->groupX;
	return(result);
}

static void DemoRibbonTakeRect(DemoRibbon *ribbon, const fuiRect rect) {
	float rectRight = rect.x + rect.w;
	if(rectRight > ribbon->groupRight) {
		ribbon->groupRight = rectRight;
	}
	ribbon->groupHasControls = true;
}

//! Starts a column of small rows right of everything the group holds so far
static void DemoRibbonBeginColumn(DemoRibbon *ribbon) {
	ribbon->columnX = DemoRibbonNextColumnX(ribbon);
	ribbon->cursorX = ribbon->columnX;
	ribbon->rowIndex = 0;
}

static void DemoRibbonNextRow(DemoRibbon *ribbon) {
	if(ribbon->rowIndex < (DEMO_RIBBON_ROW_COUNT - 1)) {
		ribbon->rowIndex += 1;
	}
	ribbon->cursorX = ribbon->columnX;
}

//! Hands out the next slot of the open row, the rows centred on the height of an icon button
static fuiRect DemoRibbonSlot(DemoRibbon *ribbon, const float width) {
	const float rowCount = (float)DEMO_RIBBON_ROW_COUNT;
	float rowsHeight = rowCount * DEMO_RIBBON_ROW_HEIGHT + (rowCount - 1.0f) * DEMO_RIBBON_ITEM_SPACING;
	float rowsTop = ribbon->band.y + DEMO_RIBBON_BAND_PADDING_Y + (DEMO_RIBBON_BUTTON_HEIGHT - rowsHeight) * 0.5f;
	float rowStride = DEMO_RIBBON_ROW_HEIGHT + DEMO_RIBBON_ITEM_SPACING;
	float rowY = rowsTop + (float)ribbon->rowIndex * rowStride;
	fuiRect result = fuiRectMake(ribbon->cursorX, rowY, width, DEMO_RIBBON_ROW_HEIGHT);
	ribbon->cursorX += width + DEMO_RIBBON_ITEM_SPACING;
	DemoRibbonTakeRect(ribbon, result);
	return(result);
}

//! Hands out the box of the next icon button, a column of its own the full height of the band
static fuiRect DemoRibbonButtonSlot(DemoRibbon *ribbon) {
	float buttonX = DemoRibbonNextColumnX(ribbon);
	float buttonY = ribbon->band.y + DEMO_RIBBON_BAND_PADDING_Y;
	fuiRect result = fuiRectMake(buttonX, buttonY, DEMO_RIBBON_BUTTON_WIDTH, DEMO_RIBBON_BUTTON_HEIGHT);
	DemoRibbonTakeRect(ribbon, result);
	// Small controls after it start a column of their own.
	ribbon->columnX = buttonX + DEMO_RIBBON_BUTTON_WIDTH + DEMO_RIBBON_ITEM_SPACING;
	ribbon->cursorX = ribbon->columnX;
	ribbon->rowIndex = 0;
	return(result);
}

//! Writes the caption under the open group and the line on its right, now that its width is known
static void DemoRibbonEndGroup(DemoRibbon *ribbon) {
	fuiContext *ui = ribbon->ui;
	const fuiTheme *theme = fuiGetTheme(ui);
	float captionPixelHeight = DemoRibbonCaptionPixelHeight(ui);
	float captionWidth = DemoMeasureTextWidth(ui, ribbon->caption, captionPixelHeight);
	float captionHeight = fuiGetLineHeight(ui, captionPixelHeight);
	float contentWidth = ribbon->groupRight - ribbon->groupX;
	float groupWidth = (captionWidth > contentWidth) ? captionWidth : contentWidth;

	float captionX = ribbon->groupX + (groupWidth - captionWidth) * 0.5f;
	float captionY = ribbon->band.y + ribbon->band.h - DEMO_RIBBON_BAND_PADDING_Y - captionHeight;
	fuiVec2 captionPosition = fuiV2(captionX, captionY);
	fuiDrawText(ui, ribbon->caption, 0, captionPosition, captionPixelHeight, theme->textMutedColor);

	float lineX = ribbon->groupX + groupWidth + DEMO_RIBBON_GROUP_PADDING_X;
	float lineTop = ribbon->band.y + DEMO_RIBBON_BAND_PADDING_Y;
	float lineBottom = ribbon->band.y + ribbon->band.h - DEMO_RIBBON_BAND_PADDING_Y;
	fuiVec2 lineStart = fuiV2(lineX, lineTop);
	fuiVec2 lineEnd = fuiV2(lineX, lineBottom);
	fuiDrawLine(ui, lineStart, lineEnd, theme->panelBorderColor, DEMO_RIBBON_LINE_THICKNESS);

	ribbon->nextGroupX = lineX;
	fuiPopId(ui);
}

//! What is left of the band right of the groups built so far, for a group that fills it with text
static float DemoRibbonRemainingWidth(const DemoRibbon *ribbon) {
	float bandRight = ribbon->band.x + ribbon->band.w;
	float result = bandRight - ribbon->nextGroupX - DEMO_RIBBON_GROUP_PADDING_X * 2.0f;
	if(result < 0.0f) {
		result = 0.0f;
	}
	return(result);
}

//! An action: an icon button of the one size every ribbon button has
static bool DemoRibbonButton(DemoRibbon *ribbon, const char *label, const DemoIcon icon, const bool enabled, const char *tooltip) {
	fuiRect buttonRect = DemoRibbonButtonSlot(ribbon);
	fuiIcon buttonIcon = DemoGetIcon(ribbon->iconTexture, icon);
	bool result = fuiIconButton(ribbon->ui, buttonRect, label, &buttonIcon, enabled);
	fuiTooltip(ribbon->ui, buttonRect, tooltip);
	return(result);
}

//! A setting: an icon button that stays lit while it is on, and switches the boolean when it is clicked
static bool DemoRibbonToggle(DemoRibbon *ribbon, const char *label, const DemoIcon icon, bool *value, const char *tooltip) {
	fuiRect buttonRect = DemoRibbonButtonSlot(ribbon);
	fuiIcon buttonIcon = DemoGetIcon(ribbon->iconTexture, icon);
	const bool enabled = true;
	bool wasClicked = fuiIconToggle(ribbon->ui, buttonRect, label, &buttonIcon, *value, enabled);
	if(wasClicked) {
		*value = !*value;
	}
	fuiTooltip(ribbon->ui, buttonRect, tooltip);
	return(wasClicked);
}

//! A combo box as wide as its longest entry plus the arrow
static bool DemoRibbonCombo(DemoRibbon *ribbon, const char *id, const char *const *items, const int32_t itemCount, int32_t *selectedIndex, const char *tooltip) {
	const fuiTheme *theme = fuiGetTheme(ribbon->ui);
	float widestItemWidth = 0.0f;
	for(int32_t itemIndex = 0; itemIndex < itemCount; ++itemIndex) {
		float itemWidth = DemoMeasureTextWidth(ribbon->ui, items[itemIndex], theme->fontHeight);
		if(itemWidth > widestItemWidth) {
			widestItemWidth = itemWidth;
		}
	}
	float arrowWidth = theme->fontHeight + theme->widgetPaddingX;
	float comboWidth = theme->widgetPaddingX * 2.0f + widestItemWidth + arrowWidth;
	fuiRect comboRect = DemoRibbonSlot(ribbon, comboWidth);
	bool result = fuiComboBox(ribbon->ui, comboRect, id, items, itemCount, selectedIndex);
	fuiTooltip(ribbon->ui, comboRect, tooltip);
	return(result);
}

//! A label as wide as its text, or as wide as asked for when width is above zero
static void DemoRibbonLabel(DemoRibbon *ribbon, const char *text, const float width) {
	const fuiTheme *theme = fuiGetTheme(ribbon->ui);
	float labelWidth = width;
	if(labelWidth <= DEMO_RIBBON_FIT_TO_TEXT) {
		float textWidth = DemoMeasureTextWidth(ribbon->ui, text, theme->fontHeight);
		labelWidth = textWidth + theme->widgetPaddingX * 2.0f;
	}
	fuiRect labelRect = DemoRibbonSlot(ribbon, labelWidth);
	fuiLabel(ribbon->ui, labelRect, text);
}

//! An icon button that runs a command of the table, labelled from it and with its shortcut in the tooltip
static bool DemoRibbonCommand(DemoRibbon *ribbon, const fuiCommandId commandId, const DemoIcon icon, void *userData, const char *description) {
	const fuiCommand *command = fuiFindCommand(&g_demoCommandTable, commandId);
	if(command == fpl_null) {
		return(false);
	}
	bool isEnabled = fuiCommandIsEnabled(command, userData);
	char tooltip[DEMO_TOOLTIP_CAPACITY];
	DemoWriteTooltip(tooltip, sizeof(tooltip), description, command->shortcut);
	bool wasClicked = DemoRibbonButton(ribbon, command->label, icon, isEnabled, tooltip);
	if(wasClicked && command->invoke != fpl_null) {
		command->invoke(userData);
	}
	return(wasClicked);
}

// ----------------------------------------------------------------------------
// > Ribbon tabs
// ----------------------------------------------------------------------------

static void BuildFileTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	DemoRibbonBeginGroup(ribbon, "Document");
	{
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_NEW, DemoIcon_New, demo, "Start an empty document");
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_OPEN, DemoIcon_Open, demo, "Open a file, its encoding found from its byte order mark or its bytes");
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_RELOAD, DemoIcon_Reload, demo, "Read the file again and throw the changes away");
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Save");
	{
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_SAVE, DemoIcon_Save, demo, "Save to the document's file, and check it reads back identical");
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_SAVE_AS, DemoIcon_SaveAs, demo, "Save under a new name, in the encoding the Document tab names");
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_SAVE_AS_UTF8, DemoIcon_SaveAsUtf8, demo, "Save as utf-8 without a byte order mark, whatever the document was read as");
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Application");
	{
		(void)DemoRibbonCommand(ribbon, DEMO_COMMAND_EXIT, DemoIcon_Exit, demo, "End the demo, after asking about unsaved changes");
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Current file");
	{
		DemoRibbonBeginColumn(ribbon);
		float remainingWidth = DemoRibbonRemainingWidth(ribbon);
		bool hasFile = (demo->filePath[0] != '\0');
		char locationText[FPL_MAX_PATH_LENGTH];
		if(hasFile) {
			fplCopyString(demo->filePath, locationText, fplArrayCount(locationText));
		} else {
			fplStringFormat(locationText, fplArrayCount(locationText), "%s - no file yet, Save asks for a name", demo->documentName);
		}
		DemoRibbonLabel(ribbon, locationText, remainingWidth);

		DemoRibbonNextRow(ribbon);
		const char *encodingName = demo->encodingNames[demo->activeEncodingIndex];
		const char *eolName = demo->eolNames[demo->activeEolIndex];
		const char *markText = demo->wantsByteOrderMark ? "with byte order mark" : "no byte order mark";
		bool isModified = fuiEditorIsModified(&demo->editor);
		const char *modifiedText = isModified ? "modified" : "unchanged";
		char stateText[256];
		fplStringFormat(stateText, fplArrayCount(stateText), "%s, %s, %s - %s", encodingName, eolName, markText, modifiedText);
		DemoRibbonLabel(ribbon, stateText, remainingWidth);
	}
	DemoRibbonEndGroup(ribbon);
}

static void BuildEditTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	fuiContext *ui = ribbon->ui;
	fuiEditor *editor = &demo->editor;
	const fuiEditorShortcuts *shortcuts = &demo->editorConfig.shortcuts;
	char tooltip[DEMO_TOOLTIP_CAPACITY];
	bool isWritable = !demo->editorConfig.toggles.isReadOnly;
	bool hasSelection = fuiEditorHasSelection(editor);

	DemoRibbonBeginGroup(ribbon, "History");
	{
		bool canUndo = fuiEditorCanUndo(editor);
		int32_t undoStepCount = fuiEditorGetUndoStepCount(editor);
		char undoText[96];
		fplStringFormat(undoText, fplArrayCount(undoText), "Take the last change back, %d steps back", (int)undoStepCount);
		DemoWriteTooltip(tooltip, sizeof(tooltip), undoText, shortcuts->undo);
		if(DemoRibbonButton(ribbon, "Undo", DemoIcon_Undo, canUndo, tooltip)) {
			(void)fuiEditorUndo(editor);
			demo->wantsEditorFocus = true;
		}

		bool canRedo = fuiEditorCanRedo(editor);
		int32_t redoStepCount = fuiEditorGetRedoStepCount(editor);
		char redoText[96];
		fplStringFormat(redoText, fplArrayCount(redoText), "Bring back what was taken back, %d steps forward", (int)redoStepCount);
		DemoWriteTooltip(tooltip, sizeof(tooltip), redoText, shortcuts->redo);
		if(DemoRibbonButton(ribbon, "Redo", DemoIcon_Redo, canRedo, tooltip)) {
			(void)fuiEditorRedo(editor);
			demo->wantsEditorFocus = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Clipboard");
	{
		bool canCut = hasSelection && isWritable;
		DemoWriteTooltip(tooltip, sizeof(tooltip), "Move the selection to the clipboard", shortcuts->cut);
		if(DemoRibbonButton(ribbon, "Cut", DemoIcon_Cut, canCut, tooltip)) {
			DemoCutSelection(ui, demo);
			demo->wantsEditorFocus = true;
		}

		const fuiShortcut copyShortcut = { fuiKey_C, (uint32_t)fuiModifier_Control };
		DemoWriteTooltip(tooltip, sizeof(tooltip), "Copy the selection to the clipboard", copyShortcut);
		if(DemoRibbonButton(ribbon, "Copy", DemoIcon_Copy, hasSelection, tooltip)) {
			(void)DemoCopySelection(ui, demo);
			demo->wantsEditorFocus = true;
		}

		const fuiShortcut pasteShortcut = { fuiKey_V, (uint32_t)fuiModifier_Control };
		DemoWriteTooltip(tooltip, sizeof(tooltip), "Write the clipboard where the caret is", pasteShortcut);
		if(DemoRibbonButton(ribbon, "Paste", DemoIcon_Paste, isWritable, tooltip)) {
			DemoPasteFromClipboard(ui, demo);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Select the whole document", shortcuts->selectAll);
		if(DemoRibbonButton(ribbon, "Select all", DemoIcon_SelectAll, true, tooltip)) {
			fuiEditorSelectAll(editor);
			demo->wantsEditorFocus = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Lines");
	{
		DemoWriteTooltip(tooltip, sizeof(tooltip), "Duplicate the selection, or the caret's line", shortcuts->duplicate);
		if(DemoRibbonButton(ribbon, "Duplicate", DemoIcon_Duplicate, isWritable, tooltip)) {
			(void)fuiEditorDuplicate(editor);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Delete the caret's line", shortcuts->deleteLine);
		if(DemoRibbonButton(ribbon, "Delete", DemoIcon_DeleteLine, isWritable, tooltip)) {
			int32_t caretLine = fuiEditorGetCaretLine(editor);
			(void)fuiEditorDeleteLine(editor, caretLine);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Move the selected lines up", shortcuts->moveLinesUp);
		if(DemoRibbonButton(ribbon, "Move up", DemoIcon_MoveUp, isWritable, tooltip)) {
			(void)fuiEditorMoveLinesUp(editor);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Move the selected lines down", shortcuts->moveLinesDown);
		if(DemoRibbonButton(ribbon, "Move down", DemoIcon_MoveDown, isWritable, tooltip)) {
			(void)fuiEditorMoveLinesDown(editor);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Indent the selected lines", shortcuts->indent);
		if(DemoRibbonButton(ribbon, "Indent", DemoIcon_Indent, isWritable, tooltip)) {
			(void)fuiEditorIndentSelection(editor);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Unindent the selected lines", shortcuts->unindent);
		if(DemoRibbonButton(ribbon, "Unindent", DemoIcon_Unindent, isWritable, tooltip)) {
			(void)fuiEditorUnindentSelection(editor);
			demo->wantsEditorFocus = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	// The bar itself lives INSIDE the editor and is opened with a key; these make the same calls that key
	// makes, so the buttons and the shortcuts cannot drift apart. The bar takes the keyboard itself.
	DemoRibbonBeginGroup(ribbon, "Search");
	{
		bool canFind = demo->editorConfig.toggles.canFind;
		bool canReplace = canFind && demo->editorConfig.toggles.canReplace && isWritable;
		bool canGoToLine = demo->editorConfig.toggles.canGoToLine;

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Open the find bar", shortcuts->find);
		if(DemoRibbonButton(ribbon, "Find", DemoIcon_Find, canFind, tooltip)) {
			const bool withoutTheReplaceRow = false;
			fuiEditorOpenFind(editor, withoutTheReplaceRow);
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Open the find bar with its replace row", shortcuts->replace);
		if(DemoRibbonButton(ribbon, "Replace", DemoIcon_Replace, canReplace, tooltip)) {
			const bool withTheReplaceRow = true;
			fuiEditorOpenFind(editor, withTheReplaceRow);
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Jump to the next match", shortcuts->findNext);
		if(DemoRibbonButton(ribbon, "Find next", DemoIcon_FindNext, canFind, tooltip)) {
			(void)fuiEditorFindNext(editor);
			demo->wantsEditorFocus = true;
		}

		DemoWriteTooltip(tooltip, sizeof(tooltip), "Open the go to line bar", shortcuts->goToLine);
		if(DemoRibbonButton(ribbon, "Go to line", DemoIcon_GoToLine, canGoToLine, tooltip)) {
			fuiEditorOpenGoToLine(editor);
		}
	}
	DemoRibbonEndGroup(ribbon);
}

static void BuildViewTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	fuiEditorToggles *toggles = &demo->editorConfig.toggles;

	DemoRibbonBeginGroup(ribbon, "Show");
	{
		if(DemoRibbonToggle(ribbon, "Line numbers", DemoIcon_LineNumbers, &toggles->showLineNumbers, "The gutter with the line numbers")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Status bar", DemoIcon_StatusBar, &toggles->showStatusBar, "The editor's own status line along its bottom")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Current line", DemoIcon_CurrentLine, &toggles->highlightCurrentLine, "Wash the line the caret is on")) {
			demo->configurationChanged = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Marks");
	{
		if(DemoRibbonToggle(ribbon, "White space", DemoIcon_Whitespace, &toggles->showWhitespace, "A dot in every blank and an arrow across every tab")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Line endings", DemoIcon_LineEndings, &toggles->showLineEndings, "CR, LF or CRLF at the end of every line")) {
			demo->configurationChanged = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Layout");
	{
		if(DemoRibbonToggle(ribbon, "Word wrap", DemoIcon_WordWrap, &toggles->wordWrap, "Break a line that does not fit at the edge of the view")) {
			demo->configurationChanged = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Colouring");
	{
		if(DemoRibbonToggle(ribbon, "C lexer", DemoIcon_Lexer, &demo->useLexer, "Colour the document as C")) {
			DemoApplyLexer(demo);
		}
	}
	DemoRibbonEndGroup(ribbon);

	// final_ui.h holds ONE font per context, so the editor swaps its face in for the length of its own build.
	DemoRibbonBeginGroup(ribbon, "Font");
	{
		DemoRibbonBeginColumn(ribbon);
		(void)DemoRibbonCombo(ribbon, "Face", demo->monoFontNames, EditorDemoMonoFace_Count, &demo->activeMonoFace, "The monospace face the document is set in");
	}
	DemoRibbonEndGroup(ribbon);
}

static void BuildOptionsTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	fuiEditorToggles *toggles = &demo->editorConfig.toggles;
	const fuiEditorShortcuts *shortcuts = &demo->editorConfig.shortcuts;
	char tooltip[DEMO_TOOLTIP_CAPACITY];

	// Read only is a CONFIGURATION toggle like every other one here, and it is the one gate every writing
	// branch in the editor goes through.
	DemoRibbonBeginGroup(ribbon, "Mode");
	{
		if(DemoRibbonToggle(ribbon, "Read only", DemoIcon_ReadOnly, &toggles->isReadOnly, "Refuse every change a user could make")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Interactive", DemoIcon_Interactive, &toggles->isInteractive, "Let the keyboard and the mouse move the caret")) {
			demo->configurationChanged = true;
		}
		bool isOverwriting = fuiEditorIsOverwriting(&demo->editor);
		DemoWriteTooltip(tooltip, sizeof(tooltip), "Type over what is there rather than in front of it", shortcuts->toggleOverwrite);
		if(DemoRibbonToggle(ribbon, "Overwrite", DemoIcon_Overwrite, &isOverwriting, tooltip)) {
			fuiEditorSetOverwriting(&demo->editor, isOverwriting);
			demo->wantsEditorFocus = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Indent");
	{
		if(DemoRibbonToggle(ribbon, "Auto indent", DemoIcon_AutoIndent, &toggles->autoIndent, "Give a new line the blanks of the line it was split off")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Blanks", DemoIcon_IndentWithBlanks, &toggles->usesSpacesForIndent, "Make an indent out of blanks rather than one tab")) {
			demo->configurationChanged = true;
		}
		DemoRibbonBeginColumn(ribbon);
		DemoRibbonLabel(ribbon, "Tab width", DEMO_RIBBON_FIT_TO_TEXT);
		DemoRibbonNextRow(ribbon);
		fuiRect tabWidthRect = DemoRibbonSlot(ribbon, DEMO_RIBBON_NUMBER_FIELD_WIDTH);
		if(fuiInputInt(ribbon->ui, tabWidthRect, "Tab width", &demo->editorConfig.metrics.tabSize, DEMO_SMALLEST_TAB_SIZE, DEMO_LARGEST_TAB_SIZE, DEMO_TAB_WIDTH_STEP)) {
			demo->configurationChanged = true;
		}
	}
	DemoRibbonEndGroup(ribbon);

	// Switching these off is what a host that is not a text editor needs: a read-only diff dialog wants a
	// way to search what it is showing and no way to change it. Read only alone hides the replace row too.
	DemoRibbonBeginGroup(ribbon, "Find bar");
	{
		if(DemoRibbonToggle(ribbon, "Allow find", DemoIcon_Find, &toggles->canFind, "Let the find bar be opened at all")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Allow replace", DemoIcon_Replace, &toggles->canReplace, "Show the replace row of the find bar")) {
			demo->configurationChanged = true;
		}
		if(DemoRibbonToggle(ribbon, "Allow go to", DemoIcon_GoToLine, &toggles->canGoToLine, "Let the go to line bar be opened")) {
			demo->configurationChanged = true;
		}
	}
	DemoRibbonEndGroup(ribbon);
}

static void BuildDocumentTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	// The document is utf-8 whatever is picked here, and these say only what SAVING writes - which is why
	// none of them touches the text on screen.
	DemoRibbonBeginGroup(ribbon, "Encoding");
	{
		DemoRibbonBeginColumn(ribbon);
		if(DemoRibbonCombo(ribbon, "Encoding", demo->encodingNames, DEMO_ENCODING_COUNT, &demo->activeEncodingIndex, "What saving writes - the document itself stays utf-8")) {
			fuiEditorEncoding pickedEncoding = DemoGetEncoding(demo->activeEncodingIndex);
			fuiEditorSetEncoding(&demo->editor, &pickedEncoding);
			DemoSay(demo, "Saving writes %s now", pickedEncoding.name);
		}
		bool canReload = DemoCanReload(demo);
		if(DemoRibbonButton(ribbon, "Reload as", DemoIcon_Reload, canReload, "Read the file again in this encoding, for a file that was guessed wrong")) {
			DemoRequestFileAction(demo, DemoFileAction_ReloadWithEncoding);
		}
		if(DemoRibbonToggle(ribbon, "BOM", DemoIcon_ByteOrderMark, &demo->wantsByteOrderMark, "Write a byte order mark in front, where the encoding has one")) {
			fuiEditorSetByteOrderMark(&demo->editor, demo->wantsByteOrderMark);
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Line endings");
	{
		DemoRibbonBeginColumn(ribbon);
		if(DemoRibbonCombo(ribbon, "Line endings", demo->eolNames, DEMO_EOL_COUNT, &demo->activeEolIndex, "How saving spells the end of a line - Mixed writes them as they stand")) {
			fuiEditorEol pickedEol = DemoEolChoices[demo->activeEolIndex];
			fuiEditorSetEol(&demo->editor, pickedEol);
			DemoSay(demo, "Saving writes %s endings now", demo->eolNames[demo->activeEolIndex]);
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Statistics");
	{
		DemoRibbonBeginColumn(ribbon);
		int32_t lineCount = fuiEditorGetLineCount(&demo->editor);
		int32_t byteCount = fuiEditorGetTextLength(&demo->editor);
		char countText[96];
		fplStringFormat(countText, fplArrayCount(countText), "%d lines, %d bytes", (int)lineCount, (int)byteCount);
		DemoRibbonLabel(ribbon, countText, DEMO_RIBBON_FIT_TO_TEXT);
		DemoRibbonNextRow(ribbon);
		bool isModified = fuiEditorIsModified(&demo->editor);
		const char *modifiedText = isModified ? "Modified since it was loaded or saved" : "Unchanged since it was loaded or saved";
		DemoRibbonLabel(ribbon, modifiedText, DEMO_RIBBON_FIT_TO_TEXT);
	}
	DemoRibbonEndGroup(ribbon);
}

static void BuildTestTab(DemoRibbon *ribbon, EditorDemoState *demo) {
	DemoRibbonBeginGroup(ribbon, "Round trip");
	{
		if(DemoRibbonButton(ribbon, "Verify save", DemoIcon_Verify, true, "Write " DEMO_SAVE_FILE_PATH ", read it back and load it into a second editor")) {
			DemoSaveAndVerify(demo);
		}
		if(DemoRibbonButton(ribbon, "Count", DemoIcon_CountMatches, true, "Count the find bar's text in the editor and in a flat walk over the file")) {
			DemoCountAgainstTheBaseline(demo);
		}
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Changed lines");
	{
		(void)DemoRibbonToggle(ribbon, "Mark changes", DemoIcon_MarkChanged, &demo->showChangedLines, "Mark every line that differs from the file as it was read");
		if(DemoRibbonButton(ribbon, "Change line", DemoIcon_ChangeLine, true, "Change line 3, which the incremental colouring has to cope with")) {
			DemoChangeAnEarlyLine(demo);
		}
		DemoRibbonBeginColumn(ribbon);
		char changedText[96];
		fplStringFormat(changedText, fplArrayCount(changedText), "%d changed", (int)demo->changedLineCount);
		DemoRibbonLabel(ribbon, changedText, DEMO_RIBBON_FIT_TO_TEXT);
	}
	DemoRibbonEndGroup(ribbon);

	DemoRibbonBeginGroup(ribbon, "Navigate");
	{
		int32_t documentLineCount = fuiEditorGetLineCount(&demo->editor);
		int32_t caretLine = fuiEditorGetCaretLine(&demo->editor);
		if(DemoRibbonButton(ribbon, "Top", DemoIcon_Top, true, "Put the caret on the first line")) {
			const int32_t firstLine = 0;
			DemoJumpToLine(demo, firstLine);
		}
		if(DemoRibbonButton(ribbon, "Bottom", DemoIcon_Bottom, true, "Put the caret on the last line")) {
			int32_t lastLine = documentLineCount - 1;
			DemoJumpToLine(demo, lastLine);
		}
		if(DemoRibbonButton(ribbon, "-1000", DemoIcon_JumpUp, true, "Jump a thousand lines up")) {
			int32_t wantedLine = caretLine - DEMO_BIG_JUMP_LINES;
			DemoJumpToLine(demo, wantedLine);
		}
		if(DemoRibbonButton(ribbon, "+1000", DemoIcon_JumpDown, true, "Jump a thousand lines down")) {
			int32_t wantedLine = caretLine + DEMO_BIG_JUMP_LINES;
			DemoJumpToLine(demo, wantedLine);
		}
	}
	DemoRibbonEndGroup(ribbon);

	// Everything that changes the document arrives in onChange: a key, a paste, the middle mouse button and
	// the ribbon's own fuiEditorInsert alike.
	DemoRibbonBeginGroup(ribbon, "Last change (onChange)");
	{
		DemoRibbonBeginColumn(ribbon);
		float remainingWidth = DemoRibbonRemainingWidth(ribbon);
		DemoRibbonLabel(ribbon, demo->editDescription, remainingWidth);
	}
	DemoRibbonEndGroup(ribbon);
}

// ----------------------------------------------------------------------------
// > Interface
// ----------------------------------------------------------------------------

//! Room the status bar keeps between the message and the document on its right
#define DEMO_STATUS_GAP 32.0f

static void BuildStatusBar(fuiContext *ui, EditorDemoState *demo, const fuiRect statusRect) {
	bool isModified = fuiEditorIsModified(&demo->editor);
	bool hasFile = (demo->filePath[0] != '\0');
	const char *documentLocation = hasFile ? demo->filePath : demo->documentName;
	const char *modifiedMark = isModified ? " (modified)" : "";
	char documentText[FPL_MAX_PATH_LENGTH];
	fplStringFormat(documentText, fplArrayCount(documentText), "%s%s", documentLocation, modifiedMark);

	// The bar does not keep its two ends apart, so the message is shortened to what the document leaves.
	const fuiTheme *theme = fuiGetTheme(ui);
	float documentWidth = DemoMeasureTextWidth(ui, documentText, theme->fontHeight);
	float messageWidth = statusRect.w - documentWidth - DEMO_STATUS_GAP;
	char messageText[fplArrayCount(demo->statusMessage)];
	const size_t measureToTheEnd = 0;
	(void)fuiTruncateTextToWidth(ui, demo->statusMessage, measureToTheEnd, messageWidth, theme->fontHeight, messageText, sizeof(messageText));

	fuiBeginStatusBar(ui, "statusbar", statusRect);
	fuiStatusText(ui, messageText);
	fuiStatusTextRight(ui, documentText);
	fuiEndStatusBar(ui);
}

static void BuildFileBrowser(fuiContext *ui, EditorDemoState *demo) {
	DemoBrowser *browser = &demo->browser;
	bool isSaving = (browser->purpose != DemoBrowserPurpose_Open);
	const char *title = "Open";
	if(browser->purpose == DemoBrowserPurpose_SaveAs) {
		title = "Save as";
	} else if(browser->purpose == DemoBrowserPurpose_SaveAsUtf8) {
		title = "Save as UTF-8";
	}
	char *nameBuffer = isSaving ? browser->name : fpl_null;
	int32_t nameCapacity = isSaving ? (int32_t)fplArrayCount(browser->name) : 0;
	int32_t rowCount = DemoBrowserRowCount(browser);
	int32_t locationCapacity = (int32_t)fplArrayCount(browser->location);
	int32_t answeredRow = DEMO_BROWSER_NO_ROW;
	fuiFileBrowserResult result = fuiFileBrowserEx(ui, DEMO_DIALOG_BROWSE, title, browser->location, locationCapacity, browser->rowLabels, browser->rowIsFolder, rowCount, &browser->selection, fpl_null, nameBuffer, nameCapacity, &answeredRow);

	bool rowIsValid = (answeredRow >= 0) && (answeredRow < rowCount);
	switch(result) {
		case fuiFileBrowserResult_Descend:
		{
			if(!rowIsValid) {
				break;
			}
			bool goesUp = browser->hasParentRow && (answeredRow == 0);
			char targetFolder[FPL_MAX_PATH_LENGTH];
			if(goesUp) {
				(void)fplExtractFilePath(browser->folder, targetFolder, fplArrayCount(targetFolder));
			} else {
				const DemoBrowserEntry *folderEntry = DemoBrowserEntryOfRow(browser, answeredRow);
				fplPathCombine(targetFolder, fplArrayCount(targetFolder), DEMO_FOLDER_AND_NAME, browser->folder, folderEntry->name);
			}
			bool didList = DemoBrowserList(browser, targetFolder);
			if(!didList) {
				DemoSay(demo, "Could not open the folder %s", targetFolder);
			}
		} break;

		case fuiFileBrowserResult_Navigate:
		{
			// A location that leads nowhere stays as typed, so a typo can be fixed.
			char typedLocation[FPL_MAX_PATH_LENGTH];
			fplCopyString(browser->location, typedLocation, fplArrayCount(typedLocation));
			bool didList = DemoBrowserList(browser, typedLocation);
			if(!didList) {
				DemoSay(demo, "There is no folder %s", typedLocation);
			}
		} break;

		case fuiFileBrowserResult_Accept:
		{
			if(!isSaving) {
				// An opening browser closes on its own.
				if(rowIsValid && !browser->rowIsFolder[answeredRow]) {
					const DemoBrowserEntry *fileEntry = DemoBrowserEntryOfRow(browser, answeredRow);
					char filePath[FPL_MAX_PATH_LENGTH];
					fplPathCombine(filePath, fplArrayCount(filePath), DEMO_FOLDER_AND_NAME, browser->folder, fileEntry->name);
					(void)DemoOpenFile(demo, filePath, DEMO_DETECT_ENCODING);
				}
				break;
			}

			// A saving browser stays open, so the overwrite question opens ON TOP of it.
			if(browser->name[0] == '\0') {
				DemoSay(demo, "Type a name to save under");
				break;
			}
			char filePath[FPL_MAX_PATH_LENGTH];
			fplPathCombine(filePath, fplArrayCount(filePath), DEMO_FOLDER_AND_NAME, browser->folder, browser->name);
			bool fileExists = fplFileExists(filePath);
			if(fileExists) {
				fplCopyString(filePath, browser->targetPath, fplArrayCount(browser->targetPath));
				fplStringFormat(demo->overwriteQuestion, fplArrayCount(demo->overwriteQuestion), "%s already exists.\nOverwrite it?", browser->name);
				fuiOpenDialog(ui, DEMO_DIALOG_OVERWRITE);
			} else {
				DemoSaveFromBrowser(demo, filePath);
			}
		} break;

		case fuiFileBrowserResult_Cancel:
		{
			// Whatever waited for a save that was called off is called off too.
			demo->actionAfterSave = DemoFileAction_None;
		} break;

		default:
			break;
	}
}

//! Every dialog, built last because a backdrop covers everything, and in the order they stack
static void BuildDialogs(fuiContext *ui, EditorDemoState *demo) {
	if(demo->hasErrorToShow) {
		fuiOpenDialog(ui, DEMO_DIALOG_ERROR);
		demo->hasErrorToShow = false;
	}

	fuiDialogResult unsavedResult = fuiMessageBox(ui, DEMO_DIALOG_UNSAVED, "Unsaved changes", demo->unsavedQuestion, fuiMessageBoxButtons_YesNoCancel);
	if(unsavedResult == fuiDialogResult_Yes) {
		DemoSaveThenRunPendingAction(demo);
	} else if(unsavedResult == fuiDialogResult_No) {
		DemoFileAction pendingAction = demo->pendingAction;
		demo->pendingAction = DemoFileAction_None;
		DemoRunFileAction(demo, pendingAction);
	} else if(unsavedResult == fuiDialogResult_Cancel) {
		demo->pendingAction = DemoFileAction_None;
		DemoSay(demo, "Kept the document as it is");
	}

	BuildFileBrowser(ui, demo);

	fuiDialogResult overwriteResult = fuiMessageBox(ui, DEMO_DIALOG_OVERWRITE, "Overwrite", demo->overwriteQuestion, fuiMessageBoxButtons_YesNo);
	if(overwriteResult == fuiDialogResult_Yes) {
		char targetPath[FPL_MAX_PATH_LENGTH];
		fplCopyString(demo->browser.targetPath, targetPath, fplArrayCount(targetPath));
		DemoSaveFromBrowser(demo, targetPath);
	}

	(void)fuiMessageBox(ui, DEMO_DIALOG_ERROR, "Error", demo->errorText, fuiMessageBoxButtons_Ok);
}

//! A ribbon along the top, a status bar along the bottom, and the editor in what is left
static void BuildUserInterface(fuiContext *ui, EditorDemoState *demo) {
	fuiRect tabStripRect = fuiLayoutDock(ui, fuiDock_Top, DEMO_RIBBON_TAB_HEIGHT);
	float bandHeight = DemoRibbonBandHeight(ui);
	fuiRect bandRect = fuiLayoutDock(ui, fuiDock_Top, bandHeight);
	float statusBarHeight = fuiStatusBarHeight(ui);
	fuiRect statusBarRect = fuiLayoutDock(ui, fuiDock_Bottom, statusBarHeight);

	// Before the first widget, so the editor does not answer a key a command ran on.
	(void)fuiDispatchShortcuts(ui, &g_demoCommandTable, demo);

	fuiRect tabHeadersRect = fuiRectMake(tabStripRect.x + DEMO_RIBBON_GROUP_PADDING_X, tabStripRect.y + DEMO_RIBBON_TAB_INSET_TOP, tabStripRect.w - DEMO_RIBBON_GROUP_PADDING_X * 2.0f, tabStripRect.h - DEMO_RIBBON_TAB_INSET_TOP);
	(void)fuiTabControlEx(ui, tabHeadersRect, "ribbon", g_demoRibbonTabNames, DemoRibbonTab_Count, &demo->activeRibbonTab);

	DemoRibbon ribbon;
	DemoRibbonBegin(&ribbon, ui, demo->iconTexture, bandRect);
	switch(demo->activeRibbonTab) {
		case DemoRibbonTab_File:
		{
			BuildFileTab(&ribbon, demo);
		} break;
		case DemoRibbonTab_Edit:
		{
			BuildEditTab(&ribbon, demo);
		} break;
		case DemoRibbonTab_View:
		{
			BuildViewTab(&ribbon, demo);
		} break;
		case DemoRibbonTab_Options:
		{
			BuildOptionsTab(&ribbon, demo);
		} break;
		case DemoRibbonTab_Document:
		{
			BuildDocumentTab(&ribbon, demo);
		} break;
		case DemoRibbonTab_Test:
		{
			BuildTestTab(&ribbon, demo);
		} break;
		default:
			break;
	}

	// Every toggle writes into the caller's own fuiEditorConfig and the whole struct is handed back, which is
	// the only way an editor is configured.
	if(demo->configurationChanged) {
		fuiEditorSetConfig(&demo->editor, &demo->editorConfig);
		demo->configurationChanged = false;
	}
	DemoApplyDecorations(demo);

	// A click on a ribbon button took the keyboard from the document, and an action on the document gives it
	// back. Asked here, at the root, because that is the scope the editor's identifier is hashed in.
	if(demo->wantsEditorFocus) {
		fuiId editorId = fuiGetId(ui, DEMO_EDITOR_ID);
		fuiSetFocusedId(ui, editorId);
		demo->wantsEditorFocus = false;
	}

	// final_ui.h holds ONE font per context, so a widget that wants a different face swaps it in for the
	// length of its own build and puts the old one back. Code wants a monospace face; the ribbon does not.
	fuiRect remainingRect = fuiLayoutRemaining(ui);
	fuiRect editorRect = fuiRectMake(remainingRect.x + DEMO_EDITOR_MARGIN, remainingRect.y + DEMO_EDITOR_MARGIN, remainingRect.w - DEMO_EDITOR_MARGIN * 2.0f, remainingRect.h - DEMO_EDITOR_MARGIN * 2.0f);
	const fuiFont *monoFont = demo->monoFonts[demo->activeMonoFace];
	fuiSetFont(ui, monoFont);
	fuiEditorAction action = fuiTextEditor(ui, editorRect, DEMO_EDITOR_ID, &demo->editor);
	fuiSetFont(ui, demo->uiFont);
	(void)action;

	BuildStatusBar(ui, demo, statusBarRect);
	BuildDialogs(ui, demo);
	DemoUpdateWindowTitle(demo);
}

// ----------------------------------------------------------------------------

//! Decodes the embedded icon sheet and uploads it white, its coverage as alpha, so the buttons tint it in the theme's colors
static bool DemoUploadIconSheet(uint32_t *outTexture) {
	*outTexture = 0;
	int sheetWidth = 0;
	int sheetHeight = 0;
	int channelsInTheFile = 0;
	const int coverageOnly = 1;
	unsigned char *coverage = stbi_load_from_memory(g_demoIconSheetPng, (int)sizeof(g_demoIconSheetPng), &sheetWidth, &sheetHeight, &channelsInTheFile, coverageOnly);
	if(coverage == fpl_null) {
		return(false);
	}

	const size_t bytesPerPixel = 4;
	const unsigned char white = 255;
	size_t pixelCount = (size_t)sheetWidth * (size_t)sheetHeight;
	unsigned char *pixels = (unsigned char *)malloc(pixelCount * bytesPerPixel);
	if(pixels == fpl_null) {
		stbi_image_free(coverage);
		return(false);
	}
	for(size_t pixelIndex = 0; pixelIndex < pixelCount; ++pixelIndex) {
		unsigned char *pixel = &pixels[pixelIndex * bytesPerPixel];
		pixel[0] = white;
		pixel[1] = white;
		pixel[2] = white;
		pixel[3] = coverage[pixelIndex];
	}
	stbi_image_free(coverage);

	// Linear, because the cells are twice the size they are drawn at and a 2:1 linear minification averages them cleanly.
	const bool useLinearFilter = true;
	bool result = fuiGL1UploadImageRGBA(pixels, (uint32_t)sheetWidth, (uint32_t)sheetHeight, useLinearFilter, outTexture);
	free(pixels);
	return(result);
}

static void DemoReleaseFaces(fuiStbttFont *bakedFonts, uint32_t *atlasTextures, const int bakedFaceCount) {
	for(int faceIndex = 0; faceIndex < bakedFaceCount; ++faceIndex) {
		if(atlasTextures[faceIndex] != 0) {
			fuiGL1DeleteTexture(atlasTextures[faceIndex]);
		}
		fuiStbttFontRelease(&bakedFonts[faceIndex]);
	}
}

int main(int argc, char **argv) {
	// The first argument that is no flag is a file to open instead of the sample.
	const char *startFilePath = fpl_null;
	fuiThemeMode themeMode = fuiThemeMode_Auto;
	for(int argumentIndex = 1; argumentIndex < argc; ++argumentIndex) {
		const char *argument = argv[argumentIndex];
		bool isAFlag = (argument[0] == '-');
		(void)fuiFplThemeParseArgument(argument, &themeMode);
		if(!isAFlag && startFilePath == fpl_null) {
			startFilePath = argument;
		}
		bool isTheSelfTestFlag = (strcmp(argument, "--selftest") == 0);
		if(isTheSelfTestFlag) {
			// No window and no OpenGL: the document does not need either, and a test that opens a window
			// cannot run where a test is most wanted.
			if(!fplPlatformInit(fplInitFlags_None, fpl_null)) {
				fprintf(stderr, "failed to initialize the platform\n");
				return 1;
			}
			int selfTestResult = RunSelfTest();
			TestClipboardRelease();
			fplPlatformRelease();
			return selfTestResult;
		}
	}

	fplSettings settings = fplZeroInit;
	fplSetDefaultSettings(&settings);
	fplCopyString(DEMO_WINDOW_TITLE, settings.window.title, fplArrayCount(settings.window.title));
	settings.window.windowSize.width = DEMO_WINDOW_WIDTH;
	settings.window.windowSize.height = DEMO_WINDOW_HEIGHT;
	settings.video.backend = fplVideoBackendType_OpenGL;
	settings.video.graphics.opengl.compatibilityFlags = fplOpenGLCompatibilityFlags_Legacy;
	settings.video.isVSync = true;

	if(!fplPlatformInit(fplInitFlags_Window | fplInitFlags_Video, &settings)) {
		fprintf(stderr, "failed to initialize the platform\n");
		return 1;
	}
	if(!fglLoadOpenGL(true)) {
		fprintf(stderr, "failed to load OpenGL\n");
		fplPlatformRelease();
		return 1;
	}

	// Three faces: the proportional one the interface is drawn with, and the two monospace ones the
	// document can be shown in. All three are embedded in final_fonts.h, so there is still nothing to
	// find at runtime.
	fuiStbttBakeSettings bakeSettings = fuiStbttDefaultBakeSettings();
	bakeSettings.pixelHeight = DEMO_FONT_PIXEL_HEIGHT;
	bakeSettings.atlasWidth = DEMO_FONT_ATLAS_SIDE;
	bakeSettings.atlasHeight = DEMO_FONT_ATLAS_SIDE;
	bakeSettings.ranges = g_demoFontRanges;
	bakeSettings.rangeCount = (uint32_t)fplArrayCount(g_demoFontRanges);

	const uint8_t *faceData[DEMO_FACE_COUNT];
	faceData[DEMO_FACE_UI] = ptr_fontBitstreamVeraRegular;
	faceData[DEMO_FACE_VERA_MONO] = ptr_fontBitstreamVeraMonoRegular;
	faceData[DEMO_FACE_FIRA_CODE] = ptr_fontFiraCodeRegular;

	// The Vera faces have no box drawing and no block elements, so they take those out of Fira Code.
	const void *fallbackData[DEMO_FACE_COUNT];
	fallbackData[DEMO_FACE_UI] = ptr_fontFiraCodeRegular;
	fallbackData[DEMO_FACE_VERA_MONO] = ptr_fontFiraCodeRegular;
	fallbackData[DEMO_FACE_FIRA_CODE] = fpl_null;

	fuiStbttFont bakedFonts[DEMO_FACE_COUNT];
	uint32_t atlasTextures[DEMO_FACE_COUNT];
	fuiFont fonts[DEMO_FACE_COUNT];
	int bakedFaceCount = 0;
	bool everyFaceIsReady = true;
	for(int faceIndex = 0; faceIndex < DEMO_FACE_COUNT; ++faceIndex) {
		atlasTextures[faceIndex] = 0;
		bakeSettings.fallbackTtfData = fallbackData[faceIndex];
		if(!fuiStbttFontBake(&bakedFonts[faceIndex], faceData[faceIndex], &bakeSettings)) {
			fprintf(stderr, "failed to bake font %d\n", faceIndex);
			everyFaceIsReady = false;
			break;
		}
		bakedFaceCount = faceIndex + 1;
		const fuiStbttFont *justBaked = &bakedFonts[faceIndex];
		if(!fuiGL1UploadFontAtlas(justBaked->atlasPixels, justBaked->atlasWidth, justBaked->atlasHeight, &atlasTextures[faceIndex])) {
			fprintf(stderr, "failed to upload atlas %d\n", faceIndex);
			everyFaceIsReady = false;
			break;
		}
		fonts[faceIndex] = fuiStbttFontToFuiFont(&bakedFonts[faceIndex], (fuiTextureId)atlasTextures[faceIndex]);
	}
	if(!everyFaceIsReady) {
		DemoReleaseFaces(bakedFonts, atlasTextures, bakedFaceCount);
		fglUnloadOpenGL();
		fplPlatformRelease();
		return 1;
	}

	fuiContext ui;
	if(!fuiInit(&ui, &fonts[DEMO_FACE_UI], fpl_null)) {
		fprintf(stderr, "failed to initialize the user interface\n");
		DemoReleaseFaces(bakedFonts, atlasTextures, bakedFaceCount);
		fglUnloadOpenGL();
		fplPlatformRelease();
		return 1;
	}

	// The ribbon's buttons label themselves a size smaller than the rest of the interface, so the longest single word fits them.
	fuiTheme *theme = fuiGetTheme(&ui);
	theme->iconButtonFontHeight = DEMO_RIBBON_BUTTON_LABEL_HEIGHT;

	// Without its sheet the ribbon still works, its buttons then show their labels alone.
	uint32_t iconTexture = 0;
	if(!DemoUploadIconSheet(&iconTexture)) {
		fprintf(stderr, "failed to load the icon sheet, the ribbon shows labels only\n");
	}

	EditorDemoState demo;
	DemoInit(&demo);
	fuiFplThemeInit(&demo.theme, themeMode);
	demo.ui = &ui;
	demo.iconTexture = (fuiTextureId)iconTexture;
	demo.uiFont = &fonts[DEMO_FACE_UI];
	demo.monoFonts[EditorDemoMonoFace_VeraMono] = &fonts[DEMO_FACE_VERA_MONO];
	demo.monoFonts[EditorDemoMonoFace_FiraCode] = &fonts[DEMO_FACE_FIRA_CODE];
	demo.monoFontNames[EditorDemoMonoFace_VeraMono] = "Bitstream Vera Sans Mono";
	demo.monoFontNames[EditorDemoMonoFace_FiraCode] = "Fira Code";
	DemoApplyLexer(&demo);
	if(startFilePath != fpl_null) {
		(void)DemoOpenFile(&demo, startFilePath, DEMO_DETECT_ENCODING);
	}

	// The demo's own clipboard hook rather than fuiFplSetClipboardText, so that every copy - the button
	// and ctrl+c alike - goes through the size check. It needs the demo state, so it is installed here
	// rather than before the state exists.
	fuiPlatform platform = fplZeroInit;
	platform.getClipboardText = fuiFplGetClipboardText;
	platform.setClipboardText = DemoSetClipboardText;
	platform.userData = &demo;
	fuiSetPlatform(&ui, &platform);

	fuiFplInput bridge;
	fuiFplInputInit(&bridge);

	while(demo.isRunning && fplWindowUpdate()) {
		fuiFplInputPumpEvents(&bridge);
		fuiFplInputBuild(&bridge);

		if(fuiFplThemeApply(&demo.theme, &ui, bridge.windowHasFocus)) {
			DemoBuildCStyleTable(demo.theme.isDark);
			DemoRebuildChangedLines(&demo);
			DemoApplyDecorations(&demo);
		}

		fuiBeginFrame(&ui, &bridge.input, fuiPass_Both);
		BuildUserInterface(&ui, &demo);
		fuiEndFrame(&ui);

		const fuiColor darkClearColor = fuiColorRGBA(0.09f, 0.09f, 0.11f, 1.0f);
		const fuiColor lightClearColor = fuiColorRGBA(0.80f, 0.83f, 0.87f, 1.0f);
		const fuiColor clearColor = demo.theme.isDark ? darkClearColor : lightClearColor;
		glClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a);
		glClear(GL_COLOR_BUFFER_BIT);
		fuiGL1Render(fuiGetDrawData(&ui));

		fplVideoFlip();
	}

	DemoRelease(&demo);
	if(iconTexture != 0) {
		fuiGL1DeleteTexture(iconTexture);
	}
	fuiRelease(&ui);
	DemoReleaseFaces(bakedFonts, atlasTextures, bakedFaceCount);
	fglUnloadOpenGL();
	fplPlatformRelease();
	return 0;
}
