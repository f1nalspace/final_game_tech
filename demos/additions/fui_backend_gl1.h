/***
fui_backend_gl1.h

--- About ---

A reference render backend for final_ui.h on LEGACY OpenGL: fixed function, client arrays, no shader and
no buffer object. It is the smallest backend that can exist, which is exactly why it is the one to read
first -- draining fuiDrawData is about forty lines, and everything else here is state setup.

final_ui.h emits raw pixel coordinates and hands every command its already-resolved clip rectangle, so a
backend needs to do only three things per command: set the scissor, bind a texture or none, and draw the
indices. There is no matrix in the draw data on purpose; installing the projection is the backend's job,
and it is the one place the y-down convention has to be turned back into whatever the API wants.

--- Getting started ---

- Include this AFTER a header that declares the OpenGL 1.1 entry points (final_dynamic_opengl.h will do)
- Define FUI_GL1_IMPLEMENTATION in ONE translation unit before including it
- Upload the font atlas once with fuiGL1UploadFontAtlas, and pass the texture it returns to the fuiFont
- Upload a COLORED sheet -- an icon sheet, a preview image -- with fuiGL1UploadImageRGBA instead

--- Usage ---

	uint32_t atlasTexture = 0;
	fuiGL1UploadFontAtlas(bakedFont.atlasPixels, bakedFont.atlasWidth, bakedFont.atlasHeight, &atlasTexture);
	fuiFont font = fuiStbttFontToFuiFont(&bakedFont, (fuiTextureId)atlasTexture);
	...
	fuiEndFrame(&context);
	fuiGL1Render(fuiGetDrawData(&context));
	fplVideoFlip();

--- License ---

MIT License, Copyright (c) 2017-2026 Torsten Spaete
***/

#ifndef FUI_BACKEND_GL1_INCLUDE_H
#define FUI_BACKEND_GL1_INCLUDE_H

#include <final_ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
* @brief Uploads a one channel coverage atlas as a texture this backend can draw text with.
* @param[in] alphaPixels One byte of coverage per texel, width * height of them.
* @param[in] width Width of the atlas in texels.
* @param[in] height Height of the atlas in texels.
* @param[out] outTexture Receives the OpenGL texture name.
* @return Returns true when the texture was created, false when the atlas is bigger than the texture size the driver supports.
* @note The atlas is EXPANDED to luminance-alpha on the way in, with the luminance forced to white. A
*       one channel GL_ALPHA texture would modulate the vertex color's rgb down to black, which is a
*       classic way to end up with invisible text and no idea why.
*/
fui_api bool fuiGL1UploadFontAtlas(const unsigned char *alphaPixels, const uint32_t width, const uint32_t height, uint32_t *outTexture);

/**
* @brief Uploads a four channel image as a texture this backend can draw pictures with.
* @param[in] rgbaPixels Four bytes per texel in the order red, green, blue, alpha, width * height of them.
* @param[in] width Width of the image in texels.
* @param[in] height Height of the image in texels.
* @param[in] useLinearFilter Smooths the image when it is drawn at another size, rather than keeping its texels hard.
* @param[out] outTexture Receives the OpenGL texture name.
* @return Returns true when the texture was created.
* @note The alpha is expected STRAIGHT rather than premultiplied, because that is the blend this backend
*       installs. The color a draw is tinted with modulates the texture, so the untouched picture is what
*       a white tint gives - which is the tint the list widgets draw their row icons with.
* @note A sheet cut into cells and drawn with the linear filter can pick up the edge texel of the cell
*       NEXT to it. Leave a texel of empty space between the cells, or upload the sheet unfiltered.
* @note Any size works. Where OpenGL takes powers of two only (before 2.0), the texture is made bigger and the texture coordinates are scaled while drawing.
* @note Returns false when the image is bigger than the texture size the driver supports.
*/
fui_api bool fuiGL1UploadImageRGBA(const unsigned char *rgbaPixels, const uint32_t width, const uint32_t height, const bool useLinearFilter, uint32_t *outTexture);

