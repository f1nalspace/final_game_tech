/*
Name:
	FUI_HeadlessTest

Description:
	Tests of final_ui.h without a window, a GPU or a font file.

	Every test builds frames from scripted input - a press here, a key there, some typed text - and checks what the widgets made of it.
	The input is scripted the way a hand would give it: the mouse rests over a widget for a frame before it presses, and a click into a field is followed by Ctrl+A before typing, because the click puts the caret where it lands.
	The font is a fake one of fixed width, which is all that layout and caret placement need.
	Each test prints PASS or FAIL with what it expected and what came instead, and the program exits with 1 when one failed.

Requirements:
	- C99 compiler

Build (from the repository root):
	gcc -std=c99 demos/FUI_HeadlessTest/fui_headless_test.c -I . -o fui_headless_test -lm
	./fui_headless_test

	Or with cmake:  cmake -S demos/FUI_HeadlessTest -B build/fui_headless_test && cmake --build build/fui_headless_test

License:
	MIT License, Copyright (c) 2017-2026 Torsten Spaete
*/

#define FUI_IMPLEMENTATION
#include <final_ui.h>

#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

// ----------------------------------------------------------------------------
// > Results
// ----------------------------------------------------------------------------

//! What a running test knows about itself
typedef struct TestResult {
	const char *name;
	int32_t failureCount;
} TestResult;

static void TestExpect(TestResult *result, const bool condition, const char *format, ...) {
	if(condition) {
		return;
	}
	result->failureCount += 1;
	printf("FAIL %s: ", result->name);
	va_list arguments;
	va_start(arguments, format);
	vprintf(format, arguments);
	va_end(arguments);
	printf("\n");
}

// ----------------------------------------------------------------------------
// > The host: a fake font and scripted input
// ----------------------------------------------------------------------------

//! Every glyph of the fake font is this wide, in font units
static const float testGlyphAdvance = 0.5f;
static const float testFontAscent = 0.8f;
static const float testFontDescent = 0.2f;
static const float testFontLineHeight = 1.2f;

static const int32_t testWindowWidth = 400;
static const int32_t testWindowHeight = 200;
static const float testFrameSeconds = 1.0f / 60.0f;

//! One press and release of a key inside one frame is two half transitions
static const int32_t testTapTransitionCount = 2;

static bool TestFontGetGlyph(void *userData, uint32_t codePoint, fuiGlyph *outGlyph) {
	(void)userData;
	(void)codePoint;
	fuiGlyph glyph;
	memset(&glyph, 0, sizeof(glyph));
	glyph.size = fuiV2(testGlyphAdvance, testFontAscent + testFontDescent);
	glyph.advance = testGlyphAdvance;
	*outGlyph = glyph;
	return(true);
}

//! Which passes a host builds each frame
typedef enum TestPasses {
	//! One build that interacts and draws, what most hosts do
	TestPasses_One = 0,
	//! An interacting build followed by a drawing one, for a host that has to know where the mouse is wanted before it draws
	TestPasses_Two,
} TestPasses;

//! Room for what the fake clipboard holds, a test copies a path at most
#define TEST_CLIPBOARD_CAPACITY 256

//! A context with its font, and the state of the mouse button carried from one frame to the next
typedef struct TestHost {
	fuiContext ui;
	fuiFont font;
	TestPasses passes;
	bool leftWasDown;
	//! The size of the window every frame is built for
	int32_t windowWidth;
	int32_t windowHeight;
	//! The file browser the frames build instead of the form, null for the form
	struct TestBrowser *browser;
	//! What the fake clipboard holds, once a test installed it
	char clipboard[TEST_CLIPBOARD_CAPACITY];
	size_t clipboardLength;
} TestHost;

//! What happens in one frame
typedef struct TestFrame {
	fuiVec2 mousePosition;
	bool leftIsDown;
	//! The left button pressed and released inside the frame
	bool leftIsTapped;
	//! The window takes no input in this frame, e.g. it has no focus
	bool isInactive;
	//! A key pressed and released inside the frame, fuiKey_None for none
	fuiKey tappedKey;
	//! Whether the left control key is held through the frame
	bool controlIsHeld;
	//! Whether the left shift key is held through the frame
	bool shiftIsHeld;
	//! Text typed in the frame, null for none
	const char *typedText;
} TestFrame;

static bool TestHostInit(TestHost *host, const TestPasses passes) {
	memset(host, 0, sizeof(*host));
	host->font = fuiZeroFont();
	host->font.getGlyph = TestFontGetGlyph;
	host->font.metrics.ascent = testFontAscent;
	host->font.metrics.descent = testFontDescent;
	host->font.metrics.lineHeight = testFontLineHeight;
	host->font.metrics.spaceAdvance = testGlyphAdvance;
	host->passes = passes;
	host->windowWidth = testWindowWidth;
	host->windowHeight = testWindowHeight;
	const fuiAllocator *defaultAllocator = fui_null;
	bool result = fuiInit(&host->ui, &host->font, defaultAllocator);
	return(result);
}

static void TestHostRelease(TestHost *host) {
	fuiRelease(&host->ui);
}

static size_t TestGetClipboardText(void *userData, char *destination, size_t maxDestinationLength) {
	const TestHost *host = (const TestHost *)userData;
	if(destination == fui_null) {
		return(host->clipboardLength);
	}
	if(host->clipboardLength + 1 > maxDestinationLength) {
		return(0);
	}
	memcpy(destination, host->clipboard, host->clipboardLength);
	destination[host->clipboardLength] = 0;
	return(host->clipboardLength);
}

static bool TestSetClipboardText(void *userData, const char *text, size_t textLength) {
	TestHost *host = (TestHost *)userData;
	if(textLength + 1 > sizeof(host->clipboard)) {
		return(false);
	}
	memcpy(host->clipboard, text, textLength);
	host->clipboard[textLength] = 0;
	host->clipboardLength = textLength;
	return(true);
}

//! Puts the text on the fake clipboard and hands the clipboard to the context
static void TestHostInstallClipboard(TestHost *host, const char *text) {
	size_t textLength = strlen(text);
	(void)TestSetClipboardText(host, text, textLength);
	fuiPlatform platform;
	memset(&platform, 0, sizeof(platform));
	platform.getClipboardText = TestGetClipboardText;
	platform.setClipboardText = TestSetClipboardText;
	platform.userData = host;
	fuiSetPlatform(&host->ui, &platform);
}

static fuiInput TestBuildInput(TestHost *host, const TestFrame *frame) {
	fuiInput input = fuiZeroInput();
	input.mousePosition = frame->mousePosition;
	input.windowSize.x = host->windowWidth;
	input.windowSize.y = host->windowHeight;
	input.deltaTime = testFrameSeconds;
	input.isActive = !frame->isInactive;

	bool leftChanged = (frame->leftIsDown != host->leftWasDown);
	input.mouseButtons[FUI_MOUSE_LEFT].endedDown = frame->leftIsDown;
	input.mouseButtons[FUI_MOUSE_LEFT].halfTransitionCount = leftChanged ? 1 : 0;
	if(frame->leftIsTapped) {
		input.mouseButtons[FUI_MOUSE_LEFT].halfTransitionCount = testTapTransitionCount;
	}
	host->leftWasDown = frame->leftIsDown;

	input.keys[fuiKey_LeftControl].endedDown = frame->controlIsHeld;
	input.keys[fuiKey_LeftShift].endedDown = frame->shiftIsHeld;

	if(frame->tappedKey != fuiKey_None) {
		input.keys[frame->tappedKey].endedDown = false;
		input.keys[frame->tappedKey].halfTransitionCount = testTapTransitionCount;
	}

	if(frame->typedText != fui_null) {
		size_t typedLength = strlen(frame->typedText);
		for(size_t typedIndex = 0; (typedIndex < typedLength) && (typedIndex < (size_t)FUI_MAX_TEXT_INPUT); ++typedIndex) {
			input.textInput[typedIndex] = (uint32_t)(unsigned char)frame->typedText[typedIndex];
			input.textInputLength += 1;
		}
	}
	return(input);
}

