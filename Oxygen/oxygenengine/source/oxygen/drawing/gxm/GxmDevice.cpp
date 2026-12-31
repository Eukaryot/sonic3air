/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/gxm/GxmDevice.h"
#include "oxygen/helper/StageTest.h"
#include "oxygen/drawing/gxm/GxmShaders.h"

#include <psp2/common_dialog.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <vitashark.h>
#include <malloc.h>


namespace
{
	constexpr int NUM_DISPLAY_BUFFERS = 3;
	constexpr int MAX_PENDING_SWAPS = 2;
	constexpr int NUM_FRAME_SLOTS = NUM_DISPLAY_BUFFERS + 1;		// Number of frames until the GPU is guaranteed not to access a frame's memory any more
	constexpr uint32 VERTEX_BUFFER_SIZE = 0x200000;					// Per frame slot, enough for more than 9000 quads
	constexpr int MAX_QUADS_PER_BATCH = 16383;						// Limited by 16-bit indices
	constexpr uint32 VIDEO_POOL_SIZE = 64 * 1024 * 1024;
	constexpr uint32 MAIN_POOL_SIZE = 4 * 1024 * 1024;		// The game's heap already uses up most of the main memory
	constexpr int NUM_BLEND_MODES = 16;

	const char* SHADER_PACKAGE_DIR = "app0:shaders";							// Precompiled shaders inside the VPK, see "update-shaders.sh"
	const char* SHADER_CACHE_DIR = "ux0:data/sonic3air/shadercache";		// Only used for shaders missing there, i.e. during development

	struct DisplayData
	{
		void* mAddress;
		bool mUncapped = false;
	};

	void displayCallback(const void* callbackData)
	{
		const DisplayData& displayData = *static_cast<const DisplayData*>(callbackData);
		SceDisplayFrameBuf frameBuf;
		memset(&frameBuf, 0, sizeof(frameBuf));
		frameBuf.size = sizeof(frameBuf);
		frameBuf.base = displayData.mAddress;
		frameBuf.pitch = GxmDevice::SCREEN_WIDTH;
		frameBuf.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
		frameBuf.width = GxmDevice::SCREEN_WIDTH;
		frameBuf.height = GxmDevice::SCREEN_HEIGHT;
		if (displayData.mUncapped)
		{
			sceDisplaySetFrameBuf(&frameBuf, SCE_DISPLAY_SETBUF_IMMEDIATE);
			return;
		}
		sceDisplaySetFrameBuf(&frameBuf, SCE_DISPLAY_SETBUF_NEXTFRAME);
		sceDisplayWaitVblankStart();
	}

	void* allocateMapped(SceKernelMemBlockType type, uint32 size, SceUID& outUID)
	{
		const uint32 alignment = (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW) ? (256 * 1024) : (4 * 1024);
		size = (size + alignment - 1) & ~(alignment - 1);
		outUID = sceKernelAllocMemBlock("s3air_gxm", type, size, nullptr);
		if (outUID < 0)
			return nullptr;
		void* memory = nullptr;
		if (sceKernelGetMemBlockBase(outUID, &memory) < 0)
			return nullptr;
		if (sceGxmMapMemory(memory, size, (SceGxmMemoryAttribFlags)(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE)) < 0)
			return nullptr;
		return memory;
	}

	void* patcherHostAlloc(void*, unsigned int size)	{ return malloc(size); }
	void patcherHostFree(void*, void* memory)			{ free(memory); }

	SceGxmBlendInfo getBlendInfo(BlendMode blendMode)
	{
		// Alpha of the render target is always left untouched, i.e. it stays 1.0
		SceGxmBlendInfo info;
		memset(&info, 0, sizeof(info));
		info.colorMask = (SceGxmColorMask)(SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B);
		info.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
		info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
		info.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
		info.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		info.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
		info.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
		switch (blendMode)
		{
			case BlendMode::OPAQUE:
				info.colorSrc = SCE_GXM_BLEND_FACTOR_ONE;
				info.colorDst = SCE_GXM_BLEND_FACTOR_ZERO;
				break;
			case BlendMode::ADDITIVE:
				info.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
				break;
			case BlendMode::SUBTRACTIVE:
				info.colorFunc = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
				info.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
				break;
			case BlendMode::MULTIPLICATIVE:
				info.colorSrc = SCE_GXM_BLEND_FACTOR_DST_COLOR;
				info.colorDst = SCE_GXM_BLEND_FACTOR_ZERO;
				break;
			case BlendMode::MINIMUM:
				info.colorFunc = SCE_GXM_BLEND_FUNC_MIN;
				info.colorSrc = SCE_GXM_BLEND_FACTOR_ONE;
				info.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
				break;
			case BlendMode::MAXIMUM:
				info.colorFunc = SCE_GXM_BLEND_FUNC_MAX;
				info.colorSrc = SCE_GXM_BLEND_FACTOR_ONE;
				info.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
				break;
			default:
				break;
		}
		return info;
	}
}


namespace gxmdevice
{
	// Only for performance tests: Measures the GPU time needed for each scene, by waiting for the notifications the GPU writes when done with it
	class SceneTimer
	{
	public:
		void beginScene(SceGxmNotification& notification, int lastShader, Vec2i size, bool isScreen)
		{
			if (mThread < 0)
			{
				mRegion = sceGxmGetNotificationRegion();
				mThread = sceKernelCreateThread("s3air_gputimer", &threadFunc, 0x40, 0x4000, 0, 0, nullptr);
				SceneTimer* self = this;
				if (mThread >= 0)
					sceKernelStartThread(mThread, sizeof(self), &self);
			}
			const uint32 number = mSubmitted + 1;
			Scene& scene = mScenes[number % NUM];
			scene.mKey = (isScreen ? 0x1000000 : 0) + lastShader * 0x10000 + size.x;
			scene.mStart = sceKernelGetProcessTimeWide();
			notification.address = mRegion + (number % NUM);
			notification.value = number;
			mSubmitted = number;
		}

	private:
		static int threadFunc(SceSize, void* args)
		{
			(*(SceneTimer**)args)->run();
			return 0;
		}

		void run()
		{
			uint64 lastEnd = 0;
			uint32 number = 1;
			while (true)
			{
				while (mSubmitted < number || (int32)(mRegion[number % NUM] - number) < 0)
					sceKernelDelayThread(40);
				const uint64 now = sceKernelGetProcessTimeWide();
				const Scene& scene = mScenes[number % NUM];
				Total* total = &mTotals[0];
				while (total->mKey != 0 && total->mKey != scene.mKey && total < &mTotals[31])
					++total;
				total->mKey = scene.mKey;
				total->mTime += now - std::max(lastEnd, scene.mStart);
				++total->mCount;
				lastEnd = now;
				if (scene.mKey >= 0x1000000 && ++mFrames == 200)
				{
					for (Total& t : mTotals)
					{
						if (t.mKey != 0)
							sceClibPrintf("GPUTIME shader %d width %d%s: %d us per scene, %d scenes\n", (t.mKey >> 16) & 0xff, t.mKey & 0xffff, (t.mKey >= 0x1000000) ? " screen" : "", (int)(t.mTime / t.mCount), (int)t.mCount);
						t = Total();
					}
					mFrames = 0;
				}
				++number;
			}
		}

