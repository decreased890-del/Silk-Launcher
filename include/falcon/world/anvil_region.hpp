#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace falcon {

class BlockRegistry;
class Chunk;

// Thread-safe Minecraft Java Edition Anvil (.mca) region file reader.
// Allows Silk Launcher to load real saved chunks from worlds created by Mojang/Vanilla,
// PojavLauncher, Prism, Modrinth, Zalith, Fold Craft, and any other Java launcher.
class AnvilRegionStore {
public:
    explicit AnvilRegionStore(std::filesystem::path regionDir);

    // Returns true if the chunk (chunkX, chunkZ) exists in r.<rx>.<rz>.mca and was
    // decoded into `chunk`. Returns false when the chunk is absent so procedural
    // generation can fill unexplored regions smoothly.
    [[nodiscard]] bool loadChunk(Chunk& chunk, int chunkX, int chunkZ, const BlockRegistry& registry);

    // True if the region directory exists and has at least one .mca file.
    [[nodiscard]] bool hasRegions() const { return hasRegions_; }

private:
    std::shared_ptr<const std::vector<unsigned char>> regionBytes(int rx, int rz);

    std::filesystem::path regionDir_;
    bool hasRegions_ = false;
    std::mutex mutex_;
    std::map<std::pair<int, int>, std::shared_ptr<const std::vector<unsigned char>>> cache_;
};

}  // namespace falcon