// ----------------------------------------------------------------------------
// > A form of two numeric fields
// ----------------------------------------------------------------------------

static const int32_t testSmallestValue = 1;
static const int32_t testLargestValue = 16384;
static const int32_t testStepSize = 1;
static const int32_t testFirstStartValue = 100;
static const int32_t testSecondStartValue = 200;

static const float testFieldX = 10.0f;
static const float testFieldWidth = 200.0f;
static const float testFieldHeight = 28.0f;
static const float testFirstFieldY = 10.0f;
static const float testSecondFieldY = 50.0f;

//! The two fields and what the form holds, built one after the other, the first above the second
typedef struct TestForm {
	int32_t first;
	int32_t second;
	//! False builds the second field alone, as if the first one had gone away
	bool firstIsBuilt;
} TestForm;

static void TestFormInit(TestForm *form) {
	form->first = testFirstStartValue;
	form->second = testSecondStartValue;
	form->firstIsBuilt = true;
}

//! The middle of a field, which is its text and not one of its step buttons
static fuiVec2 TestFieldCenter(const float fieldY) {
	float centerX = testFieldX + testFieldWidth * 0.5f;
	float centerY = fieldY + testFieldHeight * 0.5f;
	fuiVec2 result = fuiV2(centerX, centerY);
	return(result);
}

static void TestBuildForm(TestHost *host, TestForm *form, const fuiPass pass, const fuiInput *input) {
	fuiContext *ui = &host->ui;
	fuiBeginFrame(ui, input, pass);
	if(form->firstIsBuilt) {
		fuiRect firstRect = fuiRectMake(testFieldX, testFirstFieldY, testFieldWidth, testFieldHeight);
		(void)fuiInputInt(ui, firstRect, "first", &form->first, testSmallestValue, testLargestValue, testStepSize);
	}
	fuiRect secondRect = fuiRectMake(testFieldX, testSecondFieldY, testFieldWidth, testFieldHeight);
	(void)fuiInputInt(ui, secondRect, "second", &form->second, testSmallestValue, testLargestValue, testStepSize);
	fuiEndFrame(ui);
}

// ----------------------------------------------------------------------------
// > A file browser
// ----------------------------------------------------------------------------

//! Room for the location and the name of the browser, the paths of a test are short
#define TEST_BROWSER_TEXT_CAPACITY 256

static const char *testBrowserId = "testBrowser";
static const char *testBrowserTitle = "Open";
static const char *testBrowserRows[] = { "..", "pictures", "photo.png" };
static const bool testBrowserRowIsFolder[] = { true, true, false };
static const int32_t testBrowserRowCount = 3;
//! The one file row, selected from the start, so an enter that reached the button row would open it
static const int32_t testBrowserFileRow = 2;
static const char *testBrowserStartLocation = "/start";
static const char *testBrowserStartName = "picture.png";

//! The size the library opens a file browser with, in a window large enough that it is not cut down
static const float testBrowserDialogWidth = 840.0f;
static const float testBrowserDialogHeight = 680.0f;
static const int32_t testBrowserWindowWidth = 1024;
static const int32_t testBrowserWindowHeight = 768;
//! How far right of the location field's left edge a click goes, inside the text of the start location
static const float testBrowserLocationClickInset = 12.0f;

//! A browser of three rows, and what its builds answered
typedef struct TestBrowser {
	char location[TEST_BROWSER_TEXT_CAPACITY];
	char name[TEST_BROWSER_TEXT_CAPACITY];
	int32_t selectedIndex;
	//! False builds fuiFileBrowser with the location as a label
	bool hasLocationField;
	//! Whether it names a file to write, which is what gives it the name field
	bool isSaving;
	//! Whether the first build has opened the dialog yet
	bool isOpened;
	//! The last answer other than none, and how many builds gave one
	fuiFileBrowserResult answer;
	int32_t answerCount;
} TestBrowser;

static void TestBrowserInit(TestBrowser *browser, const bool hasLocationField, const bool isSaving) {
	memset(browser, 0, sizeof(*browser));
	strcpy(browser->location, testBrowserStartLocation);
	strcpy(browser->name, testBrowserStartName);
	browser->selectedIndex = testBrowserFileRow;
	browser->hasLocationField = hasLocationField;
	browser->isSaving = isSaving;
	browser->answer = fuiFileBrowserResult_None;
}

//! The host builds the browser from now on, in a window it fits into
static void TestHostUseBrowser(TestHost *host, TestBrowser *browser) {
	host->browser = browser;
	host->windowWidth = testBrowserWindowWidth;
	host->windowHeight = testBrowserWindowHeight;
}

static void TestBuildBrowser(TestHost *host, TestBrowser *browser, const fuiPass pass, const fuiInput *input) {
	fuiContext *ui = &host->ui;
	fuiBeginFrame(ui, input, pass);
	if(!browser->isOpened) {
		fuiOpenDialog(ui, testBrowserId);
		browser->isOpened = true;
	}
	char *nameBuffer = browser->isSaving ? browser->name : fui_null;
	int32_t nameCapacity = browser->isSaving ? (int32_t)sizeof(browser->name) : 0;
	const fuiListIcons *noIcons = fui_null;
	int32_t answeredRow = -1;
	fuiFileBrowserResult browserResult;
	if(browser->hasLocationField) {
		browserResult = fuiFileBrowserEx(ui, testBrowserId, testBrowserTitle, browser->location, (int32_t)sizeof(browser->location), testBrowserRows, testBrowserRowIsFolder, testBrowserRowCount, &browser->selectedIndex, noIcons, nameBuffer, nameCapacity, &answeredRow);
	} else {
		browserResult = fuiFileBrowser(ui, testBrowserId, testBrowserTitle, browser->location, testBrowserRows, testBrowserRowIsFolder, testBrowserRowCount, &browser->selectedIndex, noIcons, nameBuffer, nameCapacity, &answeredRow);
	}
	if(browserResult != fuiFileBrowserResult_None) {
		browser->answer = browserResult;
		browser->answerCount += 1;
	}
	fuiEndFrame(ui);
}

//! A point inside the location field, the first row of the dialog's content below its title bar, in a dialog nobody has moved
static fuiVec2 TestBrowserLocationPoint(const TestHost *host) {
	const fuiTheme *theme = &host->ui.theme;
	float dialogX = ((float)host->windowWidth - testBrowserDialogWidth) * 0.5f;
	float dialogY = ((float)host->windowHeight - testBrowserDialogHeight) * 0.5f;
	float titleBarHeight = fui__PanelTitleBarHeight(&host->ui);
	float contentX = dialogX + theme->panelPaddingX;
	float contentY = dialogY + titleBarHeight + theme->panelPaddingY;
	float pointX = contentX + testBrowserLocationClickInset;
	float pointY = contentY + FUI__DIALOG_FIELD_HEIGHT * 0.5f;
	fuiVec2 result = fuiV2(pointX, pointY);
	return(result);
}

//! Whatever the host builds, the browser when it has one and the form otherwise
static void TestBuildScene(TestHost *host, TestForm *form, const fuiPass pass, const fuiInput *input) {
	if(host->browser != fui_null) {
		TestBuildBrowser(host, host->browser, pass, input);
	} else {
		TestBuildForm(host, form, pass, input);
	}
}

