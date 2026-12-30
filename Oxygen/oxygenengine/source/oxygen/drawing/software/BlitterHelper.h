/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/drawing/software/Blitter.h"


struct BlitterHelper
{
	static inline uint32 multiplyColors(uint32 color1, uint32 color2)
	{
		uint32 result = 0;
		const uint8* src1 = (uint8*)&color1;
		const uint8* src2 = (uint8*)&color2;
		uint8* dst = (uint8*)&result;
		dst[0] = (uint8)((int)src1[0] * (int)src2[0] / 255);
		dst[1] = (uint8)((int)src1[1] * (int)src2[1] / 255);
		dst[2] = (uint8)((int)src1[2] * (int)src2[2] / 255);
		dst[3] = (uint8)((int)src1[3] * (int)src2[3] / 255);
		return result;
	}

	static inline void fillRect(const BitmapViewMutable<uint32>& view, Color color)
	{
		if (view.isEmpty())
			return;

		// Fill the first line, then copy it into the rest
		const uint32 rgba = color.getABGR32();
		uint32* firstLine = view.getLinePointer(0);
		for (int i = 0; i < view.getSize().x; ++i)
		{
			firstLine[i] = rgba;
		}
		for (int line = 1; line < view.getSize().y; ++line)
		{
			uint32* dst = view.getLinePointer(line);
			memcpy(dst, firstLine, (size_t)view.getSize().x * sizeof(uint32));
		}
	}

	static inline void blendRectAlpha(const BitmapViewMutable<uint32>& view, Color color)
	{
		if (view.isEmpty())
			return;

		uint16 additions[3] =
		{
			(uint16)roundToInt(color.r * color.a * 255.0f),
			(uint16)roundToInt(color.g * color.a * 255.0f),
			(uint16)roundToInt(color.b * color.a * 255.0f)
		};
		const uint16 multiplicator = (uint16)(256 - roundToInt(color.a * 256.0f));
		for (int line = 0; line < view.getSize().y; ++line)
		{
			uint8* dst = (uint8*)view.getLinePointer(line);
			for (int i = 0; i < view.getSize().x; ++i)
			{
				dst[0] = (uint8)(((dst[0] * multiplicator) >> 8) + additions[0]);
				dst[1] = (uint8)(((dst[1] * multiplicator) >> 8) + additions[1]);
				dst[2] = (uint8)(((dst[2] * multiplicator) >> 8) + additions[2]);
				dst += 4;
			}
		}
	}

	static inline void blendLineOpaque(uint32* dst, const uint32* src, size_t numPixels)
	{
		memcpy(dst, src, numPixels * sizeof(uint32));
	}