/**
* @brief Deletes a texture created by @ref fuiGL1UploadFontAtlas or @ref fuiGL1UploadImageRGBA.
* @param[in] texture The OpenGL texture name.
*/
fui_api void fuiGL1DeleteTexture(const uint32_t texture);

/**
* @brief Draws one finished frame of user interface.
* @param[in] drawData The draw data from @ref fuiGetDrawData.
* @note Saves and restores nothing: it assumes it owns the pipeline for the length of the call, which is
*       what a UI drawn last over a finished scene actually does.
*/
fui_api void fuiGL1Render(const fuiDrawData *drawData);

#ifdef __cplusplus
}
#endif

#endif // FUI_BACKEND_GL1_INCLUDE_H

// ****************************************************************************
//
// > IMPLEMENTATION
//
// ****************************************************************************
#if defined(FUI_GL1_IMPLEMENTATION) && !defined(FUI_GL1_IMPLEMENTED)
#define FUI_GL1_IMPLEMENTED

#include <stdlib.h>
#include <string.h>

// OpenGL 1.2, or the edge clamp extensions of 1.1 which use the same value
#define FUI__GL1_CLAMP_TO_EDGE 0x812F

// Scale from the texture coordinates of an image to the bigger power of two texture that holds it
typedef struct fui__GL1PaddedTexture {
	//! Next padded texture
	struct fui__GL1PaddedTexture *next;
	//! OpenGL texture name
	uint32_t texture;
	//! Horizontal scale of the texture coordinates
	float scaleU;
	//! Vertical scale of the texture coordinates
	float scaleV;
} fui__GL1PaddedTexture;

// Only filled on an OpenGL that takes powers of two only
static fui__GL1PaddedTexture *fui__gl1PaddedTextures = fui_null;

static bool fui__GL1IsVersionAtLeast(const int wantedMajor, const int wantedMinor) {
	const char *version = (const char *)glGetString(GL_VERSION);
	if(version == fui_null) {
		return(false);
	}
	char *majorEnd = fui_null;
	const int decimalBase = 10;
	int major = (int)strtol(version, &majorEnd, decimalBase);
	int minor = (*majorEnd == '.') ? (int)strtol(majorEnd + 1, fui_null, decimalBase) : 0;
	return((major > wantedMajor) || (major == wantedMajor && minor >= wantedMinor));
}

static bool fui__GL1HasExtension(const char *name) {
	const char *extensions = (const char *)glGetString(GL_EXTENSIONS);
	size_t nameLength = strlen(name);
	const char *found = (extensions != fui_null) ? strstr(extensions, name) : fui_null;
	while(found != fui_null) {
		const char *foundEnd = found + nameLength;
		bool startsWord = (found == extensions) || (found[-1] == ' ');
		bool endsWord = (*foundEnd == ' ') || (*foundEnd == '\0');
		if(startsWord && endsWord) {
			return(true);
		}
		found = strstr(foundEnd, name);
	}
	return(false);
}

static uint32_t fui__GL1NextPowerOfTwo(const uint32_t value) {
	const uint32_t highestPowerOfTwo = 0x80000000u;
	uint32_t result = 1;
	while(result < value && result < highestPowerOfTwo) {
		result <<= 1;
	}
	return(result);
}