static void TestRunFrame(TestHost *host, TestForm *form, const TestFrame *frame) {
	fuiInput input = TestBuildInput(host, frame);
	if(host->passes == TestPasses_Two) {
		TestBuildScene(host, form, fuiPass_Interact, &input);
		TestBuildScene(host, form, fuiPass_Draw, &input);
	} else {
		TestBuildScene(host, form, fuiPass_Both, &input);
	}
}

//! A frame in which nothing happens, with the mouse resting where it is
static void TestIdle(TestHost *host, TestForm *form, const fuiVec2 mousePosition) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = mousePosition;
	TestRunFrame(host, form, &frame);
}

//! The mouse comes to rest over the position for a frame, as a real one does, because hovering is resolved against the frame before. Then a press in one frame and the release in the next
static void TestClick(TestHost *host, TestForm *form, const fuiVec2 position) {
	TestIdle(host, form, position);
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = position;
	frame.leftIsDown = true;
	TestRunFrame(host, form, &frame);
	frame.leftIsDown = false;
	TestRunFrame(host, form, &frame);
}

static void TestType(TestHost *host, TestForm *form, const fuiVec2 mousePosition, const char *text) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = mousePosition;
	frame.typedText = text;
	TestRunFrame(host, form, &frame);
}

//! Ctrl+A, which selects all of a text field, so what is typed next replaces it
static void TestSelectAll(TestHost *host, TestForm *form, const fuiVec2 mousePosition) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = mousePosition;
	frame.controlIsHeld = true;
	frame.tappedKey = fuiKey_A;
	TestRunFrame(host, form, &frame);
}

static void TestTapKey(TestHost *host, TestForm *form, const fuiVec2 mousePosition, const fuiKey key) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = mousePosition;
	frame.tappedKey = key;
	TestRunFrame(host, form, &frame);
}

//! A key tapped with Ctrl held, such as Ctrl+C for a copy
static void TestTapControlKey(TestHost *host, TestForm *form, const fuiVec2 mousePosition, const fuiKey key) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = mousePosition;
	frame.controlIsHeld = true;
	frame.tappedKey = key;
	TestRunFrame(host, form, &frame);
}

// ----------------------------------------------------------------------------
// > Numeric fields
// ----------------------------------------------------------------------------

//! Tab out of a field that is typed into reads the number back and gives the keyboard to the next field
static void TestTabMovesOnFromATypedNumber(TestResult *result) {
	const int32_t typedFirst = 1234;
	const int32_t typedSecond = 77;
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestForm form;
	TestFormInit(&form);
	fuiVec2 firstCenter = TestFieldCenter(testFirstFieldY);

	TestClick(&host, &form, firstCenter);
	TestSelectAll(&host, &form, firstCenter);
	TestType(&host, &form, firstCenter, "1234");
	TestTapKey(&host, &form, firstCenter, fuiKey_Tab);
	TestIdle(&host, &form, firstCenter);
	TestExpect(result, form.first == typedFirst, "expected tab to read back %d into the first field, it holds %d", typedFirst, form.first);

	// The keyboard is in the second field now, so typing and enter end up there.
	TestType(&host, &form, firstCenter, "77");
	TestTapKey(&host, &form, firstCenter, fuiKey_Return);
	TestIdle(&host, &form, firstCenter);
	TestExpect(result, form.second == typedSecond, "expected the typing after tab to land in the second field as %d, it holds %d and the first holds %d", typedSecond, form.second, form.first);
	TestHostRelease(&host);
}

//! A click from a field that is typed into straight into the field built AFTER it reads the number back
static void TestClickIntoALaterFieldKeepsTheNumber(TestResult *result, const TestPasses passes) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, passes);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestForm form;
	TestFormInit(&form);
	fuiVec2 firstCenter = TestFieldCenter(testFirstFieldY);
	fuiVec2 secondCenter = TestFieldCenter(testSecondFieldY);

	// More than the range holds, so the number comes back clamped.
	TestClick(&host, &form, firstCenter);
	TestSelectAll(&host, &form, firstCenter);
	TestType(&host, &form, firstCenter, "99999");
	TestClick(&host, &form, secondCenter);
	TestIdle(&host, &form, secondCenter);
	TestExpect(result, form.first == testLargestValue, "expected the first field to read back 99999 clamped to %d, it holds %d", testLargestValue, form.first);
	bool secondIsTypedInto = fuiIsTypingANumber(&host.ui);
	TestExpect(result, secondIsTypedInto && (form.second == testSecondStartValue), "expected the second field to be typed into and still hold %d, it holds %d", testSecondStartValue, form.second);
	TestHostRelease(&host);
}

//! A click from a field that is typed into straight into the field built BEFORE it reads the number back
static void TestClickIntoAnEarlierFieldKeepsTheNumber(TestResult *result) {
	const int32_t typedSecond = 4321;
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestForm form;
	TestFormInit(&form);
	fuiVec2 firstCenter = TestFieldCenter(testFirstFieldY);
	fuiVec2 secondCenter = TestFieldCenter(testSecondFieldY);

	TestClick(&host, &form, secondCenter);
	TestSelectAll(&host, &form, secondCenter);
	TestType(&host, &form, secondCenter, "4321");
	TestClick(&host, &form, firstCenter);
	TestIdle(&host, &form, firstCenter);
	TestExpect(result, form.second == typedSecond, "expected the second field to read back %d, it holds %d", typedSecond, form.second);
	TestExpect(result, form.first == testFirstStartValue, "expected the first field to still hold %d, it holds %d", testFirstStartValue, form.first);
	TestHostRelease(&host);
}

//! A field that is not built again right after its edit was taken over never reads the text back, not even when it comes back later
static void TestPutAsideTextExpires(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestForm form;
	TestFormInit(&form);
	fuiVec2 firstCenter = TestFieldCenter(testFirstFieldY);
	fuiVec2 secondCenter = TestFieldCenter(testSecondFieldY);

	TestClick(&host, &form, firstCenter);
	TestSelectAll(&host, &form, firstCenter);
	TestType(&host, &form, firstCenter, "555");

	// The press takes the edit over while the first field is still built, and with the release the first field is gone.
	TestIdle(&host, &form, secondCenter);
	TestFrame press;
	memset(&press, 0, sizeof(press));
	press.mousePosition = secondCenter;
	press.leftIsDown = true;
	TestRunFrame(&host, &form, &press);
	form.firstIsBuilt = false;
	TestIdle(&host, &form, secondCenter);
	TestIdle(&host, &form, secondCenter);

	form.firstIsBuilt = true;
	TestIdle(&host, &form, secondCenter);
	TestIdle(&host, &form, secondCenter);
	TestExpect(result, form.first == testFirstStartValue, "expected the first field to keep %d after it was gone for a frame, it holds %d", testFirstStartValue, form.first);
	TestHostRelease(&host);
}

// ----------------------------------------------------------------------------
// > Keys and shortcuts
// ----------------------------------------------------------------------------

//! Room for a shortcut written out, the library says how much is always enough
#define TEST_SHORTCUT_TEXT_CAPACITY FUI_MAX_SHORTCUT_TEXT