	private:
		static constexpr uint32 NUM = 256;
		struct Scene { int mKey = 0; uint64 mStart = 0; };
		struct Total { int mKey = 0; uint64 mTime = 0; uint32 mCount = 0; };
		Scene mScenes[NUM];
		Total mTotals[32];
		volatile uint32* mRegion = nullptr;
		volatile uint32 mSubmitted = 0;
		int mFrames = 0;
		SceUID mThread = -1;
	};
}

struct GxmDevice::Internal
{
	gxmdevice::SceneTimer mSceneTimer;
	const Texture* mShotSource = nullptr;	// Game screen before upscaling, only for debugging

	struct ShaderProgram
	{
		SceGxmProgram* mProgram = nullptr;
		SceGxmShaderPatcherId mId = nullptr;
		const SceGxmProgramParameter* mParams = nullptr;
		SceGxmFragmentProgram* mFragmentPrograms[NUM_BLEND_MODES] = { nullptr };
		bool mTriedLoading = false;
	};

	struct PendingFree
	{
		void* mMemory;
		bool mInVideoMemory;
		uint32 mFrame;
	};

	struct PendingTargetDestruction
	{
		SceGxmRenderTarget* mRenderTarget;
		uint32 mFrame;
	};

	struct State
	{
		Shader mShader = Shader::_NUM;
		BlendMode mBlendMode = BlendMode::OPAQUE;
		DepthMode mDepthMode = DepthMode::NONE;
		SceGxmTexture mTextures[MAX_TEXTURE_UNITS];
		uint32 mTextureMask = 0;
		float mUniforms[8] = { 0.0f };
	};

	// Memory
	SceClibMspace mVideoPool = nullptr;
	SceClibMspace mMainPool = nullptr;
	std::vector<PendingFree> mPendingFrees;
	std::vector<PendingTargetDestruction> mPendingTargets;

	// GXM objects
	SceGxmContext* mContext = nullptr;
	SceGxmShaderPatcher* mPatcher = nullptr;
	SceGxmRenderTarget* mDisplayTarget = nullptr;
	SceGxmColorSurface mDisplaySurfaces[NUM_DISPLAY_BUFFERS];
	SceGxmSyncObject* mDisplaySync[NUM_DISPLAY_BUFFERS] = { nullptr };
	void* mDisplayBuffers[NUM_DISPLAY_BUFFERS] = { nullptr };
	int mBackBuffer = 0;
	int mFrontBuffer = NUM_DISPLAY_BUFFERS - 1;

	// Shaders
	SceGxmProgram* mVertexGxp = nullptr;
	SceGxmShaderPatcherId mVertexId = nullptr;
	SceGxmVertexProgram* mVertexProgram = nullptr;
	SceGxmFragmentProgram* mClearProgram = nullptr;
	ShaderProgram mShaders[(size_t)Shader::_NUM];
	bool mCompilerStarted = false;

	// Current frame
	uint32 mFrameNumber = 0;
	uint8* mVertexBuffers[NUM_FRAME_SLOTS] = { nullptr };
	uint16* mIndexBuffer = nullptr;
	uint32 mVertexOffset = 0;		// In vertices
	bool mSceneActive = false;
	bool mDisplayRenderedThisFrame = false;
	RenderTarget* mTarget = nullptr;
	Vec2i mTargetSize = Vec2i(SCREEN_WIDTH, SCREEN_HEIGHT);

	// Batching
	State mState;
	bool mStateDirty = true;
	uint32 mBatchStart = 0;
	uint32 mBatchVertices = 0;
	float mClip[4] = { 0.0f, 0.0f, (float)SCREEN_WIDTH, (float)SCREEN_HEIGHT };

	void* allocate(uint32 size, bool inVideoMemory, uint32 alignment)
	{
		size = (size + 63) & ~63;
		void* memory = sceClibMspaceMemalign(inVideoMemory ? mVideoPool : mMainPool, alignment, size);
		if (nullptr == memory && !inVideoMemory)
			memory = sceClibMspaceMemalign(mVideoPool, alignment, size);
		return memory;
	}

	void freeNow(void* memory)
	{
		// Find out which pool this belongs to, as "allocate" could have used a fallback
		const uint8* videoStart = mVideoPoolStart;
		const bool inVideoPool = ((uint8*)memory >= videoStart && (uint8*)memory < videoStart + mVideoPoolSize);
		sceClibMspaceFree(inVideoPool ? mVideoPool : mMainPool, memory);
	}

	void cleanupPending(bool all)
	{
		size_t count = 0;
		for (const PendingFree& pending : mPendingFrees)
		{
			if (all || mFrameNumber - pending.mFrame >= NUM_FRAME_SLOTS)
				freeNow(pending.mMemory);
			else
				mPendingFrees[count++] = pending;
		}
		mPendingFrees.resize(count);

		count = 0;
		for (const PendingTargetDestruction& pending : mPendingTargets)
		{
			if (all || mFrameNumber - pending.mFrame >= NUM_FRAME_SLOTS)
				sceGxmDestroyRenderTarget(pending.mRenderTarget);
			else
				mPendingTargets[count++] = pending;
		}
		mPendingTargets.resize(count);
	}

	SceGxmProgram* loadProgram(const char* filename)
	{
		const SceUID file = sceIoOpen(filename, SCE_O_RDONLY, 0);
		if (file < 0)
			return nullptr;
		const int size = (int)sceIoLseek32(file, 0, SCE_SEEK_END);
		sceIoLseek32(file, 0, SCE_SEEK_SET);
		SceGxmProgram* program = (size > 0) ? (SceGxmProgram*)memalign(16, size) : nullptr;
		const bool success = (nullptr != program && sceIoRead(file, program, size) == size && sceGxmProgramCheck(program) >= 0);
		sceIoClose(file);
		if (success)
			return program;
		free(program);
		return nullptr;
	}

