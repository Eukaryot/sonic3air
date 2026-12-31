/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"

#if defined(PLATFORM_VITA)

#include "oxygen/helper/StageTest.h"
#include "oxygen/application/Configuration.h"
#include "oxygen/application/input/ControlsIn.h"
#include "oxygen/drawing/DrawerTexture.h"
#include "oxygen/drawing/gxm/GxmDevice.h"
#include "oxygen/drawing/gxm/GxmResources.h"
#include "oxygen/rendering/Geometry.h"
#include "oxygen/rendering/parts/RenderParts.h"
#include "oxygen/rendering/software/SoftwareRenderer.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/power.h>

#define STAGETEST_DIR "ux0:data/sonic3air/"


StageTest& StageTest::instance()
{
	static StageTest instance;
	return instance;
}

StageTest::StageTest()
{
	FILE* file = fopen(STAGETEST_DIR "stagetest.txt", "r");
	if (nullptr == file)
		return;

	int uncapped = 0;
	if (fscanf(file, "%d %d %d %d", &mFramesPerStage, &mCompareInterval, &uncapped, &mCharacters) == 4)
	{
		unsigned int code = 0;
		while (fscanf(file, "%x", &code) == 1)
			mStages.push_back((int)code);
	}
	fclose(file);
	mStressTest = (mCharacters >= 100);
	mCharacters %= 100;
	mUncapped = (uncapped != 0);
	mActive = !mStages.empty() && mFramesPerStage > 0;
	if (mActive)
	{
		file = fopen(STAGETEST_DIR "stagetest.csv", "w");
		if (nullptr != file)
		{
			fprintf(file, "stage,frames,total_avg,total_max,over17,over34,work_avg,work_max,sim_avg,render_avg,compared,different,maxpixels,worstframe,maxdiff,sumrounding,sumdifferent\n");
			fclose(file);
		}
	}
}

int StageTest::pollNextStage()
{
	if (!mActive || (mStageIndex >= 0 && mFrame < mFramesPerStage))
		return -1;

	// Plugins can change the clock speeds, so better show what's really used
	sceClibPrintf("Clock speeds: CPU %d, bus %d, GPU %d, crossbar %d MHz\n", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());

	if (mStageIndex >= 0)
		writeResults();
	mFrame = 0;
	mResults = Results();
	++mStageIndex;
	if (mStageIndex >= (int)mStages.size())
	{
		mActive = false;
		FILE* file = fopen(STAGETEST_DIR "stagetest.csv", "a");
		if (nullptr != file)
		{
			fprintf(file, "done\n");
			fclose(file);
		}
		return -1;
	}
	return mStages[mStageIndex];
}

uint16 StageTest::getInput() const
{
	// Run to the right and jump every now and then, and go left for a moment to get around obstacles
	const int phase = mFrame % 480;
	uint16 input = (uint16)((phase >= 440) ? ControlsIn::Button::LEFT : ControlsIn::Button::RIGHT);
	if ((mFrame % 90) >= 60)
		input |= (uint16)ControlsIn::Button::A;
	return input;
}

void StageTest::onFrameRendered(RenderParts& renderParts, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture, Renderer& renderer)
{
	if (!mActive || mCompareInterval <= 0 || mStageIndex < 0 || (mFrame % mCompareInterval) != 0)
		return;

	if (nullptr == mReferenceRenderer)
	{
		mReferenceTexture = new DrawerTexture();
		mReferenceTexture->setupAsRenderTarget(Configuration::instance().mGameScreen);
		mReferenceRenderer = new SoftwareRenderer(renderParts, *mReferenceTexture);
		mReferenceRenderer->initialize();
	}

	char name[32];
	snprintf(name, sizeof(name), "%04x", mStages[mStageIndex]);
	compareImages(mResults.mComparison, geometries, gameScreenTexture, name);
	if (mStressTest)
	{
		runStressTest(renderParts, geometries, gameScreenTexture, renderer);
	}
}

