/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | Borderless Window

Description:
	A window without decoration that draws its own title area, frame and grip.
	The window manager moves and resizes it with fplWindowBeginMoveDrag() and fplWindowBeginResizeDrag(),
	when it cannot, the demo moves and resizes the window itself.
	The smallest size comes from fplSetWindowSizeLimits(), V toggles the vertical synchronization with fplSetVideoVSync().
	The content marks every edge of the window, so a frame in an older size or a black frame during a resize is easy to see.
	Escape or the red box in the title area closes the window.

Requirements:
	- C99 Compiler
	- Final Platform Layer
	- OpenGL 1.1

Author:
	Torsten Spaete

Changelog:
	## 2026-12-19
	- Initial version

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#define FPL_IMPLEMENTATION
#define FPL_LOGGING
#define FPL_NO_VIDEO_SOFTWARE
#define FPL_NO_VIDEO_VULKAN
#define FPL_NO_AUDIO
#include <final_platform_layer.h>

#include <GL/gl.h>

#include <stdio.h>

static const uint32_t StartWindowWidth = 800;
static const uint32_t StartWindowHeight = 600;
static const uint32_t SmallestWindowWidth = 320;
static const uint32_t SmallestWindowHeight = 240;

static const int32_t TitleHeight = 32;
static const int32_t CloseBoxSize = 32;
static const int32_t GripSize = 24;
static const int32_t EdgeSize = 6;
static const int32_t EdgeMarkSize = 3;
static const int32_t CornerMarkSize = 16;
static const int32_t CheckerSize = 32;

typedef struct Color {
	float r, g, b;
} Color;

static const Color BackgroundColor = { 0.10f, 0.10f, 0.12f };
static const Color CheckerColorA = { 0.18f, 0.20f, 0.26f };
static const Color CheckerColorB = { 0.22f, 0.25f, 0.32f };
static const Color TitleColor = { 0.16f, 0.32f, 0.58f };
static const Color CloseColor = { 0.80f, 0.20f, 0.20f };
static const Color GripColor = { 0.95f, 0.75f, 0.20f };
static const Color EdgeMarkColor = { 0.20f, 0.90f, 0.30f };
static const Color CornerMarkColor = { 1.00f, 1.00f, 1.00f };

// What a press of the left button at a position does
typedef enum HitArea {
	HitArea_Content = 0,
	HitArea_Title,
	HitArea_Close,
	HitArea_Edge,
} HitArea;

typedef struct HitResult {
	HitArea area;
	fplWindowEdge edge;
} HitResult;

// The move or resize the demo does itself, when the window manager cannot
typedef struct OwnDrag {
	fplWindowPosition startWindowPosition;
	fplWindowSize startWindowSize;
	int32_t startMouseX;
	int32_t startMouseY;
	fplWindowEdge edge;
	bool isMove;
	bool isActive;
} OwnDrag;

static HitResult HitTest(const int32_t x, const int32_t y, const int32_t width, const int32_t height) {
	HitResult result = { HitArea_Content, fplWindowEdge_None };
	bool isGrip = x >= width - GripSize && y >= height - GripSize;
	if (isGrip) {
		result.area = HitArea_Edge;
		result.edge = fplWindowEdge_BottomRight;
		return(result);
	}
	bool isLeft = x < EdgeSize;
	bool isRight = x >= width - EdgeSize;
	bool isTop = y < EdgeSize;
	bool isBottom = y >= height - EdgeSize;
	if (isTop && isLeft) {
		result.edge = fplWindowEdge_TopLeft;
	} else if (isTop && isRight) {
		result.edge = fplWindowEdge_TopRight;
	} else if (isBottom && isLeft) {
		result.edge = fplWindowEdge_BottomLeft;
	} else if (isBottom && isRight) {
		result.edge = fplWindowEdge_BottomRight;
	} else if (isLeft) {
		result.edge = fplWindowEdge_Left;
	} else if (isRight) {
		result.edge = fplWindowEdge_Right;
	} else if (isTop) {
		result.edge = fplWindowEdge_Top;
	} else if (isBottom) {
		result.edge = fplWindowEdge_Bottom;
	}
	if (result.edge != fplWindowEdge_None) {
		result.area = HitArea_Edge;
		return(result);
	}
	if (y < TitleHeight) {
		bool isClose = x >= width - CloseBoxSize;
		result.area = isClose ? HitArea_Close : HitArea_Title;
	}
	return(result);
}

static const char *GetEdgeName(const fplWindowEdge edge) {
	switch (edge) {
		case fplWindowEdge_Left:
			return("left");
		case fplWindowEdge_Right:
			return("right");
		case fplWindowEdge_Top:
			return("top");
		case fplWindowEdge_Bottom:
			return("bottom");
		case fplWindowEdge_TopLeft:
			return("top left");
		case fplWindowEdge_TopRight:
			return("top right");
		case fplWindowEdge_BottomLeft:
			return("bottom left");
		case fplWindowEdge_BottomRight:
			return("bottom right");
		default:
			return("none");
	}
}