// Copies the image into the top left of a bigger one and repeats its last column and row once, so the linear filter finds the edge texel there
static unsigned char *fui__GL1CreatePaddedPixels(const unsigned char *pixels, const uint32_t width, const uint32_t height, const uint32_t paddedWidth, const uint32_t paddedHeight, const size_t bytesPerTexel) {
	size_t rowSize = (size_t)width * bytesPerTexel;
	size_t paddedRowSize = (size_t)paddedWidth * bytesPerTexel;
	unsigned char *result = (unsigned char *)calloc(paddedHeight, paddedRowSize);
	if(result == fui_null) {
		return(fui_null);
	}
	for(uint32_t row = 0; row < height; ++row) {
		const unsigned char *sourceRow = pixels + (size_t)row * rowSize;
		unsigned char *targetRow = result + (size_t)row * paddedRowSize;
		memcpy(targetRow, sourceRow, rowSize);
		if(paddedWidth > width) {
			memcpy(targetRow + rowSize, sourceRow + rowSize - bytesPerTexel, bytesPerTexel);
		}
	}
	if(paddedHeight > height) {
		unsigned char *repeatedRow = result + (size_t)height * paddedRowSize;
		memcpy(repeatedRow, repeatedRow - paddedRowSize, paddedRowSize);
	}
	return(result);
}

// Creates a clamped texture out of tightly packed pixels, padded to powers of two when the driver needs it
static bool fui__GL1CreateTexture(const unsigned char *pixels, const uint32_t width, const uint32_t height, const size_t bytesPerTexel, const GLenum format, const GLint filter, uint32_t *outTexture) {
	bool takesAnySize = fui__GL1IsVersionAtLeast(2, 0) || fui__GL1HasExtension("GL_ARB_texture_non_power_of_two");
	uint32_t textureWidth = takesAnySize ? width : fui__GL1NextPowerOfTwo(width);
	uint32_t textureHeight = takesAnySize ? height : fui__GL1NextPowerOfTwo(height);

	GLint maxTextureSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
	if(maxTextureSize <= 0 || textureWidth > (uint32_t)maxTextureSize || textureHeight > (uint32_t)maxTextureSize) {
		return(false);
	}

	bool isPadded = (textureWidth != width) || (textureHeight != height);
	unsigned char *paddedPixels = fui_null;
	fui__GL1PaddedTexture *paddedTexture = fui_null;
	if(isPadded) {
		paddedPixels = fui__GL1CreatePaddedPixels(pixels, width, height, textureWidth, textureHeight, bytesPerTexel);
		paddedTexture = (fui__GL1PaddedTexture *)malloc(sizeof(fui__GL1PaddedTexture));
		if(paddedPixels == fui_null || paddedTexture == fui_null) {
			free(paddedPixels);
			free(paddedTexture);
			return(false);
		}
	}

	// Without the edge clamp the outermost half texel blends with the transparent border color
	bool hasEdgeClamp = fui__GL1IsVersionAtLeast(1, 2) || fui__GL1HasExtension("GL_EXT_texture_edge_clamp") || fui__GL1HasExtension("GL_SGIS_texture_edge_clamp");
	GLint wrapMode = hasEdgeClamp ? FUI__GL1_CLAMP_TO_EDGE : GL_CLAMP;

	GLuint textureName = 0;
	glGenTextures(1, &textureName);
	glBindTexture(GL_TEXTURE_2D, textureName);
	// Rows are byte tight rather than the four byte default, or an atlas with an odd width would come out sheared
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	const unsigned char *texturePixels = isPadded ? paddedPixels : pixels;
	glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, (GLsizei)textureWidth, (GLsizei)textureHeight, 0, format, GL_UNSIGNED_BYTE, texturePixels);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapMode);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapMode);
	glBindTexture(GL_TEXTURE_2D, 0);
	free(paddedPixels);

	if(textureName == 0) {
		free(paddedTexture);
		return(false);
	}
	if(isPadded) {
		paddedTexture->texture = (uint32_t)textureName;
		paddedTexture->scaleU = (float)width / (float)textureWidth;
		paddedTexture->scaleV = (float)height / (float)textureHeight;
		paddedTexture->next = fui__gl1PaddedTextures;
		fui__gl1PaddedTextures = paddedTexture;
	}
	*outTexture = (uint32_t)textureName;
	return(true);
}

