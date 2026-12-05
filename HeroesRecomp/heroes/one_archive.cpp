// Heroes .one archives and PRS compression (2026-12-05, Phase 3: mods replacing single files inside archives).
//
// Layout (checked against all 721 .one files on the disc, 12,492 entries):
//   +0x00  u32 0, u32 file size - 12, u32 RenderWare version (e.g. 0x1400FFFF)
//   +0x0C  name-table chunk: u32 1, u32 size (always 0x4000), u32 version, then 64-byte names (slots 0 and 1 empty)
//   then each entry: u32 name index, u32 size, u32 version, then `size` bytes of PRS data (size is a multiple of 4).
// The game reads an entry as a RenderWare memory stream: RwStreamFindChunk with the name index as the chunk type
// (sub_52870), then unpacks it with sub_37D60 into a fixed-size buffer its caller allocated. Nothing in the
// archive records the unpacked size.
//
// C++ notes:
//  - std::span<const uint8_t> is a read-only view of bytes owned by someone else (like a JS Uint8Array view):
//    no copy, just a pointer and a length.
//  - memcpy into a uint32_t reads 4 bytes as a little-endian number; it's the safe way to read unaligned data.

#include "one_archive.h"

#include <algorithm>
#include <cstring>

namespace HeroesOne
{
	static uint32_t ReadU32(std::span<const uint8_t> data, size_t pos)
	{
		uint32_t value;
		memcpy(&value, data.data() + pos, 4);
		return value;
	}

	static void AppendU32(std::vector<uint8_t>& out, uint32_t value)
	{
		uint8_t bytes[4];
		memcpy(bytes, &value, 4);
		out.insert(out.end(), bytes, bytes + 4);
	}

	constexpr size_t kNameSize = 64;

	bool Parse(std::span<const uint8_t> data, Archive& out, std::string& error)
	{
		if (data.size() < 24 || ReadU32(data, 0) != 0 || ReadU32(data, 12) != 1)
		{
			error = "not a Heroes .one archive";
			return false;
		}

		const size_t end = std::min<size_t>(data.size(), 12 + size_t(ReadU32(data, 4)));
		const size_t nameTableSize = ReadU32(data, 16);
		if (24 + nameTableSize > end)
		{
			error = "name table goes past the end of the file";
			return false;
		}

		out.version = ReadU32(data, 8);
		out.nameChunk.assign(data.begin() + 12, data.begin() + 24 + nameTableSize);
		out.entries.clear();

		const size_t nameCount = nameTableSize / kNameSize;
		size_t pos = 24 + nameTableSize;
		while (pos + 12 <= end)
		{
			Entry entry;
			entry.nameIndex = ReadU32(data, pos);
			const size_t size = ReadU32(data, pos + 4);
			entry.version = ReadU32(data, pos + 8);

			if (entry.nameIndex >= nameCount || pos + 12 + size > end)
			{
				error = "broken entry header";
				return false;
			}

			const char* name = reinterpret_cast<const char*>(data.data() + 24 + entry.nameIndex * kNameSize);
			entry.name.assign(name, strnlen(name, kNameSize));
			entry.packed.assign(data.begin() + pos + 12, data.begin() + pos + 12 + size);
			out.entries.push_back(std::move(entry));
			pos += 12 + size;
		}

		return true;
	}

	std::vector<uint8_t> Write(const Archive& archive)
	{
		size_t total = 12 + archive.nameChunk.size();
		for (const Entry& entry : archive.entries)
			total += 12 + entry.packed.size();

		std::vector<uint8_t> out;
		out.reserve(total);
		AppendU32(out, 0);
		AppendU32(out, uint32_t(total - 12));
		AppendU32(out, archive.version);
		out.insert(out.end(), archive.nameChunk.begin(), archive.nameChunk.end());

		for (const Entry& entry : archive.entries)
		{
			AppendU32(out, entry.nameIndex);
			AppendU32(out, uint32_t(entry.packed.size()));
			AppendU32(out, entry.version);
			out.insert(out.end(), entry.packed.begin(), entry.packed.end());
		}

		return out;
	}

