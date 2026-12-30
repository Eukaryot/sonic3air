/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/gxm/GxmResources.h"
#include "oxygen/rendering/parts/palette/Palette.h"
#include "oxygen/rendering/sprite/ComponentSprite.h"
#include "oxygen/rendering/sprite/PaletteSprite.h"


GxmDrawerTexture::~GxmDrawerTexture()
{
	GxmDevice::instance().destroyTexture(mTexture);
	GxmDevice::instance().destroyRenderTarget(mRenderTarget);
}

void GxmDrawerTexture::updateFromBitmap(const Bitmap& bitmap)
{
	GxmDevice::instance().updateTexture(mTexture, bitmap.getSize(), GxmDevice::PixelFormat::RGBA8, bitmap.getData(), true);
	mUsingRenderTarget = false;
	mSharedTexture = nullptr;
}

void GxmDrawerTexture::setupAsRenderTarget(const Vec2i& size)
{
	if (nullptr == mRenderTarget.mRenderTarget || mRenderTarget.mTexture.mSize != size)
	{
		GxmDevice::instance().createRenderTarget(mRenderTarget, size, true);
	}
	mUsingRenderTarget = true;
}

void GxmDrawerTexture::writeContentToBitmap(Bitmap& outBitmap)
{
	if (nullptr != mSharedTexture)
	{
		mSharedTexture->writeContentToBitmap(outBitmap);
	}
	else if (mUsingRenderTarget)
	{
		outBitmap.create(mRenderTarget.mTexture.mSize);
		GxmDevice::instance().readRenderTarget(mRenderTarget, outBitmap.getData());
	}
	else
	{
		outBitmap = mOwner.getBitmap();
	}
}

void GxmDrawerTexture::refreshImplementation(bool setupRenderTarget, const Vec2i& size)
{
	if (setupRenderTarget)
	{
		setupAsRenderTarget(size);
	}
	else if (!mOwner.accessBitmap().empty())
	{
		updateFromBitmap(mOwner.accessBitmap());
	}
}

GxmDevice::RenderTarget* GxmDrawerTexture::accessRenderTarget()
{
	if (!mUsingRenderTarget || nullptr == mRenderTarget.mRenderTarget)
	{
		setupAsRenderTarget(mOwner.getSize());
	}
	return (nullptr != mRenderTarget.mRenderTarget) ? &mRenderTarget : nullptr;
}


GxmResources& GxmResources::instance()
{
	static GxmResources resources;
	return resources;
}

void GxmResources::update(float deltaSeconds)
{
	if (mOutOfMemory)
	{
		RMX_LOG_INFO("GXM: Removing all cached sprite textures to free memory");
		clearSpriteTextures();
		mOutOfMemory = false;
	}

	// Remove custom palettes a while after their last usage
	mSecondsSinceLastCleanup += clamp(deltaSeconds, 0.0f, 0.1f);
	if (mSecondsSinceLastCleanup >= 1.0f)
	{
		for (auto it = mPalettes.begin(); it != mPalettes.end(); )
		{
			it->second.mSecondsSinceLastUse += mSecondsSinceLastCleanup;
			if (it->second.mSecondsSinceLastUse >= 5.0f)
			{
				GxmDevice::instance().destroyTexture(it->second.mTexture);
				it = mPalettes.erase(it);
			}
			else
			{
				++it;
			}
		}
		mSecondsSinceLastCleanup = 0.0f;
	}
}

void GxmResources::clearAllCaches()
{
	clearSpriteTextures();
	for (auto& pair : mPalettes)
		GxmDevice::instance().destroyTexture(pair.second.mTexture);
	mPalettes.clear();
}

void GxmResources::clearSpriteTextures()
{
	for (auto& pair : mPaletteSprites)
		GxmDevice::instance().destroyTexture(pair.second.mTexture);
	for (auto& pair : mComponentSprites)
		GxmDevice::instance().destroyTexture(pair.second.mTexture);
	mPaletteSprites.clear();
	mComponentSprites.clear();
}

const GxmDevice::Texture* GxmResources::getPaletteSpriteTexture(const SpriteCollection::Item& item, bool useUpscaledSprite)
{
	if (item.mUsesComponentSprite || nullptr == item.mSprite)
		return nullptr;

	CachedTexture& cached = mPaletteSprites[useUpscaledSprite ? (item.mKey + 0x123456) : item.mKey];
	if (!cached.mInitialized || cached.mChangeCounter != item.mChangeCounter)
	{
		const PaletteSprite& sprite = *static_cast<PaletteSprite*>(item.mSprite);
		const PaletteBitmap& bitmap = useUpscaledSprite ? sprite.getUpscaledBitmap() : sprite.getBitmap();
		if (bitmap.getSize().x <= 0 || bitmap.getSize().y <= 0)
			return nullptr;
		GxmDevice::instance().updateTexture(cached.mTexture, bitmap.getSize(), GxmDevice::PixelFormat::R8, bitmap.getData(), true);
		cached.mChangeCounter = item.mChangeCounter;
		cached.mInitialized = cached.mTexture.isValid();
		mOutOfMemory |= !cached.mInitialized;
	}
	return cached.mInitialized ? &cached.mTexture : nullptr;
}

const GxmDevice::Texture* GxmResources::getComponentSpriteTexture(const SpriteCollection::Item& item)
{
	if (!item.mUsesComponentSprite || nullptr == item.mSprite)
		return nullptr;

	CachedTexture& cached = mComponentSprites[item.mKey];
	if (!cached.mInitialized || cached.mChangeCounter != item.mChangeCounter)
	{
		const Bitmap& bitmap = static_cast<ComponentSprite*>(item.mSprite)->getBitmap();
		if (bitmap.empty())
			return nullptr;
		GxmDevice::instance().updateTexture(cached.mTexture, bitmap.getSize(), GxmDevice::PixelFormat::RGBA8, bitmap.getData(), true);
		cached.mChangeCounter = item.mChangeCounter;
		cached.mInitialized = cached.mTexture.isValid();
		mOutOfMemory |= !cached.mInitialized;
	}
	return cached.mInitialized ? &cached.mTexture : nullptr;
}

const GxmDevice::Texture& GxmResources::getPaletteTexture(const PaletteBase& primaryPalette, const PaletteBase& secondaryPalette)
{
	const uint64 combinedKey = primaryPalette.getKey() ^ (secondaryPalette.getKey() << 32) ^ (secondaryPalette.getKey() >> 32);
	CachedPalette& cached = mPalettes[combinedKey];
	cached.mSecondsSinceLastUse = 0.0f;

	bool changed = false;
	for (int k = 0; k < 2; ++k)
	{
		const PaletteBase& palette = (k == 0) ? primaryPalette : secondaryPalette;
		if (!cached.mInitialized || cached.mChangeCounters[k] != palette.getChangeCounter())
		{
			palette.dumpColors(&cached.mColors[k * 512], std::min<size_t>(palette.getSize(), 512));
			cached.mChangeCounters[k] = palette.getChangeCounter();
			changed = true;
		}
	}
	if (changed)
	{
		GxmDevice::instance().updateTexture(cached.mTexture, Vec2i(512, 2), GxmDevice::PixelFormat::RGBA8, cached.mColors, false);
		cached.mInitialized = cached.mTexture.isValid();
	}
	return cached.mTexture;
}

#endif
