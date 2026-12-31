/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"
#include "oxygen/application/audio/AudioSourceBase.h"

#if defined(PLATFORM_VITA)	// For the emergency unloads
	#include "oxygen/application/audio/AudioOutBase.h"
	#include "oxygen/application/audio/AudioPlayer.h"
	#include "oxygen/engine/EngineMain.h"
#endif


AudioSourceBase::AudioSourceBase(AudioSourceType type, CachingType cachingType) :
	mAudioSourceType(type),
	mCachingType(cachingType)
{
	mMutex = SDL_CreateMutex();
}

AudioSourceBase::~AudioSourceBase()
{
	RMX_ASSERT(!isJobRegistered(), "Job still registered, even though it should have been removed in 'shutdown'");
	SDL_DestroyMutex(mMutex);

	mAudioBuffer.lock();
	mAudioBuffer.clear();
	mAudioBuffer.unlock();
}

AudioBuffer* AudioSourceBase::startup()
{
	if (mState == State::INACTIVE || isDynamic())
	{
		// Initial startup or reset from scratch
		mState = startupInternal();
		mReadTime = 0.0f;
	}
	return &mAudioBuffer;
}

void AudioSourceBase::shutdown()
{
	if (isJobRegistered())
	{
		FTX::JobManager->removeJob(*this);
	}
}

void AudioSourceBase::progress(float precacheTime)
{
	if (mState == State::STREAMING)
	{
		progressInternal(precacheTime);
	}
}

float AudioSourceBase::getMinimumPrecacheTime() const
{
	return needsMinimalLag() ? 0.1f : 0.25f;
}

float AudioSourceBase::getPreferredPrecacheTime() const
{
#if defined(PLATFORM_VITA)
	// Playback must go on while the main thread is busy for a moment (e.g. when leaving a menu or loading a stage), or when reading from the memory card takes longer
	//  -> Dynamic emulated sounds are excluded, as they have to react to changes like the tempo speedup
	if (!isDynamic() || mAudioSourceType == AudioSourceType::OGG_VORBIS)
		return 3.0f;
#endif
	return getMinimumPrecacheTime();
}

float AudioSourceBase::calculateJobPriority(float precacheTime) const
{
	const float length = mAudioBuffer.getLengthInSec();
	const float urgentlyMissing = mReadTime + getMinimumPrecacheTime() - length;
	if (urgentlyMissing > 0.0f)
		return urgentlyMissing;

	// Loading further ahead must not delay other audio sources, so use a tiny priority; or a negative one if there's nothing to do
	return std::min(precacheTime - length, 0.0001f);
}

bool AudioSourceBase::checkForUnload(float timestamp)
{
	bool mayUnload = false;

#if defined(PLATFORM_VITA)
	// PSVITA has limited RAM, so...
	if (((float)EngineMain::instance().getAudioOut().getAudioPlayer().getMemoryUsage() / 1048576.0f) >= 80.0f) // 80 MB
	{
		// Let's make an emergency forced unload since the buffer is getting too big
		mayUnload = (timestamp - mLastUsedTimestamp > 10.0f); // Everything not used in the past 10 seconds
	}
	if (EngineMain::instance().getAudioOut().getAudioPlayer().getNumPlayingSounds() == 0) // No sound playing
	{
		// Since it's silenced, lets take the chance to unload stuff
		mayUnload = (timestamp - mLastUsedTimestamp > 30.0f); // Everything not used in the past 30 seconds
	}
#endif

	if (isDynamic())
	{
		// Ignore tracks not loaded
		if (mAudioBuffer.getLengthInSec() > 0.2f)
		{
			// Unload after a few seconds already
			mayUnload = (timestamp - mLastUsedTimestamp > 10.0f);
		}
	}
	else
	{
		// Ignore short sounds, and tracks not loaded
		if (mAudioBuffer.getLengthInSec() > 5.0f)
		{
			// Unload after 3 minutes
		#if !defined(PLATFORM_VITA)
			mayUnload = (timestamp - mLastUsedTimestamp > 180.0f);
		#else
			// PSVITA has limited RAM, so...
			mayUnload = (timestamp - mLastUsedTimestamp > 60.0f); // 60 seconds and unload
		#endif
		}
	}

	if (mayUnload)
	{
		if (isJobRegistered())
		{
			FTX::JobManager->removeJob(*this);
		}

		SDL_LockMutex(mMutex);
		mAudioBuffer.lock();
		mAudioBuffer.clear();
		mAudioBuffer.unlock();
		mState = State::INACTIVE;
		mReadTime = 0.0f;

		resetInternal();

		SDL_UnlockMutex(mMutex);
		return true;
	}
	return false;
}
