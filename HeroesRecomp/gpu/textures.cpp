#include <set>
#include <unordered_set>
#include <unordered_map>
#include <string>
#include <mutex>
#include <map>
#include <os/logger.h>
#include "video.h"
#include "swizzle.h"
#include <user/config.h>
#include <input/input.h>
#include <bc_diff.h>
#include <kernel/function.h>
#include "guest_convert.h"
#include "render_commands.h"
#include "vertexshader.h"
#include <heroes/load_profile.h>

// This page handle textures process, such as palette conversion (originally used on Xbox),
// copy to the gpu, the custom texs GUI made for Recomp etc.


struct TextureDescriptorAllocator;
extern bool foundTex;
extern std::unique_ptr<uint8_t[]> g_buttonBcDiff_GC;
extern std::unique_ptr<uint8_t[]> g_buttonBcDiff_PS2;
const uint32_t RwD3D8RasterExtOffsetAddr = 0x632898; // Heroes (Shadow 0x57DD20), xref 7/7

uint64_t NextGuestTextureGeneration();
//we need to copy the palette data so we can convert properly when copy texture in the GPU
static uint32_t* g_currentPaletteData;

// Heroes: palette data per raster (raster guest address -> palette entries guest address), recorded at palette lock.
// The host converts P8 textures to 32-bit colour at upload time, so it must use the texture's own palette.
// "Whatever palette was locked last" (Shadow's g_currentPaletteData) is wrong when the game writes the pixels before
// the palette, as Heroes does for its PNG fonts (dialog text was invisible).
// srcOverride: read the Xbox pixels from here instead of the texture's guest Data (defined further down).
void CopyTextureToGPU(GuestTexture* tex, const uint8_t* srcOverride = nullptr);
// Heroes: textures whose host lock buffer (mappedMemory) holds their current swizzled pixels, copied there from
// XGSwizzleRect's destination. For those, the guest Data is stale (the lock handed out the host buffer instead).
static std::mutex g_swizzledInMappedMutex;
static std::unordered_set<GuestTexture*> g_swizzledInMapped;
static bool Heroes_HasSwizzledCopy(GuestTexture* tex)
{
	std::lock_guard l(g_swizzledInMappedMutex);
	return g_swizzledInMapped.count(tex) != 0;
}
static std::mutex g_rasterPalettesMutex;
static std::unordered_map<uint32_t, uint32_t> g_rasterPalettes;

static uint32_t* Heroes_FindRasterPalette(uint8_t* base, uint32_t raster)
{
	std::lock_guard lock(g_rasterPalettesMutex);
	auto it = g_rasterPalettes.find(raster);
	return it != g_rasterPalettes.end() ? (uint32_t*)(base + it->second) : nullptr;
}

//rwD3D8RasterLockPalette(void** paletteOut, RwRaster* raster, flags)
// Heroes: arguments are read before the call (Shadow read the out pointer from ECX afterwards).
X86_FUNC_IMPL(__imp__sub_2B6FA0);
X86_OVERRIDE_FUNC(sub_2B6FA0)
{
	const uint32_t paletteOutPtr = X86_LOAD_U32(ctx.esp.u32 + 4);
	const uint32_t raster = X86_LOAD_U32(ctx.esp.u32 + 8);
	__imp__sub_2B6FA0(ctx, base);
	if (ctx.eax.u32 == 1)
	{
		const uint32_t paletteData = X86_LOAD_U32(paletteOutPtr);
		g_currentPaletteData = (uint32_t*)(base + paletteData);
		std::lock_guard lock(g_rasterPalettesMutex);
		g_rasterPalettes[raster] = paletteData;
	}
}

// rwD3D8RasterUnlockPalette(void*, RwRaster* raster) = Shadow sub_2DFA80 (exact match). Heroes addition: the palette is
// final now, so convert and upload the raster's P8 texture again with it.
// @address 0x2B7030
// @original sub_2B7030 (rwD3D8RasterUnlockPalette)
// @status equivalent (adds a GPU upload)
// @tested boot only
X86_FUNC_IMPL(__imp__sub_2B7030);
X86_OVERRIDE_FUNC(sub_2B7030)
{
	const uint32_t raster = X86_LOAD_U32(ctx.esp.u32 + 8);
	__imp__sub_2B7030(ctx, base);
	if (ctx.eax.u32 != 1 || raster == 0)
		return;

	uint32_t* palette = Heroes_FindRasterPalette(base, raster);
	const uint32_t texAddr = X86_LOAD_U32(raster + X86_LOAD_U32(RwD3D8RasterExtOffsetAddr));
	if (palette == nullptr || texAddr == 0)
		return;

	GuestTexture* tex = (GuestTexture*)(base + texAddr);
	const auto xboxFormat = GetXboxPixelContainerFormat((X_D3DFORMAT)tex->guestResource.Format);
	if (tex->texture != nullptr && XBFormatRequiresConversionToARGB(xboxFormat))
	{
		g_currentPaletteData = palette;
		CopyTextureToGPU(tex, Heroes_HasSwizzledCopy(tex) ? (const uint8_t*)tex->mappedMemory : nullptr);
	}
}