// Starts the move or resize at the window manager, or the own one when the window manager cannot do it
static void BeginDrag(OwnDrag *ownDrag, const HitResult hit, const int32_t mouseX, const int32_t mouseY) {
	bool isMove = hit.area == HitArea_Title;
	bool isStarted;
	if (isMove) {
		isStarted = fplWindowBeginMoveDrag();
		printf("Move: %s\n", isStarted ? "by the window manager" : "by the demo");
	} else {
		isStarted = fplWindowBeginResizeDrag(hit.edge);
		const char *edgeName = GetEdgeName(hit.edge);
		printf("Resize from the %s edge: %s\n", edgeName, isStarted ? "by the window manager" : "by the demo");
	}
	fflush(stdout);
	if (isStarted) {
		return;
	}
	fplClearStruct(ownDrag);
	fplGetWindowPosition(&ownDrag->startWindowPosition);
	fplGetWindowSize(&ownDrag->startWindowSize);
	ownDrag->startMouseX = mouseX;
	ownDrag->startMouseY = mouseY;
	ownDrag->edge = hit.edge;
	ownDrag->isMove = isMove;
	ownDrag->isActive = true;
}

// The mouse position is relative to the window, which moves with the own move: the press position stays under the cursor
static void UpdateOwnDrag(OwnDrag *ownDrag, const int32_t mouseX, const int32_t mouseY) {
	if (ownDrag->isMove) {
		fplWindowPosition currentPosition = fplZeroInit;
		fplGetWindowPosition(&currentPosition);
		int32_t newLeft = currentPosition.left + mouseX - ownDrag->startMouseX;
		int32_t newTop = currentPosition.top + mouseY - ownDrag->startMouseY;
		fplSetWindowPosition(newLeft, newTop);
		return;
	}
	// The own resize keeps the left and the top edge in place, so only the right and the bottom edge follow the mouse
	const fplWindowEdge edge = ownDrag->edge;
	bool isRight = edge == fplWindowEdge_Right || edge == fplWindowEdge_TopRight || edge == fplWindowEdge_BottomRight;
	bool isBottom = edge == fplWindowEdge_Bottom || edge == fplWindowEdge_BottomLeft || edge == fplWindowEdge_BottomRight;
	int32_t newWidth = (int32_t)ownDrag->startWindowSize.width;
	int32_t newHeight = (int32_t)ownDrag->startWindowSize.height;
	if (isRight) {
		newWidth += mouseX - ownDrag->startMouseX;
	}
	if (isBottom) {
		newHeight += mouseY - ownDrag->startMouseY;
	}
	newWidth = fplMax(newWidth, (int32_t)SmallestWindowWidth);
	newHeight = fplMax(newHeight, (int32_t)SmallestWindowHeight);
	fplSetWindowSize((uint32_t)newWidth, (uint32_t)newHeight);
}

static void SetColor(const Color color) {
	glColor3f(color.r, color.g, color.b);
}

static void DrawRect(const int32_t left, const int32_t top, const int32_t right, const int32_t bottom, const Color color) {
	SetColor(color);
	glBegin(GL_QUADS);
	glVertex2i(left, top);
	glVertex2i(right, top);
	glVertex2i(right, bottom);
	glVertex2i(left, bottom);
	glEnd();
}

