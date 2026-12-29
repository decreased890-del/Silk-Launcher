#include "falcon/world/anvil_region.hpp"

#include "falcon/assets/nbt.hpp"
#include "falcon/world/block_registry.hpp"
#include "falcon/world/chunk.hpp"

#include <stb_image.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace falcon {
namespace {

std::string paletteStateText(const NbtTag& entry) {
    if (entry.type == NbtTag::Type::String) return entry.text;
    std::string out = entry.getString("id");
    if (out.empty()) out = entry.getString("Name");
    if (out.empty()) {
        for (const auto& [k, v] : entry.fields) {
            if (v.type == NbtTag::Type::String && !v.text.empty()) {
                out = v.text;
                break;
            }
        }
    }
    const NbtTag* props = entry.get("properties");
    if (props == nullptr) props = entry.get("Properties");
    if (props != nullptr && !props->fields.empty()) {
        out += '[';
        bool first = true;
        for (const auto& [k, v] : props->fields) {
            if (!first) out += ',';
            first = false;
            out += k + "=" + v.text;
        }
        out += ']';
    }
    return out;
}

}  // namespace

AnvilRegionStore::AnvilRegionStore(std::filesystem::path regionDir) : regionDir_(std::move(regionDir)) {
    std::error_code ec;
    if (std::filesystem::is_directory(regionDir_, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(regionDir_, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".mca") {
                hasRegions_ = true;
                break;
            }
        }
    }
}

std::shared_ptr<const std::vector<unsigned char>> AnvilRegionStore::regionBytes(int rx, int rz) {
    const auto key = std::make_pair(rx, rz);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = cache_.find(key); it != cache_.end()) return it->second;
    }

    auto bytes = std::make_shared<std::vector<unsigned char>>();
    const auto path = regionDir_ / ("r." + std::to_string(rx) + "." + std::to_string(rz) + ".mca");
    std::ifstream in(path, std::ios::binary);
    if (in) {
        bytes->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    // Cap in-memory region cache (~32 regions) to keep mobile RAM tight on large imported worlds.
    if (cache_.size() >= 32) cache_.clear();
    auto [it, _] = cache_.emplace(key, std::move(bytes));
    return it->second;
}

bool AnvilRegionStore::loadChunk(Chunk& chunk, int chunkX, int chunkZ, const BlockRegistry& registry) {
    if (!hasRegions_) return false;
    const auto filePtr = regionBytes(chunkX >> 5, chunkZ >> 5);
    if (!filePtr || filePtr->size() < 8192) return false;
    const std::vector<unsigned char>& file = *filePtr;

    const std::size_t index = static_cast<std::size_t>((chunkX & 31) + (chunkZ & 31) * 32) * 4;
    const std::uint32_t entry = (static_cast<std::uint32_t>(file[index]) << 24) |
                                (static_cast<std::uint32_t>(file[index + 1]) << 16) |
                                (static_cast<std::uint32_t>(file[index + 2]) << 8) |
                                static_cast<std::uint32_t>(file[index + 3]);
    const std::size_t offset = static_cast<std::size_t>(entry >> 8) * 4096;
    if (entry == 0 || offset + 5 > file.size()) return false;

    const std::uint32_t length = (static_cast<std::uint32_t>(file[offset]) << 24) |
                                 (static_cast<std::uint32_t>(file[offset + 1]) << 16) |
                                 (static_cast<std::uint32_t>(file[offset + 2]) << 8) |
                                 static_cast<std::uint32_t>(file[offset + 3]);
    const unsigned compression = file[offset + 4];
    if (length < 1 || offset + 4 + length > file.size()) return false;

    const unsigned char* data = file.data() + offset + 5;
    const std::size_t size = length - 1;
    std::vector<unsigned char> raw;
    if (compression == 2) {
        int outLen = 0;
        char* inflated = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(data), static_cast<int>(size), &outLen);
        if (inflated == nullptr || outLen <= 0) {
            if (inflated != nullptr) std::free(inflated);
            return false;
        }
        raw.assign(reinterpret_cast<unsigned char*>(inflated), reinterpret_cast<unsigned char*>(inflated) + outLen);
        std::free(inflated);
    } else if (compression == 1) {
        auto un = gunzip(data, size);
        if (!un) return false;
        raw = std::move(*un);
    } else if (compression == 3) {
        raw.assign(data, data + size);
    } else {
        return false;
    }

    const auto rootOpt = parseNbt(raw);
    if (!rootOpt || rootOpt->type != NbtTag::Type::Compound) return false;
    const NbtTag& root = *rootOpt;

    // Support both modern 1.18+/26.x (`sections`) and legacy 1.13-1.17 (`Level.Sections`).
    const NbtTag* sections = root.get("sections");
    if (sections == nullptr) {
        if (const NbtTag* level = root.get("Level"); level != nullptr) {
            sections = level->get("Sections");
        }
    }
    if (sections == nullptr || sections->items.empty()) return false;

    const Block air = commonBlocks().air;
    bool loadedAnySection = false;
    for (const NbtTag& s : sections->items) {
        const int sectionY = static_cast<int>(s.getInt("Y"));
        const int sectionIdx = sectionY - (kMinY / kSectionSize);
        if (sectionIdx < 0 || sectionIdx >= kSectionCount) continue;

        const NbtTag* states = s.get("block_states");
        const NbtTag* palette = states != nullptr ? states->get("palette") : s.get("Palette");
        const NbtTag* packed = states != nullptr ? states->get("data") : s.get("BlockStates");
        if (palette == nullptr || palette->items.empty()) continue;

        std::vector<Block> ids;
        ids.reserve(palette->items.size());
        for (const NbtTag& palEntry : palette->items) {
            const std::string text = paletteStateText(palEntry);
            auto parsed = registry.parse(text);
            if (!parsed) {
                // Gracefully strip properties if a modded/older version used a property name Falcon doesn't have
                const std::size_t bracket = text.find('[');
                if (bracket != std::string::npos) parsed = registry.parse(text.substr(0, bracket));
            }
            ids.push_back(parsed.value_or(air));
        }

        loadedAnySection = true;
        if (ids.size() == 1 || packed == nullptr || packed->numbers.empty()) {
            const Block fill = ids[0];
            chunk.sections[static_cast<std::size_t>(sectionIdx)] = (fill == air) ? SectionPtr{} : uniformSection(fill);
            continue;
        }

        SectionBuilder builder;
        auto& dst = builder.raw();
        int bits = 4;
        while ((1u << bits) < ids.size()) ++bits;
        const int perLong = 64 / bits;
        const std::uint64_t mask = (1ull << bits) - 1;
        for (int i = 0; i < kSectionVolume; ++i) {
            const std::size_t word = static_cast<std::size_t>(i / perLong);
            if (word >= packed->numbers.size()) break;
            const std::uint64_t value = (static_cast<std::uint64_t>(packed->numbers[word]) >> ((i % perLong) * bits)) & mask;
            // Vanilla section index order `(y<<8)|(z<<4)|x` matches SectionData::index(x, y, z) identically!
            dst[static_cast<std::size_t>(i)] = value < ids.size() ? ids[value] : air;
        }
        chunk.sections[static_cast<std::size_t>(sectionIdx)] = builder.build();
    }
    return loadedAnySection;
}

}  // namespace falcon