	static inline void blendLineOpaqueWithDepth(uint32* dst, const uint32* src, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (depthTestValue >= *depthBuffer)
				*dst = *src;
			++dst;
			++src;
			++depthBuffer;
		}
	}

	static inline void blendPixelAlpha(uint8* dst, const uint8* src)
	{
		const int alpha = src[3];
		if (alpha > 0)
		{
			const int oneMinusAlpha = 255 - alpha;
			dst[0] = (uint8)((src[0] * alpha + dst[0] * oneMinusAlpha) / 255);
			dst[1] = (uint8)((src[1] * alpha + dst[1] * oneMinusAlpha) / 255);
			dst[2] = (uint8)((src[2] * alpha + dst[2] * oneMinusAlpha) / 255);
		}
	}

	static FORCE_INLINE void blendPixelAlphaFast(uint32& dst, const uint32& src)
	{
		// Same result as "blendPixelAlpha", with shortcuts for the by far most common cases of fully transparent and fully opaque pixels
		const uint32 color = src;
		const uint32 alpha = color >> 24;
		if (alpha == 0)
			return;
		if (alpha == 0xff)
			dst = (color & 0x00ffffff) | (dst & 0xff000000);
		else
			blendPixelAlpha((uint8*)&dst, (const uint8*)&src);
	}

	static inline void blendLineAlpha(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		for (size_t x = 0; x < numPixels; ++x)
		{
			blendPixelAlphaFast(dst_[x], src_[x]);
		}
	}

	static inline void blendLineAlphaWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (depthTestValue >= depthBuffer[x])
				blendPixelAlphaFast(dst_[x], src_[x]);
		}
	}

	static inline void blendLineOneBit(uint32* dst, const uint32* src, size_t numPixels)
	{
		for (size_t x = 0; x < numPixels; ++x)
		{
			*dst = (*src & 0x80000000) ? (*src | 0xff000000) : *dst;
			++dst;
			++src;
		}
	}

	static inline void blendLineOneBitWithDepth(uint32* dst, const uint32* src, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (depthTestValue >= *depthBuffer)
			{
				*dst = (*src & 0x80000000) ? (*src | 0xff000000) : *dst;
			}
			++dst;
			++src;
			++depthBuffer;
		}
	}

	static inline void blendPixelAlphaAdditive(uint8* dst, const uint8* src)
	{
		const int alpha = src[3];
		if (alpha > 0)
		{
			dst[0] = std::min(dst[0] + src[0] * alpha / 255, 0xff);
			dst[1] = std::min(dst[1] + src[1] * alpha / 255, 0xff);
			dst[2] = std::min(dst[2] + src[2] * alpha / 255, 0xff);
		}
	}

	static inline void blendLineAdditive(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			blendPixelAlphaAdditive(dst, src);
			dst += 4;
			src += 4;
		}
	}

	static inline void blendLineAdditiveWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (depthTestValue >= *depthBuffer)
				blendPixelAlphaAdditive(dst, src);
			dst += 4;
			src += 4;
			++depthBuffer;
		}
	}

	static inline void blendPixelAlphaSubtractive(uint8* dst, const uint8* src)
	{
		const int alpha = src[3];
		if (alpha > 0)
		{
			dst[0] = std::max(dst[0] - src[0] * alpha / 255, 0);
			dst[1] = std::max(dst[1] - src[1] * alpha / 255, 0);
			dst[2] = std::max(dst[2] - src[2] * alpha / 255, 0);
		}
	}

	static inline void blendLineSubtractive(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			blendPixelAlphaSubtractive(dst, src);
			dst += 4;
			src += 4;
		}
	}

	static inline void blendLineSubtractiveWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (depthTestValue >= *depthBuffer)
				blendPixelAlphaSubtractive(dst, src);
			dst += 4;
			src += 4;
			++depthBuffer;
		}
	}

	static inline void blendLineMultiplicative(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0)
			{
				dst[0] = (src[0] * dst[0]) / 255;
				dst[1] = (src[1] * dst[1]) / 255;
				dst[2] = (src[2] * dst[2]) / 255;
			}
			dst += 4;
			src += 4;
		}
	}

	static inline void blendLineMultiplicativeWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0 && depthTestValue >= *depthBuffer)
			{
				dst[0] = (src[0] * dst[0]) / 255;
				dst[1] = (src[1] * dst[1]) / 255;
				dst[2] = (src[2] * dst[2]) / 255;
			}
			dst += 4;
			src += 4;
			++depthBuffer;
		}
	}

	static inline void blendLineMinimum(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0)
			{
				dst[0] = std::min(src[0], dst[0]);
				dst[1] = std::min(src[1], dst[1]);
				dst[2] = std::min(src[2], dst[2]);
			}
			dst += 4;
			src += 4;
		}
	}

	static inline void blendLineMinimumWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0 && depthTestValue >= *depthBuffer)
			{
				dst[0] = std::min(src[0], dst[0]);
				dst[1] = std::min(src[1], dst[1]);
				dst[2] = std::min(src[2], dst[2]);
			}
			dst += 4;
			src += 4;
			++depthBuffer;
		}
	}

	static inline void blendLineMaximum(uint32* dst_, const uint32* src_, size_t numPixels)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0)
			{
				dst[0] = std::max(src[0], dst[0]);
				dst[1] = std::max(src[1], dst[1]);
				dst[2] = std::max(src[2], dst[2]);
			}
			dst += 4;
			src += 4;
		}
	}

	static inline void blendLineMaximumWithDepth(uint32* dst_, const uint32* src_, size_t numPixels, uint8* depthBuffer, uint8 depthTestValue)
	{
		uint8* dst = (uint8*)dst_;
		const uint8* src = (const uint8*)src_;
		for (size_t x = 0; x < numPixels; ++x)
		{
			if (src[3] > 0 && depthTestValue >= *depthBuffer)
			{
				dst[0] = std::max(src[0], dst[0]);
				dst[1] = std::max(src[1], dst[1]);
				dst[2] = std::max(src[2], dst[2]);
			}
			dst += 4;
			src += 4;
			++depthBuffer;
		}
	}

	static inline uint32 pointSampling(const BitmapView<uint32>& bitmap, int px, int py)
	{
		if ((unsigned)px < (unsigned)bitmap.getSize().x && (unsigned)py < (unsigned)bitmap.getSize().y)		// Comparing unsigned ints, as this implicitly checks for >= 0 as well
		{
			return bitmap.getPixel(px, py);
		}
		else
		{
			return 0;
		}
	}

	static inline uint32 pointSampling(const BitmapView<uint8>& bitmap, const Blitter::PaletteWrapper& palette, int px, int py)
	{
		if ((unsigned)px < (unsigned)bitmap.getSize().x && (unsigned)py < (unsigned)bitmap.getSize().y)		// Comparing unsigned ints, as this implicitly checks for >= 0 as well
		{
			const uint8 index = bitmap.getPixel(px, py);
			return (index < palette.mNumEntries) ? palette.mPalette[index] : 0;
		}
		else
		{
			return 0;
		}
	}

	static inline int bilinearEval(int pixel00, int pixel01, int pixel10, int pixel11, float fx, float fy)
	{
		const float blended = (((float)(pixel00 & 0xff) * (1.0f - fx) + (float)(pixel10 & 0xff) * fx) * (1.0f - fy)
							+ ((float)(pixel01 & 0xff) * (1.0f - fx) + (float)(pixel11 & 0xff) * fx) * fy);
		return roundToInt(blended);
	}

	static inline uint32 bilinearSampling(const BitmapView<uint32>& bitmap, float px, float py)
	{
		const int ix = (int)std::floor(px);
		const int iy = (int)std::floor(py);
		const float fx = px - (float)ix;
		const float fy = py - (float)iy;
		const uint32 pixel00 = pointSampling(bitmap, ix, iy);
		const uint32 pixel01 = pointSampling(bitmap, ix, iy+1);
		const uint32 pixel10 = pointSampling(bitmap, ix+1, iy);
		const uint32 pixel11 = pointSampling(bitmap, ix+1, iy+1);
		const int r = bilinearEval(pixel00,       pixel01,       pixel10,       pixel11,       fx, fy);
		const int g = bilinearEval(pixel00 >> 8,  pixel01 >> 8,  pixel10 >> 8,  pixel11 >> 8,  fx, fy);
		const int b = bilinearEval(pixel00 >> 16, pixel01 >> 16, pixel10 >> 16, pixel11 >> 16, fx, fy);
		const int a = bilinearEval(pixel00 >> 24, pixel01 >> 24, pixel10 >> 24, pixel11 >> 24, fx, fy);
		return r + (g << 8) + (b << 16) + (a << 24);
	}

	static inline uint32 bilinearSampling(const BitmapView<uint8>& bitmap, const Blitter::PaletteWrapper& palette, float px, float py)
	{
		const int ix = (int)std::floor(px);
		const int iy = (int)std::floor(py);
		const float fx = px - (float)ix;
		const float fy = py - (float)iy;
		const uint32 pixel00 = pointSampling(bitmap, palette, ix, iy);
		const uint32 pixel01 = pointSampling(bitmap, palette, ix, iy+1);
		const uint32 pixel10 = pointSampling(bitmap, palette, ix+1, iy);
		const uint32 pixel11 = pointSampling(bitmap, palette, ix+1, iy+1);
		const int r = bilinearEval(pixel00,       pixel01,       pixel10,       pixel11,       fx, fy);
		const int g = bilinearEval(pixel00 >> 8,  pixel01 >> 8,  pixel10 >> 8,  pixel11 >> 8,  fx, fy);
		const int b = bilinearEval(pixel00 >> 16, pixel01 >> 16, pixel10 >> 16, pixel11 >> 16, fx, fy);
		const int a = bilinearEval(pixel00 >> 24, pixel01 >> 24, pixel10 >> 24, pixel11 >> 24, fx, fy);
		return r + (g << 8) + (b << 16) + (a << 24);
	}

	static void mergeIntoOutputDirect(const BitmapViewMutable<uint32>& output, const BitmapView<uint32>& input, const std::vector<Blitter::PixelSegment>& pixelSegments, const Blitter::Options& options)
	{
		switch (options.mBlendMode)
		{
			case BlendMode::ALPHA:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineAlpha(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::ONE_BIT:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineOneBit(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::ADDITIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineAdditive(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::SUBTRACTIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineSubtractive(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::MULTIPLICATIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMultiplicative(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::MINIMUM:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMinimum(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			case BlendMode::MAXIMUM:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMaximum(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}

			default:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineOpaque(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels);
				break;
			}
		}
	}

	static void mergeIntoOutputWithDepth(const BitmapViewMutable<uint32>& output, const BitmapView<uint32>& input, BitmapViewMutable<uint8>& depthBuffer, const std::vector<Blitter::PixelSegment>& pixelSegments, const Blitter::Options& options)
	{
		switch (options.mBlendMode)
		{
			case BlendMode::ALPHA:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineAlphaWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::ONE_BIT:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineOneBitWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::ADDITIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineAdditiveWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::SUBTRACTIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineSubtractiveWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::MULTIPLICATIVE:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMultiplicativeWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::MINIMUM:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMinimumWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			case BlendMode::MAXIMUM:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineMaximumWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}

			default:
			{
				for (const Blitter::PixelSegment& pixelSegment : pixelSegments)
					blendLineOpaqueWithDepth(output.getPixelPointer(pixelSegment.mPosition), input.getPixelPointer(pixelSegment.mPosition), pixelSegment.mNumPixels, depthBuffer.getPixelPointer(pixelSegment.mPosition), options.mDepthTestValue);
				break;
			}
		}
	}

	static void mergeIntoOutput(const Blitter::OutputWrapper& output, const Recti& outputBoundingBox, const BitmapView<uint32>& intermediate, const std::vector<Blitter::PixelSegment>& pixelSegments, const Blitter::Options& options)
	{
		BitmapViewMutable<uint32> outputView(output.mBitmapView, Recti(outputBoundingBox.getPos(), intermediate.getSize()));
		if (nullptr == options.mDepthBuffer)
		{
			mergeIntoOutputDirect(outputView, intermediate, pixelSegments, options);
		}
		else
		{
			//RMX_ASSERT(options.mDepthBuffer->getSize() == output.mBitmapView.getSize(), "Depth buffer size differs from output bitmap size");
			BitmapViewMutable<uint8> depthBuffer(*options.mDepthBuffer, Recti(outputBoundingBox.getPos(), intermediate.getSize()));
			mergeIntoOutputWithDepth(outputView, intermediate, depthBuffer, pixelSegments, options);
		}
	}


	template<bool ALPHA_BLENDING, bool USE_TINT_COLOR>
	static inline void blitBitmapWithScaling(BitmapViewMutable<uint32>& destBitmap, Recti destRect, const BitmapViewMutable<uint32>& sourceBitmap, Recti sourceRect, uint32 tintColor)
	{
		if (destBitmap.isEmpty() || destRect.isEmpty() || sourceRect.isEmpty())
			return;

		int lastSourceY = -1;
		uint32* lastDestData = nullptr;
		const int bytesToCopyPerLine = std::min(destRect.width, destBitmap.getSize().x - destRect.x) * sizeof(uint32);

		uint32 position = 0;	// This is used as a 16.16 fixed point number
		const uint32 advance = (sourceRect.width << 16) / destRect.width;

		for (int lineIndex = 0; lineIndex < destRect.height; ++lineIndex)
		{
			const int destY = destRect.y + lineIndex;
			const int sourceY = sourceRect.y + lineIndex * sourceRect.height / destRect.height;
			uint32* destData = destBitmap.getPixelPointer(destRect.x, destY);

			if (sourceY == lastSourceY && nullptr != lastDestData && !ALPHA_BLENDING)
			{
				// Just copy the content from the last line, as it's the same contents again
				memcpy(destData, lastDestData, bytesToCopyPerLine);
			}
			else
			{
				const uint32* sourceData = sourceBitmap.getPixelPointer(sourceRect.x, sourceY);
				position = 0;

				if (USE_TINT_COLOR)
				{
					const constexpr int BUFFER_SIZE = 2048;
					RMX_ASSERT(sourceRect.width <= BUFFER_SIZE, "Buffer supports only widths of " << BUFFER_SIZE << " pixels at maximum");
					sourceRect.width = std::min(sourceRect.width, BUFFER_SIZE);
					uint32 buffer[BUFFER_SIZE];
					for (int x = 0; x < sourceRect.width; ++x)
					{
						buffer[x] = multiplyColors(sourceData[x], tintColor);
					}

					if (ALPHA_BLENDING)
					{
						for (int destX = 0; destX < destRect.width; ++destX)
						{
							blendPixelAlpha((uint8*)&destData[destX], (uint8*)&buffer[position >> 16]);
							position += advance;
						}
					}
					else
					{
						for (int destX = 0; destX < destRect.width; ++destX)
						{
							destData[destX] = buffer[position >> 16];
							position += advance;
						}
					}
				}
				else
				{
					if (ALPHA_BLENDING)
					{
						for (int destX = 0; destX < destRect.width; ++destX)
						{
							blendPixelAlpha((uint8*)&destData[destX], (uint8*)&sourceData[position >> 16]);
							position += advance;
						}
					}
					else
					{
						for (int destX = 0; destX < destRect.width; ++destX)
						{
							destData[destX] = sourceData[position >> 16];
							position += advance;
						}
					}
				}

				lastSourceY = sourceY;
				lastDestData = destData;
			}
		}
	}

	template<bool ALPHA_BLENDING, bool USE_TINT_COLOR>
	static inline void blitBitmapWithUVs(BitmapViewMutable<uint32>& destBitmap, Recti destRect, const BitmapViewMutable<uint32>& sourceBitmap, Recti sourceRect, uint32 tintColor)
	{
		if (destBitmap.isEmpty() || sourceRect.isEmpty())
			return;

		// We can't handle negative source rect coordinate values, so if needed, shift its start offset by full source bitmap sizes
		if (sourceRect.x < 0)
		{
			sourceRect.x = (sourceBitmap.getSize().x - 1) - (sourceBitmap.getSize().x - 1 - sourceRect.x) % sourceBitmap.getSize().x;
		}
		if (sourceRect.y < 0)
		{
			sourceRect.y = (sourceBitmap.getSize().y - 1) - (sourceBitmap.getSize().y - 1 - sourceRect.y) % sourceBitmap.getSize().y;
		}

		int lastSourceY = -1;
		uint32* lastDestData = nullptr;

		for (int lineIndex = 0; lineIndex < destRect.height; ++lineIndex)
		{
			const int destY = destRect.y + lineIndex;
			const int sourceY = (sourceRect.y + lineIndex * sourceRect.height / destRect.height) % sourceBitmap.getSize().y;
			uint32* destData = destBitmap.getPixelPointer(destRect.x, destY);

			if (sourceY == lastSourceY && nullptr != lastDestData)
			{
				// Just copy the content from the last line, as it's the same contents again
				memcpy(destData, lastDestData, destRect.width * sizeof(uint32));
			}
			else
			{
				const uint32* sourceData = sourceBitmap.getPixelPointer(0, sourceY);
				for (int destX = 0; destX < destRect.width; ++destX)
				{
					const int sourceX = (sourceRect.x + destX * sourceRect.width / destRect.width) % sourceBitmap.getSize().x;
					uint32 pixel;
					if (USE_TINT_COLOR)
					{
						pixel = multiplyColors(sourceData[sourceX], tintColor);
					}
					else
					{
						pixel = sourceData[sourceX];
					}

					if (ALPHA_BLENDING)
					{
						blendPixelAlpha((uint8*)&destData[destX], (uint8*)&pixel);
					}
					else
					{
						destData[destX] = pixel;
					}
				}

				lastSourceY = sourceY;
				lastDestData = destData;
			}
		}
	}
};