	// PRS stream: control bits, read one at a time (lowest bit of each control byte first), each followed by the
	// bytes it needs. A control byte is read only when the next bit is needed, so it sits right before that data.
	//   1                      literal: copy the next byte
	//   0 0 a b, byte o        short copy: length (a*2 + b) + 2 (2..5), from o - 256 (-256..-1) bytes back
	//   0 1, u16 v             long copy from (v >> 3) - 0x2000 bytes back; length (v & 7) + 2 (3..9),
	//                          or if v & 7 == 0, the next byte + 1 (1..256). v == 0 ends the stream.
	bool UnpackPRS(std::span<const uint8_t> in, std::vector<uint8_t>& out, size_t maxSize)
	{
		size_t src = 0;
		uint32_t ctrl = 0;
		int bits = 0;
		bool overrun = false;

		auto getByte = [&]() -> uint32_t
			{
				if (src >= in.size())
				{
					overrun = true;
					return 0;
				}
				return in[src++];
			};

		auto getBit = [&]() -> uint32_t
			{
				if (bits == 0)
				{
					ctrl = getByte();
					bits = 8;
				}
				uint32_t bit = ctrl & 1;
				ctrl >>= 1;
				bits--;
				return bit;
			};

		while (!overrun)
		{
			if (getBit())
			{
				uint32_t value = getByte();
				if (overrun || out.size() >= maxSize)
					return false;
				out.push_back(uint8_t(value));
				continue;
			}

			ptrdiff_t offset;
			size_t size;
			if (getBit())
			{
				uint32_t value = getByte();
				value |= getByte() << 8;
				if (overrun)
					return false;
				if (value == 0)
					return true;
				offset = ptrdiff_t(value >> 3) - 0x2000;
				size = value & 7;
				size = size == 0 ? size_t(getByte()) + 1 : size + 2;
			}
			else
			{
				// Two separate statements: the high bit comes first. (In `(getBit() << 1) | getBit()` C++ doesn't
				// say which call runs first.)
				uint32_t high = getBit();
				uint32_t low = getBit();
				size = ((high << 1) | low) + 2;
				offset = ptrdiff_t(getByte()) - 0x100;
			}

			if (overrun || ptrdiff_t(out.size()) + offset < 0 || out.size() + size > maxSize)
				return false;

			size_t from = out.size() + offset;
			for (size_t i = 0; i < size; i++)
				out.push_back(out[from + i]); // byte by byte on purpose: copies may overlap what they write
		}

		return false;
	}

	// Greedy LZ packer producing the stream above. It doesn't have to match Sega's packer byte for byte, only
	// unpack to the same data. Matches are found with hash chains over 3-byte prefixes.
	std::vector<uint8_t> PackPRS(std::span<const uint8_t> in)
	{
		constexpr size_t kWindow = 0x1FFF;   // longest distance back (0x2000 would encode as the end marker)
		constexpr size_t kShortWindow = 0x100;
		constexpr size_t kMaxLength = 0x100;
		constexpr int kMaxChain = 128;       // candidates checked per position: speed vs. size
		constexpr uint32_t kHashBits = 15;

		std::vector<uint8_t> out;
		out.reserve(in.size() + in.size() / 8 + 16);

		size_t ctrlPos = 0;
		int ctrlUsed = 8; // 8 = the current control byte is full, start a new one on the next bit
		auto putBit = [&](uint32_t bit)
			{
				if (ctrlUsed == 8)
				{
					ctrlPos = out.size();
					out.push_back(0);
					ctrlUsed = 0;
				}
				out[ctrlPos] |= uint8_t(bit << ctrlUsed);
				ctrlUsed++;
			};

		std::vector<int32_t> head(size_t(1) << kHashBits, -1);
		std::vector<int32_t> prev(in.size(), -1);
		auto hash3 = [&](size_t i) { return ((uint32_t(in[i]) << 10) ^ (uint32_t(in[i + 1]) << 5) ^ in[i + 2]) & ((1u << kHashBits) - 1); };
		auto insert = [&](size_t i)
			{
				if (i + 2 < in.size())
				{
					uint32_t h = hash3(i);
					prev[i] = head[h];
					head[h] = int32_t(i);
				}
			};

		size_t pos = 0;
		while (pos < in.size())
		{
			size_t bestLength = 0;
			size_t bestDistance = 0;

			if (pos + 2 < in.size())
			{
				const size_t maxLength = std::min(kMaxLength, in.size() - pos);
				int32_t candidate = head[hash3(pos)];
				for (int chain = 0; candidate >= 0 && pos - size_t(candidate) <= kWindow && chain < kMaxChain; chain++)
				{
					size_t length = 0;
					while (length < maxLength && in[size_t(candidate) + length] == in[pos + length])
						length++;
					if (length > bestLength)
					{
						bestLength = length;
						bestDistance = pos - size_t(candidate);
						if (length == maxLength)
							break;
					}
					candidate = prev[size_t(candidate)];
				}
			}

			if (bestLength >= 3 && bestLength <= 5 && bestDistance <= kShortWindow)
			{
				putBit(0);
				putBit(0);
				putBit(((bestLength - 2) >> 1) & 1);
				putBit((bestLength - 2) & 1);
				out.push_back(uint8_t(0x100 - bestDistance));
			}
			else if (bestLength >= 3)
			{
				const uint32_t field = uint32_t(0x2000 - bestDistance) << 3;
				putBit(0);
				putBit(1);
				if (bestLength <= 9)
				{
					const uint32_t value = field | uint32_t(bestLength - 2);
					out.push_back(uint8_t(value));
					out.push_back(uint8_t(value >> 8));
				}
				else
				{
					out.push_back(uint8_t(field));
					out.push_back(uint8_t(field >> 8));
					out.push_back(uint8_t(bestLength - 1));
				}
			}
			else
			{
				bestLength = 1;
				putBit(1);
				out.push_back(in[pos]);
			}

			for (size_t i = 0; i < bestLength; i++)
				insert(pos + i);
			pos += bestLength;
		}

		// end marker
		putBit(0);
		putBit(1);
		out.push_back(0);
		out.push_back(0);

		// every entry on the disc is a multiple of 4 bytes; the unpacker stops at the end marker
		while (out.size() % 4 != 0)
			out.push_back(0);

		return out;
	}
}
