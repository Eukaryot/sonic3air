/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

#if defined(PLATFORM_VITA)

class DrawerTexture;
class RenderParts;
class Renderer;
class SoftwareRenderer;
class Geometry;

// Automatic test for debugging: Runs through a list of stages with always the same input, measures frame times and optionally compares the GXM renderer's output to the software renderer
//  -> Only active if there's a file "ux0:data/sonic3air/stagetest.txt", with this content:
//      <number of frames per stage> <compare every n-th frame, or 0> <1 to disable v-sync> <characters> <stage codes in hex...>
//  -> Adding 100 to the characters enables the renderer stress test: Each comparison is done a second time with changed blend modes, transformations, scrolling, etc.
//  -> Results get written to "stagetest.csv", and those of the stress test to "stresstest.csv"
class StageTest
{
public:
	static StageTest& instance();

	inline bool isActive() const	{ return mActive; }
	inline bool isUncapped() const	{ return mActive && mUncapped; }
	inline uint8 getCharacters() const  { return (uint8)mCharacters; }

	int pollNextStage();	// Returns a stage code if it's time to start that stage, otherwise -1
	uint16 getInput() const;
	void onFrameRendered(RenderParts& renderParts, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture, Renderer& renderer);
	void onFrameFinished(double totalTime, double workTime, double simulationTime, double renderingTime);

private:
	StageTest();
	void writeResults();

	struct Comparison
	{
		int mNumCompared = 0;
		int mNumDifferentFrames = 0;	// Only counting frames with differences larger than just rounding
		int mMaxDifferentPixels = 0;
		int mWorstFrame = 0;
		int mMaxDifference = 0;			// Largest difference in a color channel
		int mNumRounding = 0;			// Pixels with a difference that's small enough to be just rounding
		int mNumDifferent = 0;			// All other different pixels
	};
	void compareImages(Comparison& comparison, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture, const char* name);
	void runStressTest(RenderParts& renderParts, const std::vector<Geometry*>& geometries, DrawerTexture& gameScreenTexture, Renderer& renderer);

private:
	bool mActive = false;
	int mFramesPerStage = 900;
	int mCompareInterval = 0;
	bool mUncapped = false;
	int mCharacters = 1;
	std::vector<int> mStages;

	int mStageIndex = -1;
	int mFrame = 0;
	struct Results
	{
		int mNumFrames = 0;
		int mNumSlowFrames = 0;
		int mNumVerySlowFrames = 0;
		double mSumTotal = 0.0, mMaxTotal = 0.0;
		double mSumWork = 0.0, mMaxWork = 0.0;
		double mSumSimulation = 0.0, mSumRendering = 0.0;
		Comparison mComparison;
	};
	Results mResults;

	static constexpr int NUM_VARIANTS = 24;
	bool mStressTest = false;
	int mNumStressTests = 0;
	Comparison mStressResults[NUM_VARIANTS];

	SoftwareRenderer* mReferenceRenderer = nullptr;
	DrawerTexture* mReferenceTexture = nullptr;
	std::vector<uint32> mReadBuffer;
};

#endif