// Scales the texture coordinates for a padded texture, every other texture gets the identity
static void fui__GL1LoadTextureMatrix(const uint32_t texture) {
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();
	for(const fui__GL1PaddedTexture *paddedTexture = fui__gl1PaddedTextures; paddedTexture != fui_null; paddedTexture = paddedTexture->next) {
		if(paddedTexture->texture == texture) {
			glScalef(paddedTexture->scaleU, paddedTexture->scaleV, 1.0f);
			break;
		}
	}
	glMatrixMode(GL_MODELVIEW);
}

fui_api bool fuiGL1UploadFontAtlas(const unsigned char *alphaPixels, const uint32_t width, const uint32_t height, uint32_t *outTexture) {
	if(alphaPixels == fui_null || outTexture == fui_null || width == 0 || height == 0) {
		return(false);
	}

	// Luminance white, alpha from the bake. Modulated against the vertex color this gives rgb = the text
	// color and a = the text alpha times the glyph's coverage, which is what anti-aliased text needs.
	size_t texelCount = (size_t)width * (size_t)height;
	unsigned char *luminanceAlpha = (unsigned char *)malloc(texelCount * 2u);
	if(luminanceAlpha == fui_null) {
		return(false);
	}
	for(size_t texelIndex = 0; texelIndex < texelCount; ++texelIndex) {
		luminanceAlpha[texelIndex * 2u + 0u] = 255;
		luminanceAlpha[texelIndex * 2u + 1u] = alphaPixels[texelIndex];
	}

	// Linear, because every glyph on screen is a REDUCTION of the baked size and nearest would alias it to pieces.
	const size_t bytesPerTexel = 2;
	bool result = fui__GL1CreateTexture(luminanceAlpha, width, height, bytesPerTexel, GL_LUMINANCE_ALPHA, GL_LINEAR, outTexture);
	free(luminanceAlpha);
	return(result);
}

fui_api bool fuiGL1UploadImageRGBA(const unsigned char *rgbaPixels, const uint32_t width, const uint32_t height, const bool useLinearFilter, uint32_t *outTexture) {
	if(rgbaPixels == fui_null || outTexture == fui_null || width == 0 || height == 0) {
		return(false);
	}

	// Nothing is expanded on the way in the way the font atlas is: four channels are what the pipeline
	// samples, and modulating them against a white vertex color leaves the picture exactly as authored.
	// An icon authored bigger than it is drawn wants linear, or it aliases to pieces on the way down.
	// Pixel art wants the other one, because the hard edges ARE the artwork - so the caller chooses.
	GLint textureFilter = useLinearFilter ? GL_LINEAR : GL_NEAREST;
	const size_t bytesPerTexel = 4;
	bool result = fui__GL1CreateTexture(rgbaPixels, width, height, bytesPerTexel, GL_RGBA, textureFilter, outTexture);
	return(result);
}

fui_api void fuiGL1DeleteTexture(const uint32_t texture) {
	if(texture != 0) {
		GLuint textureName = (GLuint)texture;
		glDeleteTextures(1, &textureName);
		for(fui__GL1PaddedTexture **link = &fui__gl1PaddedTextures; *link != fui_null; link = &(*link)->next) {
			fui__GL1PaddedTexture *paddedTexture = *link;
			if(paddedTexture->texture == texture) {
				*link = paddedTexture->next;
				free(paddedTexture);
				break;
			}
		}
	}
}