//! Plus, minus and the number pad have names, so a shortcut on them can be written next to its menu row
static void TestPlusMinusKeyNames(TestResult *result) {
	typedef struct ShortcutCase {
		fuiKey key;
		uint32_t modifiers;
		const char *expectedText;
	} ShortcutCase;
	const ShortcutCase cases[] = {
		{ fuiKey_Plus, fuiModifier_Control, "Ctrl++" },
		{ fuiKey_Minus, fuiModifier_Control, "Ctrl+-" },
		{ fuiKey_NumPadAdd, fuiModifier_Control, "Ctrl+Num +" },
		{ fuiKey_NumPadSubtract, fuiModifier_Control, "Ctrl+Num -" },
		{ fuiKey_NumPad0, fuiModifier_None, "Num 0" },
		{ fuiKey_NumPad9, fuiModifier_None, "Num 9" },
		{ fuiKey_NumPadMultiply, fuiModifier_None, "Num *" },
		{ fuiKey_NumPadDivide, fuiModifier_None, "Num /" },
		{ fuiKey_NumPadDecimal, fuiModifier_None, "Num ." },
	};
	const size_t caseCount = sizeof(cases) / sizeof(cases[0]);
	for(size_t caseIndex = 0; caseIndex < caseCount; ++caseIndex) {
		const ShortcutCase *shortcutCase = &cases[caseIndex];
		fuiShortcut shortcut;
		shortcut.key = shortcutCase->key;
		shortcut.modifiers = shortcutCase->modifiers;
		char text[TEST_SHORTCUT_TEXT_CAPACITY];
		fuiShortcutToText(shortcut, text, sizeof(text));
		bool textMatches = (strcmp(text, shortcutCase->expectedText) == 0);
		TestExpect(result, textMatches, "expected the shortcut to read \"%s\", it reads \"%s\"", shortcutCase->expectedText, text);
	}
}

//! The two zoom commands of an image editor, one on the main block and one on the number pad
typedef enum TestCommandId {
	TestCommandId_ZoomIn = 1,
	TestCommandId_ZoomInWithTheNumberPad,
	TestCommandId_ZoomOut,
} TestCommandId;

static const fuiCommand testZoomCommands[] = {
	{ .id = TestCommandId_ZoomIn, .label = "Zoom In", .shortcut = { fuiKey_Plus, fuiModifier_Control } },
	{ .id = TestCommandId_ZoomInWithTheNumberPad, .label = "Zoom In", .shortcut = { fuiKey_NumPadAdd, fuiModifier_Control } },
	{ .id = TestCommandId_ZoomOut, .label = "Zoom Out", .shortcut = { fuiKey_Minus, fuiModifier_Control } },
};

//! One frame that does nothing but hand its keys to the command table, and says which command ran
static fuiCommandId TestDispatchFrame(TestHost *host, const TestFrame *frame) {
	const fuiCommandTable table = { testZoomCommands, (uint32_t)(sizeof(testZoomCommands) / sizeof(testZoomCommands[0])) };
	fuiInput input = TestBuildInput(host, frame);
	fuiBeginFrame(&host->ui, &input, fuiPass_Both);
	void *noUserData = fui_null;
	fuiCommandId result = fuiDispatchShortcuts(&host->ui, &table, noUserData);
	fuiEndFrame(&host->ui);
	return(result);
}

//! Ctrl with plus, minus and the plus of the number pad each run their own command, and plus with Ctrl and Shift runs none, because modifiers match exactly
static void TestPlusMinusShortcutsDispatch(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	typedef struct DispatchCase {
		const char *name;
		fuiKey key;
		bool shiftIsHeld;
		fuiCommandId expectedCommand;
	} DispatchCase;
	const DispatchCase cases[] = {
		{ "Ctrl++", fuiKey_Plus, false, TestCommandId_ZoomIn },
		{ "Ctrl+Num +", fuiKey_NumPadAdd, false, TestCommandId_ZoomInWithTheNumberPad },
		{ "Ctrl+-", fuiKey_Minus, false, TestCommandId_ZoomOut },
		{ "Ctrl+Shift++", fuiKey_Plus, true, FUI_COMMAND_NONE },
	};
	const size_t caseCount = sizeof(cases) / sizeof(cases[0]);
	for(size_t caseIndex = 0; caseIndex < caseCount; ++caseIndex) {
		const DispatchCase *dispatchCase = &cases[caseIndex];
		TestFrame frame;
		memset(&frame, 0, sizeof(frame));
		frame.controlIsHeld = true;
		frame.shiftIsHeld = dispatchCase->shiftIsHeld;
		frame.tappedKey = dispatchCase->key;
		fuiCommandId ranCommand = TestDispatchFrame(&host, &frame);
		TestExpect(result, ranCommand == dispatchCase->expectedCommand, "expected %s to run command %d, it ran %d", dispatchCase->name, (int)dispatchCase->expectedCommand, (int)ranCommand);
	}
	TestHostRelease(&host);
}

// ----------------------------------------------------------------------------
// > File browser
// ----------------------------------------------------------------------------

//! Enter in the location field answers navigate and keeps the dialog open with the typed location, and the selected file row is not opened by the same press
static void TestBrowserEnterInTheLocationNavigates(TestResult *result) {
	const char *typedLocation = "/elsewhere";
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestBrowser browser;
	const bool withLocationField = true;
	const bool forOpening = false;
	TestBrowserInit(&browser, withLocationField, forOpening);
	TestHostUseBrowser(&host, &browser);
	TestForm *noForm = fui_null;
	fuiVec2 locationPoint = TestBrowserLocationPoint(&host);

	TestClick(&host, noForm, locationPoint);
	TestSelectAll(&host, noForm, locationPoint);
	TestType(&host, noForm, locationPoint, typedLocation);
	TestTapKey(&host, noForm, locationPoint, fuiKey_Return);
	TestIdle(&host, noForm, locationPoint);

	bool locationIsTyped = (strcmp(browser.location, typedLocation) == 0);
	TestExpect(result, locationIsTyped, "expected the location to hold \"%s\", it holds \"%s\"", typedLocation, browser.location);
	bool answeredNavigateOnce = (browser.answer == fuiFileBrowserResult_Navigate) && (browser.answerCount == 1);
	TestExpect(result, answeredNavigateOnce, "expected one answer, navigate (%d), there were %d and the last was %d", (int)fuiFileBrowserResult_Navigate, browser.answerCount, (int)browser.answer);
	bool dialogIsOpen = fuiDialogIsOpen(&host.ui, testBrowserId);
	TestExpect(result, dialogIsOpen, "expected the dialog to stay open after navigate");
	fuiId focusedId = fuiGetFocusedId(&host.ui);
	TestExpect(result, focusedId == FUI_ID_NONE, "expected enter to give the keyboard up");
	TestHostRelease(&host);
}

//! Ctrl+C with nothing selected copies the whole location, and Ctrl+V over all of it puts the clipboard in its place
static void TestBrowserLocationCopiesAndPastes(TestResult *result) {
	const char *pastedLocation = "/from/the/clipboard";
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestHostInstallClipboard(&host, "");
	TestBrowser browser;
	const bool withLocationField = true;
	const bool forOpening = false;
	TestBrowserInit(&browser, withLocationField, forOpening);
	TestHostUseBrowser(&host, &browser);
	TestForm *noForm = fui_null;
	fuiVec2 locationPoint = TestBrowserLocationPoint(&host);

	TestClick(&host, noForm, locationPoint);
	TestTapControlKey(&host, noForm, locationPoint, fuiKey_C);
	bool locationIsCopied = (strcmp(host.clipboard, testBrowserStartLocation) == 0);
	TestExpect(result, locationIsCopied, "expected Ctrl+C to copy \"%s\", the clipboard holds \"%s\"", testBrowserStartLocation, host.clipboard);

	size_t pastedLength = strlen(pastedLocation);
	(void)TestSetClipboardText(&host, pastedLocation, pastedLength);
	TestSelectAll(&host, noForm, locationPoint);
	TestTapControlKey(&host, noForm, locationPoint, fuiKey_V);
	TestIdle(&host, noForm, locationPoint);
	bool locationIsPasted = (strcmp(browser.location, pastedLocation) == 0);
	TestExpect(result, locationIsPasted, "expected Ctrl+V to put \"%s\" into the location, it holds \"%s\"", pastedLocation, browser.location);
	TestExpect(result, browser.answerCount == 0, "expected no answer while copying and pasting, there were %d", browser.answerCount);
	TestHostRelease(&host);
}