void StageTest::compareImages(Comparison& comparison, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture, const char* name)
{
	GxmDrawerTexture* texture = gameScreenTexture.getImplementation<GxmDrawerTexture>();
	GxmDevice::RenderTarget* renderTarget = (nullptr == texture) ? nullptr : texture->accessRenderTarget();
	if (nullptr == renderTarget)
		return;

	const Vec2i size = renderTarget->mTexture.mSize;
	mReferenceRenderer->setGameResolution(size);
	mReferenceRenderer->renderGameScreen(geometries);

	mReadBuffer.resize(size.x * size.y);
	GxmDevice::instance().readRenderTarget(*renderTarget, &mReadBuffer[0]);

	// Blending uses different rounding, which can add up to a few steps
	constexpr int ROUNDING_TOLERANCE = 2;
	const uint32* reference = mReferenceTexture->accessBitmap().getData();
	int numDifferent = 0;
	for (int k = 0; k < size.x * size.y; ++k)
	{
		const uint32 a = mReadBuffer[k];
		const uint32 b = reference[k];
		if (((a ^ b) & 0xffffff) == 0)
			continue;
		int difference = 0;
		for (int shift = 0; shift < 24; shift += 8)
			difference = std::max(difference, std::abs((int)((a >> shift) & 0xff) - (int)((b >> shift) & 0xff)));
		comparison.mMaxDifference = std::max(comparison.mMaxDifference, difference);
		if (difference > ROUNDING_TOLERANCE)
			++numDifferent;
		else
			++comparison.mNumRounding;
	}

	++comparison.mNumCompared;
	comparison.mNumDifferent += numDifferent;
	if (numDifferent > 0)
		++comparison.mNumDifferentFrames;
	if (numDifferent > comparison.mMaxDifferentPixels)
	{
		// Only the worst case is kept
		comparison.mMaxDifferentPixels = numDifferent;
		comparison.mWorstFrame = mFrame;
		sceIoMkdir(STAGETEST_DIR "diff", 0777);
		for (int k = 0; k < 2; ++k)
		{
			char filename[128];
			snprintf(filename, sizeof(filename), STAGETEST_DIR "diff/%s_%s.raw", name, (k == 0) ? "gxm" : "ref");
			const SceUID file = sceIoOpen(filename, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
			if (file >= 0)
			{
				sceIoWrite(file, (k == 0) ? &mReadBuffer[0] : reference, size.x * size.y * 4);
				sceIoClose(file);
			}
		}
	}
}

void StageTest::runStressTest(RenderParts& renderParts, const std::vector<Geometry*>& originalGeometries, DrawerTexture& gameScreenTexture, Renderer& renderer)
{
	using namespace renderitems;
	const int variant = (mNumStressTests++) % NUM_VARIANTS;
	std::vector<Geometry*> geometries = originalGeometries;
	ScrollOffsetsManager& som = renderParts.getScrollOffsetsManager();
	PaletteManager& paletteManager = renderParts.getPaletteManager();
	Configuration& config = Configuration::instance();

	// Always use the same random numbers
	static uint32 randomState = 0x12345678;
	const auto random = [&](int range) -> int
	{
		randomState ^= randomState << 13;
		randomState ^= randomState >> 17;
		randomState ^= randomState << 5;
		return (int)((randomState >> 4) % (uint32)range);
	};
	const auto randomFloat = [&](float minimum, float maximum) -> float  { return minimum + (maximum - minimum) * (float)random(1001) / 1000.0f; };

	// Remember everything that gets changed here
	struct SavedSprite
	{
		SpriteInfo* mSprite;
		bool mPriorityFlag;
		Color mTintColor, mAddedColor;
		BlendMode mBlendMode;
		Transform2D mTransformation;
	};
	std::vector<SavedSprite> savedSprites;
	for (const Geometry* geometry : geometries)
	{
		if (geometry->getType() != Geometry::Type::SPRITE)
			continue;
		SpriteInfo& sprite = const_cast<SpriteInfo&>(geometry->as<SpriteGeometry>().mSpriteInfo);
		if (!sprite.isSprite())
			continue;
		const bool isCustom = (sprite.getType() != RenderItem::Type::VDP_SPRITE);
		savedSprites.push_back({ &sprite, sprite.mPriorityFlag, sprite.mTintColor, sprite.mAddedColor, sprite.mBlendMode, isCustom ? static_cast<CustomSpriteInfoBase&>(sprite).mTransformation : Transform2D() });
	}
	const bool oldVerticalScrolling = som.getVerticalScrolling();
	const int16 oldBias = som.getVerticalScrollOffsetBias();
	bool oldNoRepeat[4];
	uint16 oldOffsetsH[4][0x100];
	uint16 oldOffsetsV[4][0x20];
	for (int k = 0; k < 4; ++k)
	{
		oldNoRepeat[k] = som.getHorizontalScrollNoRepeat(k);
		memcpy(oldOffsetsH[k], som.getScrollOffsetsH(k), sizeof(oldOffsetsH[k]));
		memcpy(oldOffsetsV[k], som.getScrollOffsetsV(k), sizeof(oldOffsetsV[k]));
	}
	const int oldSplit = paletteManager.mSplitPositionY;
	const auto oldBlur = config.mBackgroundBlur;

	const auto forEachSprite = [&](const std::function<void(SpriteInfo&, Transform2D*)>& callback)
	{
		for (SavedSprite& saved : savedSprites)
		{
			const bool isCustom = (saved.mSprite->getType() != RenderItem::Type::VDP_SPRITE);
			callback(*saved.mSprite, isCustom ? &static_cast<CustomSpriteInfoBase*>(saved.mSprite)->mTransformation : nullptr);
		}
	};
	const auto randomizeColumns = [&]()
	{
		som.setVerticalScrolling(true);
		for (int k = 0; k < 4; ++k)
			for (int i = 0; i < 0x20; ++i)
				const_cast<uint16*>(som.getScrollOffsetsV(k))[i] += random(32);
	};
	const auto randomizeNoRepeat = [&]()
	{
		for (int k = 0; k < 4; ++k)
		{
			som.setHorizontalScrollNoRepeat(k, true);
			const int base = random(3) * 0x700;
			for (int i = 0; i < 0x100; ++i)
				const_cast<uint16*>(som.getScrollOffsetsH(k))[i] = (uint16)((base + i * (random(2) + 1) + random(16)) & 0x0fff);
		}
	};
	const auto insertBeforeQueue = [&](Geometry& geometry, uint16 renderQueue)
	{
		geometry.mRenderQueue = renderQueue;
		size_t index = 0;
		while (index < geometries.size() && geometries[index]->mRenderQueue < renderQueue)
			++index;
		geometries.insert(geometries.begin() + index, &geometry);
	};

	ViewportGeometry viewport(Recti(20 + random(100), 10 + random(60), 60 + random(200), 40 + random(100)));
	EffectBlurGeometry blur(1 + variant % 4);
	RectGeometry rect(Recti(random(200) - 20, random(120) - 20, 40 + random(300), 40 + random(200)), Color(randomFloat(0.0f, 1.0f), randomFloat(0.0f, 1.0f), randomFloat(0.0f, 1.0f), randomFloat(0.0f, 1.0f)));
	SpriteMaskInfo maskInfo;
	maskInfo.mPosition.set(random(300) - 20, random(150) - 20);
	maskInfo.mInterpolatedPosition = maskInfo.mPosition;
	maskInfo.mSize.set(30 + random(200), 30 + random(100));
	SpriteGeometry mask(maskInfo);

	if (variant < 8)
	{
		// All blend modes, with only partially opaque sprites
		forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)
		{
			if (nullptr == transform)
				return;		// Not supported by the software renderer
			sprite.mBlendMode = (BlendMode)variant;
			if (variant != (int)BlendMode::OPAQUE)
				sprite.mTintColor.a = randomFloat(0.2f, 1.0f);
		});
	}
	else switch (variant)
	{
		case 8:		// Tint and added color
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)
			{
				sprite.mTintColor = Color(randomFloat(0.0f, 1.0f), randomFloat(0.0f, 1.0f), randomFloat(0.0f, 1.0f), 1.0f);
				sprite.mAddedColor = Color(randomFloat(0.0f, 0.5f), randomFloat(0.0f, 0.5f), randomFloat(0.0f, 0.5f), 0.0f);
			});
			break;
		case 9:		// Flips and rotations by 90 degrees
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)
			{
				static const float MATRICES[7][4] = { { -1, 0, 0, 1 }, { 1, 0, 0, -1 }, { -1, 0, 0, -1 }, { 0, 1, -1, 0 }, { 0, -1, 1, 0 }, { 0, 1, 1, 0 }, { 0, -1, -1, 0 } };
				const float* m = MATRICES[random(7)];
				if (nullptr != transform)
					transform->setByMatrix(m[0], m[1], m[2], m[3]);
			});
			break;
		case 10:	// Free rotation
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)  { if (nullptr != transform) transform->setRotationByAngle(randomFloat(-3.1f, 3.1f)); });
			break;
		case 11:	// Scaling
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)  { if (nullptr != transform) transform->setRotationAndScale(0.0f, Vec2f(randomFloat(0.3f, 3.0f), randomFloat(0.3f, 3.0f))); });
			break;
		case 12:	// Different priorities
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)  { sprite.mPriorityFlag = !sprite.mPriorityFlag; });
			break;
		case 13:	// Viewport for everything
			geometries.insert(geometries.begin(), &viewport);
			break;
		case 14:	// Viewport for sprites
			insertBeforeQueue(viewport, 0x8000);
			break;
		case 15:	// Individual vertical scroll offsets
			randomizeColumns();
			som.setVerticalScrollOffsetBias((int16)random(16));
			break;
		case 16:	// No plane repeat
			randomizeNoRepeat();
			break;
		case 17:
			randomizeNoRepeat();
			randomizeColumns();
			break;
		case 18:	// Water surface
			paletteManager.mSplitPositionY = random(224);
			break;
		case 19:	// Water surface together with rotation
			paletteManager.mSplitPositionY = 60 + random(100);
			forEachSprite([&](SpriteInfo& sprite, Transform2D* transform)  { if (nullptr != transform) transform->setRotationByAngle(randomFloat(-3.1f, 3.1f)); });
			break;
		case 20:
		case 21:	// Blur
			blur.mBlurValue = 1 + random(4);
			config.mBackgroundBlur = blur.mBlurValue;
			for (size_t k = 0; k < geometries.size(); ++k)
			{
				if (geometries[k]->getType() == Geometry::Type::EFFECT_BLUR)
					geometries.erase(geometries.begin() + (k--));
			}
			insertBeforeQueue(blur, 0x1800);
			break;
		case 22:	// Sprite mask
			mask.mRenderQueue = 0xffff;
			geometries.push_back(&mask);
			break;
		case 23:	// Half-transparent rectangle
			insertBeforeQueue(rect, 0x8000);
			break;
	}

	renderer.renderGameScreen(geometries);
	char name[32];
	snprintf(name, sizeof(name), "stress%02d", variant);
	compareImages(mStressResults[variant], geometries, gameScreenTexture, name);

	// Restore everything
	for (const SavedSprite& saved : savedSprites)
	{
		saved.mSprite->mPriorityFlag = saved.mPriorityFlag;
		saved.mSprite->mTintColor = saved.mTintColor;
		saved.mSprite->mAddedColor = saved.mAddedColor;
		saved.mSprite->mBlendMode = saved.mBlendMode;
		if (saved.mSprite->getType() != RenderItem::Type::VDP_SPRITE)
			static_cast<CustomSpriteInfoBase*>(saved.mSprite)->mTransformation = saved.mTransformation;
	}
	som.setVerticalScrolling(oldVerticalScrolling);
	som.setVerticalScrollOffsetBias(oldBias);
	for (int k = 0; k < 4; ++k)
	{
		som.setHorizontalScrollNoRepeat(k, oldNoRepeat[k]);
		memcpy(const_cast<uint16*>(som.getScrollOffsetsH(k)), oldOffsetsH[k], sizeof(oldOffsetsH[k]));
		memcpy(const_cast<uint16*>(som.getScrollOffsetsV(k)), oldOffsetsV[k], sizeof(oldOffsetsV[k]));
	}
	paletteManager.mSplitPositionY = oldSplit;
	config.mBackgroundBlur = oldBlur;
	renderer.renderGameScreen(originalGeometries);
}