unsigned int GetPixelContainerMipMapLevels(X_D3DPixelContainer* pPixelContainer)
{
	if (pPixelContainer->Size == 0)
		return (pPixelContainer->Format & X_D3DFORMAT_MIPMAP_MASK) >> X_D3DFORMAT_MIPMAP_SHIFT;

	return 1;
}



static bool LoadTexture(GuestTexture& texture, const uint8_t* data, size_t dataSize, RenderComponentMapping componentMapping, bool forceCubeMap = false)
{
	ddspp::Descriptor ddsDesc;
	if (ddspp::decode_header((unsigned char*)(data), ddsDesc) != ddspp::Error)
	{
		forceCubeMap &= (ddsDesc.type == ddspp::Texture2D) && (ddsDesc.arraySize == 1);
		uint32_t arraySize = ddsDesc.type == ddspp::TextureType::Cubemap ? (ddsDesc.arraySize * 6) : ddsDesc.arraySize;

		RenderTextureDesc desc;
		desc.dimension = ConvertTextureDimension(ddsDesc.type);
		desc.width = ddsDesc.width;
		desc.height = ddsDesc.height;
		desc.depth = ddsDesc.depth;
		desc.mipLevels = ddsDesc.numMips;
		desc.arraySize = arraySize;
		desc.format = ConvertDXGIFormat(ddsDesc.format);
		desc.flags = ddsDesc.type == ddspp::TextureType::Cubemap ? RenderTextureFlag::CUBE : RenderTextureFlag::NONE;

		if (forceCubeMap)
		{
			desc.arraySize = 6;
			desc.flags = RenderTextureFlag::CUBE;
		}

		texture.textureHolder = PlumeCreateTextureWrapper(desc);
		texture.texture = texture.textureHolder.get();
		texture.textureGeneration = NextGuestTextureGeneration();
		texture.layout = RenderTextureLayout::COPY_DEST;

		RenderTextureViewDesc viewDesc;
		viewDesc.format = desc.format;
		viewDesc.dimension = ConvertTextureViewDimension(ddsDesc.type);
		viewDesc.mipLevels = ddsDesc.numMips;
		viewDesc.componentMapping = componentMapping;

		if (forceCubeMap)
			viewDesc.dimension = RenderTextureViewDimension::TEXTURE_CUBE;

		texture.textureView = texture.texture->createTextureView(viewDesc);
		texture.descriptorIndex = AllocateTextureDescriptor();
		PlumeSetTextureWrapper(texture.descriptorIndex, texture.texture, RenderTextureLayout::SHADER_READ, texture.textureView.get());

		texture.width = ddsDesc.width;
		texture.height = ddsDesc.height;
		texture.viewDimension = viewDesc.dimension;

		struct Slice
		{
			uint32_t width;
			uint32_t height;
			uint32_t depth;
			uint32_t srcOffset;
			uint32_t dstOffset;
			uint32_t srcRowPitch;
			uint32_t dstRowPitch;
			uint32_t rowCount;
		};

		std::vector<Slice> slices;
		uint32_t curSrcOffset = 0;
		uint32_t curDstOffset = 0;

		for (uint32_t arraySlice = 0; arraySlice < arraySize; arraySlice++)
		{
			for (uint32_t mipSlice = 0; mipSlice < ddsDesc.numMips; mipSlice++)
			{
				auto& slice = slices.emplace_back();

				slice.width = std::max(1u, ddsDesc.width >> mipSlice);
				slice.height = std::max(1u, ddsDesc.height >> mipSlice);
				slice.depth = std::max(1u, ddsDesc.depth >> mipSlice);
				slice.srcOffset = curSrcOffset;
				slice.dstOffset = curDstOffset;
				uint32_t rowPitch = ((slice.width + ddsDesc.blockWidth - 1) / ddsDesc.blockWidth) * ddsDesc.bitsPerPixelOrBlock;
				slice.srcRowPitch = (rowPitch + 7) / 8;
				slice.dstRowPitch = (slice.srcRowPitch + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
				slice.rowCount = (slice.height + ddsDesc.blockHeight - 1) / ddsDesc.blockHeight;

				curSrcOffset += slice.srcRowPitch * slice.rowCount * slice.depth;
				curDstOffset += (slice.dstRowPitch * slice.rowCount * slice.depth + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);
			}
		}

		auto uploadBuffer = PlumeCreateBufferWrapper(curDstOffset);
		uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

		for (auto& slice : slices)
		{
			const uint8_t* srcData = data + ddsDesc.headerSize + slice.srcOffset;
			uint8_t* dstData = mappedMemory + slice.dstOffset;

			if (slice.srcRowPitch == slice.dstRowPitch)
			{
				memcpy(dstData, srcData, slice.srcRowPitch * slice.rowCount * slice.depth);
			}
			else
			{
				for (size_t i = 0; i < slice.rowCount * slice.depth; i++)
				{
					memcpy(dstData, srcData, slice.srcRowPitch);
					srcData += slice.srcRowPitch;
					dstData += slice.dstRowPitch;
				}
			}
		}

		uploadBuffer->unmap();

		ExecuteCopyCommandList([&](RenderCommandList* commandList)
			{
				commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture.texture, RenderTextureLayout::COPY_DEST));

				auto copyTextureRegion = [&](Slice& slice, uint32_t subresourceIndex)
					{
						commandList->copyTextureRegion(
							RenderTextureCopyLocation::Subresource(texture.texture, subresourceIndex % ddsDesc.numMips, subresourceIndex / ddsDesc.numMips),
							RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), desc.format, slice.width, slice.height, slice.depth, (slice.dstRowPitch * 8) / ddsDesc.bitsPerPixelOrBlock * ddsDesc.blockWidth, slice.dstOffset));
					};

				for (size_t i = 0; i < slices.size(); i++)
					copyTextureRegion(slices[i], i);

				// Duplicate the first face across the remaining 6 faces.
				if (forceCubeMap)
				{
					for (size_t i = 1; i < 6; i++)
					{
						for (size_t j = 0; j < slices.size(); j++)
							copyTextureRegion(slices[j], (slices.size() * i) + j);
					}
				}
			});

		return true;
	}

	int width, height;
	void* stbImage = stbi_load_from_memory(data, dataSize, &width, &height, nullptr, 4);

	if (stbImage != nullptr)
	{
		texture.width = width;
		texture.height = height;
		texture.textureHolder = PlumeCreateTextureWrapper(RenderTextureDesc::Texture2D(width, height, 1, RenderFormat::R8G8B8A8_UNORM));
		texture.texture = texture.textureHolder.get();
		texture.textureGeneration = NextGuestTextureGeneration();
		texture.viewDimension = RenderTextureViewDimension::TEXTURE_2D;
		texture.layout = RenderTextureLayout::COPY_DEST;

		texture.descriptorIndex = AllocateTextureDescriptor();
		PlumeSetTextureWrapper(texture.descriptorIndex, texture.texture, RenderTextureLayout::SHADER_READ, nullptr);

		uint32_t rowPitch = (width * 4 + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
		uint32_t slicePitch = rowPitch * height;

		auto uploadBuffer = PlumeCreateBufferWrapper(slicePitch);
		uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

		if (rowPitch == (width * 4))
		{
			memcpy(mappedMemory, stbImage, slicePitch);
		}
		else
		{
			auto data = reinterpret_cast<const uint8_t*>(stbImage);

			for (size_t i = 0; i < height; i++)
			{
				memcpy(mappedMemory, data, width * 4);
				data += width * 4;
				mappedMemory += rowPitch;
			}
		}

		uploadBuffer->unmap();

		stbi_image_free(stbImage);


		ExecuteCopyCommandList([&](RenderCommandList* commandList)
			{
				commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture.texture, RenderTextureLayout::COPY_DEST));

				commandList->copyTextureRegion(
					RenderTextureCopyLocation::Subresource(texture.texture, 0),
					RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), RenderFormat::R8G8B8A8_UNORM, width, height, 1, rowPitch / 4, 0));
			});

		return true;
	}

	return false;
}


