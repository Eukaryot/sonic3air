/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"
#include "oxygen/helper/Profiling.h"
#include "oxygen/helper/StageTest.h"


namespace profiling
{
	Profiling::Region mRootRegion;
	std::map<uint16, Profiling::Region> mRegionsByID;		// Does not contain root region
	std::vector<Profiling::Region*> mAllRegions;
	std::vector<Profiling::Region*> mRegionStack;
	Profiling::AdditionalData mAdditionalData;
	int mAccumulatedFrames = 0;

	Profiling::Region* getRegionByID(uint16 id)
	{
		const auto it = mRegionsByID.find(id);
		return (it == mRegionsByID.end()) ? nullptr : &it->second;
	}
}

using namespace profiling;


#if defined(PLATFORM_VITA)
namespace
{
	// Writes one line of frame timings per 60 frames to "perflog.csv", if a file "perflog.enable" exists in the game directory
	void writePerformanceLog(int numSimulationFrames)
	{
		if (StageTest::instance().isActive())
		{
			double times[4] = { mAllRegions[0]->mFrameTimes.back().mInclusiveTime, 0.0, 0.0, 0.0 };		// Total, frame sync, simulation, rendering
			for (const Profiling::Region* region : mAllRegions)
			{
				const int index = (region->mName == "Frame Sync") ? 1 : (region->mName == "Simulation") ? 2 : (region->mName == "Rendering") ? 3 : 0;
				if (index > 0)
					times[index] = region->mFrameTimes.back().mInclusiveTime;
			}
			StageTest::instance().onFrameFinished(times[0], times[0] - times[1], times[2], times[3]);
		}

		static const bool enabled = FTX::FileSystem->exists(L"ux0:data/sonic3air/perflog.enable");
		if (!enabled)
			return;

		constexpr int NUM_FRAMES = 60;
		constexpr int NUM_REGIONS = 8;
		static double sumTimes[NUM_REGIONS] = { 0.0 };
		static double maxTimes[NUM_REGIONS] = { 0.0 };
		static double sumWork = 0.0;
		static double maxWork = 0.0;
		static int numSlowFrames = 0;
		static int numSimFrames = 0;
		static int numFrames = 0;
		static int lineNumber = 0;

		const int numRegions = std::min<int>((int)mAllRegions.size(), NUM_REGIONS);
		double work = mAllRegions[0]->mFrameTimes.back().mInclusiveTime;
		for (int i = 0; i < numRegions; ++i)
		{
			const double time = mAllRegions[i]->mFrameTimes.back().mInclusiveTime;
			sumTimes[i] += time;
			maxTimes[i] = std::max(maxTimes[i], time);
			if (mAllRegions[i]->mName == "Frame Sync")
				work -= time;
		}
		sumWork += work;
		maxWork = std::max(maxWork, work);
		if (work > 1.0 / 60.0)
			++numSlowFrames;
		numSimFrames += numSimulationFrames;

		++numFrames;
		if (numFrames < NUM_FRAMES)
			return;

		FILE* file = fopen("ux0:data/sonic3air/perflog.csv", (lineNumber == 0) ? "w" : "a");
		if (nullptr != file)
		{
			if (lineNumber == 0)
			{
				fprintf(file, "line,fps,simframes,slow,work_avg,work_max");
				for (int i = 0; i < numRegions; ++i)
					fprintf(file, ",%s_avg,%s_max", mAllRegions[i]->mName.c_str(), mAllRegions[i]->mName.c_str());
				fprintf(file, "\n");
			}
			fprintf(file, "%d,%.1f,%d,%d,%.2f,%.2f", lineNumber, numFrames / std::max(sumTimes[0], 0.001), numSimFrames, numSlowFrames, sumWork * 1000.0 / numFrames, maxWork * 1000.0);
			for (int i = 0; i < numRegions; ++i)
				fprintf(file, ",%.2f,%.2f", sumTimes[i] * 1000.0 / numFrames, maxTimes[i] * 1000.0);
			fprintf(file, "\n");
			fclose(file);
		}
		++lineNumber;

		for (int i = 0; i < NUM_REGIONS; ++i)
			sumTimes[i] = maxTimes[i] = 0.0;
		sumWork = maxWork = 0.0;
		numSlowFrames = numSimFrames = numFrames = 0;
	}
}
#endif


void Profiling::startup()
{
	// No need to do things twice
	if (!mAllRegions.empty())
		return;

	mRootRegion.mName = "root";
	mAllRegions.push_back(&mRootRegion);
	mRegionStack.push_back(&mRootRegion);
}

void Profiling::registerRegion(uint16 id, const char* name, const Color& color)
{
	RMX_ASSERT(mRegionsByID.count(id) == 0, "Profiling region with id " << id << " registered twice, second time with name '" << name << "'");

	Profiling::Region& region = mRegionsByID[id];
	region.mName = name;
	region.mColor = color;
	mAllRegions.push_back(&region);
}