	SceGxmProgram* compile(const std::string& originalSource, bool isVertexShader, const char* name)
	{
		// For debugging: Shader source can be overridden by a file
		std::string source = originalSource;
		{
			char overrideFilename[128];
			snprintf(overrideFilename, sizeof(overrideFilename), "ux0:data/sonic3air/shader_override/%s.cg", name);
			FILE* overrideFile = fopen(overrideFilename, "rb");
			if (nullptr != overrideFile)
			{
				char buffer[1024];
				size_t bytes;
				source.clear();
				while ((bytes = fread(buffer, 1, sizeof(buffer), overrideFile)) > 0)
					source.append(buffer, bytes);
				fclose(overrideFile);
				RMX_LOG_INFO("GXM: Using override for shader '" << name << "'");
			}
		}

		// The file name includes a hash of the source, so outdated files are never used
		char filename[128];
		const uint64 hash = rmx::getMurmur2_64((const uint8*)source.data(), source.size());
		for (const char* directory : { SHADER_PACKAGE_DIR, SHADER_CACHE_DIR })
		{
			snprintf(filename, sizeof(filename), "%s/%s_%08x%08x.gxp", directory, name, (unsigned int)(hash >> 32), (unsigned int)hash);
			SceGxmProgram* program = loadProgram(filename);
			if (nullptr != program)
				return program;
		}

		if (!mCompilerStarted)
		{
			shark_set_allocators(malloc, free);
			int result = shark_init("ur0:data/libshacccg.suprx");
			if (result < 0)
				result = shark_init("ur0:data/external/libshacccg.suprx");
			if (result < 0)
			{
				RMX_LOG_INFO("GXM: Could not start the shader compiler (" << rmx::hexString((uint32)result, 8) << ")");
				return nullptr;
			}
			shark_install_log_cb([](const char* message, shark_log_level level, int line)
			{
				if (level == SHARK_LOG_ERROR)
					RMX_LOG_INFO("GXM: Shader error in line " << line << ": " << message);
			});
			mCompilerStarted = true;
		}

		uint32_t size = source.size();
		SceGxmProgram* compiled = shark_compile_shader_extended(source.c_str(), &size, isVertexShader ? SHARK_VERTEX_SHADER : SHARK_FRAGMENT_SHADER, SHARK_OPT_FAST, 1, 0, 1);
		if (nullptr == compiled)
		{
			RMX_LOG_INFO("GXM: Failed to compile shader '" << name << "'");
			shark_clear_output();
			return nullptr;
		}
		SceGxmProgram* program = (SceGxmProgram*)memalign(16, size);
		memcpy(program, compiled, size);
		shark_clear_output();
		RMX_LOG_INFO("GXM: Compiled shader '" << name << "' (" << size << " bytes)");

		sceIoMkdir(SHADER_CACHE_DIR, 0777);
		const SceUID file = sceIoOpen(filename, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
		if (file >= 0)
		{
			sceIoWrite(file, program, size);
			sceIoClose(file);
		}
		return program;
	}

	SceGxmFragmentProgram* getFragmentProgram(Shader shader, BlendMode blendMode)
	{
		ShaderProgram& shaderProgram = mShaders[(size_t)shader];
		if (!shaderProgram.mTriedLoading)
		{
			shaderProgram.mTriedLoading = true;
			const std::string discard = "#define DISCARD\n";
			const std::string vscroll = "#define VSCROLL\n";
			std::string source;
			const char* name = "";
			switch (shader)
			{
				case Shader::COLOR:					name = "color";				source = gxmshaders::COLOR;  break;
				case Shader::TEXTURED:				name = "textured";			source = gxmshaders::TEXTURED;  break;
				case Shader::TEXTURED_DISCARD:		name = "textured_d";		source = discard + gxmshaders::TEXTURED;  break;
				case Shader::INDEXED:				name = "indexed";			source = gxmshaders::INDEXED;  break;
				case Shader::INDEXED_DISCARD:		name = "indexed_d";			source = discard + gxmshaders::INDEXED;  break;
				case Shader::PATTERN:				name = "pattern";			source = gxmshaders::PATTERN;  break;
				case Shader::PATTERN_DISCARD:		name = "pattern_d";			source = discard + gxmshaders::PATTERN;  break;
				case Shader::PLANE:					name = "plane";				source = gxmshaders::PLANE;  break;
				case Shader::PLANE_DISCARD:			name = "plane_d";			source = discard + gxmshaders::PLANE;  break;
				case Shader::PLANE_VSCROLL:			name = "plane_v";			source = vscroll + gxmshaders::PLANE;  break;
				case Shader::PLANE_VSCROLL_DISCARD:	name = "plane_v_d";			source = vscroll + discard + gxmshaders::PLANE;  break;
				case Shader::BLUR:					name = "blur";				source = gxmshaders::BLUR;  break;
				case Shader::UPSCALE_SOFT:			name = "upscale_soft";		source = gxmshaders::UPSCALE_SOFT;  break;
				case Shader::UPSCALE_SCANLINES:		name = "upscale_scanlines";	source = std::string("#define SCANLINES\n") + gxmshaders::UPSCALE_SOFT;  break;
				case Shader::UPSCALE_SHARP_SCANLINES:	name = "upscale_sharp_scanlines";  source = gxmshaders::UPSCALE_SHARP_SCANLINES;  break;
				case Shader::UPSCALE_XBRZ_COLORS:	name = "xbrz_colors";		source = gxmshaders::UPSCALE_XBRZ_COLORS;  break;
				case Shader::UPSCALE_XBRZ_MAP:		name = "xbrz_map";			source = gxmshaders::UPSCALE_XBRZ_MAP;  break;
				case Shader::UPSCALE_XBRZ_CORNERS:	name = "xbrz_corners";		source = gxmshaders::UPSCALE_XBRZ_CORNERS;  break;
				case Shader::UPSCALE_XBRZ_PASS0:	name = "xbrz_pass0";		source = gxmshaders::UPSCALE_XBRZ_PASS0;  break;
				case Shader::UPSCALE_XBRZ_PASS1:	name = "xbrz_pass1";		source = gxmshaders::UPSCALE_XBRZ_PASS1;  break;
				case Shader::UPSCALE_HQX_MAP:		name = "hqx_map";			source = gxmshaders::UPSCALE_HQX_MAP;  break;
				case Shader::UPSCALE_HQX_PASS0:		name = "hqx_pass0";			source = gxmshaders::UPSCALE_HQX_PASS0;  break;
				case Shader::UPSCALE_HQ2X:			name = "hq2x";				source = std::string("#define SCALE 2.0\n") + gxmshaders::UPSCALE_HQX_PASS1;  break;
				case Shader::UPSCALE_HQ3X:			name = "hq3x";				source = std::string("#define SCALE 3.0\n") + gxmshaders::UPSCALE_HQX_PASS1;  break;
				case Shader::UPSCALE_HQ4X:			name = "hq4x";				source = std::string("#define SCALE 4.0\n") + gxmshaders::UPSCALE_HQX_PASS1;  break;
				case Shader::_NUM:					break;
			}

			if (!source.empty())
			{
				shaderProgram.mProgram = compile(source, false, name);
				if (nullptr != shaderProgram.mProgram)
				{
					sceGxmShaderPatcherRegisterProgram(mPatcher, shaderProgram.mProgram, &shaderProgram.mId);
					shaderProgram.mParams = sceGxmProgramFindParameterByName(shaderProgram.mProgram, "params");
				}
			}
			else
			{
				RMX_LOG_INFO("GXM: No source found for shader '" << name << "'");
			}
		}
		if (nullptr == shaderProgram.mId)
			return nullptr;

		SceGxmFragmentProgram*& fragmentProgram = shaderProgram.mFragmentPrograms[(size_t)blendMode % NUM_BLEND_MODES];
		if (nullptr == fragmentProgram)
		{
			// The first passes of upscalers output data in all four channels, so they need to write alpha as well
			const SceGxmBlendInfo blendInfo = getBlendInfo(blendMode);
			const bool isMap = (shader == Shader::UPSCALE_XBRZ_COLORS || shader == Shader::UPSCALE_XBRZ_MAP);
			const SceGxmBlendInfo* blendInfoPointer = (isMap || shader == Shader::UPSCALE_XBRZ_CORNERS || shader == Shader::UPSCALE_HQX_MAP) ? nullptr : &blendInfo;
			const int result = sceGxmShaderPatcherCreateFragmentProgram(mPatcher, shaderProgram.mId, isMap ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 : SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, blendInfoPointer, mVertexGxp, &fragmentProgram);
			if (result < 0)
			{
				RMX_LOG_INFO("GXM: Creating fragment program failed with " << rmx::hexString((uint32)result, 8) << " for shader " << (int)shader);
				fragmentProgram = nullptr;
			}
		}
		return fragmentProgram;
	}

	uint8* mVideoPoolStart = nullptr;
	uint32 mVideoPoolSize = 0;
};


GxmDevice& GxmDevice::instance()
{
	static GxmDevice device;
	return device;
}

bool GxmDevice::isActive()
{
	return (nullptr != instance().mInternal);
}

bool GxmDevice::startup()
{
	if (nullptr != mInternal)
		return true;

	Internal& internal = *new Internal();

	SceGxmInitializeParams initParams;
	memset(&initParams, 0, sizeof(initParams));
	initParams.displayQueueMaxPendingCount = MAX_PENDING_SWAPS;
	initParams.displayQueueCallback = &displayCallback;
	initParams.displayQueueCallbackDataSize = sizeof(DisplayData);
	initParams.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
	int result = sceGxmInitialize(&initParams);
	if (result < 0)
	{
		sceClibPrintf("GXM: Initialization failed with 0x%08x\n", result);
		return false;
	}

	// Memory pools
	SceUID uid;
	for (uint32 size = VIDEO_POOL_SIZE; size >= 16 * 1024 * 1024 && nullptr == internal.mVideoPool; size -= 8 * 1024 * 1024)
	{
		void* memory = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, uid);
		if (nullptr != memory)
		{
			internal.mVideoPool = sceClibMspaceCreate(memory, size);
			internal.mVideoPoolStart = (uint8*)memory;
			internal.mVideoPoolSize = size;
		}
	}
	void* mainMemory = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, MAIN_POOL_SIZE, uid);
	if (nullptr == internal.mVideoPool || nullptr == mainMemory)
	{
		sceClibPrintf("GXM: Not enough memory (video pool %p, main pool %p)\n", internal.mVideoPool, mainMemory);
		return false;
	}
	internal.mMainPool = sceClibMspaceCreate(mainMemory, MAIN_POOL_SIZE);

	// Context
	{
		SceGxmContextParams params;
		memset(&params, 0, sizeof(params));
		params.hostMem = malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
		params.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
		params.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
		params.vdmRingBufferMem = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, params.vdmRingBufferMemSize, uid);
		params.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
		params.vertexRingBufferMem = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, params.vertexRingBufferMemSize, uid);
		params.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
		params.fragmentRingBufferMem = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, params.fragmentRingBufferMemSize, uid);

		void* usseMemory = nullptr;
		unsigned int usseOffset = 0;
		params.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
		uid = sceKernelAllocMemBlock("s3air_usse", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, params.fragmentUsseRingBufferMemSize, nullptr);
		sceKernelGetMemBlockBase(uid, &usseMemory);
		sceGxmMapFragmentUsseMemory(usseMemory, params.fragmentUsseRingBufferMemSize, &usseOffset);
		params.fragmentUsseRingBufferMem = usseMemory;
		params.fragmentUsseRingBufferOffset = usseOffset;

		result = sceGxmCreateContext(&params, &internal.mContext);
		if (result < 0)
		{
			sceClibPrintf("GXM: Creating context failed with 0x%08x\n", result);
			return false;
		}
	}

	// Display
	{
		SceGxmRenderTargetParams params;
		memset(&params, 0, sizeof(params));
		params.width = SCREEN_WIDTH;
		params.height = SCREEN_HEIGHT;
		params.scenesPerFrame = 2;
		params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
		params.driverMemBlock = -1;
		sceGxmCreateRenderTarget(&params, &internal.mDisplayTarget);

		for (int k = 0; k < NUM_DISPLAY_BUFFERS; ++k)
		{
			internal.mDisplayBuffers[k] = internal.allocate(SCREEN_WIDTH * SCREEN_HEIGHT * 4, true, 0x1000);
			memset(internal.mDisplayBuffers[k], 0, SCREEN_WIDTH * SCREEN_HEIGHT * 4);
			sceGxmColorSurfaceInit(&internal.mDisplaySurfaces[k], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
								   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_WIDTH, internal.mDisplayBuffers[k]);
			sceGxmSyncObjectCreate(&internal.mDisplaySync[k]);
		}
	}

	// Shader patcher
	{
		const uint32 bufferSize = 256 * 1024;
		const uint32 usseSize = 256 * 1024;
		void* vertexUsse = nullptr;
		void* fragmentUsse = nullptr;
		unsigned int vertexUsseOffset = 0;
		unsigned int fragmentUsseOffset = 0;
		uid = sceKernelAllocMemBlock("s3air_vusse", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, usseSize, nullptr);
		sceKernelGetMemBlockBase(uid, &vertexUsse);
		sceGxmMapVertexUsseMemory(vertexUsse, usseSize, &vertexUsseOffset);
		uid = sceKernelAllocMemBlock("s3air_fusse", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, usseSize, nullptr);
		sceKernelGetMemBlockBase(uid, &fragmentUsse);
		sceGxmMapFragmentUsseMemory(fragmentUsse, usseSize, &fragmentUsseOffset);

		SceGxmShaderPatcherParams params;
		memset(&params, 0, sizeof(params));
		params.hostAllocCallback = &patcherHostAlloc;
		params.hostFreeCallback = &patcherHostFree;
		params.bufferMem = allocateMapped(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bufferSize, uid);
		params.bufferMemSize = bufferSize;
		params.vertexUsseMem = vertexUsse;
		params.vertexUsseMemSize = usseSize;
		params.vertexUsseOffset = vertexUsseOffset;
		params.fragmentUsseMem = fragmentUsse;
		params.fragmentUsseMemSize = usseSize;
		params.fragmentUsseOffset = fragmentUsseOffset;
		result = sceGxmShaderPatcherCreate(&params, &internal.mPatcher);
		if (result < 0)
		{
			sceClibPrintf("GXM: Creating shader patcher failed with 0x%08x\n", result);
			return false;
		}
	}

	// Vertex shader
	{
		internal.mVertexGxp = internal.compile(gxmshaders::VERTEX, true, "vertex");
		if (nullptr == internal.mVertexGxp)
			return false;
		sceGxmShaderPatcherRegisterProgram(internal.mPatcher, internal.mVertexGxp, &internal.mVertexId);

		static const char* names[4] = { "aPos", "aTex", "aTint", "aAdd" };
		static const uint8 components[4] = { 3, 3, 4, 4 };
		SceGxmVertexAttribute attributes[4];
		memset(attributes, 0, sizeof(attributes));
		uint16 offset = 0;
		for (int k = 0; k < 4; ++k)
		{
			const SceGxmProgramParameter* parameter = sceGxmProgramFindParameterByName(internal.mVertexGxp, names[k]);
			if (nullptr == parameter)
				return false;
			attributes[k].offset = offset;
			attributes[k].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
			attributes[k].componentCount = components[k];
			attributes[k].regIndex = sceGxmProgramParameterGetResourceIndex(parameter);
			offset += components[k] * sizeof(float);
		}
		SceGxmVertexStream stream;
		stream.stride = sizeof(Vertex);
		stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
		result = sceGxmShaderPatcherCreateVertexProgram(internal.mPatcher, internal.mVertexId, attributes, 4, &stream, 1, &internal.mVertexProgram);
		if (result < 0)
		{
			sceClibPrintf("GXM: Creating vertex program failed with 0x%08x\n", result);
			return false;
		}
	}

	// Basic color shader is needed for clearing, there also including the alpha channel
	if (nullptr == internal.getFragmentProgram(Shader::COLOR, BlendMode::OPAQUE))
		return false;
	sceGxmShaderPatcherCreateFragmentProgram(internal.mPatcher, internal.mShaders[(size_t)Shader::COLOR].mId, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, nullptr, internal.mVertexGxp, &internal.mClearProgram);

	// Vertex and index buffers
	for (int k = 0; k < NUM_FRAME_SLOTS; ++k)
	{
		internal.mVertexBuffers[k] = (uint8*)internal.allocate(VERTEX_BUFFER_SIZE, true, 64);
	}
	internal.mIndexBuffer = (uint16*)internal.allocate(MAX_QUADS_PER_BATCH * 6 * sizeof(uint16), false, 64);
	for (int k = 0; k < MAX_QUADS_PER_BATCH; ++k)
	{
		static const uint16 offsets[6] = { 0, 1, 2, 0, 2, 3 };
		for (int i = 0; i < 6; ++i)
			internal.mIndexBuffer[k * 6 + i] = (uint16)(k * 4 + offsets[i]);
	}

	mInternal = &internal;
	return true;
}