std::unique_ptr<GuestTexture> LoadCustomTexture(const uint8_t* data, size_t dataSize, RenderComponentMapping componentMapping)
{
	GuestTexture texture(ResourceType::Texture);

	if (LoadTexture(texture, data, dataSize, componentMapping))
		return std::make_unique<GuestTexture>(std::move(texture));

	return nullptr;
}



static bool DiffPatchControllerGUITexture(GuestTexture* texture, uint8_t* data, uint32_t dataSize, XXH64_hash_t hash)
{
	const bool isAuto = Config::ControllerIcons.Value == EControllerIcons::Auto;
	bool isXbox = Config::ControllerIcons.Value == EControllerIcons::Xbox || isAuto && input::g_inputDeviceController == input::EInputDevice::Xbox;
	bool isUnknown = isAuto && input::g_inputDeviceController == input::EInputDevice::Unknown;

	if (isXbox || isUnknown)
		return false;


	const bool isGC = Config::ControllerIcons.Value == EControllerIcons::Gamecube;
	auto ptr = g_buttonBcDiff_GC.get();
	if (Config::ControllerIcons == EControllerIcons::PlayStation2 || isAuto && input::g_inputDeviceController == input::EInputDevice::PlayStation)
	{
		ptr = g_buttonBcDiff_PS2.get();
	}

	auto header = reinterpret_cast<BlockCompressionDiffPatchHeader*>(ptr);
	auto entries = reinterpret_cast<BlockCompressionDiffEntry*>(ptr + header->entriesOffset);
	auto end = entries + header->entryCount;

	auto findResult = std::lower_bound(entries, end, hash, [](BlockCompressionDiffEntry& lhs, XXH64_hash_t rhs)
		{
			return lhs.hash < rhs;
		});

	if (findResult != end && findResult->hash == hash)
	{
		assert(findResult->dataSize <= dataSize);
		memcpy(data, ptr + findResult->dataOffset, findResult->dataSize);

		GuestTexture patchedTexture(ResourceType::Texture);
		if (LoadTexture(patchedTexture, data, dataSize, {}))
			texture->patchedTexture = std::make_unique<GuestTexture>(std::move(patchedTexture));

		return true;
	}

	return false;

}