//! A saving browser still saves on enter while the location field does not have the keyboard, and keeps the name and the location as they were
static void TestBrowserEnterElsewhereStillSaves(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestBrowser browser;
	const bool withLocationField = true;
	const bool forSaving = true;
	TestBrowserInit(&browser, withLocationField, forSaving);
	TestHostUseBrowser(&host, &browser);
	TestForm *noForm = fui_null;
	fuiVec2 locationPoint = TestBrowserLocationPoint(&host);

	TestIdle(&host, noForm, locationPoint);
	TestTapKey(&host, noForm, locationPoint, fuiKey_Return);
	TestIdle(&host, noForm, locationPoint);

	bool answeredAcceptOnce = (browser.answer == fuiFileBrowserResult_Accept) && (browser.answerCount == 1);
	TestExpect(result, answeredAcceptOnce, "expected one answer, accept (%d), there were %d and the last was %d", (int)fuiFileBrowserResult_Accept, browser.answerCount, (int)browser.answer);
	bool nameIsKept = (strcmp(browser.name, testBrowserStartName) == 0);
	bool locationIsKept = (strcmp(browser.location, testBrowserStartLocation) == 0);
	TestExpect(result, nameIsKept && locationIsKept, "expected \"%s\" in \"%s\", it is \"%s\" in \"%s\"", testBrowserStartName, testBrowserStartLocation, browser.name, browser.location);
	TestHostRelease(&host);
}

//! Escape in the location field cancels the dialog, the same as in the name field
static void TestBrowserEscapeInTheLocationCancels(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestBrowser browser;
	const bool withLocationField = true;
	const bool forOpening = false;
	TestBrowserInit(&browser, withLocationField, forOpening);
	TestHostUseBrowser(&host, &browser);
	TestForm *noForm = fui_null;
	fuiVec2 locationPoint = TestBrowserLocationPoint(&host);

	TestClick(&host, noForm, locationPoint);
	TestType(&host, noForm, locationPoint, "x");
	TestTapKey(&host, noForm, locationPoint, fuiKey_Escape);
	TestIdle(&host, noForm, locationPoint);

	bool answeredCancelOnce = (browser.answer == fuiFileBrowserResult_Cancel) && (browser.answerCount == 1);
	TestExpect(result, answeredCancelOnce, "expected one answer, cancel (%d), there were %d and the last was %d", (int)fuiFileBrowserResult_Cancel, browser.answerCount, (int)browser.answer);
	bool dialogIsOpen = fuiDialogIsOpen(&host.ui, testBrowserId);
	TestExpect(result, !dialogIsOpen, "expected escape to close the dialog");
	TestHostRelease(&host);
}

//! fuiFileBrowser keeps the location a label that typing does not reach, and enter opens the selected file as before
static void TestBrowserLabelOpensOnEnter(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestBrowser browser;
	const bool withLocationLabel = false;
	const bool forOpening = false;
	TestBrowserInit(&browser, withLocationLabel, forOpening);
	TestHostUseBrowser(&host, &browser);
	TestForm *noForm = fui_null;
	fuiVec2 locationPoint = TestBrowserLocationPoint(&host);

	TestClick(&host, noForm, locationPoint);
	TestType(&host, noForm, locationPoint, "x");
	TestTapKey(&host, noForm, locationPoint, fuiKey_Return);
	TestIdle(&host, noForm, locationPoint);

	bool locationIsKept = (strcmp(browser.location, testBrowserStartLocation) == 0);
	TestExpect(result, locationIsKept, "expected the label to stay \"%s\", it is \"%s\"", testBrowserStartLocation, browser.location);
	bool answeredAcceptOnce = (browser.answer == fuiFileBrowserResult_Accept) && (browser.answerCount == 1);
	TestExpect(result, answeredAcceptOnce, "expected one answer, accept (%d), there were %d and the last was %d", (int)fuiFileBrowserResult_Accept, browser.answerCount, (int)browser.answer);
	bool dialogIsOpen = fuiDialogIsOpen(&host.ui, testBrowserId);
	TestExpect(result, !dialogIsOpen, "expected the opening accept to close the dialog");
	TestHostRelease(&host);
}

// ----------------------------------------------------------------------------
// > The click that activates the window
// ----------------------------------------------------------------------------

static const fuiRect testButtonRect = { 10.0f, 10.0f, 120.0f, 28.0f };

//! One frame with a single button, counting its clicks
static void TestRunButtonFrame(TestHost *host, const TestFrame *frame, int32_t *clickCount) {
	fuiInput input = TestBuildInput(host, frame);
	bool isTwoPasses = (host->passes == TestPasses_Two);
	fuiPass firstPass = isTwoPasses ? fuiPass_Interact : fuiPass_Both;
	fuiBeginFrame(&host->ui, &input, firstPass);
	bool wasClicked = fuiButton(&host->ui, testButtonRect, "OK");
	fuiEndFrame(&host->ui);
	if(wasClicked) {
		*clickCount += 1;
	}
	if(isTwoPasses) {
		fuiBeginFrame(&host->ui, &input, fuiPass_Draw);
		bool wasClickedInTheDrawPass = fuiButton(&host->ui, testButtonRect, "OK");
		fuiEndFrame(&host->ui);
		if(wasClickedInTheDrawPass) {
			*clickCount += 1;
		}
	}
}

//! The mouse rests over the button of a window without focus, which hovers nothing. The press comes in the frame the window gets the focus, the release in a later one
static void TestClickThatActivatesPressesTheButton(TestResult *result, const TestPasses passes) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, passes);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	fuiVec2 buttonCenter = fuiRectCenter(testButtonRect);
	int32_t clickCount = 0;
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = buttonCenter;
	frame.isInactive = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.isInactive = false;
	frame.leftIsDown = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.leftIsDown = false;
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestExpect(result, clickCount == 1, "expected the click that activates the window to click the button once, it clicked %d times", clickCount);
	TestHostRelease(&host);
}

//! A click shorter than a frame activates the window, and the input is inactive again in the next frame, as without a window manager that would hand over the focus
static void TestShortClickThatActivatesPressesTheButton(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	fuiVec2 buttonCenter = fuiRectCenter(testButtonRect);
	int32_t clickCount = 0;
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = buttonCenter;
	frame.isInactive = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.isInactive = false;
	frame.leftIsTapped = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.isInactive = true;
	frame.leftIsTapped = false;
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestExpect(result, clickCount == 1, "expected the short click that activates the window to click the button once, it clicked %d times", clickCount);
	TestHostRelease(&host);
}

//! Without active input a press and its release do nothing
static void TestClickWithoutActiveInputDoesNothing(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	fuiVec2 buttonCenter = fuiRectCenter(testButtonRect);
	int32_t clickCount = 0;
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = buttonCenter;
	frame.isInactive = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.leftIsDown = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.leftIsDown = false;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.leftIsTapped = true;
	TestRunButtonFrame(&host, &frame, &clickCount);
	frame.leftIsTapped = false;
	TestRunButtonFrame(&host, &frame, &clickCount);
	TestExpect(result, clickCount == 0, "expected no click without active input, it clicked %d times", clickCount);
	TestHostRelease(&host);
}

// ----------------------------------------------------------------------------
// > Icon buttons
// ----------------------------------------------------------------------------