static void DrawFrame(const int32_t width, const int32_t height) {
	glViewport(0, 0, width, height);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	const double nearPlane = -1.0;
	const double farPlane = 1.0;
	glOrtho(0.0, (double)width, (double)height, 0.0, nearPlane, farPlane);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	glClearColor(BackgroundColor.r, BackgroundColor.g, BackgroundColor.b, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	// Checker board over the whole content, it shows where the frame ends
	for (int32_t y = TitleHeight; y < height; y += CheckerSize) {
		for (int32_t x = 0; x < width; x += CheckerSize) {
			int32_t cellX = x / CheckerSize;
			int32_t cellY = y / CheckerSize;
			bool isOdd = ((cellX + cellY) & 1) != 0;
			Color cellColor = isOdd ? CheckerColorA : CheckerColorB;
			DrawRect(x, y, x + CheckerSize, y + CheckerSize, cellColor);
		}
	}

	// Title area with the close box
	DrawRect(0, 0, width, TitleHeight, TitleColor);
	DrawRect(width - CloseBoxSize, 0, width, CloseBoxSize, CloseColor);

	// Grip as a triangle in the bottom right corner
	SetColor(GripColor);
	glBegin(GL_TRIANGLES);
	glVertex2i(width, height - GripSize);
	glVertex2i(width, height);
	glVertex2i(width - GripSize, height);
	glEnd();

	// A line at every edge and a square at every corner: a frame in an older size misses them at the new edges
	DrawRect(0, 0, width, EdgeMarkSize, EdgeMarkColor);
	DrawRect(0, height - EdgeMarkSize, width, height, EdgeMarkColor);
	DrawRect(0, 0, EdgeMarkSize, height, EdgeMarkColor);
	DrawRect(width - EdgeMarkSize, 0, width, height, EdgeMarkColor);
	DrawRect(0, 0, CornerMarkSize, CornerMarkSize, CornerMarkColor);
	DrawRect(width - CornerMarkSize, 0, width, CornerMarkSize, CornerMarkColor);
	DrawRect(0, height - CornerMarkSize, CornerMarkSize, height, CornerMarkColor);
	DrawRect(width - CornerMarkSize, height - CornerMarkSize, width, height, CornerMarkColor);
}

static void UpdateTitle(const uint32_t width, const uint32_t height) {
	bool isVSync = fplIsVideoVSync();
	char title[FPL_MAX_NAME_LENGTH];
	fplStringFormat(title, fplArrayCount(title), "FPL Demo - Borderless Window - %u x %u - VSync %s (V)", width, height, isVSync ? "on" : "off");
	fplSetWindowTitle(title);
}

int main(int argc, char **args) {
	(void)argc;
	(void)args;
	fplSettings settings = fplMakeDefaultSettings();
	fplCopyString("FPL Demo - Borderless Window", settings.window.title, fplArrayCount(settings.window.title));
	settings.window.isDecorated = false;
	settings.window.isResizable = true;
	settings.window.windowSize.width = StartWindowWidth;
	settings.window.windowSize.height = StartWindowHeight;
	const uint8_t backgroundRed = (uint8_t)(BackgroundColor.r * 255.0f);
	const uint8_t backgroundGreen = (uint8_t)(BackgroundColor.g * 255.0f);
	const uint8_t backgroundBlue = (uint8_t)(BackgroundColor.b * 255.0f);
	const uint8_t opaqueAlpha = 255;
	settings.window.background = fplCreateColorRGBA(backgroundRed, backgroundGreen, backgroundBlue, opaqueAlpha);
	settings.video.backend = fplVideoBackendType_OpenGL;
	settings.video.graphics.opengl.compatibilityFlags = fplOpenGLCompatibilityFlags_Legacy;
	settings.video.isVSync = true;

	if (!fplPlatformInit(fplInitFlags_Window | fplInitFlags_Video, &settings)) {
		return(-1);
	}

	fplSetWindowSizeLimits(SmallestWindowWidth, SmallestWindowHeight, 0, 0);

	OwnDrag ownDrag = fplZeroInit;
	uint32_t titleWidth = 0;
	uint32_t titleHeight = 0;
	bool isTitleDirty = true;

	while (fplWindowUpdate()) {
		fplWindowSize windowSize = fplZeroInit;
		fplGetWindowSize(&windowSize);

		fplEvent ev;
		while (fplPollEvent(&ev)) {
			if (ev.type == fplEventType_Keyboard && ev.keyboard.type == fplKeyboardEventType_Button && ev.keyboard.buttonState == fplButtonState_Press) {
				if (ev.keyboard.mappedKey == fplKey_Escape) {
					fplWindowShutdown();
				} else if (ev.keyboard.mappedKey == fplKey_V) {
					bool isVSync = fplIsVideoVSync();
					bool isChanged = fplSetVideoVSync(!isVSync);
					printf("VSync %s: %s\n", !isVSync ? "on" : "off", isChanged ? "changed" : "not supported");
					fflush(stdout);
					isTitleDirty = true;
				}
			} else if (ev.type == fplEventType_Mouse) {
				const fplMouseEvent *mouse = &ev.mouse;
				bool isLeftButton = mouse->type == fplMouseEventType_Button && mouse->mouseButton == fplMouseButtonType_Left;
				if (isLeftButton && mouse->buttonState == fplButtonState_Press) {
					HitResult hit = HitTest(mouse->mouseX, mouse->mouseY, (int32_t)windowSize.width, (int32_t)windowSize.height);
					if (hit.area == HitArea_Close) {
						fplWindowShutdown();
					} else if (hit.area == HitArea_Title || hit.area == HitArea_Edge) {
						BeginDrag(&ownDrag, hit, mouse->mouseX, mouse->mouseY);
					}
				} else if (isLeftButton && mouse->buttonState == fplButtonState_Release) {
					ownDrag.isActive = false;
				} else if (mouse->type == fplMouseEventType_Move && ownDrag.isActive) {
					UpdateOwnDrag(&ownDrag, mouse->mouseX, mouse->mouseY);
				}
			} else if (ev.type == fplEventType_Window && ev.window.type == fplWindowEventType_Resized) {
				// Drawn in the new size right away, the window manager shows the size together with this frame
				windowSize = ev.window.size;
			}
		}

		if (isTitleDirty || windowSize.width != titleWidth || windowSize.height != titleHeight) {
			UpdateTitle(windowSize.width, windowSize.height);
			titleWidth = windowSize.width;
			titleHeight = windowSize.height;
			isTitleDirty = false;
		}

		DrawFrame((int32_t)windowSize.width, (int32_t)windowSize.height);
		fplVideoFlip();
	}

	fplPlatformRelease();
	return(0);
}