void CopyTextureToGPU(GuestTexture* tex, const uint8_t* srcOverride)
{
	LoadProfile::ScopeTimer loadTimer(LoadProfile::texNs); // Heroes: load profiler
	LoadProfile::texUploads++;
	auto base = g_memory.base;
	auto format = GetXboxPixelContainerFormat((X_D3DFORMAT)tex->guestResource.Format);
	bool isSwizzled = FormatIsSwizzled(format);
	bool bCompressed = XBFormatIsCompressed(format);
	bool bCubemap = tex->guestResource.Format & X_D3DFORMAT_CUBEMAP;
	bool bConvertARGB = XBFormatRequiresConversionToARGB(format); // convert to RGBA if needed

	struct Slice
	{
		uint32_t width;
		uint32_t height;
		uint32_t depth;
		uint32_t srcOffset; // offset in xbox memory (relative to VirtualAddr + header)
		uint32_t dstOffset;  // offset in upload buffer
		uint32_t srcRowPitch; // as stored on Xbox (bytes or block-row bytes)
		uint32_t dstRowPitch; // aligned row pitch used in upload buffer
		uint32_t rowCount;   // number of rows (or block rows for compressed)
	};

	std::vector<Slice> slices;
	uint32_t curSrcOffset = 0;
	uint32_t curDstOffset = 0;
	uint32_t baseW = tex->width;
	uint32_t baseH = tex->height;
	uint32_t baseD = tex->depth == 0 ? 1 : tex->depth;

	UINT dwMipMapLevels = GetPixelContainerMipMapLevels((X_D3DPixelContainer*)&tex->guestResource);

	D3DCUBEMAP_FACES last_face = (bCubemap) ? D3DCUBEMAP_FACE_NEGATIVE_Z : D3DCUBEMAP_FACE_POSITIVE_X;

	// Block size only applies to compressed DXT formats
	// DXT1 block size is 8 bytes
	// Other Xbox DXT formats are 16 bytes
	DWORD blockSize = 0;

	if (bCompressed)
	{
		blockSize = format == X_D3DFMT_DXT1 ? 8 : 16;
	}

	for (int32_t face = D3DCUBEMAP_FACE_POSITIVE_X; face <= last_face; face++)
	{
		for (uint32_t mipmap_level = 0; mipmap_level < dwMipMapLevels; mipmap_level++)
		{
			auto& slice = slices.emplace_back();

			//ensures that we never go below 1 when computing sizes for each level.
			slice.width = std::max(1u, baseW >> mipmap_level);
			slice.height = std::max(1u, baseH >> mipmap_level);
			slice.depth = std::max(1u, baseD >> mipmap_level);


			// compute srcRowPitch (Xbox layout)
			if (bCompressed)
			{
				// rowPitch in bytes for block columns (each block covers 4 pixels horizontally)
				uint32_t blockCols = (slice.width + 3) / 4;
				slice.srcRowPitch = blockCols * blockSize;
				slice.rowCount = (slice.height + 3) / 4;
			}
			else
			{
				uint32_t bpp = XBFormatBitsPerPixel(format);
				uint32_t srcBytesPerRow = (slice.width * bpp) / 8;
				// Xbox often aligns rows to X_D3DTEXTURE_PITCH_ALIGNMENT (64) in "Size" path,
				// here we put the tight row (will be copied into a dst aligned pitch later)
				slice.srcRowPitch = srcBytesPerRow;
				slice.rowCount = slice.height;
			}

			uint32_t mip2dSize = slice.srcRowPitch * slice.rowCount;
			uint32_t mipSlicePitch = mip2dSize * slice.depth;

			slice.srcOffset = curSrcOffset;

			// destination: align each slice placement to PLACEMENT_ALIGN
			uint32_t dstBpp = bConvertARGB ? 32 : XBFormatBitsPerPixel(format); // 32 bits if converting to ARGB
			uint32_t rawDstRowPitch = (slice.width * dstBpp) / 8;

			if (bCompressed)
			{
				uint32_t blockCols = (slice.width + 3) / 4;
				rawDstRowPitch = blockCols * blockSize;
			}

			slice.dstRowPitch = (rawDstRowPitch + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
			slice.dstOffset = curDstOffset;

			uint32_t alignedSliceSize = (slice.dstRowPitch * slice.rowCount * slice.depth + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);

			curSrcOffset += mipSlicePitch;
			curDstOffset += alignedSliceSize;
		}
	}

	// allocate upload buffer with curDstOffset
	auto uploadBuffer = PlumeCreateBufferWrapper(curDstOffset);
	uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

	// For each slice: copy/unswizzle/convert into mapped + dstOffset

	XXH64_hash_t hash;


	for (auto& slice : slices)
	{
		unsigned long VirtualAddr = (unsigned long)GetDataFromXboxResource((X_D3DResource*)(&tex->guestResource));
		uint8_t* srcData = srcOverride ? const_cast<uint8_t*>(srcOverride) + slice.srcOffset
			: reinterpret_cast<uint8_t*>(base + VirtualAddr + slice.srcOffset);
		uint8_t* dstData = mappedMemory + slice.dstOffset;

		// shadow tex don't have mipmap so it should be safe to do this here
		hash = XXH3_64bits(srcData, slice.srcRowPitch * slice.rowCount * slice.depth);

		if (DiffPatchControllerGUITexture(tex, mappedMemory, curDstOffset, hash))
		{
			break;
		}

		if (bConvertARGB)
		{
			ConvertD3DTextureToARGBBuffer(format, (uint8_t*)srcData, slice.width, slice.height, slice.srcRowPitch, slice.srcRowPitch * slice.rowCount,
				dstData, slice.dstRowPitch, slice.dstRowPitch * slice.rowCount, slice.depth, (void*)g_currentPaletteData);
		}
		else if (isSwizzled)
		{
			uint32_t dstSlicePitch = slice.dstRowPitch * slice.rowCount * slice.depth;
			uint32_t srcBpp = bCompressed ? (blockSize) : (XBFormatBitsPerPixel(format) / 8);

			UnswizzleBox(
				(PVOID)srcData, slice.width, slice.height, slice.depth,
				srcBpp,
				dstData, slice.dstRowPitch, dstSlicePitch);
		}
		else if (bCompressed)
		{
			// Heroes fix (chrome-looking characters on Story select, garbled loading-screen panels, 2026-12-01):
			// the upload buffer's rows are padded to PITCH_ALIGNMENT (256 bytes), so a single memcpy is only right when
			// a block row is already a multiple of that. A 64-wide DXT1 row is 128 bytes: the GPU read every row twice
			// as far apart (image squashed, then data past the texture). Copy block row by block row, like the
			// uncompressed path below. Frame trace: guest copy (T<id>.guest) fine, GPU copy (T<id>.dds) squashed.
			if (slice.srcRowPitch == slice.dstRowPitch)
			{
				memcpy(dstData, srcData, slice.srcRowPitch * slice.rowCount * slice.depth);
			}
			else
			{
				for (size_t i = 0; i < slice.rowCount * slice.depth; i++)
				{
					memcpy(dstData, srcData, slice.srcRowPitch);
					srcData += slice.srcRowPitch;
					dstData += slice.dstRowPitch;
				}
			}
		}
		else
		{
			if (slice.srcRowPitch == slice.dstRowPitch)
			{
				memcpy(dstData, srcData, slice.srcRowPitch * slice.rowCount * slice.depth);
			}
			else
			{
				for (size_t i = 0; i < slice.rowCount * slice.depth; i++)
				{
					memcpy(dstData, srcData, slice.srcRowPitch);
					srcData += slice.srcRowPitch;
					dstData += slice.dstRowPitch;
				}
			}
		}
	}

	//finish
	uploadBuffer->unmap();

	ExecuteCopyCommandList([&](RenderCommandList* commandList)
		{
			commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(tex->texture, RenderTextureLayout::COPY_DEST));

			auto copyTextureRegion = [&](Slice& slice, uint32_t subresourceIndex)
				{
					uint32_t mipIndex = subresourceIndex % dwMipMapLevels;
					uint32_t arrayIndex = subresourceIndex / dwMipMapLevels;
					// Plume wants the row width in pixels, a compressed block covers 4 of them.
					uint32_t uploadRowPitchInTexels = slice.dstRowPitch / RenderFormatSize(tex->format) * RenderFormatBlockWidth(tex->format);

					commandList->copyTextureRegion(
						RenderTextureCopyLocation::Subresource(tex->texture, mipIndex, arrayIndex),
						RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), tex->format, slice.width, slice.height, slice.depth, uploadRowPitchInTexels, slice.dstOffset));
				};

			for (size_t i = 0; i < slices.size(); i++)
				copyTextureRegion(slices[i], i);

			// Duplicate the first face across the remaining 6 faces. (todo check if this is accurate)
			if (bCubemap)
			{
				for (size_t i = 1; i < 6; i++)
				{
					for (size_t j = 0; j < slices.size(); j++)
						copyTextureRegion(slices[j], (slices.size() * i) + j);
				}
			}
		});
}

