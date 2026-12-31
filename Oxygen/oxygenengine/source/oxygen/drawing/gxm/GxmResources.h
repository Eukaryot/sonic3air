/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/DrawerTexture.h"
#include "oxygen/drawing/gxm/GxmDevice.h"
#include "oxygen/resources/SpriteCollection.h"

class PaletteBase;


class GxmDrawerTexture final : public DrawerTextureImplementation
{
public:
	inline explicit GxmDrawerTexture(DrawerTexture& owner) : DrawerTextureImplementation(owner) {}
	~GxmDrawerTexture();

	void updateFromBitmap(const Bitmap& bitmap) override;
	void setupAsRenderTarget(const Vec2i& size) override;
	void writeContentToBitmap(Bitmap& outBitmap) override;
	void refreshImplementation(bool setupRenderTarget, const Vec2i& size) override;

	inline const GxmDevice::Texture& getTexture() const  { return (nullptr != mSharedTexture) ? mSharedTexture->getTexture() : mUsingRenderTarget ? mRenderTarget.mTexture : mTexture; }
	inline bool isRenderTarget() const  { return mUsingRenderTarget; }
	// If set, this render target's content is the same as the given texture, and wasn't copied
	inline GxmDrawerTexture* getSharedTexture() const			{ return mSharedTexture; }
	inline void setSharedTexture(GxmDrawerTexture* texture)	{ mSharedTexture = texture; }

	GxmDevice::RenderTarget* accessRenderTarget();		// To be called when about to render into it

private:
	GxmDevice::Texture mTexture;
	GxmDevice::RenderTarget mRenderTarget;
	bool mUsingRenderTarget = false;
	GxmDrawerTexture* mSharedTexture = nullptr;
};


// Textures shared between drawer and renderer
class GxmResources
{
public:
	static GxmResources& instance();

	void update(float deltaSeconds);
	void clearAllCaches();

	const GxmDevice::Texture* getPaletteSpriteTexture(const SpriteCollection::Item& item, bool useUpscaledSprite);
	const GxmDevice::Texture* getComponentSpriteTexture(const SpriteCollection::Item& item);
	const GxmDevice::Texture& getPaletteTexture(const PaletteBase& primaryPalette, const PaletteBase& secondaryPalette);

private:
	struct CachedTexture
	{
		GxmDevice::Texture mTexture;
		uint32 mChangeCounter = 0;
		bool mInitialized = false;
	};
	struct CachedPalette
	{
		GxmDevice::Texture mTexture;
		uint32 mColors[512 * 2] = { 0 };	// First row is the primary palette, second row the secondary one (used e.g. underwater)
		uint16 mChangeCounters[2] = { 0, 0 };
		bool mInitialized = false;
		float mSecondsSinceLastUse = 0.0f;
	};

	void clearSpriteTextures();

private:
	std::unordered_map<uint64, CachedTexture> mPaletteSprites;
	std::unordered_map<uint64, CachedTexture> mComponentSprites;
	std::unordered_map<uint64, CachedPalette> mPalettes;
	bool mOutOfMemory = false;
	float mSecondsSinceLastCleanup = 0.0f;
};

#endif