void Profiling::pushRegion(uint16 id)
{
	Region* region = getRegionByID(id);
	RMX_ASSERT(nullptr != region, "Profiling region with id " << id << " not found");
	RMX_ASSERT(!region->mOnStack, "Profiling region with name '" << region->mName << "' is already on the stack");
	RMX_ASSERT(mRegionStack.size() >= 1, "Profiling region stack got emptied before");

	mRegionStack.push_back(region);
	region->mOnStack = true;
	region->mTimer.resumeTiming();

	if (nullptr == region->mParent)
	{
		region->mParent = mRegionStack[mRegionStack.size() - 2];
		region->mParent->mChildren.push_back(region);
	}
	else
	{
		RMX_ASSERT(region->mParent == mRegionStack[mRegionStack.size() - 2], "Profiling region '" << region->mName << "' has different parents on the stack: '" << region->mParent->mName << "' and '" << mRegionStack[mRegionStack.size() - 2] << "'");
	}
}

void Profiling::popRegion(uint16 id)
{
	Region* region = getRegionByID(id);
	RMX_ASSERT(nullptr != region, "Profiling region with id " << id << " not found");
	RMX_ASSERT(mRegionStack.size() >= 2, "Can't pop another profiling region from stack, that would remove the root region");
	RMX_ASSERT(mRegionStack.back() == region, "Profiling region to be popped must be top of stack");

	mRegionStack.pop_back();
	region->mOnStack = false;
	region->mTimer.pauseTiming();
}

void Profiling::nextFrame(int simulationFrameNumber)
{
	RMX_ASSERT(mRegionStack.size() == 1, "Profiling region stack must only contain the root on frame end");

	for (Region* region : mAllRegions)
	{
		const double lastTime = region->mTimer.getAccumulatedSecondsAndRestart();	// For root timer (which is usually still running), this will perform a stop and immediate restart
		while (region->mFrameTimes.size() >= MAX_FRAMES)
			region->mFrameTimes.pop_front();
		region->mFrameTimes.emplace_back();
		Region::Frame& frame = region->mFrameTimes.back();
		frame.mInclusiveTime = lastTime;
		frame.mExclusiveTime = lastTime;
		region->mAccumulatedTime += lastTime;
		region->mTimer.resetTiming();
	}
	for (Region* region : mAllRegions)
	{
		if (nullptr != region->mParent)
		{
			region->mParent->mFrameTimes.back().mExclusiveTime -= region->mFrameTimes.back().mExclusiveTime;
		}
	}
	mRootRegion.mTimer.resumeTiming();		// Needed for first frame to start timing

	static const PerFrameData dummy;
	const PerFrameData& oldData = mAdditionalData.mFrames.empty() ? dummy : mAdditionalData.mFrames.back();
	while (mAdditionalData.mFrames.size() >= MAX_FRAMES)
		mAdditionalData.mFrames.pop_front();
	mAdditionalData.mFrames.emplace_back();
	PerFrameData& data = mAdditionalData.mFrames.back();
	data.mSimulationFrameNumber = simulationFrameNumber;
	data.mNumSimulationFrames = simulationFrameNumber - oldData.mSimulationFrameNumber;
	mAdditionalData.mAccumulatedSimulationFrames += data.mNumSimulationFrames;

#if defined(PLATFORM_VITA)
	writePerformanceLog(data.mNumSimulationFrames);
#endif

	++mAccumulatedFrames;
	if (mAccumulatedFrames >= 30 || mRootRegion.mAccumulatedTime >= 1.0)
	{
		mAdditionalData.mAverageSimulationsPerSecond = (float)mAdditionalData.mAccumulatedSimulationFrames / (float)mRootRegion.mAccumulatedTime;
		mAdditionalData.mAccumulatedSimulationFrames = 0;

		while (mAdditionalData.mSimulationsPerSecondDeque.size() >= 10)
			mAdditionalData.mSimulationsPerSecondDeque.pop_front();
		mAdditionalData.mSimulationsPerSecondDeque.push_back(mAdditionalData.mAverageSimulationsPerSecond);
		mAdditionalData.mSmoothedSimulationsPerSecond = 0.0f;
		for (float value : mAdditionalData.mSimulationsPerSecondDeque)
			mAdditionalData.mSmoothedSimulationsPerSecond += value;
		mAdditionalData.mSmoothedSimulationsPerSecond /= (float)std::max<size_t>(1, mAdditionalData.mSimulationsPerSecondDeque.size());

		for (Region* region : mAllRegions)
		{
			region->mAverageTime = region->mAccumulatedTime / (float)mAccumulatedFrames;
			region->mAccumulatedTime = 0.0;
		}
		mAccumulatedFrames = 0;
	}
}

Profiling::Region& Profiling::getRootRegion()
{
	return mRootRegion;
}

void Profiling::listRegionsRecursive(std::vector<std::pair<Region*, int>>& outRegions)
{
	outRegions.clear();
	listRegionsRecursiveInternal(outRegions, mRootRegion, 1);
}

Profiling::AdditionalData& Profiling::getAdditionalData()
{
	return mAdditionalData;
}

void Profiling::listRegionsRecursiveInternal(std::vector<std::pair<Region*, int>>& outRegions, Region& parent, int level)
{
	for (Region* child : parent.mChildren)
	{
		outRegions.emplace_back(child, level);
		listRegionsRecursiveInternal(outRegions, *child, level + 1);
	}
}