// rwD3D8NativeTextureRead(stream, RwTexture** texture): after RenderWare reads a texture from a TXD, convert and
// upload its pixels (unswizzle, palette conversion, D3D12 alignment).
// Heroes sub_2B8920 = Shadow sub_2ED0D0 (same body, older RW version range; cdecl, plain ret).
// Shadow reads the RwTexture** from ECX after the call; here it is taken from the stack argument before the call,
// so it doesn't depend on what the compiled code leaves in ECX.
// @address 0x2B8920
// @original sub_2B8920 (Shadow sub_2ED0D0)
// @status equivalent (adds the GPU upload)
// @tested boot only
X86_FUNC_IMPL(__imp__sub_2B8920);
X86_OVERRIDE_FUNC(sub_2B8920)
{
	const uint32_t texturePtrAddr = X86_LOAD_U32(ctx.esp.u32 + 8); // RwTexture**

	__imp__sub_2B8920(ctx, base);

	if (ctx.eax.u32 == 1) // the texture was created
	{
		const uint32_t textureAddr = X86_LOAD_U32(texturePtrAddr);
		RwTexture* rwTex = (RwTexture*)(base + textureAddr);
		const uint32_t parentRaster = X86_LOAD_U32(rwTex->raster); // RwRaster.parent

		// RenderWare keeps the D3D texture in the raster plugin extension, not in the raster itself
		const uint32_t rasterExtAddr = parentRaster + X86_LOAD_U32(RwD3D8RasterExtOffsetAddr);
		GuestTexture* tex = (GuestTexture*)(base + X86_LOAD_U32(rasterExtAddr));

		CopyTextureToGPU(tex);
		foundTex = false;
	}
}

