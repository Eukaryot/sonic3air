/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/DrawerInterface.h"
#include <psp2/gxm.h>


// Thin layer on top of sceGxm, used by both the GXM drawer and the GXM renderer.
//  -> Everything gets drawn as quads using one common vertex format, so that successive quads using the same state can be merged into a single draw call
//  -> Coordinates are always pixels inside the current render target, with (0, 0) being the upper left corner
class GxmDevice
{
public:
	static constexpr int SCREEN_WIDTH = 960;
	static constexpr int SCREEN_HEIGHT = 544;
	static constexpr int MAX_TEXTURE_UNITS = 4;

	enum class Shader : uint8
	{
		COLOR,				// Tint color only
		TEXTURED,			// Texture * tint + added color
		TEXTURED_DISCARD,	// Same, but transparent pixels are discarded (for blend modes that ignore alpha)
		INDEXED,			// 8-bit indexed texture + palette
		INDEXED_DISCARD,
		PATTERN,			// 8x8 pattern from the pattern cache + palette
		PATTERN_DISCARD,
		PLANE,				// Plane made out of patterns
		PLANE_DISCARD,		// Needed when writing depth
		PLANE_VSCROLL,		// Plane with individual vertical scroll offsets per column of 16 pixels
		PLANE_VSCROLL_DISCARD,
		BLUR,
		UPSCALE_SOFT,
		UPSCALE_SCANLINES,
		UPSCALE_SHARP_SCANLINES,
		UPSCALE_XBRZ_COLORS,
		UPSCALE_XBRZ_MAP,
		UPSCALE_XBRZ_CORNERS,
		UPSCALE_XBRZ_PASS0,
		UPSCALE_XBRZ_PASS1,
		UPSCALE_HQX_MAP,
		UPSCALE_HQX_PASS0,
		UPSCALE_HQ2X,
		UPSCALE_HQ3X,
		UPSCALE_HQ4X,
		_NUM
	};

	enum class DepthMode : uint8
	{
		NONE,		// Neither depth test nor write
		WRITE,		// Always write depth
		TEST		// Only draw where the depth value is greater or equal
	};

	enum class PixelFormat : uint8
	{
		RGBA8,
		R8,
		RG8,
		RGBA16F
	};

	struct Vertex
	{
		float x, y, z;
		float u, v, w;
		float tint[4];
		float add[4];
	};

	struct Texture
	{
		void* mData = nullptr;
		SceGxmTexture mGxmTexture;
		Vec2i mSize;
		int mStride = 0;		// In pixels
		PixelFormat mFormat = PixelFormat::RGBA8;
		int mBytesPerPixel = 0;
		bool mInVideoMemory = false;

		inline bool isValid() const  { return (nullptr != mData); }
	};

	struct RenderTarget
	{
		Texture mTexture;
		SceGxmRenderTarget* mRenderTarget = nullptr;
		SceGxmColorSurface mColorSurface;
		SceGxmDepthStencilSurface mDepthSurface;
		void* mDepthData = nullptr;
		bool mHasDepth = false;
		bool mClearRequested = false;
		uint32 mClearColor = 0xff000000;
	};

public:
	static GxmDevice& instance();
	static bool isActive();			// Returns false if vitaGL is used instead

public:
	bool startup();
	void shutdown();
	void preloadShaders();			// Avoids hitches when shaders are first used

	// Textures
	bool createTexture(Texture& texture, Vec2i size, PixelFormat format, bool inVideoMemory, bool tiled = false);
	void destroyTexture(Texture& texture);		// Memory gets freed only when the GPU is certainly not using it any more
	void updateTexture(Texture& texture, Vec2i size, PixelFormat format, const void* data, bool inVideoMemory, bool tiled = false);

	// Render targets
	bool createRenderTarget(RenderTarget& target, Vec2i size, bool withDepth, PixelFormat format = PixelFormat::RGBA8);
	void destroyRenderTarget(RenderTarget& target);
	void setRenderTarget(RenderTarget* target);		// Use a null pointer for the screen
	void skipDisplayClear();						// To be called when the whole screen gets overwritten anyways
	void requestClear(RenderTarget& target, uint32 color);
	void readRenderTarget(RenderTarget& target, uint32* output);

	// Drawing state
	void setClipRect(const Recti& rect);			// Pixel-precise clipping, that's done by actually clipping the quads
	void setShader(Shader shader, BlendMode blendMode, DepthMode depthMode = DepthMode::NONE);
	void setTexture(int unit, const Texture& texture, bool linearFilter = false, bool repeat = false);
	void setUniforms(const float* params8);			// Only used by upscaler shaders

	// Drawing
	void drawQuad(const Vertex* vertices);			// Four vertices, in circular order
	void drawTriangle(const Vertex* vertices);
	void drawRect(float x0, float y0, float x1, float y1, float z, float u0, float v0, float u1, float v1, float w, const float* tint, const float* add);

	// Frames
	void present();
	void waitUntilIdle();
	void setShotSource(const Texture* texture);		// Only for debugging

private:
	struct Internal;
	Internal* mInternal = nullptr;

	void beginSceneIfNeeded();
	void endScene();
	void flush();
	void addVertices(const Vertex* vertices);
	void drawPolygon(const Vertex* vertices, int count);
};

#endif
