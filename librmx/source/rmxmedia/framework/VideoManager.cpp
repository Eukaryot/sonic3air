/*
*	rmx Library
*	Copyright (C) 2008-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "rmxmedia.h"

#if defined(PLATFORM_WINDOWS)
	#pragma warning(disable: 4005)	// Macro redefinition of APIENTRY

	#ifndef RMX_USE_SDL3
		#if defined(__GNUC__)
			#include <SDL2/SDL_syswm.h>
		#else
			#include <SDL/SDL_syswm.h>
		#endif
	#endif

	#define WIN32_LEAN_AND_MEAN
	#include "CleanWindowsInclude.h"

#elif defined(PLATFORM_WEB)
	#include <emscripten.h>
	#include <emscripten/html5.h>

#endif


namespace rmx
{

	VideoManager::VideoManager()
	{
	}

	VideoManager::~VideoManager()
	{
		shutdown();
	}

	bool VideoManager::setVideoMode(const VideoConfig& videoConfig)
	{
		// Change video mode
		uint32 flags = 0;
	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (videoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
			flags |= SDL_WINDOW_OPENGL;
		}
	#endif
		if (videoConfig.mFullscreen)
		{
			flags |= SDL_WINDOW_FULLSCREEN;
		}
		else
		{
			if (videoConfig.mBorderless)
				flags |= SDL_WINDOW_BORDERLESS;
			if (videoConfig.mResizeable)
				flags |= SDL_WINDOW_RESIZABLE;
		}

		int startX = SDL_WINDOWPOS_CENTERED_DISPLAY(videoConfig.mDisplayIndex);
		int startY = SDL_WINDOWPOS_CENTERED_DISPLAY(videoConfig.mDisplayIndex);
		if (videoConfig.mPositioning)
		{
			startX = videoConfig.mStartPos.x;
			startY = videoConfig.mStartPos.y;
		}

	#ifdef RMX_USE_SDL3
		{
			SDL_PropertiesID props = SDL_CreateProperties();
			SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, *videoConfig.mCaption);
			SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, startX);
			SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, startY);
			SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, videoConfig.mWindowRect.width);
			SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, videoConfig.mWindowRect.height);
			SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags);
			mMainWindow = SDL_CreateWindowWithProperties(props);
			SDL_DestroyProperties(props);
		}
	#else
		mMainWindow = SDL_CreateWindow(*videoConfig.mCaption, startX, startY, videoConfig.mWindowRect.width, videoConfig.mWindowRect.height, flags);
	#endif

		// Success so far?
		if (nullptr == mMainWindow)
		{
			RMX_ERROR("SDL_CreateWindow failed with error: " << SDL_GetError(), );
			return false;
		}

	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (videoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
			mOpenGLContext = SDL_GL_CreateContext(mMainWindow);
			RMX_CHECK(nullptr != mOpenGLContext, "SDL_GL_CreateContext failed with error: " << SDL_GetError(), return false);

			SDL_GL_MakeCurrent(mMainWindow, mOpenGLContext);
			SDL_GL_SetSwapInterval(videoConfig.mVSync ? 1 : 0);
		}
	#endif

		// Copy video config
		mVideoConfig = videoConfig;

		SDL_GetWindowSize(mMainWindow, &mVideoConfig.mWindowRect.width, &mVideoConfig.mWindowRect.height);
		SDL_ShowCursor(!videoConfig.mHideCursor);

	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (videoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
			// Defaults for OpenGL
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		#ifdef ALLOW_LEGACY_OPENGL
			glEnable(GL_ALPHA_TEST);
			glAlphaFunc(GL_GREATER, 0.001f);
		#endif
		}
	#endif
		return true;
	}

	bool VideoManager::initialize(const VideoConfig& videoconfig)
	{
		// Initialize video mode
		if (!FTX::System->initialize())
			return false;

		// Only change the mode?
		if (mInitialized)
			return setVideoMode(videoconfig);

	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (videoconfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
			// Setup video mode for OpenGL
			SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
			SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
			SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
			SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
			SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
			SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, videoconfig.mMultisampling);
		}
	#endif

		if (!setVideoMode(videoconfig))
			return false;

	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (videoconfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
		#ifdef RMX_USE_GLEW
			const GLenum result = glewInit();
			if (result != GLEW_OK)
			{
				RMX_ERROR("Error in OpenGL initialization (glewInit):\n" << glewGetErrorString(result), );
				return false;
			}
		#endif
		#ifdef RMX_USE_GLAD
			gladLoadGL();
		#endif
		}
	#endif

		mInitialized = true;

	#ifdef PLATFORM_WINDOWS
		// Set icon (Windows)
		if (mVideoConfig.mIconResource != 0)
		{
			HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(mVideoConfig.mIconResource));
			SendMessage((HWND)FTX::Video->getNativeWindowHandle(), WM_SETICON, ICON_BIG, (LPARAM)hIcon);
		}
	#endif

		// Set icon (general)
		if (nullptr != mVideoConfig.mIconBitmap.getData() || mVideoConfig.mIconSource.nonEmpty())
		{
			Bitmap tmp;
			Bitmap* bitmap = &mVideoConfig.mIconBitmap;
			if (bitmap->empty())
			{
				bitmap = nullptr;
				if (tmp.load(mVideoConfig.mIconSource.toWString()))
				{
					bitmap = &tmp;
				}
			}

			if (nullptr != bitmap)
			{
				bitmap->rescale(32, 32);
			#ifdef RMX_USE_SDL3
				SDL_Surface* icon = SDL_CreateSurfaceFrom(32, 32, SDL_PIXELFORMAT_ABGR8888, bitmap->getData(), bitmap->getWidth() * sizeof(uint32));
			#else
				SDL_Surface* icon = SDL_CreateRGBSurfaceFrom(bitmap->getData(), 32, 32, 32, bitmap->getWidth() * sizeof(uint32), 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
			#endif
				SDL_SetWindowIcon(mMainWindow, icon);
				SDL_FreeSurface(icon);
			}
		}

		return true;
	}

	void VideoManager::setInitialized(const VideoConfig& videoconfig, SDL_Window* window)
	{
		mVideoConfig = videoconfig;
		mMainWindow = window;
		mInitialized = true;
	}

	void VideoManager::shutdown()
	{
		if (nullptr != mOpenGLContext)
		{
			SDL_GL_DeleteContext(mOpenGLContext);
			mOpenGLContext = nullptr;
		}

		if (nullptr != mMainWindow)
		{
			SDL_DestroyWindow(mMainWindow);
			mMainWindow = nullptr;
		}

		SDL_GL_MakeCurrent(nullptr, nullptr);
	}

	void VideoManager::reshape(int width, int height)
	{
		// Called e.g. when window size changed
		if (mVideoConfig.mWindowRect.width == width && mVideoConfig.mWindowRect.height == height)
			return;

		mVideoConfig.mWindowRect.width = width;
		mVideoConfig.mWindowRect.height = height;
		mReshaped = true;
	/*
		// Reset video mode
		setVideoMode(mVideoConfig);
	*/
	}

	void VideoManager::beginRendering()
	{
		if (mVideoConfig.mAutoClearScreen)
		{
		#ifdef RMX_WITH_OPENGL_SUPPORT
			if (mVideoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
			{
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			}
		#endif
		}
	}

	void VideoManager::endRendering()
	{
		if (mVideoConfig.mAutoSwapBuffers)
		{
		#ifdef RMX_WITH_OPENGL_SUPPORT
			if (mVideoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
			{
				SDL_GL_SwapWindow(mMainWindow);
			}
		#endif
		}
		mReshaped = false;
	}

	void VideoManager::setPixelView()
	{
	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (mVideoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
		#ifdef ALLOW_LEGACY_OPENGL
			// Set 2D view
			glViewport(0, 0, mVideoConfig.mWindowRect.width, mVideoConfig.mWindowRect.height);
			glMatrixMode(GL_PROJECTION);
			glLoadIdentity();
			glOrtho(0.0, mVideoConfig.mWindowRect.width, mVideoConfig.mWindowRect.height, 0.0, +1.0, -1.0);
			glMatrixMode(GL_MODELVIEW);
			glLoadIdentity();
		#else
			RMX_ASSERT(false, "Unsupported without legacy OpenGL support");
		#endif
		}
	#endif
	}

	void VideoManager::setPerspective2D(double fov, double dnear, double dfar)
	{
	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (mVideoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
		#ifdef ALLOW_LEGACY_OPENGL
			// Set perspective 2D view
			glMatrixMode(GL_PROJECTION);
			glLoadIdentity();
			double dx = mVideoConfig.mWindowRect.width * dnear * 0.5;
			double dy = mVideoConfig.mWindowRect.height * dnear * 0.5;
			glFrustum(-dx, dx, dy, -dy, dnear, dfar);
			glMatrixMode(GL_MODELVIEW);
			glLoadIdentity();
			glTranslatef(-mVideoConfig.mWindowRect.width * 0.5f, -mVideoConfig.mWindowRect.height * 0.5f, -1.0f);
		#else
			RMX_ASSERT(false, "Unsupported without legacy OpenGL support");
		#endif
		}
	#endif
	}

	void VideoManager::getScreenBitmap(Bitmap& bitmap)
	{
	#ifdef RMX_WITH_OPENGL_SUPPORT
		if (mVideoConfig.mRenderer == VideoConfig::Renderer::OPENGL)
		{
			const Recti& screen = getScreenRect();
			bitmap.create(screen.width, screen.height);
			glReadPixels(screen.left, screen.top, screen.width, screen.height, GL_RGBA, GL_UNSIGNED_BYTE, bitmap.getData());
			bitmap.mirrorVertical();
		}
	#endif
	}

	uint64 VideoManager::getNativeWindowHandle() const
	{
	#ifdef PLATFORM_WINDOWS

		#ifdef RMX_USE_SDL3
			HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(mMainWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
			return (uint64)hwnd;
		#else
			SDL_SysWMinfo info;
			SDL_VERSION(&info.version);
			if (!SDL_GetWindowWMInfo(mMainWindow, &info))
				return 0;
			return (uint64)info.info.win.window;
		#endif

	#else
		// TODO: Implement this
		return 0;
	#endif
	}

}