static void UnlockTextureRect(GuestTexture* texture)
{
	if (texture->isRenderTarget == true)
	{
		return;
	}

	RenderCommand cmd;
	cmd.type = RenderCommandType::UnlockTextureRect;
	cmd.unlockTextureRect.texture = texture;
	// Heroes fix (movie tearing about 1/4 down the screen): the render thread uploads this a frame or more later,
	// while the movie decoder is already writing the next frame into the same lock buffer, so the upload mixed two
	// frames. Copy the pixels now, when the game says they are finished; the render thread uploads the copy.
	cmd.unlockTextureRect.snapshot = nullptr;
	if (texture->mappedMemory != nullptr && texture->sizeOfTextureRect != 0)
	{
		cmd.unlockTextureRect.snapshot = (uint8_t*)malloc(texture->sizeOfTextureRect);
		if (cmd.unlockTextureRect.snapshot != nullptr)
			memcpy(cmd.unlockTextureRect.snapshot, texture->mappedMemory, texture->sizeOfTextureRect);
	}

	g_frameReadsGuestMemory = true;
	SendRenderCommand(cmd);
}


GuestTexture* g_currentTextureRect = nullptr;
static thread_local bool g_uploadedDuringUnlock = false; // set when XGSwizzleRect already uploaded inside this RasterUnlock
// rwD3D8RasterUnlock
// Heroes: sub_2B6E20 = Shadow sub_2DF870 (same decompiled bodies, Ghidra 2026-11-29)
X86_FUNC_IMPL(__imp__sub_2B6E20);
X86_OVERRIDE_FUNC(sub_2B6E20)
{
	// Texture data aren't stored in the raster, instead they store the image in another raster using the extension offset to reach it
	auto rasterAddr = X86_LOAD_U32(ctx.esp.u32 + 8); // get raster param addr 
	auto RasterExtOffsetAddr = (uint32_t)(X86_LOAD_U32(rasterAddr) + X86_LOAD_U32(RwD3D8RasterExtOffsetAddr));
	auto TexAddr = X86_LOAD_U32(RasterExtOffsetAddr);
	g_currentTextureRect = (GuestTexture*)(base + TexAddr);
	g_uploadedDuringUnlock = false;
	if (uint32_t* palette = Heroes_FindRasterPalette(base, rasterAddr)) // Heroes: this raster's own palette, if it has one
		g_currentPaletteData = palette;
	__imp__sub_2B6E20(ctx, base);

	// Heroes fix (black intro movie): Sofdec writes each frame into a locked 720x480 LINEAR texture. Only swizzled
	// textures go through XGSwizzleRect (which uploads); a linear one has nothing to swizzle, so the host never saw the
	// new frame. Upload linear, uncompressed textures here, after the game has written them.
	GuestTexture* tex = g_currentTextureRect;
	if (tex && !g_uploadedDuringUnlock && tex->mappedMemory != nullptr && tex->texture != nullptr)
	{
		const auto xboxFormat = GetXboxPixelContainerFormat((X_D3DFORMAT)tex->guestResource.Format);
		if (!FormatIsSwizzled(xboxFormat) && !XBFormatIsCompressed(xboxFormat))
		{
			UnlockTextureRect(tex);
		}
	}
}