void StageTest::onFrameFinished(double totalTime, double workTime, double simulationTime, double renderingTime)
{
	if (!mActive || mStageIndex < 0)
		return;

	++mFrame;
	if (mFrame <= 30)
		return;		// Don't count level loading

	if (totalTime > 0.03)
		sceClibPrintf("SLOWFRAME stage %04x frame %d: total %d, work %d, simulation %d, rendering %d us\n", mStages[mStageIndex], mFrame, (int)(totalTime * 1e6), (int)(workTime * 1e6), (int)(simulationTime * 1e6), (int)(renderingTime * 1e6));

	++mResults.mNumFrames;
	mResults.mSumTotal += totalTime;
	mResults.mSumWork += workTime;
	mResults.mSumSimulation += simulationTime;
	mResults.mSumRendering += renderingTime;
	mResults.mMaxTotal = std::max(mResults.mMaxTotal, totalTime);
	mResults.mMaxWork = std::max(mResults.mMaxWork, workTime);
	if (totalTime > 0.0175)
		++mResults.mNumSlowFrames;
	if (totalTime > 0.034)
		++mResults.mNumVerySlowFrames;
}

void StageTest::writeResults()
{
	const Results& r = mResults;
	const double factor = 1000.0 / (double)std::max(r.mNumFrames, 1);
	FILE* file = fopen(STAGETEST_DIR "stagetest.csv", "a");
	if (nullptr == file)
		return;
	fprintf(file, "%04x,%d,%.2f,%.2f,%d,%d,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d\n", mStages[mStageIndex], r.mNumFrames, r.mSumTotal * factor, r.mMaxTotal * 1000.0, r.mNumSlowFrames, r.mNumVerySlowFrames,
			r.mSumWork * factor, r.mMaxWork * 1000.0, r.mSumSimulation * factor, r.mSumRendering * factor, r.mComparison.mNumCompared, r.mComparison.mNumDifferentFrames, r.mComparison.mMaxDifferentPixels, r.mComparison.mWorstFrame,
			r.mComparison.mMaxDifference, r.mComparison.mNumRounding, r.mComparison.mNumDifferent);
	fclose(file);

	if (mStressTest && nullptr != (file = fopen(STAGETEST_DIR "stresstest.csv", "w")))
	{
		fprintf(file, "variant,compared,different,maxpixels,maxdiff,sumrounding,sumdifferent\n");
		for (int k = 0; k < NUM_VARIANTS; ++k)
		{
			const Comparison& c = mStressResults[k];
			fprintf(file, "%d,%d,%d,%d,%d,%d,%d\n", k, c.mNumCompared, c.mNumDifferentFrames, c.mMaxDifferentPixels, c.mMaxDifference, c.mNumRounding, c.mNumDifferent);
		}
		fclose(file);
	}
}

#endif
