/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"

#if defined(PLATFORM_VITA)

#include "oxygen/rendering/gxm/GxmRenderer.h"
#include "oxygen/rendering/parts/RenderParts.h"
#include "oxygen/rendering/utils/RenderUtils.h"
#include "oxygen/application/Configuration.h"
#include "oxygen/drawing/gxm/GxmResources.h"


namespace
{
	const float NO_COLOR[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const float WHITE[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

	// Depth values are only ever written by planes using the priority flag, and tested by sprites
	const float DEPTH_SPRITE = 0.25f;
	const float DEPTH_PRIORITY_PLANE = 0.5f;
	const float DEPTH_PRIORITY_SPRITE = 0.75f;

	void copyPatternIntoAtlas(uint8* atlas, int patternIndex, const uint8* pixels)
	{
		uint8* output = &atlas[(patternIndex >> 6) * 8 * 512 + (patternIndex & 0x3f) * 8];
		for (int y = 0; y < 8; ++y)
			memcpy(&output[y * 512], &pixels[y * 8], 8);
	}

	Vec4f getBlurKernel(int blurValue)
	{
		// These are the same weights as used in "SoftwareBlur::blurBitmap", see also OpenGLRenderer
		const float x = (float)((blurValue % 5) * 16) / 256.0f;
		const float y = 1.0f - 2.0f * x;
		return Vec4f(y * y, y * x, x * y, x * x);
	}
}


GxmRenderer::GxmRenderer(RenderParts& renderParts, DrawerTexture& outputTexture) :
	Renderer(RENDERER_TYPE_ID, renderParts, outputTexture),
	mDevice(GxmDevice::instance())
{
}

GxmRenderer::~GxmRenderer()
{
	mDevice.destroyRenderTarget(mProcessingBuffer);
	mDevice.destroyTexture(mPatternCacheTexture);
	mDevice.destroyTexture(mPlanePaletteTexture);
	for (int k = 0; k < 4; ++k)
	{
		mDevice.destroyTexture(mPlaneTextures[k]);
		mDevice.destroyTexture(mVScrollTextures[k]);
	}
}

void GxmRenderer::initialize()
{
	mDevice.preloadShaders();
	mPatternCacheData.resize(0x800 * 0x40);
	setGameResolution(Configuration::instance().mGameScreen);
}

void GxmRenderer::reset()
{
	mAllPatternsDirty = true;
	for (PlaneCache& cache : mPlaneCaches)
		cache.mPatterns.clear();
	GxmResources::instance().clearAllCaches();
	clearGameScreen();
}

void GxmRenderer::setGameResolution(const Vec2i& gameResolution)
{
	if (mGameResolution != gameResolution || nullptr == mProcessingBuffer.mRenderTarget)
	{
		mGameResolution = gameResolution;
		mDevice.createRenderTarget(mProcessingBuffer, gameResolution, false);
	}
}

void GxmRenderer::clearGameScreen()
{
	GxmDevice::RenderTarget* gameScreen = accessGameScreen();
	if (nullptr == gameScreen)
		return;
	mDevice.setRenderTarget(gameScreen);
	mDevice.requestClear(*gameScreen, 0xff000000);
	mDevice.setRenderTarget(nullptr);
}

void GxmRenderer::renderGameScreen(const std::vector<Geometry*>& geometries)
{
	GxmDevice::RenderTarget* gameScreen = accessGameScreen();
	if (nullptr == gameScreen)
		return;

	startRendering();
	refreshResources();

	const uint32 backdropColor = mRenderParts.getPaletteManager().getBackdropColor().getABGR32();
	mClipRect = Recti(0, 0, mGameResolution.x, mGameResolution.y);
	mDevice.requestClear(*gameScreen, backdropColor);

	// For the blur effect, everything in the background needs to be rendered into the processing buffer first
	mIsRenderingToProcessingBuffer = false;
	if (Configuration::instance().mBackgroundBlur > 0)
	{
		for (const Geometry* geometry : geometries)
		{
			if (geometry->getType() == Geometry::Type::EFFECT_BLUR)
			{
				mIsRenderingToProcessingBuffer = true;
				mDevice.requestClear(mProcessingBuffer, backdropColor);
				break;
			}
		}
	}
	setRenderTarget(mIsRenderingToProcessingBuffer ? &mProcessingBuffer : gameScreen);

	for (const Geometry* geometry : geometries)
	{
		if (!progressRendering())
			break;

		if (geometry->getType() == Geometry::Type::SPRITE && geometry->as<SpriteGeometry>().mSpriteInfo.getType() == RenderItem::Type::SPRITE_MASK)
		{
			const renderitems::SpriteMaskInfo& mask = static_cast<const renderitems::SpriteMaskInfo&>(geometry->as<SpriteGeometry>().mSpriteInfo);
			renderSpriteMask(Recti(mask.mPosition, mask.mSize), geometries, backdropColor);
			continue;
		}
		renderGeometry(*geometry);
	}

	mDevice.setRenderTarget(nullptr);
}

void GxmRenderer::renderDebugDraw(int debugDrawMode, const Recti& rect)
{
	if (debugDrawMode < 0 || debugDrawMode > PlaneManager::PLANE_DEBUG || !mPlaneTextures[debugDrawMode].isValid())
		return;

	const Vec2i size = mPlaneTextures[debugDrawMode].mSize;
	const Recti target = RenderUtils::getLetterBoxRect(rect, (float)size.x / (float)size.y);
	mDevice.setRenderTarget(nullptr);
	mDevice.setShader(GxmDevice::Shader::PLANE, BlendMode::ALPHA);
	mDevice.setTexture(0, mPlaneTextures[debugDrawMode]);
	mDevice.setTexture(1, mPlanePaletteTexture);
	for (int priority = 0; priority < 2; ++priority)
	{
		const float add[4] = { 0.0f, 0.0f, 0.0f, (priority == 1) ? 128.0f : 0.0f };
		mDevice.drawRect((float)target.x, (float)target.y, (float)(target.x + target.width), (float)(target.y + target.height), 0.0f,
						 0.0f, 0.0f, 1.0f, 1.0f, 0.25f, WHITE, add);
	}
}

void GxmRenderer::blurGameScreen()
{
	GxmDevice::RenderTarget* gameScreen = accessGameScreen();
	if (nullptr == gameScreen)
		return;

	copyGameScreenToProcessingBuffer();
	mDevice.setRenderTarget(gameScreen);
	drawBlurred(Vec4f(0.8f, 0.08f, 0.02f, 0.005f));		// That's a total of slightly more than one, so the image gets brighter over time
	mDevice.setRenderTarget(nullptr);
}

GxmDevice::RenderTarget* GxmRenderer::accessGameScreen()
{
	GxmDrawerTexture* texture = mGameScreenTexture.getImplementation<GxmDrawerTexture>();
	return (nullptr == texture) ? nullptr : texture->accessRenderTarget();
}

void GxmRenderer::refreshResources()
{
	const bool allPatternsChanged = mAllPatternsDirty;

	// Pattern cache, as an atlas with 64 x 32 patterns
	{
		const PatternManager::CacheItem* patternCache = mRenderParts.getPatternManager().getPatternCache();
		const BitArray<0x800>& changeBits = mRenderParts.getPatternManager().getChangeBits();
		bool anyChange = mAllPatternsDirty || !mPatternCacheTexture.isValid();
		if (anyChange)
		{
			for (int k = 0; k < 0x800; ++k)
				copyPatternIntoAtlas(&mPatternCacheData[0], k, patternCache[k].mFlipVariation[0].mPixels);
		}
		else
		{
			for (int k = changeBits.getNextSetBit(0); k >= 0 && k < 0x800; k = changeBits.getNextSetBit(k + 1))
			{
				copyPatternIntoAtlas(&mPatternCacheData[0], k, patternCache[k].mFlipVariation[0].mPixels);
				anyChange = true;
				if (k == 0x7ff)
					break;
			}
		}
		if (anyChange)
		{
			mDevice.updateTexture(mPatternCacheTexture, Vec2i(512, 256), GxmDevice::PixelFormat::R8, &mPatternCacheData[0], true);
			mAllPatternsDirty = false;
		}
	}

	// Plane contents, already converted to 8-bit color indices
	{
		const PlaneManager& planeManager = mRenderParts.getPlaneManager();
		const PatternManager::CacheItem* patternCache = mRenderParts.getPatternManager().getPatternCache();
		const BitArray<0x800>& changeBits = mRenderParts.getPatternManager().getChangeBits();
		bool changedPatterns[0x800];
		bool anyPatternChanged = false;
		for (int k = 0; k < 0x800; ++k)
		{
			changedPatterns[k] = changeBits.isBitSet(k);
			anyPatternChanged |= changedPatterns[k];
		}

		for (int index = 0; index < 4; ++index)
		{
			PlaneCache& cache = mPlaneCaches[index];
			if (!planeManager.isPlaneUsed(index))
			{
				// Everything needs to be updated when it gets used again
				cache.mPatterns.clear();
				continue;
			}

			const Vec2i size = (index <= PlaneManager::PLANE_A) ? planeManager.getPlayfieldSizeInPatterns() : Vec2i(64, 32);
			const int numPatterns = size.x * size.y;
			const uint16* buffer = planeManager.getPlanePatternsBuffer((uint8)index);
			const bool updateAll = allPatternsChanged || (int)cache.mPatterns.size() != numPatterns || cache.mSize != size || !mPlaneTextures[index].isValid();
			if (!updateAll && !anyPatternChanged && memcmp(&cache.mPatterns[0], buffer, numPatterns * 2) == 0)
				continue;

			if (updateAll)
			{
				cache.mSize = size;
				cache.mPatterns.resize(numPatterns);
				cache.mPixels.resize(numPatterns * 0x40);
			}

			bool anyChange = updateAll;
			const int stride = size.x * 8;
			for (int k = 0; k < numPatterns; ++k)
			{
				const uint16 pattern = buffer[k];
				if (!updateAll && cache.mPatterns[k] == pattern && !changedPatterns[pattern & 0x07ff])
					continue;

				cache.mPatterns[k] = pattern;
				anyChange = true;
				const uint32 bits = ((pattern >> 9) & 0x70) * 0x01010101;		// Palette line and priority flag
				const uint32* input = (const uint32*)patternCache[pattern & 0x07ff].mFlipVariation[(pattern >> 11) & 0x03].mPixels;
				uint32* output = (uint32*)&cache.mPixels[(k / size.x) * 8 * stride + (k % size.x) * 8];
				for (int y = 0; y < 8; ++y)
				{
					output[0] = input[0] | bits;
					output[1] = input[1] | bits;
					input += 2;
					output += stride / 4;
				}
			}
			if (anyChange)
			{
				mDevice.updateTexture(mPlaneTextures[index], size * 8, GxmDevice::PixelFormat::R8, &cache.mPixels[0], true);
			}
		}
	}

	// Palette for planes: Each row has two sections, one for rendering of non-priority patterns and the other for priority patterns; all others are transparent there
	{
		const PaletteManager& paletteManager = mRenderParts.getPaletteManager();
		uint32 colors[512] = { 0 };
		for (int row = 0; row < 2; ++row)
		{
			uint32* output = &colors[row * 256];
			paletteManager.getMainPalette(row).dumpColors(output, 0x40);
			memcpy(&output[0xc0], output, 0x40 * 4);
		}
		if (!mPlanePaletteTexture.isValid() || memcmp(mPlanePalette, colors, sizeof(colors)) != 0)
		{
			memcpy(mPlanePalette, colors, sizeof(colors));
			mDevice.updateTexture(mPlanePaletteTexture, Vec2i(256, 2), GxmDevice::PixelFormat::RGBA8, colors, false);
		}
	}

	// Vertical scroll offsets are only needed as a texture if they differ between columns
	const ScrollOffsetsManager& scrollOffsetsManager = mRenderParts.getScrollOffsetsManager();
	if (scrollOffsetsManager.getVerticalScrolling())
	{
		for (int index = 0; index < 4; ++index)
		{
			mDevice.updateTexture(mVScrollTextures[index], Vec2i(0x20, 1), GxmDevice::PixelFormat::RG8, scrollOffsetsManager.getScrollOffsetsV(index), false);
		}
	}
}

void GxmRenderer::copyGameScreenToProcessingBuffer()
{
	mDevice.setRenderTarget(&mProcessingBuffer);
	mDevice.setShader(GxmDevice::Shader::TEXTURED, BlendMode::OPAQUE);
	mDevice.setTexture(0, accessGameScreen()->mTexture);
	mDevice.drawRect(0.0f, 0.0f, (float)mGameResolution.x, (float)mGameResolution.y, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, WHITE, NO_COLOR);
}

void GxmRenderer::renderSpriteMask(const Recti& rect, const std::vector<Geometry*>& geometries, uint32 backdropColor)
{
	// Sprite masks show the planes again, without the sprites on top
	//  -> Other renderers make a copy of the whole screen before drawing sprites, but the Vita's GPU needs quite some time for each change of the render target
	//  -> So instead, draw everything again that's behind the sprites, but only inside the mask
	const Recti oldClipRect = mClipRect;
	mMaskRect = rect;
	mMaskRect.intersect(mClipRect);
	if (mMaskRect.width > 0 && mMaskRect.height > 0)
	{
		mIsRenderingMask = true;
		mClipRect = Recti(0, 0, mGameResolution.x, mGameResolution.y);
		applyClipRect();

		// With background blur, the processing buffer still has the background before the blur
		size_t startIndex = 0;
		bool usingBlur = false;
		if (Configuration::instance().mBackgroundBlur > 0)
		{
			for (size_t k = 0; k < geometries.size() && !usingBlur; ++k)
			{
				if (geometries[k]->getType() == Geometry::Type::EFFECT_BLUR)
				{
					drawBlurred(getBlurKernel(geometries[k]->as<EffectBlurGeometry>().mBlurValue));
					usingBlur = true;
					startIndex = k + 1;
				}
			}
		}
		if (!usingBlur)
		{
			const Color color = Color::fromABGR32(backdropColor);
			const float tint[4] = { color.r, color.g, color.b, 1.0f };
			mDevice.setShader(GxmDevice::Shader::COLOR, BlendMode::OPAQUE);
			mDevice.drawRect(0.0f, 0.0f, (float)mGameResolution.x, (float)mGameResolution.y, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, tint, NO_COLOR);
		}
		for (size_t k = startIndex; k < geometries.size() && geometries[k]->mRenderQueue < 0x8000; ++k)
		{
			renderGeometry(*geometries[k]);
		}
		mIsRenderingMask = false;
	}
	mClipRect = oldClipRect;
	applyClipRect();
}

void GxmRenderer::applyClipRect()
{
	Recti rect = mClipRect;
	if (mIsRenderingMask)
		rect.intersect(mMaskRect);
	if (rect.width <= 0 || rect.height <= 0)
		rect = Recti(0, 0, 0, 0);
	mDevice.setClipRect(rect);
}

void GxmRenderer::drawBlurred(const Vec4f& kernel)
{
	const float tint[4] = { kernel.x, kernel.y, kernel.z, kernel.w };
	const float add[4] = { 1.0f / (float)mGameResolution.x, 1.0f / (float)mGameResolution.y, 0.0f, 0.0f };
	mDevice.setShader(GxmDevice::Shader::BLUR, BlendMode::OPAQUE);
	mDevice.setTexture(0, mProcessingBuffer.mTexture);
	mDevice.drawRect(0.0f, 0.0f, (float)mGameResolution.x, (float)mGameResolution.y, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, tint, add);
}

void GxmRenderer::setRenderTarget(GxmDevice::RenderTarget* renderTarget)
{
	mDevice.setRenderTarget(renderTarget);
	applyClipRect();
}

void GxmRenderer::renderGeometry(const Geometry& geometry)
{
	switch (geometry.getType())
	{
		case Geometry::Type::UNDEFINED:
			break;

		case Geometry::Type::PLANE:
			renderPlane(geometry.as<PlaneGeometry>());
			break;

		case Geometry::Type::SPRITE:
		{
			const renderitems::SpriteInfo& spriteInfo = geometry.as<SpriteGeometry>().mSpriteInfo;
			switch (spriteInfo.getType())
			{
				case RenderItem::Type::VDP_SPRITE:
					renderVdpSprite(static_cast<const renderitems::VdpSpriteInfo&>(spriteInfo));
					break;

				case RenderItem::Type::PALETTE_SPRITE:
					renderPaletteSprite(static_cast<const renderitems::PaletteSpriteInfo&>(spriteInfo));
					break;

				case RenderItem::Type::COMPONENT_SPRITE:
					renderComponentSprite(static_cast<const renderitems::ComponentSpriteInfo&>(spriteInfo));
					break;

				default:
					break;
			}
			break;
		}

		case Geometry::Type::RECT:
		{
			const RectGeometry& rg = geometry.as<RectGeometry>();
			const float tint[4] = { rg.mColor.r, rg.mColor.g, rg.mColor.b, rg.mColor.a };
			mDevice.setShader(GxmDevice::Shader::COLOR, BlendMode::ALPHA);
			mDevice.drawRect((float)rg.mRect.x, (float)rg.mRect.y, (float)(rg.mRect.x + rg.mRect.width), (float)(rg.mRect.y + rg.mRect.height), 0.0f,
							 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, tint, NO_COLOR);
			break;
		}

		case Geometry::Type::TEXTURED_RECT:
		{
			const TexturedRectGeometry& tg = geometry.as<TexturedRectGeometry>();
			const GxmDrawerTexture* texture = tg.mDrawerTexture.getImplementation<GxmDrawerTexture>();
			if (nullptr == texture || !texture->getTexture().isValid())
				break;

			const float tint[4] = { tg.mTintColor.r, tg.mTintColor.g, tg.mTintColor.b, tg.mTintColor.a };
			const float add[4] = { tg.mAddedColor.r, tg.mAddedColor.g, tg.mAddedColor.b, 0.0f };
			mDevice.setShader(GxmDevice::Shader::TEXTURED, BlendMode::ALPHA);
			mDevice.setTexture(0, texture->getTexture());
			mDevice.drawRect((float)tg.mRect.x, (float)tg.mRect.y, (float)(tg.mRect.x + tg.mRect.width), (float)(tg.mRect.y + tg.mRect.height), 0.0f,
							 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, tint, add);
			break;
		}

		case Geometry::Type::EFFECT_BLUR:
		{
			if (!mIsRenderingToProcessingBuffer)
				break;
			mIsRenderingToProcessingBuffer = false;
			setRenderTarget(accessGameScreen());
			drawBlurred(getBlurKernel(geometry.as<EffectBlurGeometry>().mBlurValue));
			break;
		}

		case Geometry::Type::VIEWPORT:
		{
			mClipRect = geometry.as<ViewportGeometry>().mRect;
			applyClipRect();
			break;
		}
	}
}

void GxmRenderer::renderPlane(const PlaneGeometry& geometry)
{
	const PlaneManager& planeManager = mRenderParts.getPlaneManager();
	const ScrollOffsetsManager& som = mRenderParts.getScrollOffsetsManager();
	const int planeIndex = geometry.mPlaneIndex;
	if (planeIndex < 0 || planeIndex > 3 || !mPlaneTextures[planeIndex].isValid())
		return;

	Recti rect = geometry.mActiveRect;
	rect.intersect(Recti(0, 0, mGameResolution.x, mGameResolution.y));
	if (rect.width <= 0 || rect.height <= 0)
		return;

	const Vec2i playfieldSize = (planeIndex <= PlaneManager::PLANE_A) ? planeManager.getPlayfieldSizeInPixels() : Vec2i(512, 256);
	const bool isPlaneW = (planeIndex == PlaneManager::PLANE_W);
	const bool noRepeat = !isPlaneW && som.getHorizontalScrollNoRepeat(geometry.mScrollOffsets);
	const bool useVScrollTexture = !isPlaneW && !noRepeat && som.getVerticalScrolling() && geometry.mScrollOffsets < 4;
	const bool writeDepth = geometry.mPriorityFlag && !mIsRenderingToProcessingBuffer;

	mDevice.setShader(useVScrollTexture ? (writeDepth ? GxmDevice::Shader::PLANE_VSCROLL_DISCARD : GxmDevice::Shader::PLANE_VSCROLL)
										: (writeDepth ? GxmDevice::Shader::PLANE_DISCARD : GxmDevice::Shader::PLANE),
					  BlendMode::ONE_BIT, writeDepth ? GxmDevice::DepthMode::WRITE : GxmDevice::DepthMode::NONE);
	mDevice.setTexture(0, mPlaneTextures[planeIndex], false, true);
	mDevice.setTexture(1, mPlanePaletteTexture);
	if (useVScrollTexture)
		mDevice.setTexture(2, mVScrollTextures[geometry.mScrollOffsets], false, true);

	const uint16* scrollOffsetsH = isPlaneW ? nullptr : som.getScrollOffsetsH(geometry.mScrollOffsets);
	const int scrollY = useVScrollTexture ? 0 : ((isPlaneW ? som.getPlaneWScrollOffset().y : (int)som.getScrollOffsetsV(geometry.mScrollOffsets)[0]) & (playfieldSize.y - 1));
	const float columnBias = useVScrollTexture ? (float)som.getVerticalScrollOffsetBias() : 0.0f;

	const Vec2f scale(1.0f / (float)playfieldSize.x, 1.0f / (float)playfieldSize.y);
	const auto drawPart = [&](int x0, int x1, int y0, int y1, int scrollX)
	{
		x0 = std::max(x0, rect.x);
		x1 = std::min(x1, rect.x + rect.width);
		if (x0 >= x1)
			return;

		GxmDevice::Vertex vertices[4];
		for (int k = 0; k < 4; ++k)
		{
			const float x = (float)((k == 1 || k == 2) ? x1 : x0);
			const float y = (float)((k >= 2) ? y1 : y0);
			vertices[k] = { x, y, DEPTH_PRIORITY_PLANE, (x + (float)scrollX) * scale.x, (y + (float)scrollY) * scale.y, getPaletteRow(y),
							{ 1.0f, 1.0f, 1.0f, 1.0f }, { x - columnBias, scale.y, 0.0f, geometry.mPriorityFlag ? 128.0f : 0.0f } };
		}
		mDevice.drawQuad(vertices);
	};

	// Draw successive lines sharing the same scroll offset at once
	const int endY = rect.y + rect.height;
	for (int y = rect.y; y < endY; )
	{
		int nextY = endY;
		int scrollX = 0;
		if (isPlaneW)
		{
			scrollX = som.getPlaneWScrollOffset().x & 0x0fff;
		}
		else
		{
			scrollX = scrollOffsetsH[y & 0xff] & 0x0fff;
			nextY = y + 1;
			while (nextY < endY && (scrollOffsetsH[nextY & 0xff] & 0x0fff) == scrollX)
				++nextY;
		}

		if (noRepeat)
		{
			// Only a single repetition of the plane is visible, though it can wrap around at 0x1000
			drawPart(-scrollX, playfieldSize.x - scrollX, y, nextY, scrollX);
			drawPart(0x1000 - scrollX, 0x1000 + playfieldSize.x - scrollX, y, nextY, scrollX);
		}
		else
		{
			// Using the smallest possible scroll offset, as interpolation has only limited precision
			drawPart(rect.x, rect.x + rect.width, y, nextY, scrollX & (playfieldSize.x - 1));
		}
		y = nextY;
	}
}

void GxmRenderer::renderVdpSprite(const renderitems::VdpSpriteInfo& spriteInfo)
{
	const Vec2i position = spriteInfo.mInterpolatedPosition;
	const Vec2i size = spriteInfo.mSize;
	if (position.x >= mGameResolution.x || position.y >= mGameResolution.y || position.x + size.x * 8 <= 0 || position.y + size.y * 8 <= 0)
		return;

	float tint[4];
	float added[4];
	getSpriteColors(spriteInfo, tint, added);

	mDevice.setShader((spriteInfo.mBlendMode == BlendMode::OPAQUE) ? GxmDevice::Shader::PATTERN_DISCARD : GxmDevice::Shader::PATTERN, spriteInfo.mBlendMode, getSpriteDepthMode());
	mDevice.setTexture(0, mPatternCacheTexture);
	mDevice.setTexture(1, getMainPaletteTexture());

	const bool flipX = (spriteInfo.mFirstPattern & 0x0800) != 0;
	const bool flipY = (spriteInfo.mFirstPattern & 0x1000) != 0;
	const float z = spriteInfo.mPriorityFlag ? DEPTH_PRIORITY_SPRITE : DEPTH_SPRITE;
	for (int column = 0; column < size.x; ++column)
	{
		for (int row = 0; row < size.y; ++row)
		{
			const int patternIndex = spriteInfo.mFirstPattern + column * size.y + row;
			added[3] = (float)((patternIndex >> 9) & 0x30);
			const float u0 = (float)(patternIndex & 0x3f) / 64.0f;
			const float v0 = (float)((patternIndex >> 6) & 0x1f) / 32.0f;
			const float x0 = (float)(position.x + (flipX ? (size.x - 1 - column) : column) * 8);
			const float y0 = (float)(position.y + (flipY ? (size.y - 1 - row) : row) * 8);

			GxmDevice::Vertex vertices[4];
			for (int k = 0; k < 4; ++k)
			{
				const bool right = (k == 1 || k == 2);
				const bool bottom = (k >= 2);
				const float y = bottom ? (y0 + 8.0f) : y0;
				vertices[k] = { right ? (x0 + 8.0f) : x0, y, z, (right != flipX) ? (u0 + 1.0f / 64.0f) : u0, (bottom != flipY) ? (v0 + 1.0f / 32.0f) : v0, getPaletteRow(y),
								{ tint[0], tint[1], tint[2], tint[3] }, { added[0], added[1], added[2], added[3] } };
			}
			mDevice.drawQuad(vertices);
		}
	}
}

void GxmRenderer::renderPaletteSprite(const renderitems::PaletteSpriteInfo& spriteInfo)
{
	if (nullptr == spriteInfo.mCacheItem || spriteInfo.mSize.x <= 0 || spriteInfo.mSize.y <= 0)
		return;

	GxmResources& resources = GxmResources::instance();
	const GxmDevice::Texture* texture = resources.getPaletteSpriteTexture(*spriteInfo.mCacheItem, spriteInfo.mUseUpscaledSprite);
	if (nullptr == texture)
		return;

	const PaletteManager& paletteManager = mRenderParts.getPaletteManager();
	const PaletteBase& primaryPalette = (nullptr != spriteInfo.mPrimaryPalette) ? *spriteInfo.mPrimaryPalette : paletteManager.getMainPalette(0);
	const PaletteBase& secondaryPalette = (nullptr != spriteInfo.mSecondaryPalette) ? *spriteInfo.mSecondaryPalette : paletteManager.getMainPalette(1);
	const GxmDevice::Texture& paletteTexture = resources.getPaletteTexture(primaryPalette, secondaryPalette);
	if (!paletteTexture.isValid())
		return;

	mDevice.setShader(GxmDevice::Shader::INDEXED, spriteInfo.mBlendMode, getSpriteDepthMode());
	mDevice.setTexture(0, *texture);
	mDevice.setTexture(1, paletteTexture);
	drawTransformedSprite(spriteInfo, (float)spriteInfo.mAtex);
}

void GxmRenderer::renderComponentSprite(const renderitems::ComponentSpriteInfo& spriteInfo)
{
	if (nullptr == spriteInfo.mCacheItem || spriteInfo.mSize.x <= 0 || spriteInfo.mSize.y <= 0)
		return;

	const GxmDevice::Texture* texture = GxmResources::instance().getComponentSpriteTexture(*spriteInfo.mCacheItem);
	if (nullptr == texture)
		return;

	mDevice.setShader(GxmDevice::Shader::TEXTURED, spriteInfo.mBlendMode, getSpriteDepthMode());
	mDevice.setTexture(0, *texture);
	drawTransformedSprite(spriteInfo, 0.0f);
}

void GxmRenderer::drawTransformedSprite(const renderitems::CustomSpriteInfoBase& spriteInfo, float atex)
{
	float tint[4];
	float added[4];
	getSpriteColors(spriteInfo, tint, added);

	const Vec4f& matrix = spriteInfo.mTransformation.mMatrix;
	const float z = spriteInfo.mPriorityFlag ? DEPTH_PRIORITY_SPRITE : DEPTH_SPRITE;
	GxmDevice::Vertex vertices[4];
	for (int k = 0; k < 4; ++k)
	{
		const float u = (k == 1 || k == 2) ? 1.0f : 0.0f;
		const float v = (k >= 2) ? 1.0f : 0.0f;
		const float localX = u * (float)spriteInfo.mSize.x + (float)spriteInfo.mPivotOffset.x;
		const float localY = v * (float)spriteInfo.mSize.y + (float)spriteInfo.mPivotOffset.y;
		const float x = (float)spriteInfo.mInterpolatedPosition.x + localX * matrix.x + localY * matrix.y;
		const float y = (float)spriteInfo.mInterpolatedPosition.y + localX * matrix.z + localY * matrix.w;
		vertices[k] = { x, y, z, u, v, getPaletteRow(y), { tint[0], tint[1], tint[2], tint[3] }, { added[0], added[1], added[2], atex } };
	}
	mDevice.drawQuad(vertices);
}

void GxmRenderer::getSpriteColors(const renderitems::SpriteInfo& spriteInfo, float* outTint, float* outAdded) const
{
	Vec4f tintColor = spriteInfo.mTintColor;
	Vec4f addedColor = spriteInfo.mAddedColor;
	if (spriteInfo.mUseGlobalComponentTint)
	{
		mRenderParts.getPaletteManager().applyGlobalComponentTint(tintColor, addedColor);
	}
	for (int k = 0; k < 4; ++k)
	{
		outTint[k] = tintColor[k];
		outAdded[k] = addedColor[k];
	}
}

GxmDevice::DepthMode GxmRenderer::getSpriteDepthMode() const
{
	// There's no depth buffer for the processing buffer
	return mIsRenderingToProcessingBuffer ? GxmDevice::DepthMode::NONE : GxmDevice::DepthMode::TEST;
}

const GxmDevice::Texture& GxmRenderer::getMainPaletteTexture()
{
	const PaletteManager& paletteManager = mRenderParts.getPaletteManager();
	return GxmResources::instance().getPaletteTexture(paletteManager.getMainPalette(0), paletteManager.getMainPalette(1));
}

float GxmRenderer::getPaletteRow(float y) const
{
	// Everything below 0.5 uses the first row in the palette texture, everything above uses the second (underwater) row
	return (y - (float)mRenderParts.getPaletteManager().mSplitPositionY) / (float)mGameResolution.y + 0.5f;
}

#endif