// XGSwizzleRect - This is the final step where texture are ready for Xbox to use, we can upload safely here. (Used during FMV.)
// Heroes: sub_35E848 = Shadow sub_40B363 (same decompiled bodies, Ghidra 2026-11-29)
X86_FUNC_IMPL(__imp__sub_35E848);
X86_OVERRIDE_FUNC(sub_35E848)
{
	auto textureData = GetHostParameter(ctx, 4, CallConvention::Stdcall, ParameterType::Pointer);
	auto bytesPerPixel = GetHostParameter(ctx, 8, CallConvention::Stdcall, ParameterType::Integer);

	__imp__sub_35E848(ctx, base);

	if (g_currentTextureRect)
	{
		auto tex = g_currentTextureRect;
		g_uploadedDuringUnlock = true;

		// Heroes fix (crash 16): the dynamic path below is Shadow's FMV path. It copies the swizzled pixels as-is, so
		// it only works when the Xbox format and the host format have the same bytes per pixel. Heroes also swizzles
		// palettized (P8) and other converted formats through here; uploading those raw sent the GPU a copy 4x larger
		// than its data (device lost). Those go through CopyTextureToGPU, which does the palette/format conversion.
		// Its source must be XGSwizzleRect's destination (textureData), not the texture's guest Data: the lock handed
		// out the host buffer, so the guest Data is stale (invisible dialog text: the font was converted from garbage).
		// The swizzled pixels are kept in mappedMemory so a later palette unlock can convert them again.
		const auto xboxFormat = GetXboxPixelContainerFormat((X_D3DFORMAT)tex->guestResource.Format);
		if (XBFormatRequiresConversionToARGB(xboxFormat) ||
			(!XBFormatIsCompressed(xboxFormat) && XBFormatBitsPerPixel(xboxFormat) / 8 != RenderFormatSize(tex->format)))
		{
			const uint32_t swizzledSize = tex->g_width * tex->g_height * bytesPerPixel;
			if (tex->mappedMemory != nullptr && swizzledSize <= tex->sizeOfTextureRect)
			{
				memcpy(tex->mappedMemory, (void*)textureData, swizzledSize);
				{
					std::lock_guard l(g_swizzledInMappedMutex);
					g_swizzledInMapped.insert(tex);
				}
				CopyTextureToGPU(tex, (const uint8_t*)tex->mappedMemory);
			}
			else
			{
				CopyTextureToGPU(tex, (const uint8_t*)textureData);
			}
			return;
		}

		uint32_t size = tex->width * tex->height * bytesPerPixel;

		if (size > tex->sizeOfTextureRect) // this should never pass, but just in case.
			size = tex->sizeOfTextureRect;

		memcpy(tex->mappedMemory, (void*)textureData, size);
		UnlockTextureRect(g_currentTextureRect);
	}
}