fui_api void fuiGL1Render(const fuiDrawData *drawData) {
	if(drawData == fui_null || drawData->commandCount == 0 || drawData->vertexCount == 0) {
		return;
	}

	GLsizei windowWidth = (GLsizei)drawData->windowSize.x;
	GLsizei windowHeight = (GLsizei)drawData->windowSize.y;
	if(windowWidth <= 0 || windowHeight <= 0) {
		return;
	}

	glViewport(0, 0, windowWidth, windowHeight);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	// The ONE place the convention is turned around: final_ui.h works y-down from the top left, and this
	// ortho puts the top of the window at y = 0 by passing bottom and top the other way round.
	glOrtho(0.0, (double)windowWidth, (double)windowHeight, 0.0, -1.0, 1.0);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_SCISSOR_TEST);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	const fuiVertex *vertices = drawData->vertices;
	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glVertexPointer(2, GL_FLOAT, (GLsizei)sizeof(fuiVertex), &vertices->position);
	glTexCoordPointer(2, GL_FLOAT, (GLsizei)sizeof(fuiVertex), &vertices->uv);
	// The packed color is byte order red, green, blue, alpha on a little endian machine, which is exactly
	// what GL_UNSIGNED_BYTE wants. That is why final_ui.h packs it the way it does.
	glColorPointer(4, GL_UNSIGNED_BYTE, (GLsizei)sizeof(fuiVertex), &vertices->color);

	uint32_t boundTexture = 0;
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);

	// The scissor is set only when it CHANGES. A run of commands inside one panel all carry the same clip,
	// and a dense interface is mostly such runs, so this is most of the scissor calls gone for the price
	// of four comparisons. The first command always sets it, because nothing has been set yet.
	GLint lastScissorX = 0;
	GLint lastScissorY = 0;
	GLsizei lastScissorWidth = -1;
	GLsizei lastScissorHeight = -1;

	for(uint32_t commandIndex = 0; commandIndex < drawData->commandCount; ++commandIndex) {
		const fuiDrawCommand *command = &drawData->commands[commandIndex];
		if(command->indexCount == 0) {
			continue;
		}

		// The clip rectangle rides along on every command already intersected with everything enclosing it,
		// so there is no clip stack to keep here. The scissor box counts from the BOTTOM of the window.
		fuiRect clip = command->clipRect;
		GLint scissorX = (GLint)clip.x;
		GLint scissorY = (GLint)((float)windowHeight - (clip.y + clip.h));
		GLsizei scissorWidth = (GLsizei)clip.w;
		GLsizei scissorHeight = (GLsizei)clip.h;
		if(scissorWidth <= 0 || scissorHeight <= 0) {
			continue;
		}
		bool scissorChanged = (scissorX != lastScissorX) || (scissorY != lastScissorY) || (scissorWidth != lastScissorWidth) || (scissorHeight != lastScissorHeight);
		if(scissorChanged) {
			glScissor(scissorX, scissorY, scissorWidth, scissorHeight);
			lastScissorX = scissorX;
			lastScissorY = scissorY;
			lastScissorWidth = scissorWidth;
			lastScissorHeight = scissorHeight;
		}

		uint32_t wantedTexture = (uint32_t)command->texture;
		if(wantedTexture != boundTexture) {
			if(wantedTexture != 0) {
				glEnable(GL_TEXTURE_2D);
				glBindTexture(GL_TEXTURE_2D, (GLuint)wantedTexture);
				if(fui__gl1PaddedTextures != fui_null) {
					fui__GL1LoadTextureMatrix(wantedTexture);
				}
			} else {
				glDisable(GL_TEXTURE_2D);
				glBindTexture(GL_TEXTURE_2D, 0);
			}
			boundTexture = wantedTexture;
		}

		// Every command's kind is ignored here: the indices describe the same geometry either way, and a
		// backend only reaches for the fast path payloads when it has a cheaper call to make than triangles.
		const fuiDrawIndex *indices = drawData->indices + command->indexOffset;
#if FUI_USE_16BIT_INDICES
		glDrawElements(GL_TRIANGLES, (GLsizei)command->indexCount, GL_UNSIGNED_SHORT, indices);
#else
		glDrawElements(GL_TRIANGLES, (GLsizei)command->indexCount, GL_UNSIGNED_INT, indices);
#endif
	}

	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	if(fui__gl1PaddedTextures != fui_null) {
		// Texture zero is never padded, so this puts the identity back
		fui__GL1LoadTextureMatrix(0);
	}
}

#endif // FUI_GL1_IMPLEMENTATION
