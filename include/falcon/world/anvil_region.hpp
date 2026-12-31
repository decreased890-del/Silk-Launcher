#pragma once

#include "falcon/world/chunk.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace falcon {

class BlockRegistry;
namespace worldgen {
class BiomeRegistry;
}

// Thread-safe Minecraft Java Edition Anvil (.mca) region file reader & atomic writer.
// Supports gzip (1), zlib (2), uncompressed (3), LZ4Block (4), external .mcc chunks (128+),
// legacy 1.13-1.15 spanning bit-packing, biomes, light arrays, and lossless block-edit write-back.
class AnvilRegionStore {
public:
    explicit AnvilRegionStore(std::filesystem::path regionDir);

    // Returns true if the chunk (chunkX, chunkZ) exists in r.<rx>.<rz>.mca (or .mcc) and was
    // decoded into `chunk`. Returns false when absent so procedural generation can fill it.
    [[nodiscard]] bool loadChunk(Chunk& chunk, int chunkX, int chunkZ, const BlockRegistry& registry,
                                 const worldgen::BiomeRegistry* biomes = nullptr);

    // Losslessly merges block edits into existing r.<rx>.<rz>.mca region files, preserving all
    // unmodified chunks, timestamps, biomes, block entities, entities, ticks, and unknown NBT tags.
    // Creates a one-time .mca.bak backup and writes via .mca.tmp + atomic rename (and .mcc overflow).
    // Returns the number of chunks successfully updated.
    std::size_t writeEditedBlocks(
        const std::unordered_map<ChunkPos, std::unordered_map<std::uint32_t, std::uint16_t>, ChunkPosHash>& edits,
        const BlockRegistry& registry, int dataVersion);

    // True if the region directory exists and has at least one .mca file.
    [[nodiscard]] bool hasRegions() const { return hasRegions_; }
    [[nodiscard]] const std::filesystem::path& regionDir() const { return regionDir_; }

private:
    std::shared_ptr<const std::vector<unsigned char>> regionBytes(int rx, int rz);

    std::filesystem::path regionDir_;
    bool hasRegions_ = false;
    std::mutex mutex_;
    std::map<std::pair<int, int>, std::shared_ptr<const std::vector<unsigned char>>> cache_;
};

}  // namespace falcon