void GxmDevice::preloadShaders()
{
	for (int shader = 0; shader < (int)Shader::_NUM; ++shader)
	{
		// Create the variants for all blend modes that can be used together with the shader
		const bool isPlane = (shader >= (int)Shader::PLANE && shader <= (int)Shader::PLANE_VSCROLL_DISCARD);
		for (int blendMode = 0; blendMode <= (int)BlendMode::MAXIMUM; ++blendMode)
		{
			if (shader >= (int)Shader::BLUR && blendMode != (int)BlendMode::OPAQUE)
				continue;
			if (isPlane && blendMode != (int)BlendMode::ONE_BIT)
				continue;
			mInternal->getFragmentProgram((Shader)shader, (BlendMode)blendMode);
		}
	}
}

void GxmDevice::shutdown()
{
	if (nullptr == mInternal)
		return;

	// The process is about to end, so it's sufficient to wait for the GPU
	waitUntilIdle();
}

bool GxmDevice::createTexture(Texture& texture, Vec2i size, PixelFormat format, bool inVideoMemory, bool tiled)
{
	destroyTexture(texture);
	if (size.x <= 0 || size.y <= 0 || size.x > 4096 || size.y > 4096)
		return false;

	SceGxmTextureFormat gxmFormat = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
	texture.mBytesPerPixel = 4;
	texture.mFormat = format;
	if (format == PixelFormat::R8)
	{
		gxmFormat = SCE_GXM_TEXTURE_FORMAT_U8_1RRR;
		texture.mBytesPerPixel = 1;
	}
	else if (format == PixelFormat::RG8)
	{
		gxmFormat = SCE_GXM_TEXTURE_FORMAT_U8U8_00GR;
		texture.mBytesPerPixel = 2;
	}
	else if (format == PixelFormat::RGBA16F)
	{
		gxmFormat = SCE_GXM_TEXTURE_FORMAT_F16F16F16F16_ABGR;
		texture.mBytesPerPixel = 8;
	}

	texture.mSize = size;
	texture.mStride = tiled ? ((size.x + 31) & ~31) : ((size.x + 7) & ~7);
	texture.mInVideoMemory = inVideoMemory;
	texture.mData = mInternal->allocate(texture.mStride * (tiled ? ((size.y + 31) & ~31) : size.y) * texture.mBytesPerPixel, inVideoMemory, tiled ? 256 : 64);
	if (nullptr == texture.mData)
	{
		RMX_LOG_INFO("GXM: Out of texture memory for size " << size.x << " x " << size.y);
		return false;
	}
	if (tiled)
		sceGxmTextureInitTiled(&texture.mGxmTexture, texture.mData, gxmFormat, size.x, size.y, 0);
	else
		sceGxmTextureInitLinear(&texture.mGxmTexture, texture.mData, gxmFormat, size.x, size.y, 0);
	return true;
}

