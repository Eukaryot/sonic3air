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
#include "oxygen/application/input/ControlsIn.h"
#include "oxygen/drawing/DrawerTexture.h"
#include "oxygen/drawing/gxm/GxmDevice.h"
#include "oxygen/drawing/gxm/GxmResources.h"
#include "oxygen/rendering/software/SoftwareRenderer.h"

#include <psp2/io/stat.h>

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
	mUncapped = (uncapped != 0);
	mActive = !mStages.empty() && mFramesPerStage > 0;
	if (mActive)
	{
		file = fopen(STAGETEST_DIR "stagetest.csv", "w");
		if (nullptr != file)
		{
			fprintf(file, "stage,frames,total_avg,total_max,over17,over34,work_avg,work_max,sim_avg,render_avg,compared,different,maxpixels,worstframe\n");
			fclose(file);
		}
	}
}

int StageTest::pollNextStage()
{
	if (!mActive || (mStageIndex >= 0 && mFrame < mFramesPerStage))
		return -1;

	if (mStageIndex >= 0)
		writeResults();
	mFrame = 0;
	mResults = Results();
	mNumSavedImages = 0;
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

void StageTest::onFrameRendered(RenderParts& renderParts, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture)
{
	if (!mActive || mCompareInterval <= 0 || mStageIndex < 0 || (mFrame % mCompareInterval) != 0)
		return;
	GxmDrawerTexture* texture = gameScreenTexture.getImplementation<GxmDrawerTexture>();
	GxmDevice::RenderTarget* renderTarget = (nullptr == texture) ? nullptr : texture->accessRenderTarget();
	if (nullptr == renderTarget)
		return;

	const Vec2i size = renderTarget->mTexture.mSize;
	if (nullptr == mReferenceRenderer)
	{
		mReferenceTexture = new DrawerTexture();
		mReferenceTexture->setupAsRenderTarget(size);
		mReferenceRenderer = new SoftwareRenderer(renderParts, *mReferenceTexture);
		mReferenceRenderer->initialize();
	}
	mReferenceRenderer->setGameResolution(size);
	mReferenceRenderer->renderGameScreen(geometries);

	mReadBuffer.resize(size.x * size.y);
	GxmDevice::instance().readRenderTarget(*renderTarget, &mReadBuffer[0]);

	const uint32* reference = mReferenceTexture->accessBitmap().getData();
	int numDifferent = 0;
	for (int k = 0; k < size.x * size.y; ++k)
	{
		const uint32 a = mReadBuffer[k];
		const uint32 b = reference[k];
		if (std::abs((int)(a & 0xff) - (int)(b & 0xff)) > 5 || std::abs((int)((a >> 8) & 0xff) - (int)((b >> 8) & 0xff)) > 5 || std::abs((int)((a >> 16) & 0xff) - (int)((b >> 16) & 0xff)) > 5)
			++numDifferent;
	}

	++mResults.mNumCompared;
	if (numDifferent > 0)
		++mResults.mNumDifferentFrames;
	const bool isWorst = (numDifferent > mResults.mMaxDifferentPixels);
	if (isWorst)
	{
		mResults.mMaxDifferentPixels = numDifferent;
		mResults.mWorstFrame = mFrame;
	}
	if (isWorst && numDifferent >= 20 && mNumSavedImages < 6)
	{
		// Only the worst case is kept
		++mNumSavedImages;
		sceIoMkdir(STAGETEST_DIR "diff", 0777);
		for (int k = 0; k < 2; ++k)
		{
			char filename[128];
			snprintf(filename, sizeof(filename), STAGETEST_DIR "diff/%04x_%s.raw", mStages[mStageIndex], (k == 0) ? "gxm" : "ref");
			FILE* file = fopen(filename, "wb");
			if (nullptr != file)
			{
				fwrite((k == 0) ? &mReadBuffer[0] : reference, 4, size.x * size.y, file);
				fclose(file);
			}
		}
	}
}

void StageTest::onFrameFinished(double totalTime, double workTime, double simulationTime, double renderingTime)
{
	if (!mActive || mStageIndex < 0)
		return;

	++mFrame;
	if (mFrame <= 30)
		return;		// Don't count level loading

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
	fprintf(file, "%04x,%d,%.2f,%.2f,%d,%d,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%d\n", mStages[mStageIndex], r.mNumFrames, r.mSumTotal * factor, r.mMaxTotal * 1000.0, r.mNumSlowFrames, r.mNumVerySlowFrames,
			r.mSumWork * factor, r.mMaxWork * 1000.0, r.mSumSimulation * factor, r.mSumRendering * factor, r.mNumCompared, r.mNumDifferentFrames, r.mMaxDifferentPixels, r.mWorstFrame);
	fclose(file);
}

#endif