static const fuiRect testIconButtonRect = { 10.0f, 10.0f, 72.0f, 72.0f };

//! The texture the fake icon is drawn from, nothing samples it
static const fuiTextureId testIconTexture = (fuiTextureId)7;

//! Where the mouse rests when it is over nothing
static const fuiVec2 testMouseOverNothing = { 300.0f, 150.0f };

//! What one icon button frame builds
typedef struct TestIconButton {
	const char *label;
	bool hasIcon;
	bool isToggle;
	bool isActive;
	bool enabled;
	fuiRect rect;
} TestIconButton;

static TestIconButton TestIconButtonDefault(const char *label) {
	TestIconButton result;
	memset(&result, 0, sizeof(result));
	result.label = label;
	result.hasIcon = true;
	result.enabled = true;
	result.rect = testIconButtonRect;
	return(result);
}

//! One frame with one icon button or toggle, counting its clicks
static void TestRunIconButtonFrame(TestHost *host, const TestFrame *frame, const TestIconButton *button, int32_t *clickCount) {
	fuiIcon icon;
	memset(&icon, 0, sizeof(icon));
	icon.texture = testIconTexture;
	icon.uvMax = fuiV2(0.5f, 0.5f);
	const fuiIcon *iconOrNone = button->hasIcon ? &icon : fui_null;

	fuiInput input = TestBuildInput(host, frame);
	fuiBeginFrame(&host->ui, &input, fuiPass_Both);
	bool wasClicked = false;
	if(button->isToggle) {
		wasClicked = fuiIconToggle(&host->ui, button->rect, button->label, iconOrNone, button->isActive, button->enabled);
	} else {
		wasClicked = fuiIconButton(&host->ui, button->rect, button->label, iconOrNone, button->enabled);
	}
	fuiEndFrame(&host->ui);
	if(wasClicked) {
		*clickCount += 1;
	}
}

//! Builds one frame with the mouse away from the button, so the draw data shows it at rest
static const fuiDrawData *TestDrawIconButtonAtRest(TestHost *host, const TestIconButton *button) {
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = testMouseOverNothing;
	int32_t ignoredClicks = 0;
	TestRunIconButtonFrame(host, &frame, button, &ignoredClicks);
	const fuiDrawData *result = fuiGetDrawData(&host->ui);
	return(result);
}

//! The image command of the fake icon, or null when none was drawn
static const fuiDrawCommand *TestFindIconCommand(const fuiDrawData *drawData) {
	for(uint32_t commandIndex = 0; commandIndex < drawData->commandCount; ++commandIndex) {
		const fuiDrawCommand *command = &drawData->commands[commandIndex];
		if(command->kind == fuiDrawKind_Image && command->texture == testIconTexture) {
			return(command);
		}
	}
	return(fui_null);
}

//! How many text commands were drawn, and the first and the last of them
static uint32_t TestFindTextCommands(const fuiDrawData *drawData, const fuiDrawCommand **outFirst, const fuiDrawCommand **outLast) {
	uint32_t result = 0;
	*outFirst = fui_null;
	*outLast = fui_null;
	for(uint32_t commandIndex = 0; commandIndex < drawData->commandCount; ++commandIndex) {
		const fuiDrawCommand *command = &drawData->commands[commandIndex];
		if(command->kind != fuiDrawKind_Text) {
			continue;
		}
		if(result == 0) {
			*outFirst = command;
		}
		*outLast = command;
		result += 1;
	}
	return(result);
}

static bool TestColorsMatch(const fuiColor left, const fuiColor right) {
	bool result = (left.r == right.r) && (left.g == right.g) && (left.b == right.b) && (left.a == right.a);
	return(result);
}

static bool TestIsWholePixel(const float value) {
	float truncated = (float)(int32_t)value;
	bool result = (truncated == value);
	return(result);
}

//! Rests over the button for a frame, presses in the next and releases in the one after
static int32_t TestClickIconButton(TestHost *host, const TestIconButton *button) {
	fuiVec2 buttonCenter = fuiRectCenter(button->rect);
	int32_t clickCount = 0;
	TestFrame frame;
	memset(&frame, 0, sizeof(frame));
	frame.mousePosition = buttonCenter;
	TestRunIconButtonFrame(host, &frame, button, &clickCount);
	frame.leftIsDown = true;
	TestRunIconButtonFrame(host, &frame, button, &clickCount);
	frame.leftIsDown = false;
	TestRunIconButtonFrame(host, &frame, button, &clickCount);
	TestRunIconButtonFrame(host, &frame, button, &clickCount);
	return(clickCount);
}

//! A click clicks an icon button once, and a disabled one never
static void TestIconButtonClicks(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestIconButton button = TestIconButtonDefault("Open");
	int32_t enabledClicks = TestClickIconButton(&host, &button);
	TestExpect(result, enabledClicks == 1, "expected one click, it clicked %d times", enabledClicks);
	button.enabled = false;
	int32_t disabledClicks = TestClickIconButton(&host, &button);
	TestExpect(result, disabledClicks == 0, "expected a disabled icon button never to click, it clicked %d times", disabledClicks);
	TestHostRelease(&host);
}

//! The icon is a whole pixel square of the theme's size, tinted in the text color, and the label sits under it in the label height
static void TestIconButtonDrawsIconAndLabel(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	const fuiTheme *theme = fuiGetTheme(&host.ui);
	TestIconButton button = TestIconButtonDefault("Open");
	const fuiDrawData *drawData = TestDrawIconButtonAtRest(&host, &button);
	const fuiDrawCommand *iconCommand = TestFindIconCommand(drawData);
	TestExpect(result, iconCommand != fui_null, "expected the icon to be drawn");
	if(iconCommand != fui_null) {
		fuiRect iconRect = iconCommand->payload.image.rect;
		bool isSquare = (iconRect.w == iconRect.h);
		TestExpect(result, isSquare && iconRect.w == theme->iconButtonIconSize, "expected a square of %.1f, it is %.1f x %.1f", (double)theme->iconButtonIconSize, (double)iconRect.w, (double)iconRect.h);
		bool isOnWholePixels = TestIsWholePixel(iconRect.x) && TestIsWholePixel(iconRect.y);
		TestExpect(result, isOnWholePixels, "expected the icon on whole pixels, it is at %.2f, %.2f", (double)iconRect.x, (double)iconRect.y);
		bool isInside = (iconRect.x >= button.rect.x) && (iconRect.y >= button.rect.y) && (iconRect.x + iconRect.w <= button.rect.x + button.rect.w) && (iconRect.y + iconRect.h <= button.rect.y + button.rect.h);
		TestExpect(result, isInside, "expected the icon inside the button");
		bool isTinted = TestColorsMatch(iconCommand->payload.image.color, theme->textColor);
		TestExpect(result, isTinted, "expected the icon tinted in the text color");
	}

	const fuiDrawCommand *firstText = fui_null;
	const fuiDrawCommand *lastText = fui_null;
	uint32_t textCount = TestFindTextCommands(drawData, &firstText, &lastText);
	TestExpect(result, textCount == 1, "expected one line of label, there are %u", (unsigned)textCount);
	if(firstText != fui_null && iconCommand != fui_null) {
		float iconBottom = iconCommand->payload.image.rect.y + iconCommand->payload.image.rect.h;
		TestExpect(result, firstText->payload.text.position.y >= iconBottom, "expected the label under the icon");
		TestExpect(result, firstText->payload.text.pixelHeight == theme->iconButtonFontHeight, "expected the label in the icon button label height");
	}

	// Disabled, the icon and the label take the muted color.
	button.enabled = false;
	drawData = TestDrawIconButtonAtRest(&host, &button);
	iconCommand = TestFindIconCommand(drawData);
	textCount = TestFindTextCommands(drawData, &firstText, &lastText);
	bool iconIsMuted = (iconCommand != fui_null) && TestColorsMatch(iconCommand->payload.image.color, theme->textMutedColor);
	bool labelIsMuted = (firstText != fui_null) && TestColorsMatch(firstText->payload.text.color, theme->textMutedColor);
	TestExpect(result, iconIsMuted && labelIsMuted, "expected a disabled icon button to draw icon and label muted");
	TestHostRelease(&host);
}