void GxmDevice::destroyTexture(Texture& texture)
{
	if (nullptr != texture.mData)
	{
		mInternal->mPendingFrees.push_back({ texture.mData, texture.mInVideoMemory, mInternal->mFrameNumber });
		texture.mData = nullptr;
	}
}

void GxmDevice::updateTexture(Texture& texture, Vec2i size, PixelFormat format, const void* data, bool inVideoMemory, bool tiled)
{
	// Always use new memory, as the GPU could be using the old content right now
	if (!createTexture(texture, size, format, inVideoMemory, tiled))
		return;

	if (tiled)
	{
		// Rearrange into tiles with 32 x 32 pixels; this is better for the GPU's texture cache if access is more or less random
		const int bytesPerPixel = texture.mBytesPerPixel;
		const int tilesPerRow = texture.mStride / 32;
		for (int y = 0; y < size.y; ++y)
		{
			for (int x = 0; x < size.x; x += 32)
			{
				uint8* output = (uint8*)texture.mData + (((y / 32) * tilesPerRow + x / 32) * 32 + (y % 32)) * 32 * bytesPerPixel;
				memcpy(output, (const uint8*)data + (y * size.x + x) * bytesPerPixel, std::min(32, size.x - x) * bytesPerPixel);
			}
		}
		return;
	}

	const uint32 lineBytes = size.x * texture.mBytesPerPixel;
	const uint32 strideBytes = texture.mStride * texture.mBytesPerPixel;
	if (lineBytes == strideBytes)
	{
		memcpy(texture.mData, data, lineBytes * size.y);
	}
	else
	{
		for (int y = 0; y < size.y; ++y)
			memcpy((uint8*)texture.mData + y * strideBytes, (const uint8*)data + y * lineBytes, lineBytes);
	}
}

