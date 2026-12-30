/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/gxm/GxmDevice.h"
#include "oxygen/rendering/Renderer.h"
#include "oxygen/rendering/Geometry.h"


// Hardware-accelerated rendering of the game screen, using sceGxm directly
class GxmRenderer final : public Renderer
{
public:
	static const int8 RENDERER_TYPE_ID = 0x30;

public:
	GxmRenderer(RenderParts& renderParts, DrawerTexture& outputTexture);
	~GxmRenderer();

	void initialize() override;
	void reset() override;
	void setGameResolution(const Vec2i& gameResolution) override;
	void clearGameScreen() override;
	void renderGameScreen(const std::vector<Geometry*>& geometries) override;
	void renderDebugDraw(int debugDrawMode, const Recti& rect) override;

	void blurGameScreen();

private:
	GxmDevice::RenderTarget* accessGameScreen();
	void refreshResources();
	void copyGameScreenToProcessingBuffer();
	void renderSpriteMask(const Recti& rect, const std::vector<Geometry*>& geometries, uint32 backdropColor);
	void applyClipRect();
	void drawBlurred(const Vec4f& kernel);

	void setRenderTarget(GxmDevice::RenderTarget* renderTarget);
	void renderGeometry(const Geometry& geometry);
	void renderPlane(const PlaneGeometry& geometry);
	void renderVdpSprite(const renderitems::VdpSpriteInfo& spriteInfo);
	void renderPaletteSprite(const renderitems::PaletteSpriteInfo& spriteInfo);
	void renderComponentSprite(const renderitems::ComponentSpriteInfo& spriteInfo);

	void drawTransformedSprite(const renderitems::CustomSpriteInfoBase& spriteInfo, float atex);
	void getSpriteColors(const renderitems::SpriteInfo& spriteInfo, float* outTint, float* outAdded) const;
	GxmDevice::DepthMode getSpriteDepthMode() const;
	const GxmDevice::Texture& getMainPaletteTexture();
	float getPaletteRow(float y) const;

private:
	GxmDevice& mDevice;
	Vec2i mGameResolution;
	Recti mClipRect;
	Recti mMaskRect;
	bool mIsRenderingMask = false;
	GxmDevice::RenderTarget mProcessingBuffer;
	bool mIsRenderingToProcessingBuffer = false;

	std::vector<uint8> mPatternCacheData;
	GxmDevice::Texture mPatternCacheTexture;
	bool mAllPatternsDirty = true;

	GxmDevice::Texture mPlaneTextures[4];
	struct PlaneCache
	{
		Vec2i mSize;						// In patterns
		std::vector<uint16> mPatterns;		// Plane content that "mPixels" was built from
		std::vector<uint8> mPixels;
	};
	PlaneCache mPlaneCaches[4];
	GxmDevice::Texture mPlanePaletteTexture;
	uint32 mPlanePalette[512] = { 0 };
	GxmDevice::Texture mVScrollTextures[4];
};

#endif
