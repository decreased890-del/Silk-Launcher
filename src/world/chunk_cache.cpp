#include "falcon/world/chunk_cache.hpp"

#include <stb_image.h>  // (only the declarations: stbi_zlib_decode_malloc)

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

// stb_image_write.h compiles its zlib compressor into image.cpp with external linkage; it is declared here to be used.
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

namespace falcon {

namespace {

constexpr unsigned char kFormat = 2;

void put32(std::vector<unsigned char>& out, std::uint32_t v) {
    out.push_back(static_cast<unsigned char>(v & 0xFFu));
    out.push_back(static_cast<unsigned char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((v >> 24) & 0xFFu));
}

void putBytes(std::vector<unsigned char>& out, const std::vector<unsigned char>& data) {
    put32(out, static_cast<std::uint32_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
}

void putStr(std::vector<unsigned char>& out, const std::string& s) {
    put32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

void put16(std::vector<unsigned char>& out, unsigned v) {
    out.push_back(static_cast<unsigned char>(v & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 8) & 0xFF));
}

struct Reader {
    const unsigned char* p;
    const unsigned char* end;
    bool bad = false;
    unsigned u8() {
        if (p >= end) { bad = true; return 0; }
        return *p++;
    }
    unsigned u16() {
        const unsigned lo = u8();
        return lo | (u8() << 8);
    }
    void bytes(unsigned char* dst, std::size_t n) {
        if (static_cast<std::size_t>(end - p) < n) { bad = true; return; }
        std::memcpy(dst, p, n);
        p += n;
    }
    std::uint32_t u32() {
        const std::uint32_t lo = u16();
        return lo | (static_cast<std::uint32_t>(u16()) << 16);
    }
    std::vector<unsigned char> blob() {
        const std::uint32_t n = u32();
        if (static_cast<std::size_t>(end - p) < n) { bad = true; return {}; }
        std::vector<unsigned char> out(p, p + n);
        p += n;
        return out;
    }
    std::string str() {
        const std::uint32_t n = u32();
        if (static_cast<std::size_t>(end - p) < n) { bad = true; return {}; }
        std::string out(reinterpret_cast<const char*>(p), n);
        p += n;
        return out;
    }
};

}  // namespace

std::vector<unsigned char> ChunkCache::compress(const Chunk& chunk) {
    // Raw form: for each section its kind (0 air, then the Packing + 1), and what it needs; then whether there are biomes, and them.
    std::vector<unsigned char> raw;
    raw.reserve(16 * 1024);
    raw.push_back(kFormat);
    for (const SectionPtr& s : chunk.sections) {
        if (!s) {
            raw.push_back(0);
            continue;
        }
        raw.push_back(static_cast<unsigned char>(static_cast<int>(s->packing) + 1));
        switch (s->packing) {
            case Packing::Uniform: put16(raw, static_cast<unsigned>(s->uniform)); break;
            case Packing::Nibble:
            case Packing::Byte: {
                put16(raw, static_cast<unsigned>(s->palette.size()));
                for (const Block b : s->palette) put16(raw, static_cast<unsigned>(b));
                const std::size_t n = s->packing == Packing::Nibble ? 2048 : 4096;
                raw.insert(raw.end(), s->data.get(), s->data.get() + n);
                break;
            }
            case Packing::Wide: raw.insert(raw.end(), s->data.get(), s->data.get() + 8192); break;
        }
    }
    raw.push_back(chunk.biomes ? 1 : 0);
    if (chunk.biomes) raw.insert(raw.end(), chunk.biomes->ids.begin(), chunk.biomes->ids.end());
    raw.push_back(chunk.metadata ? 1 : 0);
    if (chunk.metadata) {
        put32(raw, static_cast<std::uint32_t>(chunk.metadata->blockEntities.size()));
        for (const ChunkBlockEntity& be : chunk.metadata->blockEntities) {
            put32(raw, static_cast<std::uint32_t>(be.x));
            put32(raw, static_cast<std::uint32_t>(be.y));
            put32(raw, static_cast<std::uint32_t>(be.z));
            putStr(raw, be.id);
            putBytes(raw, be.nbt.type != NbtTag::Type::End ? serializeNbt(be.nbt) : std::vector<unsigned char>{});
        }
        put32(raw, static_cast<std::uint32_t>(chunk.metadata->entities.size()));
        for (const ChunkEntitySpawn& es : chunk.metadata->entities) {
            putStr(raw, es.id);
            const std::array<double, 3> pos{es.x, es.y, es.z};
            const auto* dp = reinterpret_cast<const unsigned char*>(pos.data());
            raw.insert(raw.end(), dp, dp + sizeof(pos));
            const auto* fp = reinterpret_cast<const unsigned char*>(&es.yaw);
            raw.insert(raw.end(), fp, fp + sizeof(es.yaw));
            putBytes(raw, es.nbt.type != NbtTag::Type::End ? serializeNbt(es.nbt) : std::vector<unsigned char>{});
        }
        put32(raw, static_cast<std::uint32_t>(chunk.metadata->structureBoxes.size()));
        for (const ChunkStructureBox& b : chunk.metadata->structureBoxes) {
            putStr(raw, b.structure);
            put32(raw, static_cast<std::uint32_t>(b.x0));
            put32(raw, static_cast<std::uint32_t>(b.y0));
            put32(raw, static_cast<std::uint32_t>(b.z0));
            put32(raw, static_cast<std::uint32_t>(b.x1));
            put32(raw, static_cast<std::uint32_t>(b.y1));
            put32(raw, static_cast<std::uint32_t>(b.z1));
            raw.push_back(b.piece ? 1 : 0);
        }
    }

    int length = 0;
    unsigned char* deflated = stbi_zlib_compress(raw.data(), static_cast<int>(raw.size()), &length, 6);
    if (deflated == nullptr) return raw;  // (cannot happen in practice) kept as it is, marked by its first byte being the format
    std::vector<unsigned char> out;
    out.reserve(static_cast<std::size_t>(length) + 5);
    out.push_back(0xD5);  // deflated
    put16(out, static_cast<unsigned>(raw.size() & 0xFFFF));
    put16(out, static_cast<unsigned>(raw.size() >> 16));
    out.insert(out.end(), deflated, deflated + length);
    std::free(deflated);  // (STBIW_FREE is free)
    return out;
}

std::shared_ptr<Chunk> ChunkCache::decompress(const std::vector<unsigned char>& bytes) {
    std::vector<unsigned char> raw;
    if (!bytes.empty() && bytes[0] == 0xD5 && bytes.size() > 5) {
        int length = 0;
        char* inflated = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(bytes.data() + 5), static_cast<int>(bytes.size() - 5), &length);
        if (inflated == nullptr) return nullptr;
        raw.assign(reinterpret_cast<unsigned char*>(inflated), reinterpret_cast<unsigned char*>(inflated) + length);
        std::free(inflated);
    } else {
        raw = bytes;
    }
    Reader r{raw.data(), raw.data() + raw.size()};
    const unsigned fmt = r.u8();
    if (fmt != 1 && fmt != kFormat) return nullptr;
    auto chunk = std::make_shared<Chunk>();
    for (SectionPtr& slot : chunk->sections) {
        const unsigned kind = r.u8();
        if (kind == 0) continue;
        auto s = std::make_shared<SectionData>();
        s->packing = static_cast<Packing>(kind - 1);
        switch (s->packing) {
            case Packing::Uniform: s->uniform = static_cast<Block>(r.u16()); break;
            case Packing::Nibble:
            case Packing::Byte: {
                const unsigned count = r.u16();
                s->palette.resize(count);
                for (unsigned i = 0; i < count; ++i) s->palette[i] = static_cast<Block>(r.u16());
                const std::size_t n = s->packing == Packing::Nibble ? 2048 : 4096;
                s->data = std::make_unique<std::uint8_t[]>(n);
                r.bytes(s->data.get(), n);
                break;
            }
            case Packing::Wide:
                s->data = std::make_unique<std::uint8_t[]>(8192);
                r.bytes(s->data.get(), 8192);
                break;
            default: return nullptr;
        }
        slot = std::move(s);
    }
    if (r.u8() == 1) {
        auto grid = std::make_shared<BiomeGrid>();
        r.bytes(grid->ids.data(), grid->ids.size());
        chunk->biomes = std::move(grid);
    }
    if (fmt >= 2 && r.u8() == 1) {
        auto meta = std::make_shared<ChunkMetadata>();
        const std::uint32_t beCount = r.u32();
        meta->blockEntities.reserve(beCount);
        for (std::uint32_t i = 0; i < beCount && !r.bad; ++i) {
            ChunkBlockEntity be;
            be.x = static_cast<int>(r.u32());
            be.y = static_cast<int>(r.u32());
            be.z = static_cast<int>(r.u32());
            be.id = r.str();
            if (const auto b = r.blob(); !b.empty()) {
                if (auto tag = parseNbt(b)) be.nbt = std::move(*tag);
            }
            meta->blockEntities.push_back(std::move(be));
        }
        const std::uint32_t entCount = r.u32();
        meta->entities.reserve(entCount);
        for (std::uint32_t i = 0; i < entCount && !r.bad; ++i) {
            ChunkEntitySpawn es;
            es.id = r.str();
            std::array<double, 3> pos{};
            r.bytes(reinterpret_cast<unsigned char*>(pos.data()), sizeof(pos));
            es.x = pos[0]; es.y = pos[1]; es.z = pos[2];
            r.bytes(reinterpret_cast<unsigned char*>(&es.yaw), sizeof(es.yaw));
            if (const auto b = r.blob(); !b.empty()) {
                if (auto tag = parseNbt(b)) es.nbt = std::move(*tag);
            }
            meta->entities.push_back(std::move(es));
        }
        const std::uint32_t boxCount = r.u32();
        meta->structureBoxes.reserve(boxCount);
        for (std::uint32_t i = 0; i < boxCount && !r.bad; ++i) {
            ChunkStructureBox b;
            b.structure = r.str();
            b.x0 = static_cast<int>(r.u32());
            b.y0 = static_cast<int>(r.u32());
            b.z0 = static_cast<int>(r.u32());
            b.x1 = static_cast<int>(r.u32());
            b.y1 = static_cast<int>(r.u32());
            b.z1 = static_cast<int>(r.u32());
            b.piece = r.u8() != 0;
            meta->structureBoxes.push_back(std::move(b));
        }
        chunk->metadata = std::move(meta);
    }
    return r.bad ? nullptr : chunk;
}

void ChunkCache::hold(ChunkPos pos, std::shared_ptr<Chunk> chunk) {
    std::lock_guard<std::mutex> lock(mutex_);
    Entry& e = entries_[pos];
    packedBytes_ -= e.packed.size();
    e.packed.clear();
    e.held = std::move(chunk);
}

void ChunkCache::pack(ChunkPos pos) {
    std::shared_ptr<Chunk> chunk;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(pos);
        if (it == entries_.end() || !it->second.held) return;  // taken back (or forgotten) before its turn came
        chunk = it->second.held;
    }
    std::vector<unsigned char> packed = compress(*chunk);  // the slow part, outside the lock
    packed.shrink_to_fit();
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(pos);
    if (it == entries_.end() || it->second.held != chunk) return;  // changed meanwhile
    packedBytes_ += packed.size();
    it->second.packed = std::move(packed);
    it->second.held.reset();
}

