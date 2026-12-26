/***
fui_theme_fpl.h

--- About ---

Picks the light or the dark theme of final_ui.h from the theme of the desktop, asked with fplWindowGetTheme() of final_platform_layer.h.

final_ui.h knows nothing about a platform, so it only has the two themes and the fuiThemeMode. This header resolves fuiThemeMode_Auto.
The desktop is asked at the start and when the window gets the focus back, never every frame, because the system may take a moment to answer.
A desktop that does not tell its theme gets the dark one.

--- Getting started ---

- Include this AFTER final_platform_layer.h and final_ui.h
- Define FUI_THEME_FPL_IMPLEMENTATION in ONE translation unit before including it
- Call fuiFplThemeInit once after fplPlatformInit and fuiFplThemeApply once per frame before fuiBeginFrame

--- Usage ---

	fuiFplTheme theme;
	fuiFplThemeInit(&theme, fuiThemeMode_Auto);
	while(fplWindowUpdate()) {
		...
		if(fuiFplThemeApply(&theme, &context, bridge.windowHasFocus)) {
			UpdateMyOwnColors(theme.isDark);
		}
		fuiBeginFrame(&context, &bridge.input, fuiPass_Both);
		...
	}

--- License ---

MIT License, Copyright (c) 2017-2026 Torsten Spaete
***/

#ifndef FUI_THEME_FPL_INCLUDE_H
#define FUI_THEME_FPL_INCLUDE_H

#include <final_platform_layer.h>
#include <final_ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
* @struct fuiFplTheme
* @brief The wanted theme mode and the theme it resolved to.
* @note Only `mode` is meant to be written and only `isDark` to be read, everything else is bookkeeping.
*/
typedef struct fuiFplTheme {
	//! The wanted mode, may be changed at any time and counts from the next update
	fuiThemeMode mode;
	//! The mode the last update resolved
	fuiThemeMode resolvedMode;
	//! Whether the dark theme is the current one
	bool isDark;
	//! Whether any update has run yet
	bool isResolved;
	//! Whether the window had the focus at the last update
	bool hadFocus;
} fuiFplTheme;

/**
* @brief Prepares the theme for its first update.
* @param[out] theme Reference to the theme @ref fuiFplTheme to initialize.
* @param[in] mode The wanted mode @ref fuiThemeMode.
*/
fui_api void fuiFplThemeInit(fuiFplTheme *theme, const fuiThemeMode mode);

/**
* @brief Resolves the mode to light or dark, for an application that has colors of its own only.
* @param[in,out] theme Reference to the theme @ref fuiFplTheme.
* @param[in] windowHasFocus Whether the window has the focus, the desktop is asked again when it comes back.
* @return Returns true on the first call and whenever the theme changed between light and dark.
*/
fui_api bool fuiFplThemeUpdate(fuiFplTheme *theme, const bool windowHasFocus);

/**
* @brief Resolves the mode and puts the colors of the light or dark theme onto the context when it changed.
* @param[in,out] theme Reference to the theme @ref fuiFplTheme.
* @param[in,out] context Reference to the user interface context @ref fuiContext.
* @param[in] windowHasFocus Whether the window has the focus, the desktop is asked again when it comes back.
* @return Returns true on the first call and whenever the theme changed between light and dark, that is the moment to set colors of your own.
* @note Call this outside of a frame. The sizes of the context's theme stay as they are.
*/
fui_api bool fuiFplThemeApply(fuiFplTheme *theme, fuiContext *context, const bool windowHasFocus);

/**
* @brief Reads the command line argument --theme=auto, --theme=light or --theme=dark.
* @param[in] argument The command line argument.
* @param[out] outMode Receives the mode, unchanged when the function returns false.
* @return Returns true when the argument was one of the three.
*/
fui_api bool fuiFplThemeParseArgument(const char *argument, fuiThemeMode *outMode);

#ifdef __cplusplus
}
#endif

#endif // FUI_THEME_FPL_INCLUDE_H

// ****************************************************************************
//
// > IMPLEMENTATION
//
// ****************************************************************************
#if defined(FUI_THEME_FPL_IMPLEMENTATION) && !defined(FUI_THEME_FPL_IMPLEMENTED)
#define FUI_THEME_FPL_IMPLEMENTED

fui_api void fuiFplThemeInit(fuiFplTheme *theme, const fuiThemeMode mode) {
	fplClearStruct(theme);
	theme->mode = mode;
	theme->resolvedMode = mode;
	theme->isDark = true;
}

fui_api bool fuiFplThemeUpdate(fuiFplTheme *theme, const bool windowHasFocus) {
	const bool isFirstUpdate = !theme->isResolved;
	const bool isModeChanged = theme->mode != theme->resolvedMode;
	const bool isFocusRegained = windowHasFocus && !theme->hadFocus;
	theme->hadFocus = windowHasFocus;

	bool isDark = theme->isDark;
	if(theme->mode == fuiThemeMode_Light) {
		isDark = false;
	} else if(theme->mode == fuiThemeMode_Dark) {
		isDark = true;
	} else if(isFirstUpdate || isModeChanged || isFocusRegained) {
		// Without an answer the current theme stays, which is the dark one at the start
		fplWindowThemeType desktopTheme = fplWindowThemeType_Unknown;
		if(fplWindowGetTheme(&desktopTheme)) {
			isDark = desktopTheme != fplWindowThemeType_Light;
		}
	}

	const bool result = isFirstUpdate || (isDark != theme->isDark);
	theme->isDark = isDark;
	theme->isResolved = true;
	theme->resolvedMode = theme->mode;
	return result;
}

fui_api bool fuiFplThemeApply(fuiFplTheme *theme, fuiContext *context, const bool windowHasFocus) {
	const bool result = fuiFplThemeUpdate(theme, windowHasFocus);
	if(result) {
		const fuiTheme colors = theme->isDark ? fuiDefaultTheme() : fuiLightTheme();
		fuiTheme *contextTheme = fuiGetTheme(context);
		fuiCopyThemeColors(contextTheme, &colors);
	}
	return result;
}

fui_api bool fuiFplThemeParseArgument(const char *argument, fuiThemeMode *outMode) {
	if(fplIsStringEqual(argument, "--theme=auto")) {
		*outMode = fuiThemeMode_Auto;
	} else if(fplIsStringEqual(argument, "--theme=light")) {
		*outMode = fuiThemeMode_Light;
	} else if(fplIsStringEqual(argument, "--theme=dark")) {
		*outMode = fuiThemeMode_Dark;
	} else {
		return false;
	}
	return true;
}

#endif // FUI_THEME_FPL_IMPLEMENTATION