bool GxmDevice::createRenderTarget(RenderTarget& target, Vec2i size, bool withDepth, PixelFormat format)
{
	destroyRenderTarget(target);
	if (!createTexture(target.mTexture, size, format, true, true))
		return false;

	SceGxmRenderTargetParams params;
	memset(&params, 0, sizeof(params));
	params.width = size.x;
	params.height = size.y;
	params.scenesPerFrame = 4;
	params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
	params.driverMemBlock = -1;
	int result = sceGxmCreateRenderTarget(&params, &target.mRenderTarget);
	if (result < 0)
	{
		RMX_LOG_INFO("GXM: Creating render target failed with " << rmx::hexString((uint32)result, 8));
		target.mRenderTarget = nullptr;
		return false;
	}
	const bool isFloat = (format == PixelFormat::RGBA16F);
	sceGxmColorSurfaceInit(&target.mColorSurface, isFloat ? SCE_GXM_COLOR_FORMAT_F16F16F16F16_ABGR : SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_TILED, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
						   isFloat ? SCE_GXM_OUTPUT_REGISTER_SIZE_64BIT : SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, size.x, size.y, target.mTexture.mStride, target.mTexture.mData);

	target.mHasDepth = withDepth;
	if (withDepth)
	{
		const int depthWidth = (size.x + SCE_GXM_TILE_SIZEX - 1) & ~(SCE_GXM_TILE_SIZEX - 1);
		const int depthHeight = (size.y + SCE_GXM_TILE_SIZEY - 1) & ~(SCE_GXM_TILE_SIZEY - 1);
		target.mDepthData = mInternal->allocate(depthWidth * depthHeight * 4, true, 64);
		sceGxmDepthStencilSurfaceInit(&target.mDepthSurface, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, depthWidth, target.mDepthData, nullptr);
		sceGxmDepthStencilSurfaceSetBackgroundDepth(&target.mDepthSurface, 0.0f);
		sceGxmDepthStencilSurfaceSetForceStoreMode(&target.mDepthSurface, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);		// Depth is only needed within a single scene
	}
	requestClear(target, 0xff000000);
	return true;
}

void GxmDevice::destroyRenderTarget(RenderTarget& target)
{
	if (nullptr != mInternal && mInternal->mTarget == &target)
	{
		endScene();
		mInternal->mTarget = nullptr;
		mInternal->mTargetSize.set(SCREEN_WIDTH, SCREEN_HEIGHT);
	}
	destroyTexture(target.mTexture);
	if (nullptr != target.mDepthData)
	{
		mInternal->mPendingFrees.push_back({ target.mDepthData, true, mInternal->mFrameNumber });
		target.mDepthData = nullptr;
	}
	if (nullptr != target.mRenderTarget)
	{
		mInternal->mPendingTargets.push_back({ target.mRenderTarget, mInternal->mFrameNumber });
		target.mRenderTarget = nullptr;
	}
}

void GxmDevice::setRenderTarget(RenderTarget* target)
{
	Internal& internal = *mInternal;
	if (internal.mTarget != target)
	{
		// Make sure that a requested clear gets executed even if nothing was drawn afterwards
		if (nullptr != internal.mTarget && internal.mTarget->mClearRequested)
			beginSceneIfNeeded();
		endScene();
		internal.mTarget = target;
	}
	internal.mTargetSize = (nullptr != target) ? target->mTexture.mSize : Vec2i(SCREEN_WIDTH, SCREEN_HEIGHT);
	setClipRect(Recti(0, 0, internal.mTargetSize.x, internal.mTargetSize.y));
}

void GxmDevice::requestClear(RenderTarget& target, uint32 color)
{
	if (nullptr != mInternal && mInternal->mTarget == &target)
		endScene();
	target.mClearRequested = true;
	target.mClearColor = color | 0xff000000;
}

void GxmDevice::readRenderTarget(RenderTarget& target, uint32* output)
{
	Internal& internal = *mInternal;
	if (target.mClearRequested)
	{
		RenderTarget* previous = internal.mTarget;
		setRenderTarget(&target);
		beginSceneIfNeeded();
		setRenderTarget(previous);
	}
	waitUntilIdle();
	// Render targets are made out of tiles with 32 x 32 pixels
	const int tilesPerRow = target.mTexture.mStride / 32;
	const uint32* input = (const uint32*)target.mTexture.mData;
	for (int y = 0; y < target.mTexture.mSize.y; ++y)
	{
		for (int x = 0; x < target.mTexture.mSize.x; x += 32)
		{
			const uint32* tile = &input[((y / 32) * tilesPerRow + x / 32) * 32 * 32];
			memcpy(&output[y * target.mTexture.mSize.x + x], &tile[(y % 32) * 32], std::min(32, target.mTexture.mSize.x - x) * 4);
		}
	}
}

void GxmDevice::setClipRect(const Recti& rect)
{
	Internal& internal = *mInternal;
	internal.mClip[0] = (float)std::max(rect.x, 0);
	internal.mClip[1] = (float)std::max(rect.y, 0);
	internal.mClip[2] = (float)std::min(rect.x + rect.width, internal.mTargetSize.x);
	internal.mClip[3] = (float)std::min(rect.y + rect.height, internal.mTargetSize.y);
}

void GxmDevice::setShader(Shader shader, BlendMode blendMode, DepthMode depthMode)
{
	Internal& internal = *mInternal;

	// Use the variant with discard for blend modes that don't consider alpha
	if (blendMode == BlendMode::MULTIPLICATIVE || blendMode == BlendMode::MINIMUM || blendMode == BlendMode::MAXIMUM)
	{
		if (shader == Shader::TEXTURED)
			shader = Shader::TEXTURED_DISCARD;
		else if (shader == Shader::INDEXED)
			shader = Shader::INDEXED_DISCARD;
		else if (shader == Shader::PATTERN)
			shader = Shader::PATTERN_DISCARD;
	}

	Internal::State& state = internal.mState;
	if (state.mShader != shader || state.mBlendMode != blendMode || state.mDepthMode != depthMode)
	{
		flush();
		state.mShader = shader;
		state.mBlendMode = blendMode;
		state.mDepthMode = depthMode;
		internal.mStateDirty = true;
	}
}

void GxmDevice::setTexture(int unit, const Texture& texture, bool linearFilter, bool repeat)
{
	Internal& internal = *mInternal;
	SceGxmTexture gxmTexture = texture.mGxmTexture;
	const SceGxmTextureFilter filter = linearFilter ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
	const SceGxmTextureAddrMode addrMode = repeat ? SCE_GXM_TEXTURE_ADDR_REPEAT : SCE_GXM_TEXTURE_ADDR_CLAMP;
	sceGxmTextureSetMinFilter(&gxmTexture, filter);
	sceGxmTextureSetMagFilter(&gxmTexture, filter);
	sceGxmTextureSetUAddrMode(&gxmTexture, addrMode);
	sceGxmTextureSetVAddrMode(&gxmTexture, addrMode);

	Internal::State& state = internal.mState;
	if ((state.mTextureMask & (1 << unit)) == 0 || memcmp(&state.mTextures[unit], &gxmTexture, sizeof(gxmTexture)) != 0)
	{
		flush();
		state.mTextures[unit] = gxmTexture;
		state.mTextureMask |= (1 << unit);
		internal.mStateDirty = true;
	}
}

void GxmDevice::setUniforms(const float* params8)
{
	flush();
	memcpy(mInternal->mState.mUniforms, params8, sizeof(mInternal->mState.mUniforms));
	mInternal->mStateDirty = true;
}