std::shared_ptr<Chunk> ChunkCache::take(ChunkPos pos) {
    Entry e;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(pos);
        if (it == entries_.end()) return nullptr;
        e = std::move(it->second);
        packedBytes_ -= e.packed.size();
        entries_.erase(it);
    }
    if (e.held) {
        auto chunk = std::make_shared<Chunk>();
        chunk->sections = e.held->sections;
        chunk->biomes = e.held->biomes;
        chunk->metadata = e.held->metadata;
        return chunk;  // (no light: it is made again)
    }
    return decompress(e.packed);
}

bool ChunkCache::contains(ChunkPos pos) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.contains(pos);
}

void ChunkCache::trim(ChunkPos center) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (packedBytes_ <= budget_) return;
    std::vector<std::pair<long long, ChunkPos>> order;
    order.reserve(entries_.size());
    for (const auto& [pos, e] : entries_) {
        if (e.held) continue;  // not packed yet: leave it, it is on its way
        const long long dx = pos.x - center.x, dz = pos.z - center.z;
        order.push_back({dx * dx + dz * dz, pos});
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });  // furthest first
    for (const auto& [d2, pos] : order) {
        if (packedBytes_ <= budget_) break;
        const auto it = entries_.find(pos);
        packedBytes_ -= it->second.packed.size();
        entries_.erase(it);
    }
}

void ChunkCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
    packedBytes_ = 0;
}

std::size_t ChunkCache::count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

std::size_t ChunkCache::packedBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return packedBytes_;
}

void ChunkCache::setBudget(std::size_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    budget_ = bytes;
}

}  // namespace falcon
