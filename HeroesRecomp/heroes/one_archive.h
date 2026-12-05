#pragma once
// Heroes .one archives and PRS compression, for the mod loader's per-entry replacement (replace.ini).
// Format and evidence: docs/notes.md, "2026-12-05: Heroes .one archives (mod loader)".

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace HeroesOne
{
	// One entry of a .one archive. `packed` is the PRS data exactly as stored in the file.
	struct Entry
	{
		uint32_t nameIndex;          // index into the name table (the entry header's first field; the game looks it up)
		std::string name;            // from the name table, e.g. "EN_EQ_CANNON.DFF"
		uint32_t version;           // RenderWare version stamp of the entry header (kept as is)
		std::vector<uint8_t> packed; // PRS-compressed bytes
	};

	struct Archive
	{
		uint32_t version = 0;              // RenderWare version stamp of the file header
		std::vector<uint8_t> nameChunk;    // the whole name-table chunk (header included), written back unchanged
		std::vector<Entry> entries;
	};

	// Reads a .one file. Returns false (with a reason in `error`) if it isn't a well-formed Heroes .one.
	bool Parse(std::span<const uint8_t> data, Archive& out, std::string& error);

	// Writes an archive back in the same layout the game reads.
	std::vector<uint8_t> Write(const Archive& archive);

	// PRS, the game's LZ compression (unpacker: Heroes sub_37D60, same code as Shadow sub_192E0).
	// Unpack returns false if the data is broken or would exceed maxSize.
	bool UnpackPRS(std::span<const uint8_t> in, std::vector<uint8_t>& out, size_t maxSize);
	std::vector<uint8_t> PackPRS(std::span<const uint8_t> in);
}