//! A label too wide for one line is broken onto two at a space, and the icon shrinks to leave them room
static void TestIconButtonBreaksALongLabel(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	const fuiTheme *theme = fuiGetTheme(&host.ui);
	TestIconButton button = TestIconButtonDefault("Save as UTF-8");
	const fuiDrawData *drawData = TestDrawIconButtonAtRest(&host, &button);
	const fuiDrawCommand *firstText = fui_null;
	const fuiDrawCommand *lastText = fui_null;
	uint32_t textCount = TestFindTextCommands(drawData, &firstText, &lastText);
	TestExpect(result, textCount == 2, "expected the label on two lines, it is on %u", (unsigned)textCount);
	const fuiDrawCommand *iconCommand = TestFindIconCommand(drawData);
	TestExpect(result, iconCommand != fui_null, "expected the icon to be drawn");
	if(textCount == 2 && iconCommand != fui_null) {
		fuiRect iconRect = iconCommand->payload.image.rect;
		TestExpect(result, iconRect.w < theme->iconButtonIconSize, "expected the icon to shrink below %.1f, it is %.1f", (double)theme->iconButtonIconSize, (double)iconRect.w);
		bool linesFollow = (lastText->payload.text.position.y > firstText->payload.text.position.y) && (firstText->payload.text.position.y >= iconRect.y + iconRect.h);
		TestExpect(result, linesFollow, "expected the two lines under the icon, one below the other");
		float lineBottom = lastText->payload.text.position.y + theme->iconButtonFontHeight;
		TestExpect(result, lineBottom <= button.rect.y + button.rect.h, "expected the second line inside the button");
	}
	TestHostRelease(&host);
}

//! Without an icon the button draws its label alone and no image at all
static void TestIconButtonWithoutAnIcon(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	TestIconButton button = TestIconButtonDefault("Open");
	button.hasIcon = false;
	const fuiDrawData *drawData = TestDrawIconButtonAtRest(&host, &button);
	const fuiDrawCommand *iconCommand = TestFindIconCommand(drawData);
	TestExpect(result, iconCommand == fui_null, "expected no image without an icon");
	const fuiDrawCommand *firstText = fui_null;
	const fuiDrawCommand *lastText = fui_null;
	uint32_t textCount = TestFindTextCommands(drawData, &firstText, &lastText);
	TestExpect(result, textCount == 1, "expected the label, there are %u lines", (unsigned)textCount);
	TestHostRelease(&host);
}

//! Two equal buttons tall enough for two lines draw their icons alike, whether the label needs one line or two
static void TestIconButtonsLineUpTheirIcons(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	const fuiTheme *theme = fuiGetTheme(&host.ui);
	const float tallEnough = 120.0f;
	TestIconButton shortLabel = TestIconButtonDefault("Open");
	shortLabel.rect.h = tallEnough;
	TestIconButton longLabel = TestIconButtonDefault("Save as UTF-8");
	longLabel.rect.h = tallEnough;

	const fuiDrawData *drawData = TestDrawIconButtonAtRest(&host, &shortLabel);
	const fuiDrawCommand *iconCommand = TestFindIconCommand(drawData);
	fuiRect shortIconRect = (iconCommand != fui_null) ? iconCommand->payload.image.rect : fuiRectMake(0.0f, 0.0f, 0.0f, 0.0f);
	drawData = TestDrawIconButtonAtRest(&host, &longLabel);
	iconCommand = TestFindIconCommand(drawData);
	fuiRect longIconRect = (iconCommand != fui_null) ? iconCommand->payload.image.rect : fuiRectMake(0.0f, 0.0f, 0.0f, 0.0f);

	bool linesUp = (shortIconRect.y == longIconRect.y) && (shortIconRect.w == longIconRect.w) && (shortIconRect.w == theme->iconButtonIconSize);
	TestExpect(result, linesUp, "expected both icons at %.1f in full size, they are at %.1f (%.1f) and %.1f (%.1f)", (double)shortIconRect.y, (double)shortIconRect.y, (double)shortIconRect.w, (double)longIconRect.y, (double)longIconRect.w);
	TestHostRelease(&host);
}

//! A lit toggle is drawn pushed in with its icon in the accent color, and a click reports itself without switching anything
static void TestIconToggleIsLitWhileActive(TestResult *result) {
	TestHost host;
	bool hostIsReady = TestHostInit(&host, TestPasses_One);
	TestExpect(result, hostIsReady, "expected the context to come up");
	if(!hostIsReady) {
		return;
	}
	const fuiTheme *theme = fuiGetTheme(&host.ui);
	TestIconButton toggle = TestIconButtonDefault("Word wrap");
	toggle.isToggle = true;
	const fuiDrawData *drawData = TestDrawIconButtonAtRest(&host, &toggle);
	const fuiDrawCommand *iconCommand = TestFindIconCommand(drawData);
	fuiRect restingIconRect = (iconCommand != fui_null) ? iconCommand->payload.image.rect : fuiRectMake(0.0f, 0.0f, 0.0f, 0.0f);
	toggle.isActive = true;
	drawData = TestDrawIconButtonAtRest(&host, &toggle);
	iconCommand = TestFindIconCommand(drawData);
	TestExpect(result, iconCommand != fui_null, "expected the icon to be drawn");
	if(iconCommand != fui_null) {
		fuiRect litIconRect = iconCommand->payload.image.rect;
		float shiftX = litIconRect.x - restingIconRect.x;
		float shiftY = litIconRect.y - restingIconRect.y;
		bool isPushedIn = (shiftX > 0.0f) && (shiftY > 0.0f) && (shiftX <= theme->widgetPressOffset + 1.0f);
		TestExpect(result, isPushedIn, "expected a lit toggle pushed in, its icon moved by %.2f, %.2f", (double)shiftX, (double)shiftY);
		bool iconIsLit = TestColorsMatch(iconCommand->payload.image.color, theme->accentColor);
		TestExpect(result, iconIsLit, "expected the icon of a lit toggle in the accent color");
	}
	const fuiDrawCommand *firstText = fui_null;
	const fuiDrawCommand *lastText = fui_null;
	(void)TestFindTextCommands(drawData, &firstText, &lastText);
	bool labelStaysReadable = (firstText != fui_null) && TestColorsMatch(firstText->payload.text.color, theme->textColor);
	TestExpect(result, labelStaysReadable, "expected the label of a lit toggle in the text color");
	int32_t clickCount = TestClickIconButton(&host, &toggle);
	TestExpect(result, clickCount == 1 && toggle.isActive, "expected one click reported and the setting left to the caller, it clicked %d times", clickCount);
	TestHostRelease(&host);
}

// ----------------------------------------------------------------------------
// > Main
// ----------------------------------------------------------------------------

//! One test and its name
typedef struct TestEntry {
	const char *name;
	void (*run)(TestResult *result);
} TestEntry;

static void TestClickIntoALaterFieldOnePass(TestResult *result) {
	TestClickIntoALaterFieldKeepsTheNumber(result, TestPasses_One);
}

static void TestClickIntoALaterFieldTwoPasses(TestResult *result) {
	TestClickIntoALaterFieldKeepsTheNumber(result, TestPasses_Two);
}

