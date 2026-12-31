/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#include "oxygen/pch.h"

#if defined(PLATFORM_VITA)

#include "oxygen/drawing/gxm/GxmDrawer.h"
#include "oxygen/drawing/gxm/GxmResources.h"
#include "oxygen/drawing/DrawCollection.h"
#include "oxygen/drawing/DrawCommand.h"
#include "oxygen/application/Configuration.h"
#include "oxygen/helper/FileHelper.h"
#include "oxygen/resources/PaletteCollection.h"
#include "oxygen/resources/SpriteCollection.h"

#include <arm_neon.h>


namespace gxmdrawer
{
	static const float NO_COLOR[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	// Glyph atlas for a single font
	class FontOutput
	{
	public:
		struct Glyph
		{
			int mPage = -1;
			Vec2i mPosition;
			Vec2i mSize;
			int mBorderLeft = 0;
			int mBorderTop = 0;
		};

	public:
		const Glyph* getGlyph(Font& font, const Font::TypeInfo& typeInfo)
		{
			if (mChangeCounter != font.getChangeCounter())
			{
				clear();
				mChangeCounter = font.getChangeCounter();
			}

			const auto it = mGlyphs.find(typeInfo.mUnicode);
			if (it != mGlyphs.end())
				return (it->second.mPage >= 0) ? &it->second : nullptr;

			Glyph& glyph = mGlyphs[typeInfo.mUnicode];
			const Font::CharacterInfo& info = font.applyEffects(typeInfo);
			const Bitmap& bitmap = info.mCachedBitmap;
			glyph.mBorderLeft = info.mBorderLeft;
			glyph.mBorderTop = info.mBorderTop;
			glyph.mSize = bitmap.getSize();
			if (bitmap.empty() || bitmap.getWidth() + 2 > PAGE_SIZE || bitmap.getHeight() + 2 > PAGE_SIZE)
				return nullptr;

			// Find a place using simple rows, with one transparent pixel in between glyphs
			const Vec2i paddedSize = bitmap.getSize() + Vec2i(1, 1);
			if (mPages.empty() || !fitsIn(paddedSize))
			{
				GxmDevice::Texture page;
				if (!GxmDevice::instance().createTexture(page, Vec2i(PAGE_SIZE, PAGE_SIZE), GxmDevice::PixelFormat::RGBA8, true))
					return nullptr;
				memset(page.mData, 0, page.mStride * PAGE_SIZE * 4);
				mPages.push_back(page);
				mCursor.set(1, 1);
				mRowHeight = 0;
				fitsIn(paddedSize);
			}

			// This part of the page was not used before, so it's safe to write there even while the GPU is still busy
			const GxmDevice::Texture& page = mPages.back();
			for (int y = 0; y < bitmap.getHeight(); ++y)
			{
				memcpy((uint32*)page.mData + (mCursor.y + y) * page.mStride + mCursor.x, bitmap.getPixelPointer(0, y), bitmap.getWidth() * 4);
			}
			glyph.mPage = (int)mPages.size() - 1;
			glyph.mPosition = mCursor;
			mCursor.x += paddedSize.x;
			mRowHeight = std::max(mRowHeight, paddedSize.y);
			return &glyph;
		}

		inline const GxmDevice::Texture& getPage(int index) const  { return mPages[index]; }

	private:
		bool fitsIn(const Vec2i& paddedSize)
		{
			if (mCursor.x + paddedSize.x > PAGE_SIZE)
			{
				mCursor.set(1, mCursor.y + mRowHeight);
				mRowHeight = 0;
			}
			return (mCursor.y + paddedSize.y <= PAGE_SIZE);
		}

		void clear()
		{
			for (GxmDevice::Texture& page : mPages)
				GxmDevice::instance().destroyTexture(page);
			mPages.clear();
			mGlyphs.clear();
		}

	public:
		static constexpr int PAGE_SIZE = 512;

	private:
		uint32 mChangeCounter = 0;
		std::unordered_map<uint32, Glyph> mGlyphs;
		std::vector<GxmDevice::Texture> mPages;
		Vec2i mCursor;
		int mRowHeight = 0;
	};


	struct Internal
	{
		GxmDevice& mDevice = GxmDevice::instance();
		Recti mViewport = Recti(0, 0, GxmDevice::SCREEN_WIDTH, GxmDevice::SCREEN_HEIGHT);
		GxmDevice::RenderTarget* mTarget = nullptr;
		GxmDrawerTexture* mTargetTexture = nullptr;		// Texture that "mTarget" belongs to
		bool mTargetUntouched = false;					// Set if nothing was drawn since the target was set
		BlendMode mBlendMode = BlendMode::OPAQUE;
		SamplingMode mSamplingMode = SamplingMode::POINT;
		TextureWrapMode mWrapMode = TextureWrapMode::CLAMP;
		std::vector<Recti> mScissorStack;
		std::unordered_map<Font*, FontOutput> mFontOutputs;

		GxmDevice::RenderTarget mPass0Target;
		GxmDevice::RenderTarget mMapTargets[3];
		GxmDevice::Texture mBlendTexture;
		float mBlendTextureScale = 0.0f;
		GxmDevice::Texture mNextBlendTexture;			// Gets filled over multiple frames after a change of the scale
		float mNextBlendTextureScale = 0.0f;
		int mNextBlendTextureRow = 0;
		std::vector<float> mBlendRows;
		std::vector<float> mBlendColumns;
		std::vector<float> mBlendColumnFactors;
		GxmDevice::Texture mLookupTextures[3];
		bool mLookupTextureLoaded[3] = { false, false, false };

		void applyTarget()
		{
			mDevice.setRenderTarget(mTarget);
			applyClipping();
		}

		void applyClipping()
		{
			Recti rect = mViewport;
			if (!mScissorStack.empty())
				rect.intersect(mScissorStack.back());
			if (rect.width <= 0 || rect.height <= 0)
				rect = Recti(0, 0, 0, 0);
			mDevice.setClipRect(rect);
		}

		// To be called before anything gets drawn
		void beforeDrawing()
		{
			mTargetUntouched = false;
			if (nullptr != mTargetTexture && nullptr != mTargetTexture->getSharedTexture())
			{
				// Now there's need for an actual copy
				const GxmDevice::Texture& texture = mTargetTexture->getSharedTexture()->getTexture();
				mTargetTexture->setSharedTexture(nullptr);
				const float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
				mDevice.setClipRect(Recti(Vec2i(), texture.mSize));
				mDevice.setShader(GxmDevice::Shader::TEXTURED, BlendMode::OPAQUE);
				mDevice.setTexture(0, texture);
				mDevice.drawRect(0.0f, 0.0f, (float)texture.mSize.x, (float)texture.mSize.y, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, tint, NO_COLOR);
				applyClipping();
			}
		}

		// Check if a draw command is only copying a render target of the same size, which can be omitted when nothing else gets drawn on top
		bool tryShareTexture(const RectDrawCommand& dc)
		{
			if (!mTargetUntouched || nullptr == mTargetTexture || nullptr == mTarget || mBlendMode != BlendMode::OPAQUE || !mScissorStack.empty())
				return false;
			GxmDrawerTexture& source = *dc.mTexture->getImplementation<GxmDrawerTexture>();
			const Vec2i size = mTarget->mTexture.mSize;
			if (&source == mTargetTexture || !source.isRenderTarget() || nullptr != source.getSharedTexture() || source.getTexture().mSize != size)
				return false;
			const Recti fullRect(0, 0, size.x, size.y);
			if (mViewport != fullRect || dc.mRect != fullRect || dc.mColor != Color::WHITE || dc.mUV0 != Vec2f(0.0f, 0.0f) || dc.mUV1 != Vec2f(1.0f, 1.0f))
				return false;
			mTargetTexture->setSharedTexture(&source);
			return true;
		}

		inline bool isLinear() const  { return mSamplingMode == SamplingMode::BILINEAR; }
		inline bool isRepeat() const  { return mWrapMode == TextureWrapMode::REPEAT; }

		void drawQuad(const Recti& rect, const Vec2f& uv0, const Vec2f& uv1, float w, const Color& color, const float* add)
		{
			const float x = (float)(rect.x + mViewport.x);
			const float y = (float)(rect.y + mViewport.y);
			const float tint[4] = { color.r, color.g, color.b, color.a };
			mDevice.drawRect(x, y, x + (float)rect.width, y + (float)rect.height, 0.0f, uv0.x, uv0.y, uv1.x, uv1.y, w, tint, add);
		}

		void drawTextured(const Recti& rect, const GxmDevice::Texture& texture, const Color& color, const Vec2f& uv0 = Vec2f(0.0f, 0.0f), const Vec2f& uv1 = Vec2f(1.0f, 1.0f), bool isSprite = false)
		{
			if (!texture.isValid())
				return;
			mDevice.setShader(GxmDevice::Shader::TEXTURED, mBlendMode);
			mDevice.setTexture(0, texture, isLinear(), isRepeat() && !isSprite);		// Sprites never repeat
			drawQuad(rect, uv0, uv1, 0.0f, color, NO_COLOR);
		}

		void drawSprite(const SpriteDrawCommand& sc)
		{
			const SpriteCollection::Item* item = SpriteCollection::instance().getSprite(sc.mSpriteKey);
			if (nullptr == item || nullptr == item->mSprite)
				return;

			const SpriteBase& sprite = *item->mSprite;
			Vec2i offset = sprite.mOffset;
			Vec2i size = sprite.getSize();
			if (sc.mScale.x != 1.0f || sc.mScale.y != 1.0f)
			{
				offset.x = roundToInt((float)offset.x * sc.mScale.x);
				offset.y = roundToInt((float)offset.y * sc.mScale.y);
				size.x = roundToInt((float)size.x * sc.mScale.x);
				size.y = roundToInt((float)size.y * sc.mScale.y);
			}
			const Recti targetRect(sc.mPosition + offset, size);

			if (item->mUsesComponentSprite)
			{
				const GxmDevice::Texture* texture = GxmResources::instance().getComponentSpriteTexture(*item);
				if (nullptr != texture)
				{
					drawTextured(targetRect, *texture, sc.mTintColor, Vec2f(0.0f, 0.0f), Vec2f(1.0f, 1.0f), true);
				}
			}
			else
			{
				const GxmDevice::Texture* texture = GxmResources::instance().getPaletteSpriteTexture(*item, false);
				const PaletteBase* palette = PaletteCollection::instance().getPalette(sc.mPaletteKey, 0);
				if (nullptr == texture || nullptr == palette)
					return;
				const GxmDevice::Texture& paletteTexture = GxmResources::instance().getPaletteTexture(*palette, *palette);
				if (!paletteTexture.isValid())
					return;

				mDevice.setShader(GxmDevice::Shader::INDEXED, mBlendMode);
				mDevice.setTexture(0, *texture);
				mDevice.setTexture(1, paletteTexture);
				drawQuad(targetRect, Vec2f(0.0f, 0.0f), Vec2f(1.0f, 1.0f), 0.25f, sc.mTintColor, NO_COLOR);
			}
		}

		void drawMesh(const MeshDrawCommand& dc)
		{
			if (nullptr == dc.mTexture)
				return;
			const GxmDevice::Texture& texture = dc.mTexture->getImplementation<GxmDrawerTexture>()->getTexture();
			if (!texture.isValid())
				return;

			mDevice.setShader(GxmDevice::Shader::TEXTURED, mBlendMode);
			mDevice.setTexture(0, texture, isLinear(), isRepeat());
			for (size_t i = 0; i + 2 < dc.mTriangles.size(); i += 3)
			{
				GxmDevice::Vertex vertices[3];
				for (int k = 0; k < 3; ++k)
				{
					const DrawerMeshVertex& src = dc.mTriangles[i + k];
					vertices[k] = { src.mPosition.x + (float)mViewport.x, src.mPosition.y + (float)mViewport.y, 0.0f,
									src.mTexcoords.x, src.mTexcoords.y, 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
				}
				mDevice.drawTriangle(vertices);
			}
		}

		void drawMesh(const MeshVertexColorDrawCommand& dc)
		{
			mDevice.setShader(GxmDevice::Shader::COLOR, mBlendMode);
			for (size_t i = 0; i + 2 < dc.mTriangles.size(); i += 3)
			{
				GxmDevice::Vertex vertices[3];
				for (int k = 0; k < 3; ++k)
				{
					const DrawerMeshVertex_P2_C4& src = dc.mTriangles[i + k];
					vertices[k] = { src.mPosition.x + (float)mViewport.x, src.mPosition.y + (float)mViewport.y, 0.0f,
									0.0f, 0.0f, 0.0f, { src.mColor.r, src.mColor.g, src.mColor.b, src.mColor.a }, { 0.0f, 0.0f, 0.0f, 0.0f } };
				}
				mDevice.drawTriangle(vertices);
			}
		}

		void printText(Font& font, const StringReader& text, const Recti& rect, const DrawerPrintOptions& printOptions)
		{
			const Vec2i position = font.alignText(rect, text, printOptions.mAlignment);
			static std::vector<Font::TypeInfo> typeInfos;
			typeInfos.clear();
			font.getTypeInfos(typeInfos, position, text, printOptions.mSpacing);
			if (typeInfos.empty())
				return;

			mBlendMode = BlendMode::ALPHA;
			mDevice.setShader(GxmDevice::Shader::TEXTURED, BlendMode::ALPHA);

			FontOutput& fontOutput = mFontOutputs[&font];
			constexpr float scale = 1.0f / (float)FontOutput::PAGE_SIZE;
			constexpr int TOLERANCE = 32;
			for (const Font::TypeInfo& typeInfo : typeInfos)
			{
				if (nullptr == typeInfo.mBitmap)
					continue;

				// Skip characters that are certainly not visible
				if (typeInfo.mPosition.x >= mViewport.width + TOLERANCE || typeInfo.mPosition.x + typeInfo.mBitmap->getWidth() <= -TOLERANCE ||
					typeInfo.mPosition.y >= mViewport.height + TOLERANCE || typeInfo.mPosition.y + typeInfo.mBitmap->getHeight() <= -TOLERANCE)
					continue;

				const FontOutput::Glyph* glyph = fontOutput.getGlyph(font, typeInfo);
				if (nullptr == glyph)
					continue;

				mDevice.setTexture(0, fontOutput.getPage(glyph->mPage), isLinear());
				const Recti glyphRect(typeInfo.mPosition.x - glyph->mBorderLeft, typeInfo.mPosition.y - glyph->mBorderTop, glyph->mSize.x, glyph->mSize.y);
				drawQuad(glyphRect, Vec2f(glyph->mPosition) * scale, Vec2f(glyph->mPosition + glyph->mSize) * scale, 0.0f, printOptions.mTintColor, NO_COLOR);
			}
		}

		const GxmDevice::Texture* getLookupTexture(int index)
		{
			if (!mLookupTextureLoaded[index])
			{
				mLookupTextureLoaded[index] = true;
				static const wchar_t* FILENAMES[3] = { L"data/shader/hq2x.png", L"data/shader/hq3x.png", L"data/shader/hq4x.png" };
				Bitmap bitmap;
				if (FileHelper::loadBitmap(bitmap, FILENAMES[index]))
				{
					// Original table has one column per pattern, and one row for each combination of crossing and position inside the pixel
					//  -> Exchange rows and columns, so that everything needed for one game pixel is close together in memory
					//  -> Also normalize the weights: The sum is always a power of two up to 16, so this gives multiples of 1/16, and using a maximum of 240 there's no rounding needed
					const Vec2i size = bitmap.getSize();
					Bitmap converted;
					converted.create(size.y, size.x);
					for (int y = 0; y < size.y; ++y)
					{
						for (int x = 0; x < size.x; ++x)
						{
							const uint8* input = (const uint8*)&bitmap.getData()[x + y * size.x];
							uint8* output = (uint8*)&converted.getData()[y + x * size.y];
							const int sum = std::max(input[0] + input[1] + input[2] + input[3], 1);
							for (int k = 0; k < 4; ++k)
								output[k] = (uint8)(input[k] * 240 / sum);
						}
					}
					mDevice.updateTexture(mLookupTextures[index], converted.getSize(), GxmDevice::PixelFormat::RGBA8, converted.getData(), true, true);
				}
			}
			return mLookupTextures[index].isValid() ? &mLookupTextures[index] : nullptr;
		}

		// Texture with blend weights for the last xBRZ pass
		//  -> Each corner of a game pixel is in one of 11 states: 0 = no blending; or 1 = blending without a line, 2 = diagonal line, 3 = shallow line, 4 = steep line,
		//     5 = both shallow and steep; plus 5 if the first one of the two neighbors at that corner is the closer color, and not the second one
		//  -> For each combination of these states, there's a block with the weights of the neighbors above, left, right, below, depending on the position inside the game pixel
		static const int NUM_BLEND_STATES = 11;
		static const int BLEND_COMBINATIONS = NUM_BLEND_STATES * NUM_BLEND_STATES;
		static const int BLEND_BLOCK_SIZE = 16;

		// Prepare everything needed to fill the blend texture for the given scale
		//  -> Each block is the combination of all four corners' blending, always done in the order bottom right (2), bottom left (3), top right (1), top left (0)
		//  -> The block's x-position only depends on corners 0 and 1, and its y-position on corners 2 and 3; so it's possible to calculate both separately, and combining them is very simple
		void startBlendTexture(float scale)
		{
			constexpr int N = BLEND_BLOCK_SIZE;
			constexpr int PIXELS = N * N;
			static const int NEIGHBORS[4][2] = { { 1, 0 }, { 2, 0 }, { 3, 2 }, { 3, 1 } };		// Second and first neighbor for each corner

			// Start with how much each corner on its own covers
			std::vector<float> ratios(4 * NUM_BLEND_STATES * PIXELS, 0.0f);
			for (int corner = 0; corner < 4; ++corner)
			{
				for (int state = 1; state < NUM_BLEND_STATES; ++state)
				{
					const int line = (state - 1) % 5;
					const bool shallow = (line == 2 || line == 4);
					const bool steep = (line == 3 || line == 4);
					const float nx = steep ? 2.0f : 1.0f;
					const float ny = shallow ? 2.0f : 1.0f;
					const float origin = (line == 0) ? 0.70710678f : shallow ? 0.25f : 0.5f;
					const float factor = scale / std::sqrt(nx * nx + ny * ny) * 0.70710678f;
					for (int k = 0; k < PIXELS; ++k)
					{
						// Rotate the position so that all four corners can be handled like the bottom right one
						const float x = (float)(k % N) / (float)(N - 1) - 0.5f;
						const float y = (float)(k / N) / (float)(N - 1) - 0.5f;
						const float px = (corner == 0) ? -x : (corner == 1) ? -y : (corner == 2) ? x : y;
						const float py = (corner == 0) ? -y : (corner == 1) ? x : (corner == 2) ? y : -x;
						const float t = clamp((nx * px + ny * (py - origin)) * factor + 0.5f, 0.0f, 1.0f);
						ratios[(corner * NUM_BLEND_STATES + state) * PIXELS + k] = t * t * (3.0f - 2.0f * t);
					}
				}
			}

			mBlendRows.assign(BLEND_COMBINATIONS * PIXELS * 4, 0.0f);
			mBlendColumns.assign(BLEND_COMBINATIONS * PIXELS * 4, 0.0f);
			mBlendColumnFactors.resize(BLEND_COMBINATIONS * PIXELS);
			for (int index = 0; index < BLEND_COMBINATIONS; ++index)
			{
				const int first = index / NUM_BLEND_STATES;
				const int second = index % NUM_BLEND_STATES;
				for (int k = 0; k < PIXELS; ++k)
				{
					const int position = index * PIXELS + k;
					float* row = &mBlendRows[position * 4];
					const float ratio2 = ratios[(2 * NUM_BLEND_STATES + first) * PIXELS + k] * 255.0f;
					const float ratio3 = ratios[(3 * NUM_BLEND_STATES + second) * PIXELS + k];
					row[NEIGHBORS[2][(first > 5) ? 1 : 0]] = ratio2 * (1.0f - ratio3);
					row[NEIGHBORS[3][(second > 5) ? 1 : 0]] += ratio3 * 255.0f;

					float* column = &mBlendColumns[position * 4];
					const float ratio0 = ratios[first * PIXELS + k];
					const float ratio1 = ratios[(1 * NUM_BLEND_STATES + second) * PIXELS + k];
					column[NEIGHBORS[1][(second > 5) ? 1 : 0]] = ratio1 * (1.0f - ratio0) * 255.0f;
					column[NEIGHBORS[0][(first > 5) ? 1 : 0]] += ratio0 * 255.0f;
					for (int i = 0; i < 4; ++i)
						column[i] += 0.5f;		// For rounding
					mBlendColumnFactors[position] = (1.0f - ratio0) * (1.0f - ratio1);
				}
			}
		}

		// Fill a row of blocks inside the texture, which is made out of tiles with 32 x 32 pixels
		void fillBlendTextureRow(GxmDevice::Texture& texture, int blockY)
		{
			constexpr int N = BLEND_BLOCK_SIZE;
			static_assert(N == 16, "Two blocks need to fit exactly into a tile");
			const int tilesPerRow = texture.mStride / 32;
			for (int blockX = 0; blockX < BLEND_COMBINATIONS; ++blockX)
			{
				uint8* output = (uint8*)texture.mData + ((((blockY / 2) * tilesPerRow + blockX / 2) * 32 + (blockY % 2) * N) * 32 + (blockX % 2) * N) * 4;
				const float* row = &mBlendRows[blockY * N * N * 4];
				const float* column = &mBlendColumns[blockX * N * N * 4];
				const float* factor = &mBlendColumnFactors[blockX * N * N];
				for (int y = 0; y < N; ++y)
				{
					for (int x = 0; x < N; x += 4)
					{
						const float32x4_t factors = vld1q_f32(factor);
						const uint16x4_t pixel0 = vmovn_u32(vcvtq_u32_f32(vmlaq_lane_f32(vld1q_f32(column),      vld1q_f32(row),      vget_low_f32(factors), 0)));
						const uint16x4_t pixel1 = vmovn_u32(vcvtq_u32_f32(vmlaq_lane_f32(vld1q_f32(column + 4),  vld1q_f32(row + 4),  vget_low_f32(factors), 1)));
						const uint16x4_t pixel2 = vmovn_u32(vcvtq_u32_f32(vmlaq_lane_f32(vld1q_f32(column + 8),  vld1q_f32(row + 8),  vget_high_f32(factors), 0)));
						const uint16x4_t pixel3 = vmovn_u32(vcvtq_u32_f32(vmlaq_lane_f32(vld1q_f32(column + 12), vld1q_f32(row + 12), vget_high_f32(factors), 1)));
						vst1q_u8(output + x * 4, vcombine_u8(vqmovn_u16(vcombine_u16(pixel0, pixel1)), vqmovn_u16(vcombine_u16(pixel2, pixel3))));
						row += 16;
						column += 16;
						factor += 4;
					}
					output += 32 * 4;
				}
			}
		}

		const GxmDevice::Texture* getBlendTexture(float scale)
		{
			const bool isFirst = !mBlendTexture.isValid();
			if (!isFirst && mBlendTextureScale == scale)
			{
				if (mNextBlendTexture.isValid())
					mDevice.destroyTexture(mNextBlendTexture);
				return &mBlendTexture;
			}

			if (!mNextBlendTexture.isValid() || mNextBlendTextureScale != scale)
			{
				const int size = BLEND_COMBINATIONS * BLEND_BLOCK_SIZE;
				if (!mDevice.createTexture(mNextBlendTexture, Vec2i(size, size), GxmDevice::PixelFormat::RGBA8, true, true))
				{
					// Just go on using the old one, that's only a small difference in sharpness
					mBlendTextureScale = scale;
					return isFirst ? nullptr : &mBlendTexture;
				}
				startBlendTexture(scale);
				mNextBlendTextureScale = scale;
				mNextBlendTextureRow = 0;
			}

			// If there's an old texture, use that one until the new one is complete, so that there's no interruption
			const int endRow = isFirst ? BLEND_COMBINATIONS : std::min(mNextBlendTextureRow + 2, BLEND_COMBINATIONS);
			for (; mNextBlendTextureRow < endRow; ++mNextBlendTextureRow)
				fillBlendTextureRow(mNextBlendTexture, mNextBlendTextureRow);

			if (mNextBlendTextureRow == BLEND_COMBINATIONS)
			{
				mDevice.destroyTexture(mBlendTexture);
				mBlendTexture = mNextBlendTexture;
				mBlendTextureScale = scale;
				mNextBlendTexture.mData = nullptr;		// Ownership was transferred
			}
			return &mBlendTexture;
		}

		// First passes of upscalers have a resolution similar to the game screen
		//  -> Those creating a map of comparisons include a border around the screen, so that the next pass can also access the comparisons made there
		static const int MAP_BORDER = 2;

		// Draw a rectangle that also has the texture coordinates of four more pixels
		void drawFilterRect(float x, float y, float width, float height, Vec2f uv0, Vec2f uv1, const float* offsets, Vec2f pixelSize)
		{
			GxmDevice::Vertex vertices[4];
			for (int k = 0; k < 4; ++k)
			{
				const bool right = (k == 1 || k == 2);
				const bool bottom = (k >= 2);
				GxmDevice::Vertex& vertex = vertices[k];
				vertex.x = right ? (x + width) : x;
				vertex.y = bottom ? (y + height) : y;
				vertex.z = 0.0f;
				vertex.u = right ? uv1.x : uv0.x;
				vertex.v = bottom ? uv1.y : uv0.y;
				vertex.w = 0.0f;
				for (int i = 0; i < 2; ++i)
				{
					vertex.tint[i * 2]     = vertex.u + offsets[i * 2] * pixelSize.x;
					vertex.tint[i * 2 + 1] = vertex.v + offsets[i * 2 + 1] * pixelSize.y;
					vertex.add[i * 2]      = vertex.u + offsets[i * 2 + 4] * pixelSize.x;
					vertex.add[i * 2 + 1]  = vertex.v + offsets[i * 2 + 5] * pixelSize.y;
				}
			}
			mDevice.drawQuad(vertices);
		}

		// Render one of the first passes; "shift" is the difference in position between output and input pixels
		bool renderFilterPass(GxmDevice::RenderTarget& target, GxmDevice::Shader shader, Vec2i targetSize, Vec2i size, int shift, GxmDevice::PixelFormat format, const float* offsets,
							  const GxmDevice::Texture& texture0)
		{
			if (!texture0.isValid())
				return false;
			if (nullptr == target.mRenderTarget || target.mTexture.mSize != targetSize || target.mTexture.mFormat != format)
			{
				if (!mDevice.createRenderTarget(target, targetSize, false, format))
					return false;
			}
			const Vec2f resolution(texture0.mSize);
			const Vec2f pixelSize(1.0f / resolution.x, 1.0f / resolution.y);
			const float params[8] = { resolution.x, resolution.y, pixelSize.x, pixelSize.y, 0.0f, 0.0f, 0.0f, 0.0f };
			const Vec2f uv0((float)shift * pixelSize.x, (float)shift * pixelSize.y);
			const Vec2f uv1((float)(size.x + shift) * pixelSize.x, (float)(size.y + shift) * pixelSize.y);

			mDevice.setRenderTarget(&target);
			target.mClearRequested = false;		// Everything gets overwritten anyways
			mDevice.setShader(shader, BlendMode::OPAQUE);
			mDevice.setTexture(0, texture0);
			mDevice.setUniforms(params);
			drawFilterRect(0.0f, 0.0f, (float)size.x, (float)size.y, uv0, uv1, offsets, pixelSize);
			return true;
		}

		bool renderXBRZPasses(const GxmDevice::Texture& texture)
		{
			static const float NEIGHBORS[8]	= { 1, 0,   0, 1,   1, 1,   -1, 1 };
			static const float KNIGHTS[8]	= { 2, 1,   1, 2,   2, -1,  -1, 2 };
			static const float CORNERS[8]	= { 1, 0,   0, 1,   1, -1,  1, 1 };
			static const float COMBINE[8]	= { -1, -1, 0, -1,  -1, 0,  0, 0 };
			const Vec2i size = texture.mSize;
			const Vec2i mapSize = size + Vec2i(MAP_BORDER * 2, MAP_BORDER * 2);

			if (!renderFilterPass(mMapTargets[2], GxmDevice::Shader::UPSCALE_XBRZ_COLORS, size, size, 0, GxmDevice::PixelFormat::RGBA16F, NEIGHBORS, texture))
				return false;

			// Both parts of the second pass are drawn into the same render target, one below the other
			if (!renderFilterPass(mMapTargets[0], GxmDevice::Shader::UPSCALE_XBRZ_MAP, Vec2i(mapSize.x, mapSize.y * 2), mapSize, -MAP_BORDER, GxmDevice::PixelFormat::RGBA16F, NEIGHBORS, mMapTargets[2].mTexture))
				return false;
			const Vec2f pixelSize(1.0f / (float)size.x, 1.0f / (float)size.y);
			const Vec2f uv0((float)-MAP_BORDER * pixelSize.x, (float)-MAP_BORDER * pixelSize.y);
			const Vec2f uv1(1.0f - uv0.x, 1.0f - uv0.y);
			drawFilterRect(0.0f, (float)mapSize.y, (float)mapSize.x, (float)mapSize.y, uv0, uv1, KNIGHTS, pixelSize);

			return renderFilterPass(mMapTargets[1], GxmDevice::Shader::UPSCALE_XBRZ_CORNERS, mapSize, mapSize, 0, GxmDevice::PixelFormat::RGBA8, CORNERS, mMapTargets[0].mTexture) &&
				   renderFilterPass(mPass0Target, GxmDevice::Shader::UPSCALE_XBRZ_PASS0, size, size, MAP_BORDER, GxmDevice::PixelFormat::RGBA8, COMBINE, mMapTargets[1].mTexture);
		}

		bool renderHQxPasses(const GxmDevice::Texture& texture)
		{
			static const float NEIGHBORS[8]	= { 1, 0,   0, 1,   1, 1,   -1, 1 };
			const Vec2i size = texture.mSize;
			return renderFilterPass(mMapTargets[0], GxmDevice::Shader::UPSCALE_HQX_MAP, size + Vec2i(MAP_BORDER * 2, MAP_BORDER * 2), size + Vec2i(MAP_BORDER * 2, MAP_BORDER * 2), -MAP_BORDER, GxmDevice::PixelFormat::RGBA8, NEIGHBORS, texture) &&
				   renderFilterPass(mPass0Target, GxmDevice::Shader::UPSCALE_HQX_PASS0, size, size, MAP_BORDER, GxmDevice::PixelFormat::RGBA8, NEIGHBORS, mMapTargets[0].mTexture);
		}

		void drawUpscaled(const Recti& rect, const GxmDevice::Texture& texture)
		{
			if (!texture.isValid())
				return;

			const Configuration::ScreenFilter& config = Configuration::instance().mScreenFilter;
			mDevice.setShotSource(&texture);
			const Vec2f resolution(texture.mSize);
			float params[8] = { resolution.x, resolution.y, 1.0f / resolution.x, 1.0f / resolution.y, 1.0f, 0.0f, (float)rect.width, (float)rect.height };
			mBlendMode = BlendMode::OPAQUE;

			GxmDevice::Shader shader = GxmDevice::Shader::TEXTURED;
			bool filterLinear = false;
			const GxmDevice::Texture* mainTexture = &texture;
			const GxmDevice::Texture* secondTexture = nullptr;
			const GxmDevice::Texture* lookupTexture = nullptr;
			bool lookupLinear = false;

			if (config.mUpscalerName == "pixel")
			{
				float pixelFactor = (float)rect.height / resolution.y;
				pixelFactor *= (config.mPixelVariant == 0) ? 1000.0f : (config.mPixelVariant == 1) ? 2.0f : 1.0f;
				params[4] = clamp(pixelFactor, 1.0f, 1000.0f);
				params[5] = (float)config.mScanlines * 0.25f;
				filterLinear = (config.mPixelVariant != 0);
				if (config.mPixelVariant == 0)
				{
					// With this high factor, the result is the same as just using the nearest pixel, and that's a lot faster
					shader = (config.mScanlines > 0) ? GxmDevice::Shader::UPSCALE_SHARP_SCANLINES : GxmDevice::Shader::TEXTURED;
				}
				else
				{
					shader = (config.mScanlines > 0) ? GxmDevice::Shader::UPSCALE_SCANLINES : GxmDevice::Shader::UPSCALE_SOFT;
				}
			}
			else if (config.mUpscalerName == "xbrz")
			{
				lookupTexture = getBlendTexture((float)rect.height / resolution.y);
				if (nullptr != lookupTexture && renderXBRZPasses(texture))
				{
					shader = GxmDevice::Shader::UPSCALE_XBRZ_PASS1;
					mainTexture = &mPass0Target.mTexture;
					secondTexture = &texture;
					lookupLinear = true;
					params[4] = 1.0f / (float)BLEND_COMBINATIONS;
					params[5] = (float)(BLEND_BLOCK_SIZE - 1) / (float)(BLEND_BLOCK_SIZE * BLEND_COMBINATIONS);
					params[6] = 0.5f / (float)(BLEND_BLOCK_SIZE * BLEND_COMBINATIONS);
				}
			}
			else if (config.mUpscalerName == "hqx")
			{
				const int variant = clamp(config.mHQxVariant, 0, 2);
				lookupTexture = getLookupTexture(variant);
				if (nullptr != lookupTexture && renderHQxPasses(texture))
				{
					shader = (variant == 0) ? GxmDevice::Shader::UPSCALE_HQ2X : (variant == 1) ? GxmDevice::Shader::UPSCALE_HQ3X : GxmDevice::Shader::UPSCALE_HQ4X;
					mainTexture = &mPass0Target.mTexture;
					secondTexture = &texture;
				}
			}

			applyTarget();
			if (nullptr == mTarget && rect.x + mViewport.x <= 0 && rect.x + mViewport.x + rect.width >= GxmDevice::SCREEN_WIDTH && mScissorStack.empty() && mViewport == Recti(0, 0, GxmDevice::SCREEN_WIDTH, GxmDevice::SCREEN_HEIGHT))
			{
				// Clearing the whole screen would take surprisingly long, so draw only the black bars instead
				const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
				mDevice.skipDisplayClear();
				mDevice.setShader(GxmDevice::Shader::COLOR, BlendMode::OPAQUE);
				if (rect.y > 0)
					mDevice.drawRect(0.0f, 0.0f, (float)GxmDevice::SCREEN_WIDTH, (float)rect.y, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, black, NO_COLOR);
				if (rect.y + rect.height < GxmDevice::SCREEN_HEIGHT)
					mDevice.drawRect(0.0f, (float)(rect.y + rect.height), (float)GxmDevice::SCREEN_WIDTH, (float)GxmDevice::SCREEN_HEIGHT, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, black, NO_COLOR);
			}

			mDevice.setShader(shader, BlendMode::OPAQUE);
			mDevice.setTexture(0, *mainTexture, filterLinear);
			if (nullptr != secondTexture)
				mDevice.setTexture(1, *secondTexture);
			if (nullptr != lookupTexture)
				mDevice.setTexture(2, *lookupTexture, lookupLinear);
			mDevice.setUniforms(params);
			if (shader == GxmDevice::Shader::UPSCALE_XBRZ_PASS1)
			{
				static const float NEIGHBORS[8] = { 0, -1,  -1, 0,  1, 0,  0, 1 };
				drawFilterRect((float)(rect.x + mViewport.x), (float)(rect.y + mViewport.y), (float)rect.width, (float)rect.height, Vec2f(0.0f, 0.0f), Vec2f(1.0f, 1.0f), NEIGHBORS, Vec2f(params[2], params[3]));
			}
			else
			{
				drawQuad(rect, Vec2f(0.0f, 0.0f), Vec2f(1.0f, 1.0f), 0.0f, Color::WHITE, NO_COLOR);
			}
		}
	};
}


GxmDrawer::GxmDrawer() :
	mInternal(*new gxmdrawer::Internal())
{
}

GxmDrawer::~GxmDrawer()
{
	delete &mInternal;
}

bool GxmDrawer::wasSetupSuccessful()
{
	return GxmDevice::isActive();
}

void GxmDrawer::updateDrawer(float deltaSeconds)
{
	GxmResources::instance().update(deltaSeconds);
}

void GxmDrawer::createTexture(DrawerTexture& outTexture)
{
	outTexture.setImplementation(new GxmDrawerTexture(outTexture));
}

void GxmDrawer::refreshTexture(DrawerTexture& texture)
{
	createTexture(texture);
}

void GxmDrawer::performRendering(const DrawCollection& drawCollection)
{
	// The renderer could have changed the render target in the meantime
	mInternal.applyTarget();

	for (DrawCommand* drawCommand : drawCollection.getDrawCommands())
	{
		switch (drawCommand->getType())
		{
			case DrawCommand::Type::UNDEFINED:
			{
				RMX_ERROR("Got invalid draw command", );
				continue;
			}

			case DrawCommand::Type::SET_WINDOW_RENDER_TARGET:
			{
				mInternal.mTarget = nullptr;
				mInternal.mTargetTexture = nullptr;
				mInternal.mViewport = drawCommand->as<SetWindowRenderTargetDrawCommand>().mViewport;
				mInternal.applyTarget();
				break;
			}

			case DrawCommand::Type::SET_RENDER_TARGET:
			{
				SetRenderTargetDrawCommand& dc = drawCommand->as<SetRenderTargetDrawCommand>();
				mInternal.mTargetTexture = dc.mTexture->getImplementation<GxmDrawerTexture>();
				mInternal.mTargetTexture->setSharedTexture(nullptr);
				mInternal.mTargetUntouched = true;
				mInternal.mTarget = mInternal.mTargetTexture->accessRenderTarget();
				mInternal.mViewport = dc.mViewport;
				mInternal.applyTarget();
				break;
			}

			case DrawCommand::Type::RECT:
			{
				RectDrawCommand& dc = drawCommand->as<RectDrawCommand>();
				if (nullptr != dc.mTexture && mInternal.tryShareTexture(dc))
					break;
				mInternal.beforeDrawing();
				if (nullptr != dc.mTexture)
				{
					mInternal.drawTextured(dc.mRect, dc.mTexture->getImplementation<GxmDrawerTexture>()->getTexture(), dc.mColor, dc.mUV0, dc.mUV1);
				}
				else
				{
					mInternal.mDevice.setShader(GxmDevice::Shader::COLOR, mInternal.mBlendMode);
					mInternal.drawQuad(dc.mRect, Vec2f(0.0f, 0.0f), Vec2f(0.0f, 0.0f), 0.0f, dc.mColor, gxmdrawer::NO_COLOR);
				}
				break;
			}

			case DrawCommand::Type::UPSCALED_RECT:
			{
				mInternal.beforeDrawing();
				UpscaledRectDrawCommand& dc = drawCommand->as<UpscaledRectDrawCommand>();
				mInternal.drawUpscaled(dc.mRect, dc.mTexture->getImplementation<GxmDrawerTexture>()->getTexture());
				break;
			}

			case DrawCommand::Type::SPRITE:
			{
				mInternal.beforeDrawing();
				mInternal.drawSprite(drawCommand->as<SpriteDrawCommand>());
				break;
			}

			case DrawCommand::Type::SPRITE_RECT:
			{
				mInternal.beforeDrawing();
				SpriteRectDrawCommand& sc = drawCommand->as<SpriteRectDrawCommand>();
				const SpriteCollection::Item* item = SpriteCollection::instance().getSprite(sc.mSpriteKey);
				const GxmDevice::Texture* texture = (nullptr == item) ? nullptr : GxmResources::instance().getComponentSpriteTexture(*item);
				if (nullptr != texture)
				{
					mInternal.drawTextured(sc.mRect, *texture, sc.mTintColor, Vec2f(0.0f, 0.0f), Vec2f(1.0f, 1.0f), true);
				}
				break;
			}

			case DrawCommand::Type::MESH:
			{
				mInternal.beforeDrawing();
				mInternal.drawMesh(drawCommand->as<MeshDrawCommand>());
				break;
			}

			case DrawCommand::Type::MESH_VERTEX_COLOR:
			{
				mInternal.beforeDrawing();
				mInternal.drawMesh(drawCommand->as<MeshVertexColorDrawCommand>());
				break;
			}

			case DrawCommand::Type::SET_BLEND_MODE:
			{
				mInternal.mBlendMode = drawCommand->as<SetBlendModeDrawCommand>().mBlendMode;
				break;
			}

			case DrawCommand::Type::SET_SAMPLING_MODE:
			{
				mInternal.mSamplingMode = drawCommand->as<SetSamplingModeDrawCommand>().mSamplingMode;
				break;
			}

			case DrawCommand::Type::SET_WRAP_MODE:
			{
				mInternal.mWrapMode = drawCommand->as<SetWrapModeDrawCommand>().mWrapMode;
				break;
			}

			case DrawCommand::Type::PRINT_TEXT:
			{
				mInternal.beforeDrawing();
				PrintTextDrawCommand& dc = drawCommand->as<PrintTextDrawCommand>();
				mInternal.printText(*dc.mFont, dc.mText, dc.mRect, dc.mPrintOptions);
				break;
			}

			case DrawCommand::Type::PRINT_TEXT_W:
			{
				mInternal.beforeDrawing();
				PrintTextWDrawCommand& dc = drawCommand->as<PrintTextWDrawCommand>();
				mInternal.printText(*dc.mFont, dc.mText, dc.mRect, dc.mPrintOptions);
				break;
			}

			case DrawCommand::Type::PUSH_SCISSOR:
			{
				Recti scissorRect = drawCommand->as<PushScissorDrawCommand>().mRect;
				if (!mInternal.mScissorStack.empty())
					scissorRect.intersect(mInternal.mScissorStack.back());
				mInternal.mScissorStack.emplace_back(scissorRect);
				mInternal.applyClipping();
				break;
			}

			case DrawCommand::Type::POP_SCISSOR:
			{
				if (!mInternal.mScissorStack.empty())
					mInternal.mScissorStack.pop_back();
				mInternal.applyClipping();
				break;
			}
		}
	}
}

void GxmDrawer::presentScreen()
{
	mInternal.mTarget = nullptr;
	mInternal.mDevice.present();
}

#endif
