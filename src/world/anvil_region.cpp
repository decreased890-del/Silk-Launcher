#include "falcon/world/anvil_region.hpp"

#include "falcon/assets/nbt.hpp"
#include "falcon/world/block_registry.hpp"
#include "falcon/world/chunk.hpp"
#include "falcon/world/light.hpp"
#include "falcon/worldgen/biome.hpp"

#include <stb_image.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

namespace falcon {
namespace {

std::uint32_t readU32BE(const unsigned char* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

void writeU32BE(unsigned char* p, std::uint32_t v) {
    p[0] = static_cast<unsigned char>((v >> 24) & 0xFFu);
    p[1] = static_cast<unsigned char>((v >> 16) & 0xFFu);
    p[2] = static_cast<unsigned char>((v >> 8) & 0xFFu);
    p[3] = static_cast<unsigned char>(v & 0xFFu);
}

std::uint32_t readU32LE(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

// Decodes net.jpountz.lz4.LZ4BlockInputStream frames (Anvil compression type 4).
bool decodeLz4BlockStream(const unsigned char* data, std::size_t size, std::vector<unsigned char>& out) {
    out.clear();
    std::size_t pos = 0;
    while (pos < size) {
        if (pos + 21 > size) return false;
        if (std::memcmp(data + pos, "LZ4Block", 8) != 0) return false;
        const unsigned token = data[pos + 8];
        const unsigned method = token & 0xF0u;
        const std::uint32_t compLen = readU32LE(data + pos + 9);
        const std::uint32_t decompLen = readU32LE(data + pos + 13);
        pos += 21;  // skip magic(8) + token(1) + compLen(4) + decompLen(4) + checksum(4)
        if (compLen == 0 && decompLen == 0) break;  // end-of-stream block
        if (pos + compLen > size || decompLen > 64u * 1024u * 1024u) return false;
        const std::size_t dstStart = out.size();
        out.resize(dstStart + decompLen);
        if (method == 0x10u) {  // uncompressed block
            if (compLen != decompLen) return false;
            std::memcpy(out.data() + dstStart, data + pos, decompLen);
        } else if (method == 0x20u) {  // LZ4 compressed block
            std::size_t s = pos;
            const std::size_t sEnd = pos + compLen;
            std::size_t d = dstStart;
            const std::size_t dEnd = dstStart + decompLen;
            while (s < sEnd) {
                const unsigned tok = data[s++];
                std::size_t litLen = tok >> 4;
                if (litLen == 15) {
                    unsigned byte = 0;
                    do {
                        if (s >= sEnd) return false;
                        byte = data[s++];
                        litLen += byte;
                    } while (byte == 255);
                }
                if (s + litLen > sEnd || d + litLen > dEnd) return false;
                if (litLen > 0) {
                    std::memcpy(out.data() + d, data + s, litLen);
                    s += litLen;
                    d += litLen;
                }
                if (s >= sEnd) break;
                if (s + 2 > sEnd) return false;
                const std::size_t matchOffset = static_cast<std::size_t>(data[s]) |
                                                (static_cast<std::size_t>(data[s + 1]) << 8);
                s += 2;
                if (matchOffset == 0 || matchOffset > d - dstStart) return false;
                std::size_t matchLen = (tok & 0x0Fu) + 4;
                if ((tok & 0x0Fu) == 15) {
                    unsigned byte = 0;
                    do {
                        if (s >= sEnd) return false;
                        byte = data[s++];
                        matchLen += byte;
                    } while (byte == 255);
                }
                if (d + matchLen > dEnd) return false;
                for (std::size_t m = 0; m < matchLen; ++m) {
                    out[d + m] = out[d + m - matchOffset];
                }
                d += matchLen;
            }
            if (d != dEnd) return false;
        } else {
            return false;
        }
        pos += compLen;
    }
    return !out.empty();
}

bool decompressPayload(unsigned method, const unsigned char* data, std::size_t size, std::vector<unsigned char>& raw) {
    if (method == 2) {
        int outLen = 0;
        char* inflated = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(data), static_cast<int>(size), &outLen);
        if (inflated == nullptr || outLen <= 0) {
            if (inflated != nullptr) std::free(inflated);
            return false;
        }
        raw.assign(reinterpret_cast<unsigned char*>(inflated), reinterpret_cast<unsigned char*>(inflated) + outLen);
        std::free(inflated);
        return true;
    }
    if (method == 1) {
        auto un = gunzip(data, size);
        if (!un) return false;
        raw = std::move(*un);
        return true;
    }
    if (method == 3) {
        raw.assign(data, data + size);
        return true;
    }
    if (method == 4) {
        return decodeLz4BlockStream(data, size, raw);
    }
    return false;
}

bool readExternalChunk(const std::filesystem::path& regionDir, int chunkX, int chunkZ, unsigned method,
                       std::vector<unsigned char>& raw) {
    const auto path = regionDir / ("c." + std::to_string(chunkX) + "." + std::to_string(chunkZ) + ".mcc");
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::vector<unsigned char> ext((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (ext.empty()) return false;
    return decompressPayload(method, ext.data(), ext.size(), raw);
}

bool decodeChunkBytes(const std::filesystem::path& regionDir, const std::vector<unsigned char>& file,
                      int chunkX, int chunkZ, std::vector<unsigned char>& raw) {
    if (file.size() < 8192) return false;
    const std::size_t index = static_cast<std::size_t>((chunkX & 31) + (chunkZ & 31) * 32) * 4;
    const std::uint32_t entry = readU32BE(file.data() + index);
    const std::size_t sectorOffset = static_cast<std::size_t>(entry >> 8);
    const std::size_t offset = sectorOffset * 4096;
    if (entry == 0 || sectorOffset < 2 || offset + 5 > file.size()) return false;
    const std::uint32_t length = readU32BE(file.data() + offset);
    const unsigned compression = file[offset + 4];
    if (length < 1 || offset + 4 + length > file.size()) return false;
    if ((compression & 0x80u) != 0) {
        return readExternalChunk(regionDir, chunkX, chunkZ, compression & 0x7Fu, raw);
    }
    return decompressPayload(compression, file.data() + offset + 5, length - 1, raw);
}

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

std::string withNamespace(const std::string& desc) {
    const std::size_t bracket = desc.find('[');
    const std::string base = bracket == std::string::npos ? desc : desc.substr(0, bracket);
    if (base.find(':') != std::string::npos) return desc;
    return "minecraft:" + desc;
}

NbtTag makePaletteEntry(const std::string& described, bool useIdFormat, bool useStringFormat) {
    const std::string full = withNamespace(described);
    const std::size_t bracket = full.find('[');
    if (useStringFormat && bracket == std::string::npos) {
        return NbtTag::ofString(full);
    }
    const std::string name = bracket == std::string::npos ? full : full.substr(0, bracket);
    NbtTag tag = NbtTag::compound();
    tag.put(useIdFormat ? "id" : "Name", NbtTag::ofString(name));
    if (bracket != std::string::npos && full.back() == ']') {
        NbtTag props = NbtTag::compound();
        const std::string body = full.substr(bracket + 1, full.size() - bracket - 2);
        std::size_t pos = 0;
        while (pos < body.size()) {
            const std::size_t comma = body.find(',', pos);
            const std::string pair = body.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            const std::size_t eq = pair.find('=');
            if (eq != std::string::npos) {
                props.put(pair.substr(0, eq), NbtTag::ofString(pair.substr(eq + 1)));
            }
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        if (!props.fields.empty()) tag.put(useIdFormat ? "properties" : "Properties", std::move(props));
    }
    return tag;
}

void unpackBlockIndices(const NbtTag& packed, std::size_t paletteSize, bool spanning, std::vector<std::uint32_t>& out) {
    out.assign(kSectionVolume, 0);
    if (paletteSize <= 1 || packed.numbers.empty()) return;
    int bits = 4;
    while ((1u << bits) < paletteSize) ++bits;
    const std::uint64_t mask = (1ull << bits) - 1;
    if (!spanning) {
        const int perLong = 64 / bits;
        for (int i = 0; i < kSectionVolume; ++i) {
            const std::size_t word = static_cast<std::size_t>(i / perLong);
            if (word >= packed.numbers.size()) break;
            const std::uint64_t value = (static_cast<std::uint64_t>(packed.numbers[word]) >> ((i % perLong) * bits)) & mask;
            out[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(value < paletteSize ? value : 0);
        }
    } else {
        for (int i = 0; i < kSectionVolume; ++i) {
            const std::size_t bitIndex = static_cast<std::size_t>(i) * static_cast<std::size_t>(bits);
            const std::size_t startLong = bitIndex / 64;
            const std::size_t startOff = bitIndex % 64;
            if (startLong >= packed.numbers.size()) break;
            std::uint64_t value = static_cast<std::uint64_t>(packed.numbers[startLong]) >> startOff;
            if (startOff + static_cast<std::size_t>(bits) > 64 && startLong + 1 < packed.numbers.size()) {
                value |= static_cast<std::uint64_t>(packed.numbers[startLong + 1]) << (64 - startOff);
            }
            value &= mask;
            out[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(value < paletteSize ? value : 0);
        }
    }
}

NbtTag packBlockIndices(const std::vector<std::uint32_t>& indices, std::size_t paletteSize) {
    int bits = 4;
    while ((1u << bits) < paletteSize) ++bits;
    const int perLong = 64 / bits;
    const std::size_t longCount = (kSectionVolume + static_cast<std::size_t>(perLong) - 1) / static_cast<std::size_t>(perLong);
    NbtTag data;
    data.type = NbtTag::Type::LongArray;
    data.numbers.assign(longCount, 0);
    for (int i = 0; i < kSectionVolume; ++i) {
        const std::size_t word = static_cast<std::size_t>(i / perLong);
        const int shift = (i % perLong) * bits;
        data.numbers[word] = static_cast<std::int64_t>(
            static_cast<std::uint64_t>(data.numbers[word]) |
            (static_cast<std::uint64_t>(indices[static_cast<std::size_t>(i)]) << shift));
    }
    return data;
}

NbtTag* findFieldMutable(NbtTag& compound, const char* name) {
    for (auto& [k, v] : compound.fields) {
        if (k == name) return &v;
    }
    return nullptr;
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

bool AnvilRegionStore::loadChunk(Chunk& chunk, int chunkX, int chunkZ, const BlockRegistry& registry,
                                 const worldgen::BiomeRegistry* biomes) {
    if (!hasRegions_) return false;
    const auto filePtr = regionBytes(chunkX >> 5, chunkZ >> 5);
    if (!filePtr) return false;
    std::vector<unsigned char> raw;
    if (!decodeChunkBytes(regionDir_, *filePtr, chunkX, chunkZ, raw)) return false;

    const auto rootOpt = parseNbt(raw);
    if (!rootOpt || rootOpt->type != NbtTag::Type::Compound) return false;
    const NbtTag& root = *rootOpt;
    const std::int64_t dataVersion = root.getInt("DataVersion", 0);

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
    std::shared_ptr<BiomeGrid> biomesGrid;
    std::shared_ptr<ChunkLight> light;
    int lightSections = 0;
    int skySections = 0;
    for (const NbtTag& s : sections->items) {
        const int sectionY = static_cast<int>(s.getInt("Y"));
        const int sectionIdx = sectionY - (kMinY / kSectionSize);
        if (sectionIdx < 0 || sectionIdx >= kSectionCount) continue;

        const NbtTag* states = s.get("block_states");
        const NbtTag* palette = states != nullptr ? states->get("palette") : s.get("Palette");
        const NbtTag* packed = states != nullptr ? states->get("data") : s.get("BlockStates");
        if (palette != nullptr && !palette->items.empty()) {
            std::vector<Block> ids;
            ids.reserve(palette->items.size());
            for (const NbtTag& palEntry : palette->items) {
                const std::string text = paletteStateText(palEntry);
                auto parsed = registry.parse(text);
                if (!parsed) {
                    const std::size_t bracket = text.find('[');
                    if (bracket != std::string::npos) parsed = registry.parse(text.substr(0, bracket));
                }
                ids.push_back(parsed.value_or(air));
            }
            loadedAnySection = true;
            if (ids.size() == 1 || packed == nullptr || packed->numbers.empty()) {
                const Block fill = ids[0];
                chunk.sections[static_cast<std::size_t>(sectionIdx)] = (fill == air) ? SectionPtr{} : uniformSection(fill);
            } else {
                int bits = 4;
                while ((1u << bits) < ids.size()) ++bits;
                const bool spanning = (dataVersion > 0 && dataVersion < 2529) &&
                                      (packed->numbers.size() == (static_cast<std::size_t>(kSectionVolume) * static_cast<std::size_t>(bits) + 63) / 64);
                std::vector<std::uint32_t> indices;
                unpackBlockIndices(*packed, ids.size(), spanning, indices);
                SectionBuilder builder;
                auto& dst = builder.raw();
                for (int i = 0; i < kSectionVolume; ++i) {
                    const std::uint32_t idx = indices[static_cast<std::size_t>(i)];
                    dst[static_cast<std::size_t>(i)] = idx < ids.size() ? ids[idx] : air;
                }
                chunk.sections[static_cast<std::size_t>(sectionIdx)] = builder.build();
            }
        }

        if (biomes != nullptr) {
            if (const NbtTag* bComp = s.get("biomes"); bComp != nullptr && bComp->type == NbtTag::Type::Compound) {
                const NbtTag* bPal = bComp->get("palette");
                const NbtTag* bData = bComp->get("data");
                if (bPal != nullptr && !bPal->items.empty()) {
                    std::vector<worldgen::BiomeId> bIds;
                    bIds.reserve(bPal->items.size());
                    for (const NbtTag& bEntry : bPal->items) {
                        const worldgen::BiomeId found = biomes->find(bEntry.text);
                        bIds.push_back(found != worldgen::kNoBiome ? found : 0);
                    }
                    if (!biomesGrid) biomesGrid = std::make_shared<BiomeGrid>();
                    const int qyBase = sectionIdx * 4;
                    if (bIds.size() == 1 || bData == nullptr || bData->numbers.empty()) {
                        for (int qy = 0; qy < 4; ++qy) {
                            for (int qz = 0; qz < 4; ++qz) {
                                for (int qx = 0; qx < 4; ++qx) {
                                    biomesGrid->ids[static_cast<std::size_t>((qz * 4 + qx) * BiomeGrid::kQuartsY + qyBase + qy)] = bIds[0];
                                }
                            }
                        }
                    } else {
                        int bBits = 1;
                        while ((1u << bBits) < bIds.size()) ++bBits;
                        const int perLong = 64 / bBits;
                        const std::uint64_t mask = (1ull << bBits) - 1;
                        for (int bi = 0; bi < 64; ++bi) {
                            const std::size_t word = static_cast<std::size_t>(bi / perLong);
                            if (word >= bData->numbers.size()) break;
                            const std::uint64_t val = (static_cast<std::uint64_t>(bData->numbers[word]) >> ((bi % perLong) * bBits)) & mask;
                            const int qx = bi & 3;
                            const int qz = (bi >> 2) & 3;
                            const int qy = (bi >> 4) & 3;
                            const worldgen::BiomeId id = val < bIds.size() ? bIds[static_cast<std::size_t>(val)] : 0;
                            biomesGrid->ids[static_cast<std::size_t>((qz * 4 + qx) * BiomeGrid::kQuartsY + qyBase + qy)] = id;
                        }
                    }
                }
            }
        }

        const NbtTag* skyTag = s.get("SkyLight");
        const NbtTag* blkTag = s.get("BlockLight");
        const bool hasSky = skyTag != nullptr && skyTag->type == NbtTag::Type::ByteArray && skyTag->numbers.size() == 2048;
        const bool hasBlk = blkTag != nullptr && blkTag->type == NbtTag::Type::ByteArray && blkTag->numbers.size() == 2048;
        if (hasSky || hasBlk) {
            if (!light) {
                light = std::make_shared<ChunkLight>();
                light->skyFill.fill(0);
                light->blockFill.fill(0);
            }
            ++lightSections;
            if (hasSky) {
                ++skySections;
                auto arr = std::make_shared<NibbleArray>();
                for (std::size_t k = 0; k < 2048; ++k) arr->data[k] = static_cast<std::uint8_t>(skyTag->numbers[k] & 0xFF);
                light->sky[static_cast<std::size_t>(sectionIdx)] = std::move(arr);
            }
            if (hasBlk) {
                auto arr = std::make_shared<NibbleArray>();
                for (std::size_t k = 0; k < 2048; ++k) arr->data[k] = static_cast<std::uint8_t>(blkTag->numbers[k] & 0xFF);
                light->block[static_cast<std::size_t>(sectionIdx)] = std::move(arr);
            }
        }
    }
    if (biomesGrid) chunk.biomes = std::move(biomesGrid);
    // Only trust imported light when sky coverage is complete; otherwise leave null so computeChunkLight rebuilds it accurately.
    if (light && skySections >= kSectionCount - 4 && lightSections > 0) {
        chunk.light = std::move(light);
    }
    return loadedAnySection;
}

std::size_t AnvilRegionStore::writeEditedBlocks(
    const std::unordered_map<ChunkPos, std::unordered_map<std::uint32_t, std::uint16_t>, ChunkPosHash>& edits,
    const BlockRegistry& registry, int dataVersion) {
    if (!hasRegions_ || edits.empty()) return 0;

    std::map<std::pair<int, int>, std::vector<ChunkPos>> byRegion;
    for (const auto& [pos, blocks] : edits) {
        if (blocks.empty()) continue;
        byRegion[{pos.x >> 5, pos.z >> 5}].push_back(pos);
    }

    std::size_t chunksUpdated = 0;
    const std::uint32_t nowSec = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());

    for (const auto& [regionKey, chunkList] : byRegion) {
        const auto mcaPath = regionDir_ / ("r." + std::to_string(regionKey.first) + "." + std::to_string(regionKey.second) + ".mca");
        std::error_code ec;
        if (!std::filesystem::is_regular_file(mcaPath, ec)) continue;

        std::vector<unsigned char> file;
        {
            std::ifstream in(mcaPath, std::ios::binary);
            if (!in) continue;
            file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        if (file.size() < 8192) continue;

        // Keep untouched chunks verbatim by copying their raw payload bytes; replace only edited chunks.
        std::vector<std::vector<unsigned char>> payloads(1024);
        std::vector<std::uint32_t> timestamps(1024, 0);
        for (std::size_t idx = 0; idx < 1024; ++idx) {
            timestamps[idx] = readU32BE(file.data() + 4096 + idx * 4);
            const std::uint32_t entry = readU32BE(file.data() + idx * 4);
            const std::size_t secOff = static_cast<std::size_t>(entry >> 8);
            const std::size_t secCnt = static_cast<std::size_t>(entry & 0xFFu);
            if (entry == 0 || secOff < 2 || secCnt == 0) continue;
            const std::size_t byteOff = secOff * 4096;
            if (byteOff + 5 > file.size()) continue;
            const std::uint32_t len = readU32BE(file.data() + byteOff);
            if (len < 1 || byteOff + 4 + len > file.size()) continue;
            payloads[idx].assign(file.data() + byteOff, file.data() + byteOff + 4 + len);
        }

        bool regionDirty = false;
        for (const ChunkPos& pos : chunkList) {
            const std::size_t slot = static_cast<std::size_t>((pos.x & 31) + (pos.z & 31) * 32);
            if (payloads[slot].empty()) continue;

            std::vector<unsigned char> raw;
            if (!decodeChunkBytes(regionDir_, file, pos.x, pos.z, raw)) continue;
            auto rootOpt = parseNbt(raw);
            if (!rootOpt || rootOpt->type != NbtTag::Type::Compound) continue;
            NbtTag& root = *rootOpt;
            const std::int64_t chunkDV = root.getInt("DataVersion", 0);
            const bool isLegacyRoot = root.get("sections") == nullptr && root.get("Level") != nullptr;
            NbtTag* sections = findFieldMutable(root, "sections");
            if (sections == nullptr) {
                if (NbtTag* level = findFieldMutable(root, "Level"); level != nullptr) {
                    sections = findFieldMutable(*level, "Sections");
                }
            }
            if (sections == nullptr || sections->type != NbtTag::Type::List) continue;

            // Group block edits by section index.
            std::map<int, std::vector<std::pair<std::uint32_t, std::uint16_t>>> bySec;
            for (const auto& [packedKey, state] : edits.at(pos)) {
                const int y = static_cast<int>(packedKey >> 8);
                bySec[y >> 4].push_back({packedKey, state});
            }

            bool chunkChanged = false;
            for (const auto& [sectionIdx, secEdits] : bySec) {
                const int sectionY = sectionIdx + (kMinY / kSectionSize);
                NbtTag* targetSec = nullptr;
                for (NbtTag& s : sections->items) {
                    if (static_cast<int>(s.getInt("Y", -999)) == sectionY) {
                        targetSec = &s;
                        break;
                    }
                }
                if (targetSec == nullptr) {
                    NbtTag fresh = NbtTag::compound();
                    fresh.put("Y", NbtTag::ofInteger(NbtTag::Type::Byte, sectionY));
                    NbtTag airEntry = NbtTag::compound();
                    airEntry.put("Name", NbtTag::ofString("minecraft:air"));
                    NbtTag bs = NbtTag::compound();
                    bs.put("palette", NbtTag::ofList({std::move(airEntry)}));
                    fresh.put("block_states", std::move(bs));
                    sections->items.push_back(std::move(fresh));
                    targetSec = &sections->items.back();
                }

                NbtTag* bs = findFieldMutable(*targetSec, "block_states");
                const bool modern = bs != nullptr && !isLegacyRoot;
                NbtTag* palette = modern ? findFieldMutable(*bs, "palette") : findFieldMutable(*targetSec, "Palette");
                NbtTag* dataTag = modern ? findFieldMutable(*bs, "data") : findFieldMutable(*targetSec, "BlockStates");
                if (palette == nullptr || palette->type != NbtTag::Type::List) continue;

                bool useIdFormat = false;
                bool useStringFormat = false;
                if (!palette->items.empty()) {
                    useStringFormat = palette->items[0].type == NbtTag::Type::String;
                    useIdFormat = palette->items[0].contains("id");
                }
                const bool spanning = (chunkDV > 0 && chunkDV < 2529);
                std::vector<std::uint32_t> indices;
                if (dataTag != nullptr && !dataTag->numbers.empty()) {
                    unpackBlockIndices(*dataTag, palette->items.size(), spanning, indices);
                } else {
                    indices.assign(kSectionVolume, 0);
                }

                // Map canonical described state -> palette index.
                std::unordered_map<std::string, std::uint32_t> palLookup;
                for (std::size_t pi = 0; pi < palette->items.size(); ++pi) {
                    palLookup.emplace(withNamespace(paletteStateText(palette->items[pi])), static_cast<std::uint32_t>(pi));
                }

                for (const auto& [packedKey, state] : secEdits) {
                    const int lx = static_cast<int>(packedKey & 15);
                    const int lz = static_cast<int>((packedKey >> 4) & 15);
                    const int ly = static_cast<int>((packedKey >> 8) & 15);
                    const int idx = SectionData::index(lx, ly, lz);
                    const std::string described = registry.describe(static_cast<Block>(state));
                    const std::string full = withNamespace(described);
                    auto pit = palLookup.find(full);
                    std::uint32_t palIdx = 0;
                    if (pit != palLookup.end()) {
                        palIdx = pit->second;
                    } else {
                        palIdx = static_cast<std::uint32_t>(palette->items.size());
                        palette->items.push_back(makePaletteEntry(described, useIdFormat, useStringFormat));
                        palLookup.emplace(full, palIdx);
                    }
                    indices[static_cast<std::size_t>(idx)] = palIdx;
                }

                // Compact unused/packed block states cleanly.
                if (palette->items.size() <= 1) {
                    if (modern) {
                        std::erase_if(bs->fields, [](const auto& kv) { return kv.first == "data"; });
                    } else {
                        std::erase_if(targetSec->fields, [](const auto& kv) { return kv.first == "BlockStates"; });
                    }
                } else {
                    NbtTag newPacked = packBlockIndices(indices, palette->items.size());
                    if (modern) bs->put("data", std::move(newPacked));
                    else targetSec->put("BlockStates", std::move(newPacked));
                }
                chunkChanged = true;
            }

            if (!chunkChanged) continue;
            if (!isLegacyRoot && dataVersion > 0 && chunkDV < dataVersion) {
                root.put("DataVersion", NbtTag::ofInteger(NbtTag::Type::Int, dataVersion));
            }
            std::vector<unsigned char> serialized = serializeNbt(root, "");
            if (serialized.empty()) continue;
            int compLen = 0;
            unsigned char* comp = stbi_zlib_compress(serialized.data(), static_cast<int>(serialized.size()), &compLen, 6);
            if (comp == nullptr || compLen <= 0) {
                if (comp != nullptr) std::free(comp);
                continue;
            }

            const std::uint32_t chunkLen = static_cast<std::uint32_t>(compLen + 1);
            if (chunkLen + 4 > 255u * 4096u) {
                // Overflow chunk: write external c.<cx>.<cz>.mcc atomically and mark bit 7 in region header.
                const auto mccPath = regionDir_ / ("c." + std::to_string(pos.x) + "." + std::to_string(pos.z) + ".mcc");
                const auto mccTmp = regionDir_ / ("c." + std::to_string(pos.x) + "." + std::to_string(pos.z) + ".mcc.tmp");
                std::ofstream mccOut(mccTmp, std::ios::binary | std::ios::trunc);
                if (mccOut) {
                    mccOut.write(reinterpret_cast<const char*>(comp), compLen);
                    mccOut.flush();
                    if (mccOut) {
                        mccOut.close();
                        std::filesystem::rename(mccTmp, mccPath, ec);
                        payloads[slot].assign(5, 0);
                        writeU32BE(payloads[slot].data(), 1);
                        payloads[slot][4] = static_cast<unsigned char>(2u | 0x80u);
                    }
                }
            } else {
                payloads[slot].resize(static_cast<std::size_t>(compLen) + 5);
                writeU32BE(payloads[slot].data(), chunkLen);
                payloads[slot][4] = 2u;  // zlib RFC 1950
                std::memcpy(payloads[slot].data() + 5, comp, static_cast<std::size_t>(compLen));
            }
            std::free(comp);
            timestamps[slot] = nowSec;
            regionDirty = true;
            ++chunksUpdated;
        }

        if (!regionDirty) continue;

        // Build new sector-aligned .mca image.
        std::vector<unsigned char> outBytes(8192, 0);
        std::uint32_t nextSector = 2;
        for (std::size_t idx = 0; idx < 1024; ++idx) {
            writeU32BE(outBytes.data() + 4096 + idx * 4, timestamps[idx]);
            if (payloads[idx].empty()) continue;
            const std::uint32_t sectors = static_cast<std::uint32_t>((payloads[idx].size() + 4095) / 4096);
            if (sectors == 0 || sectors > 255 || nextSector + sectors > 0xFFFFFFu) continue;
            const std::uint32_t loc = (nextSector << 8) | sectors;
            writeU32BE(outBytes.data() + idx * 4, loc);
            const std::size_t writeOff = outBytes.size();
            outBytes.resize(writeOff + static_cast<std::size_t>(sectors) * 4096, 0);
            std::memcpy(outBytes.data() + writeOff, payloads[idx].data(), payloads[idx].size());
            nextSector += sectors;
        }

        // One-time backup of original region file before first write-back.
        const auto bakPath = regionDir_ / ("r." + std::to_string(regionKey.first) + "." + std::to_string(regionKey.second) + ".mca.bak");
        if (!std::filesystem::exists(bakPath, ec)) {
            std::filesystem::copy_file(mcaPath, bakPath, ec);
        }
        const auto tmpPath = regionDir_ / ("r." + std::to_string(regionKey.first) + "." + std::to_string(regionKey.second) + ".mca.tmp");
        {
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out) continue;
            out.write(reinterpret_cast<const char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size()));
            out.flush();
            if (!out) {
                std::filesystem::remove(tmpPath, ec);
                continue;
            }
        }
        std::filesystem::rename(tmpPath, mcaPath, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, ec);
            continue;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        cache_.erase(regionKey);
    }
    return chunksUpdated;
}

}  // namespace falcon