void GxmDevice::beginSceneIfNeeded()
{
	Internal& internal = *mInternal;
	if (internal.mSceneActive)
		return;

	RenderTarget* target = internal.mTarget;
	bool needsClear = false;
	uint32 clearColor = 0xff000000;
	int result = 0;
	if (nullptr == target)
	{
		needsClear = !internal.mDisplayRenderedThisFrame;
		internal.mDisplayRenderedThisFrame = true;
		result = sceGxmBeginScene(internal.mContext, 0, internal.mDisplayTarget, nullptr, nullptr, internal.mDisplaySync[internal.mBackBuffer], &internal.mDisplaySurfaces[internal.mBackBuffer], nullptr);
	}
	else
	{
		needsClear = target->mClearRequested;
		clearColor = target->mClearColor;
		target->mClearRequested = false;
		if (target->mHasDepth)
			sceGxmDepthStencilSurfaceSetForceLoadMode(&target->mDepthSurface, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
		result = sceGxmBeginScene(internal.mContext, 0, target->mRenderTarget, nullptr, nullptr, nullptr, &target->mColorSurface, target->mHasDepth ? &target->mDepthSurface : nullptr);
	}
	if (result < 0)
	{
		static int errorCount = 0;
		if (++errorCount <= 5)
			RMX_LOG_INFO("GXM: Begin scene failed with " << rmx::hexString((uint32)result, 8));
		return;
	}
	internal.mSceneActive = true;
	internal.mStateDirty = true;

	sceGxmSetViewport(internal.mContext, internal.mTargetSize.x * 0.5f, internal.mTargetSize.x * 0.5f, internal.mTargetSize.y * 0.5f, internal.mTargetSize.y * -0.5f, 0.0f, 1.0f);
	sceGxmSetRegionClip(internal.mContext, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, internal.mTargetSize.x - 1, internal.mTargetSize.y - 1);
	sceGxmSetCullMode(internal.mContext, SCE_GXM_CULL_NONE);
	sceGxmSetVertexProgram(internal.mContext, internal.mVertexProgram);

	if (needsClear && (internal.mVertexOffset + 4) * sizeof(Vertex) <= VERTEX_BUFFER_SIZE)
	{
		// Draw a fullscreen quad directly, without touching the current batch and state
		const uint32 slot = internal.mFrameNumber % NUM_FRAME_SLOTS;
		Vertex* dst = (Vertex*)internal.mVertexBuffers[slot] + internal.mVertexOffset;
		for (int k = 0; k < 4; ++k)
		{
			Vertex vertex;
			memset(&vertex, 0, sizeof(vertex));
			vertex.x = (k == 1 || k == 2) ? 1.0f : -1.0f;
			vertex.y = (k >= 2) ? -1.0f : 1.0f;
			for (int i = 0; i < 4; ++i)
				vertex.tint[i] = (float)((clearColor >> (i * 8)) & 0xff) / 255.0f;
			dst[k] = vertex;
		}
		sceGxmSetFrontDepthFunc(internal.mContext, SCE_GXM_DEPTH_FUNC_ALWAYS);
		sceGxmSetFrontDepthWriteEnable(internal.mContext, SCE_GXM_DEPTH_WRITE_DISABLED);
		sceGxmSetFragmentProgram(internal.mContext, internal.mClearProgram);
		sceGxmSetVertexStream(internal.mContext, 0, dst);
		sceGxmDraw(internal.mContext, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, internal.mIndexBuffer, 6);
		internal.mVertexOffset += 4;
		if (internal.mBatchVertices == 0)
			internal.mBatchStart = internal.mVertexOffset;
	}
}

void GxmDevice::endScene()
{
	Internal& internal = *mInternal;
	flush();
	if (internal.mSceneActive)
	{
		if (StageTest::instance().isUncapped())
		{
			// Measure how long the GPU takes for each scene
			SceGxmNotification notification;
			internal.mSceneTimer.beginScene(notification, (int)internal.mState.mShader, internal.mTargetSize, internal.mTarget == nullptr);
			sceGxmEndScene(internal.mContext, nullptr, &notification);
		}
		else
		{
			sceGxmEndScene(internal.mContext, nullptr, nullptr);
		}
		internal.mSceneActive = false;
	}
}

void GxmDevice::flush()
{
	Internal& internal = *mInternal;
	if (internal.mBatchVertices == 0)
		return;

	const uint32 numVertices = internal.mBatchVertices;
	const uint32 start = internal.mBatchStart;
	internal.mBatchVertices = 0;
	internal.mBatchStart = internal.mVertexOffset;

	if (!internal.mSceneActive)
		return;

	SceGxmContext* context = internal.mContext;
	Internal::State& state = internal.mState;
	SceGxmFragmentProgram* fragmentProgram = internal.getFragmentProgram(state.mShader, state.mBlendMode);
	if (nullptr == fragmentProgram)
		return;

	if (internal.mStateDirty)
	{
		internal.mStateDirty = false;
		sceGxmSetFragmentProgram(context, fragmentProgram);
		sceGxmSetFrontDepthFunc(context, (state.mDepthMode == DepthMode::TEST) ? SCE_GXM_DEPTH_FUNC_GREATER_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS);
		sceGxmSetFrontDepthWriteEnable(context, (state.mDepthMode == DepthMode::WRITE) ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
		for (int unit = 0; unit < MAX_TEXTURE_UNITS; ++unit)
		{
			if (state.mTextureMask & (1 << unit))
				sceGxmSetFragmentTexture(context, unit, &state.mTextures[unit]);
		}
	}

	const SceGxmProgramParameter* params = internal.mShaders[(size_t)state.mShader].mParams;
	if (nullptr != params)
	{
		void* uniformBuffer = nullptr;
		if (sceGxmReserveFragmentDefaultUniformBuffer(context, &uniformBuffer) >= 0)
			sceGxmSetUniformDataF(uniformBuffer, params, 0, 8, state.mUniforms);
	}

	const uint32 slot = internal.mFrameNumber % NUM_FRAME_SLOTS;
	sceGxmSetVertexStream(context, 0, (Vertex*)internal.mVertexBuffers[slot] + start);
	sceGxmDraw(context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, internal.mIndexBuffer, numVertices / 4 * 6);
}

void GxmDevice::addVertices(const Vertex* vertices)
{
	Internal& internal = *mInternal;
	beginSceneIfNeeded();
	if (internal.mBatchVertices + 4 > MAX_QUADS_PER_BATCH * 4)
		flush();
	if ((internal.mVertexOffset + 4) * sizeof(Vertex) > VERTEX_BUFFER_SIZE)
		return;		// This would be really a lot of quads

	const uint32 slot = internal.mFrameNumber % NUM_FRAME_SLOTS;
	Vertex* dst = (Vertex*)internal.mVertexBuffers[slot] + internal.mVertexOffset;
	const float scaleX = 2.0f / (float)internal.mTargetSize.x;
	const float scaleY = -2.0f / (float)internal.mTargetSize.y;
	for (int k = 0; k < 4; ++k)
	{
		Vertex vertex = vertices[k];
		vertex.x = vertex.x * scaleX - 1.0f;
		vertex.y = vertex.y * scaleY + 1.0f;
		dst[k] = vertex;
	}
	internal.mVertexOffset += 4;
	internal.mBatchVertices += 4;
}

void GxmDevice::drawPolygon(const Vertex* vertices, int count)
{
	constexpr int MAX_VERTICES = 12;
	constexpr int NUM_FLOATS = sizeof(Vertex) / sizeof(float);
	Internal& internal = *mInternal;
	const float* clip = internal.mClip;
	if (clip[0] >= clip[2] || clip[1] >= clip[3])
		return;

	// Check which clipping is needed
	int clipFlags = 0;
	for (int side = 0; side < 4; ++side)
	{
		int numOutside = 0;
		for (int k = 0; k < count; ++k)
		{
			const float value = (side & 1) ? vertices[k].y : vertices[k].x;
			if ((side < 2) ? (value < clip[side]) : (value > clip[side]))
				++numOutside;
		}
		if (numOutside == count)
			return;
		if (numOutside > 0)
			clipFlags |= (1 << side);
	}

	Vertex buffers[2][MAX_VERTICES];
	const Vertex* input = vertices;
	int target = 0;
	for (int side = 0; side < 4 && clipFlags != 0; ++side)
	{
		if ((clipFlags & (1 << side)) == 0)
			continue;

		// Sutherland-Hodgman clipping against one side
		const float sign = (side < 2) ? 1.0f : -1.0f;
		Vertex* output = buffers[target];
		int outputCount = 0;
		for (int k = 0; k < count; ++k)
		{
			const Vertex& a = input[k];
			const Vertex& b = input[(k + 1) % count];
			const float distanceA = (((side & 1) ? a.y : a.x) - clip[side]) * sign;
			const float distanceB = (((side & 1) ? b.y : b.x) - clip[side]) * sign;
			if (distanceA >= 0.0f && outputCount < MAX_VERTICES)
				output[outputCount++] = a;
			if ((distanceA >= 0.0f) != (distanceB >= 0.0f) && outputCount < MAX_VERTICES)
			{
				const float factor = distanceA / (distanceA - distanceB);
				const float* srcA = &a.x;
				const float* srcB = &b.x;
				float* dst = &output[outputCount++].x;
				for (int i = 0; i < NUM_FLOATS; ++i)
					dst[i] = srcA[i] + (srcB[i] - srcA[i]) * factor;
			}
		}
		if (outputCount < 3)
			return;
		input = output;
		count = outputCount;
		target ^= 1;
	}

	if (count == 4)
	{
		addVertices(input);
		return;
	}
	for (int k = 1; k + 1 < count; k += 2)
	{
		Vertex quad[4] = { input[0], input[k], input[k + 1], input[std::min(k + 2, count - 1)] };
		addVertices(quad);
	}
}

void GxmDevice::drawQuad(const Vertex* vertices)
{
	drawPolygon(vertices, 4);
}

void GxmDevice::drawTriangle(const Vertex* vertices)
{
	drawPolygon(vertices, 3);
}

void GxmDevice::drawRect(float x0, float y0, float x1, float y1, float z, float u0, float v0, float u1, float v1, float w, const float* tint, const float* add)
{
	Vertex vertices[4];
	for (int k = 0; k < 4; ++k)
	{
		const bool right = (k == 1 || k == 2);
		const bool bottom = (k >= 2);
		vertices[k].x = right ? x1 : x0;
		vertices[k].y = bottom ? y1 : y0;
		vertices[k].z = z;
		vertices[k].u = right ? u1 : u0;
		vertices[k].v = bottom ? v1 : v0;
		vertices[k].w = w;
		memcpy(vertices[k].tint, tint, sizeof(vertices[k].tint));
		memcpy(vertices[k].add, add, sizeof(vertices[k].add));
	}
	drawPolygon(vertices, 4);
}

void GxmDevice::present()
{
	Internal& internal = *mInternal;
	setRenderTarget(nullptr);
	beginSceneIfNeeded();
	endScene();

	// Update system dialogs (e.g. trophy setup or on-screen keyboard)
	{
		SceCommonDialogUpdateParam updateParam;
		memset(&updateParam, 0, sizeof(updateParam));
		updateParam.renderTarget.colorFormat = SCE_GXM_COLOR_FORMAT_A8B8G8R8;
		updateParam.renderTarget.surfaceType = SCE_GXM_COLOR_SURFACE_LINEAR;
		updateParam.renderTarget.width = SCREEN_WIDTH;
		updateParam.renderTarget.height = SCREEN_HEIGHT;
		updateParam.renderTarget.strideInPixels = SCREEN_WIDTH;
		updateParam.renderTarget.colorSurfaceData = internal.mDisplayBuffers[internal.mBackBuffer];
		updateParam.displaySyncObject = internal.mDisplaySync[internal.mBackBuffer];
		sceCommonDialogUpdate(&updateParam);
	}

	// Debugging: Save a screenshot if requested
	if ((internal.mFrameNumber % 30) == 0)
	{
		static const char* REQUEST_FILE = "ux0:data/sonic3air/shot.trigger";
		static bool enabled = false;
		static bool checked = false;
		static SceDateTime lastRequest = {};
		SceIoStat stat = {};
		if (!checked)
		{
			enabled = (sceIoGetstat("ux0:data/sonic3air/perflog.enable", &stat) >= 0);
			stat = {};
			sceIoGetstat(REQUEST_FILE, &stat);
			lastRequest = stat.st_mtime;
			checked = true;
		}
		// The request file is not removed here, as that would interfere with whatever is still writing it
		stat = {};
		if (enabled && sceIoGetstat(REQUEST_FILE, &stat) >= 0 && memcmp(&stat.st_mtime, &lastRequest, sizeof(lastRequest)) != 0)
		{
			lastRequest = stat.st_mtime;
			sceGxmFinish(internal.mContext);
			const SceUID file = sceIoOpen("ux0:data/sonic3air/shot.raw", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
			if (file >= 0)
			{
				sceIoWrite(file, internal.mDisplayBuffers[internal.mBackBuffer], SCREEN_WIDTH * SCREEN_HEIGHT * 4);
				if (nullptr != internal.mShotSource && internal.mShotSource->isValid())
				{
					// Add the game screen's texture memory as it is, i.e. made out of tiles with 32 x 32 pixels
					const Texture& texture = *internal.mShotSource;
					sceIoWrite(file, texture.mData, texture.mStride * ((texture.mSize.y + 31) & ~31) * 4);
				}
				sceIoClose(file);
			}
		}
	}

	sceGxmPadHeartbeat(&internal.mDisplaySurfaces[internal.mBackBuffer], internal.mDisplaySync[internal.mBackBuffer]);

	DisplayData displayData;
	displayData.mAddress = internal.mDisplayBuffers[internal.mBackBuffer];
	displayData.mUncapped = StageTest::instance().isUncapped();		// Don't access this in the callback, as that's a different thread
	sceGxmDisplayQueueAddEntry(internal.mDisplaySync[internal.mFrontBuffer], internal.mDisplaySync[internal.mBackBuffer], &displayData);
	internal.mFrontBuffer = internal.mBackBuffer;
	internal.mBackBuffer = (internal.mBackBuffer + 1) % NUM_DISPLAY_BUFFERS;

	++internal.mFrameNumber;
	internal.mVertexOffset = 0;
	internal.mBatchStart = 0;
	internal.mBatchVertices = 0;
	internal.mDisplayRenderedThisFrame = false;
	internal.cleanupPending(false);
}

void GxmDevice::skipDisplayClear()
{
	mInternal->mDisplayRenderedThisFrame = true;
}

void GxmDevice::setShotSource(const Texture* texture)
{
	mInternal->mShotSource = texture;
}

void GxmDevice::waitUntilIdle()
{
	endScene();
	sceGxmFinish(mInternal->mContext);
}

#endif