// Always use guest size, a smaller host size overflow the buffer and corrupt memory.
static uint32_t ComputeTexturePitch(GuestTexture* texture)
{
	// Heroes fix: use the larger of the host and the Xbox bytes per pixel. The game writes rows in its own (Xbox)
	// format; if the host format is smaller (crash 19: a 720x480 LIN_A8R8G8B8 movie texture created as R8_UNORM),
	// a host-sized buffer is overrun every frame and the physical heap gets corrupted.
	const auto xboxFormat = GetXboxPixelContainerFormat(texture->guestResource.Format);
	const uint32_t hostBytes = RenderFormatSize(texture->format);
	const uint32_t xboxBytes = (XBFormatBitsPerPixel(xboxFormat) + 7) / 8;

	// Heroes fix (streaked attract movie): for LINEAR textures return the pitch a real Xbox returns, width * bpp
	// rounded up to 64 bytes (D3D's linear texture pitch alignment). Sofdec writes the attract movie with
	// 720 * 4 = 2880-byte rows regardless of the pitch it is given; the host's 256-byte alignment (3072) made every
	// row land in the wrong place. The upload reads with this pitch and repacks rows for the GPU.
	if (FormatIsLinear(xboxFormat))
		return (texture->g_width * std::max(hostBytes, xboxBytes) + 63) & ~63u;

	return (texture->g_width * std::max(hostBytes, xboxBytes) + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
}

static void LockTextureRect(GuestTexture* texture, int32_t level, GuestLockedRect* lockedRect, RECT* pRect, uint32_t flags)
{
	uint32_t pitch = ComputeTexturePitch(texture);
	uint32_t slicePitch = pitch * texture->g_height;

	if (texture->mappedMemory == nullptr)
	{
		texture->mappedMemory = g_userHeap.AllocPhysical(slicePitch, 0x10);
	}

	texture->sizeOfTextureRect = slicePitch;

	// Heroes fix (garbled subtitles, MISSION text, hint text and HUD icons, 2026-12-01): for SWIZZLED textures report
	// the pitch a real Xbox reports, width * Xbox bytes per pixel. RenderWare keeps the lock pitch as the raster's
	// stride, the game draws text into RenderWare's linear copy with that stride, and RenderWare's unlock swizzles the
	// copy back with XGSwizzleRect(Pitch = 0), i.e. tight Xbox rows. For an 8-bit P8 texture (host copy 32-bit) the
	// old pitch was 4x too large, so rows were written 1024 bytes apart and read 256 apart (frame trace 1, T2).
	// The buffer stays allocated with the larger pitch above, so nothing can overrun it.
	const auto xboxFormat = GetXboxPixelContainerFormat(texture->guestResource.Format);
	if (FormatIsSwizzled(xboxFormat) && !XBFormatIsCompressed(xboxFormat))
		pitch = texture->g_width * ((XBFormatBitsPerPixel(xboxFormat) + 7) / 8);

	lockedRect->pitch = pitch;
	lockedRect->bits = g_memory.MapVirtual(texture->mappedMemory);
}

static GuestTexture* CreateTexture_(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t usage, X_D3DFORMAT format, X_D3DRESOURCETYPE type)
{
	return CreateTexture(width, height, depth, levels, usage, format, type);
}


// rwD3D8 raster texture creation: replace the texture RenderWare builds with a host GuestTexture, like Shadow's
// sub_2DFE20. The other texture hooks (RasterUnlock 0x2B6E20, XGSwizzleRect 0x35E848, NativeTextureRead 0x2B8920)
// treat the raster's texture as a GuestTexture, so without this one they wrote pixel data through garbage pointers
// (crash 14: host heap corruption + upload of a texture with no GPU resource).
// Heroes differs from Shadow in registers (Ghidra 2026-11-30, same body otherwise):
//   Shadow sub_2DFE20: ecx = RwRaster*, eax = struct with mip count at +0x13, D3D format = stack arg, ret 4
//   Heroes sub_2B7430: edx = RwRaster*, ecx = struct with mip count at +0x13, D3D format = eax, plain ret
// @address 0x2B7430
// @original sub_2B7430 (Shadow sub_2DFE20)
// @status equivalent (host texture instead of the guest one)
// @tested boot only
X86_FUNC_IMPL(__imp__sub_2B7430);
X86_OVERRIDE_FUNC(sub_2B7430)
{
	RwRaster* info = (RwRaster*)g_memory.Translate(ctx.edx.u32);
	uint8_t level = X86_LOAD_U8(ctx.ecx.u32 + 0x13);
	const uint32_t usage = (info->cType & 0xFF) == rwRASTERTYPECAMERATEXTURE ? 1 : 0;
	X_D3DFORMAT format = (X_D3DFORMAT)ctx.eax.u32;

	__imp__sub_2B7430(ctx, base);

	if (ctx.eax.u32 != 0)
	{
		XD3DResource* texture = (XD3DResource*)(g_memory.Translate(ctx.eax.u32));
		X_D3DRESOURCETYPE textureType = GetXboxTextureType((X_D3DResource*)texture);


		auto newTex = CreateTexture(info->width, info->height, 1, level, usage, format, textureType);

		newTex->guestResource.Common = texture->Common;
		newTex->guestResource.Data = texture->Data;
		newTex->guestResource.Format = texture->Format;
		newTex->guestResource.Lock = texture->Lock;
		newTex->guestResource.Size = texture->Size;

		// Unlike Shadow, don't free the original header: in Heroes it is an entry inside a RenderWare freelist block
		// (allocated through [0x6338E4]), not a heap block of its own, so g_userHeap.Free would corrupt the heap.
		// It stays allocated (20 bytes per texture).
		ctx.eax.u32 = g_memory.MapVirtual(newTex);
	}
}


extern GuestTexture* g_texturesPSDef[4];
void SetTexture(uint32_t stage, GuestTexture* texture)
{
	if (texture && texture->patchedTexture != nullptr)
		texture = texture->patchedTexture.get();

	RenderCommand cmd;
	cmd.type = RenderCommandType::SetTexture;
	cmd.setTexture.index = stage;
	cmd.setTexture.texture = texture;
	cmd.setTexture.isFixed = g_Xbox_VertexShaderMode == VertexShaderMode::FixedFunction;
	g_texturesPSDef[stage] = texture;
	g_pendingRenderCommands.enqueue() = cmd;
}

GUEST_FUNCTION_HOOK_STDCALL(sub_32BF60, SetTexture);
// Heroes: sub_338930 = Shadow sub_3DD710, sub_338A30 = Shadow sub_3DD810 (same decompiled bodies, Ghidra 2026-11-29)
GUEST_FUNCTION_HOOK_STDCALL(sub_338930, CreateTexture_); //not used for 2D stuff at least.
GUEST_FUNCTION_HOOK_STDCALL(sub_338A30, LockTextureRect); //todo cube version?