static void TestClickThatActivatesOnePass(TestResult *result) {
	TestClickThatActivatesPressesTheButton(result, TestPasses_One);
}

static void TestClickThatActivatesTwoPasses(TestResult *result) {
	TestClickThatActivatesPressesTheButton(result, TestPasses_Two);
}

static double TestLinearChannel(const float channel) {
	const double value = (double)channel;
	const double linearLimit = 0.04045;
	double result = (value <= linearLimit) ? (value / 12.92) : pow((value + 0.055) / 1.055, 2.4);
	return(result);
}

static double TestLuminance(const fuiColor color) {
	double red = TestLinearChannel(color.r);
	double green = TestLinearChannel(color.g);
	double blue = TestLinearChannel(color.b);
	double result = red * 0.2126 + green * 0.7152 + blue * 0.0722;
	return(result);
}

//! Checks the WCAG contrast of two opaque colors, from 1 for the same color to 21 for black on white
static void TestExpectContrast(TestResult *result, const char *name, const fuiColor foreground, const fuiColor background, const double minContrast) {
	const double ambient = 0.05;
	double foregroundLuminance = TestLuminance(foreground) + ambient;
	double backgroundLuminance = TestLuminance(background) + ambient;
	bool isForegroundBrighter = foregroundLuminance > backgroundLuminance;
	double contrast = isForegroundBrighter ? (foregroundLuminance / backgroundLuminance) : (backgroundLuminance / foregroundLuminance);
	TestExpect(result, contrast >= minContrast, "expected a contrast of %.1f for %s, it is %.2f", minContrast, name, contrast);
}

static void TestThemeIsReadable(TestResult *result, const fuiTheme *theme) {
	const double textContrast = 4.5;
	const double heldContrast = 4.0;
	const double mutedContrast = 3.0;
	const double markContrast = 3.0;
	TestExpectContrast(result, "text on a panel", theme->textColor, theme->panelBackgroundColor, textContrast);
	TestExpectContrast(result, "text in a field", theme->textColor, theme->widgetTrackColor, textContrast);
	TestExpectContrast(result, "text on a button", theme->textColor, theme->widgetColor, textContrast);
	TestExpectContrast(result, "text on a hovered button", theme->textColor, theme->widgetHoveredColor, textContrast);
	TestExpectContrast(result, "text on a held button", theme->textColor, theme->widgetActiveColor, heldContrast);
	TestExpectContrast(result, "text on a menu highlight", theme->textColor, theme->menuHighlightColor, textContrast);
	TestExpectContrast(result, "text in a tooltip", theme->tooltipTextColor, theme->tooltipBackgroundColor, textContrast);
	TestExpectContrast(result, "muted text on a panel", theme->textMutedColor, theme->panelBackgroundColor, mutedContrast);
	TestExpectContrast(result, "the accent on a panel", theme->accentColor, theme->panelBackgroundColor, markContrast);
	TestExpectContrast(result, "a mark in a field", theme->accentColor, theme->widgetTrackColor, markContrast);
	TestExpectContrast(result, "a knob in its track", theme->knobColor, theme->widgetTrackColor, markContrast);
	fuiColor litLabelColor = fui__LabelColorOnAccent(theme);
	TestExpectContrast(result, "a label on the accent", litLabelColor, theme->accentColor, markContrast);
}

static void TestDarkThemeIsReadable(TestResult *result) {
	fuiTheme theme = fuiDefaultTheme();
	TestThemeIsReadable(result, &theme);
}

static void TestLightThemeIsReadable(TestResult *result) {
	fuiTheme theme = fuiLightTheme();
	TestThemeIsReadable(result, &theme);
}

//! The colors come from the source and the sizes stay
static void TestCopyThemeColorsKeepsTheSizes(TestResult *result) {
	const float ownFontHeight = 31.0f;
	fuiTheme expected = fuiLightTheme();
	expected.fontHeight = ownFontHeight;
	fuiTheme theme = fuiDefaultTheme();
	theme.fontHeight = ownFontHeight;
	fuiTheme lightTheme = fuiLightTheme();
	fuiCopyThemeColors(&theme, &lightTheme);
	bool isTheSame = memcmp(&theme, &expected, sizeof(theme)) == 0;
	TestExpect(result, isTheSame, "expected every color of the light theme and the own font height");
}

static const TestEntry testEntries[] = {
	{ "theme/dark-is-readable", TestDarkThemeIsReadable },
	{ "theme/light-is-readable", TestLightThemeIsReadable },
	{ "theme/copy-colors-keeps-the-sizes", TestCopyThemeColorsKeepsTheSizes },
	{ "numeric/tab-moves-on-from-a-typed-number", TestTabMovesOnFromATypedNumber },
	{ "numeric/click-into-a-later-field-keeps-the-number", TestClickIntoALaterFieldOnePass },
	{ "numeric/click-into-a-later-field-keeps-the-number-two-passes", TestClickIntoALaterFieldTwoPasses },
	{ "numeric/click-into-an-earlier-field-keeps-the-number", TestClickIntoAnEarlierFieldKeepsTheNumber },
	{ "numeric/put-aside-text-expires", TestPutAsideTextExpires },
	{ "keys/plus-minus-names", TestPlusMinusKeyNames },
	{ "keys/plus-minus-shortcuts-dispatch", TestPlusMinusShortcutsDispatch },
	{ "browser/enter-in-the-location-navigates", TestBrowserEnterInTheLocationNavigates },
	{ "browser/location-copies-and-pastes", TestBrowserLocationCopiesAndPastes },
	{ "browser/enter-elsewhere-still-saves", TestBrowserEnterElsewhereStillSaves },
	{ "browser/escape-in-the-location-cancels", TestBrowserEscapeInTheLocationCancels },
	{ "browser/label-opens-on-enter", TestBrowserLabelOpensOnEnter },
	{ "activation/click-that-activates-presses-the-button", TestClickThatActivatesOnePass },
	{ "activation/click-that-activates-presses-the-button-two-passes", TestClickThatActivatesTwoPasses },
	{ "activation/short-click-that-activates-presses-the-button", TestShortClickThatActivatesPressesTheButton },
	{ "activation/click-without-active-input-does-nothing", TestClickWithoutActiveInputDoesNothing },
	{ "icon-button/clicks", TestIconButtonClicks },
	{ "icon-button/draws-icon-and-label", TestIconButtonDrawsIconAndLabel },
	{ "icon-button/breaks-a-long-label", TestIconButtonBreaksALongLabel },
	{ "icon-button/without-an-icon", TestIconButtonWithoutAnIcon },
	{ "icon-button/lines-up-its-icons", TestIconButtonsLineUpTheirIcons },
	{ "icon-toggle/is-lit-while-active", TestIconToggleIsLitWhileActive },
};

int main(int argc, char **argv) {
	(void)argc;
	(void)argv;
	const size_t testCount = sizeof(testEntries) / sizeof(testEntries[0]);
	int32_t failedTestCount = 0;
	for(size_t testIndex = 0; testIndex < testCount; ++testIndex) {
		const TestEntry *entry = &testEntries[testIndex];
		TestResult result;
		result.name = entry->name;
		result.failureCount = 0;
		entry->run(&result);
		if(result.failureCount == 0) {
			printf("PASS %s\n", entry->name);
		} else {
			failedTestCount += 1;
		}
	}
	int32_t passedTestCount = (int32_t)testCount - failedTestCount;
	printf("\n%d passed, %d failed\n", passedTestCount, failedTestCount);
	int exitCode = (failedTestCount == 0) ? 0 : 1;
	return(exitCode);
}
