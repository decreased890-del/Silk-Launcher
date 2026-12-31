// How mobs come and go: the animals a chunk starts with, the monsters that appear where it is dark (NaturalSpawner, in a simpler form), and the ones that fade away.
#include "falcon/world/mob.hpp"

#include "falcon/render/mob_renderer.hpp"
#include "falcon/world/player.hpp"
#include "falcon/world/spawn_tables.hpp"
#include "falcon/worldgen/java_random.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace falcon {
namespace {

int fl(double v) { return static_cast<int>(std::floor(v)); }

// The lists without the game's biome data (a test's world): each dimension's monsters and the grassland's animals.
const std::vector<SpawnChoice>& fallback(int dimension, SpawnCategory category) {
    static const std::vector<SpawnChoice> overworld = {{"zombie", 95, 4, 4}, {"skeleton", 100, 4, 4}, {"creeper", 100, 4, 4}, {"spider", 100, 4, 4}, {"enderman", 10, 1, 4}};
    static const std::vector<SpawnChoice> nether = {{"zombified_piglin", 100, 2, 4}, {"ghast", 50, 1, 1}};
    static const std::vector<SpawnChoice> end = {{"enderman", 10, 4, 4}};
    static const std::vector<SpawnChoice> animals = {{"sheep", 12, 4, 4}, {"pig", 10, 4, 4}, {"chicken", 10, 4, 4}, {"cow", 8, 4, 4}};
    static const std::vector<SpawnChoice> none;
    if (category == SpawnCategory::Monster) return dimension == 1 ? nether : dimension == 2 ? end : overworld;
    return category == SpawnCategory::Creature && dimension == 0 ? animals : none;
}

// What the two structures with spawns of their own (their structure's spawn_overrides) give, told by what they are built of.
const std::vector<SpawnChoice>& fortressMonsters() {
    static const std::vector<SpawnChoice> list = {{"blaze", 10, 2, 3}, {"zombified_piglin", 5, 4, 4}, {"wither_skeleton", 8, 5, 5}, {"skeleton", 2, 5, 5}, {"magma_cube", 3, 4, 4}};
    return list;
}
const std::vector<SpawnChoice>& monumentMonsters() {
    static const std::vector<SpawnChoice> list = {{"guardian", 1, 2, 4}};
    return list;
}
const std::vector<SpawnChoice>& swampHutMonsters() {
    static const std::vector<SpawnChoice> list = {{"witch", 1, 1, 1}};
    return list;
}
const std::vector<SpawnChoice>& swampHutCreatures() {
    static const std::vector<SpawnChoice> list = {{"cat", 1, 1, 1}};
    return list;
}
const std::vector<SpawnChoice>& outpostMonsters() {
    static const std::vector<SpawnChoice> list = {{"pillager", 1, 1, 1}};
    return list;
}
const std::vector<SpawnChoice>& emptySpawns() {
    static const std::vector<SpawnChoice> list;
    return list;
}

const SpawnChoice& pickChoice(const std::vector<SpawnChoice>& list, float roll01) {
    int total = 0;
    for (const SpawnChoice& c : list) total += c.weight;
    int roll = std::min(total - 1, static_cast<int>(roll01 * static_cast<float>(total)));
    for (const SpawnChoice& c : list) {
        if (roll < c.weight) return c;
        roll -= c.weight;
    }
    return list.back();
}

// Which species stand on what (the game's <mob>_spawnable_on tags, in short).
bool spawnableOn(std::string_view species, std::string_view block) {
    if (species == "mooshroom") return block == "mycelium";
    if (species == "polar_bear" && (block == "ice" || block == "snow_block")) return true;
    if (species == "turtle" || species == "camel") return block == "sand" || (species == "camel" && block == "red_sand");
    if (species == "frog") return block == "grass_block" || block == "mud" || block == "moss_block";
    if (species == "armadillo") return block == "grass_block" || block == "red_sand" || block == "coarse_dirt" || block.ends_with("terracotta");
    if (species == "goat") return block == "grass_block" || block == "stone" || block == "snow_block" || block == "gravel";
    if (species == "parrot") return block == "grass_block" || block.ends_with("_leaves") || block.ends_with("_log");
    if (species == "rabbit") return block == "grass_block" || block == "sand" || block == "snow_block";
    if (species == "wolf" || species == "fox") return block == "grass_block" || block == "snow_block" || block == "podzol" || block == "coarse_dirt";
    if (species == "strider") return block == "lava";
    return block == "grass_block";
}

// The game's numbers for the natural spawner. Each mob category has a cap counted over the chunks a player's spawn area holds (17x17 chunks): 70 monsters, 10 animals. A mob
// never appears within 24 blocks of a player and never further than 128 (MobCategory.getDespawnDistance); one that is further than 128 away is gone at once, and one between 32
// and 128 blocks away may go on any tick past its 600th, one in 800 (Mob.checkDespawn).
// MobCategory's caps, in SpawnCategory's order.
constexpr int kCategoryCap[kSpawnCategories] = {70, 10, 15, 5, 5, 5, 20};
constexpr int kCapAreaChunks = 17 * 17;
constexpr int kSpawnChunkRadius = 8;
constexpr double kNearPlayer = 24.0;
constexpr double kDespawnDistance = 128.0;
constexpr double kNoDespawnDistance = 32.0;
constexpr int kNoDespawnAge = 600;
constexpr int kDespawnRoll = 800;

// A place a mob `rows` blocks tall can stand near (x, y, z): air, with a block that holds it up below, room for its body, and nothing liquid or dangerous. `y` is moved to the floor.
bool findFloor(const Level& level, int x, int& y, int z, int rows) {
    if (!level.isLoaded(x, z)) return false;
    const BlockRegistry& registry = blockRegistry();
    for (int tries = 0; tries < 12; ++tries) {
        if (mobBlocks(level.block(x, y, z))) {
            ++y;  // inside rock: climb out
            continue;
        }
        const Block below = level.block(x, y - 1, z);
        if (!mobBlocks(below)) {
            if (y <= kMinY + 1) return false;
            --y;  // in the air: down to the floor
            continue;
        }
        if (mobHazard(below)) return false;
        for (int i = 0; i < rows; ++i) {
            const Block b = level.block(x, y + i, z);
            if (mobBlocks(b) || mobHazard(b) || registry.state(b).has(kStateLiquid)) return false;
        }
        return true;
    }
    return false;
}

// Room for a mob that floats: a cube of air round it.
bool airAround(const Level& level, int x, int y, int z, int halfWidth, int rows) {
    for (int dx = -halfWidth; dx <= halfWidth; ++dx) {
        for (int dz = -halfWidth; dz <= halfWidth; ++dz) {
            if (!level.isLoaded(x + dx, z + dz)) return false;
            for (int dy = 0; dy < rows; ++dy) {
                const Block b = level.block(x + dx, y + dy, z + dz);
                if (mobBlocks(b) || mobHazard(b) || blockRegistry().state(b).has(kStateLiquid)) return false;
            }
        }
    }
    return true;
}

}  // namespace

// Places up to `count` mobs of a species round a point, each on a spot of its own within five blocks, by the rules of its category: in the dark, on
// its ground in the light, or in water. Returns how many were placed.
int Mobs::spawnGroup(const std::string& id, int count, int x, int y, int z, const MobTick& in, SpawnCategory category) {
    const MobSpecies* species = mobSpecies(id);
    if (species == nullptr) return 0;
    float w = 0.6f, h = 1.8f;
    (void)MobRenderer::sizeOf(id, w, h);
    const int rows = std::max(2, static_cast<int>(std::ceil(static_cast<double>(h) - 1.0e-6)));
    const bool flies = (species->traits & kMobFlies) != 0;
    const bool swims = category == SpawnCategory::Water || category == SpawnCategory::WaterAmbient || category == SpawnCategory::UndergroundWater ||
                       category == SpawnCategory::Axolotls || id == "drowned" || id == "guardian";
    const Level& level = *in.level;
    const BlockRegistry& registry = blockRegistry();
    int placed = 0;
    for (int i = 0; i < count * 2 && placed < count; ++i) {
        const int gx = x + (i == 0 ? 0 : randomInt(11) - 5), gz = z + (i == 0 ? 0 : randomInt(11) - 5);
        if (in.isChunkRendered && !in.isChunkRendered(chunkOf(gx), chunkOf(gz))) continue;
        int gy = y;
        if (swims) {
            if (!level.isLoaded(gx, gz) || !registry.state(level.block(gx, gy, gz)).has(kStateWater)) continue;
        } else if (flies) {
            if (!airAround(level, gx, gy, gz, 2, 4)) continue;
        } else if (!findFloor(level, gx, gy, gz, rows)) {
            continue;
        }
        const double dx = gx + 0.5 - in.player[0], dy = gy - in.player[1], dz = gz + 0.5 - in.player[2];
        if (dx * dx + dy * dy + dz * dz < 24.0 * 24.0) continue;  // (the game keeps 24 blocks clear round a player)
        int sky = 0, block = 0;
        if (host_.light) host_.light(gx, gy, gz, sky, block);
        std::string biome;
        if (in.biomeAt) (void)in.biomeAt(gx, gy, gz, biome);
        if (category == SpawnCategory::Monster) {
            if (id == "guardian") {
                if (!registry.state(level.block(gx, gy, gz)).has(kStateWater)) continue;
                if (sky > 0 && randomInt(20) != 0) continue;  // Guardian.checkGuardianSpawnRules: 1/20 if open to sky
            } else if (in.dimension == 0) {
                const int effective = std::max(0, sky - static_cast<int>(std::lround(in.darkSteps)));
                if (id == "slime") {
                    const bool swamp = biome.ends_with("swamp") && gy > 50 && gy < 70 && block <= randomInt(8);
                    const int scx = chunkOf(gx), scz = chunkOf(gz);
                    const std::int64_t slimeSeed =
                        (in.seed +
                         static_cast<std::int64_t>(static_cast<std::int32_t>(scx * scx * 4987142)) +
                         static_cast<std::int64_t>(static_cast<std::int32_t>(scx * 5947611)) +
                         static_cast<std::int64_t>(static_cast<std::int32_t>(scz * scz)) * 4392871LL +
                         static_cast<std::int64_t>(static_cast<std::int32_t>(scz * 389711))) ^ 987234911LL;
                    worldgen::JavaRandom sr(slimeSeed);
                    const bool deep = gy < 40 && sr.nextInt(10) == 0;
                    if (!swamp && !deep) continue;
                } else if (block > 0 || effective > randomInt(8)) {
                    continue;
                }
            } else if (in.dimension == 1) {
                if (id == "blaze" && block > 11) continue;
                if ((id == "wither_skeleton" || id == "skeleton") && block > 7) continue;
            } else if (in.dimension == 2 && block > 0) {
                continue;
            }
        } else if (category == SpawnCategory::Creature) {
            if (sky < 9 || (!flies && !spawnableOn(id, registry.type(level.block(gx, gy - 1, gz)).name))) continue;  // (Animal.isBrightEnoughToSpawn)
        } else if (category == SpawnCategory::Ambient) {
            if (gy >= 63 || block > 4) continue;  // (Bat.checkBatSpawnRules)
        } else if (category == SpawnCategory::UndergroundWater) {
            if (gy > 30 || sky > 0 || block > 0) continue;  // (GlowSquid.checkGlowSquidSpawnRules)
        } else if (category == SpawnCategory::Water || category == SpawnCategory::WaterAmbient) {
            if (gy < 50 || gy > 64) continue;  // (WaterAnimal.checkSurfaceWaterAnimalSpawnRules)
        }
        if (Mob* made = spawn(id, gx + 0.5, gy, gz + 0.5); made != nullptr) {
            ++placed;
            // Zombie.finalizeSpawn and AbstractPiglin's: one in twenty is a baby, and stays one.
            if ((id == "zombie" || id == "husk" || id == "drowned" || id == "zombie_villager" || id == "zombified_piglin" || id == "piglin") && randomInt(20) == 0) {
                made->equipment = {};
                setAge(made->id, kAnimalBabyAge);
            }
            if (id == "polar_bear" && placed > 1) setAge(made->id, kAnimalBabyAge);  // (PolarBear.finalizeSpawn: the rest of a group are cubs)
            if (id == "frog" || id == "pig" || id == "cow" || id == "chicken") {  // biome climate variants (26.3: dappled_forest -> cold)
                const bool warm = biome.ends_with("mangrove_swamp") || biome.ends_with("desert") || biome.find("jungle") != std::string::npos ||
                                  biome.find("savanna") != std::string::npos || biome.find("badlands") != std::string::npos;
                const bool cold = biome.find("snowy") != std::string::npos || biome.find("frozen") != std::string::npos ||
                                  biome.find("grove") != std::string::npos || biome.find("peaks") != std::string::npos ||
                                  biome.find("taiga") != std::string::npos || biome.find("dappled_forest") != std::string::npos;
                made->variant = warm ? 1 : cold ? 2 : 0;
            }
            // Spider.finalizeSpawn: one spider in a hundred carries a skeleton. Zombie.finalizeSpawn: one baby in twenty rides a chicken.
            const int madeId = made->id;
            if (id == "spider" && randomInt(100) == 0) {
                if (Mob* rider = spawn("skeleton", gx + 0.5, gy, gz + 0.5); rider != nullptr) rider->vehicle = madeId;
            } else if (made->baby() && (id == "zombie" || id == "husk" || id == "drowned" || id == "zombie_villager" || id == "zombified_piglin") && randomInt(20) == 0) {
                if (const Mob* chicken = spawn("chicken", gx + 0.5, gy, gz + 0.5); chicken != nullptr) {
                    const int chickenId = chicken->id;
                    if (Mob* rider = find(madeId)) rider->vehicle = chickenId;
                }
            }
        }
    }
    return placed;
}

void Mobs::despawn(const MobTick& in) {
    for (Mob& m : mobs_) {
        if (m.dead()) continue;
        if (m.species && (m.species->traits & kMobDragon) != 0) continue;
        if (m.leashed) continue;  // (Mob.checkDespawn: a leashed one stays)
        const int mcx = chunkOf(fl(m.x));
        const int mcz = chunkOf(fl(m.z));
        if (in.isChunkRendered && !in.isChunkRendered(mcx, mcz)) {
            if (m.tamed || m.persistent) continue;  // persistent/tamed mobs survive leaving render distance
            m.health = 0.0f;
            m.deathTime = 100;
            continue;
        }
        // WanderingTrader.maybeDespawn: forty minutes and it moves on.
        if (std::string_view(m.species->id) == "wandering_trader" && !m.persistent && m.age > 48000) {
            m.health = 0.0f;
            m.deathTime = 100;
            continue;
        }
        // (an animal stays, and so does a named, summoned or tamed one; bats and the water's creatures go like monsters do)
        if (m.persistent || m.tamed || m.carried != Block::Air || (m.species->kind != MobKind::Hostile && spawnCategoryOf(m.species->id) == SpawnCategory::Creature)) continue;
        const double dx = m.x - in.player[0], dy = m.y - in.player[1], dz = m.z - in.player[2];
        const double distSq = dx * dx + dy * dy + dz * dz;
        const double maxDist = in.renderDistance > 0 ? static_cast<double>(in.renderDistance) * 16.0 : kDespawnDistance;
        // Mob.checkDespawn: noActionTime counts the ticks a mob has spent with no player within 32 blocks. Past 600 of them, one tick in 800 sends it away — and at once
        // beyond 128 blocks (or beyond what Falcon has loaded and drawn).
        if (distSq < kNoDespawnDistance * kNoDespawnDistance) {
            m.idle = 0;
        } else {
            ++m.idle;
        }
        if (distSq > kDespawnDistance * kDespawnDistance || distSq > maxDist * maxDist || (m.idle > kNoDespawnAge && randomInt(kDespawnRoll) == 0)) {
            m.health = 0.0f;
            m.deathTime = 100;  // (gone: no drops, no sound)
        }
    }
}

// How many of the chunks round the player Falcon has loaded and drawn: the count the mob caps are scaled by (NaturalSpawner's spawnable chunk count).
int Mobs::spawnableChunks(const MobTick& in) const {
    if (in.level == nullptr) return 0;
    const int pcx = chunkOf(fl(in.player[0])), pcz = chunkOf(fl(in.player[2]));
    int count = 0;
    for (int cx = pcx - kSpawnChunkRadius; cx <= pcx + kSpawnChunkRadius; ++cx) {
        for (int cz = pcz - kSpawnChunkRadius; cz <= pcz + kSpawnChunkRadius; ++cz) {
            if (in.isChunkRendered && !in.isChunkRendered(cx, cz)) continue;
            if (!in.level->isLoaded(cx * 16, cz * 16)) continue;
            ++count;
        }
    }
    return count;
}

// The list a position draws from for a category: its biome's, or a structure's where one has its own.
const std::vector<SpawnChoice>* Mobs::spawnList(const MobTick& in, SpawnCategory category, int x, int y, int z) const {
    if (in.level != nullptr) {
        if (const Chunk* chunk = in.level->chunk({chunkOf(x), chunkOf(z)}); chunk != nullptr && chunk->metadata) {
            for (const ChunkStructureBox& box : chunk->metadata->structureBoxes) {
                if (x < box.x0 || x > box.x1 || y < box.y0 || y > box.y1 || z < box.z0 || z > box.z1) continue;
                if (box.structure == "ancient_city") return &emptySpawns();
                if (box.structure == "fortress" && category == SpawnCategory::Monster) return &fortressMonsters();
                if (box.structure == "monument") {
                    if (category == SpawnCategory::Monster) return &monumentMonsters();
                    if (category == SpawnCategory::Axolotls || category == SpawnCategory::UndergroundWater) return &emptySpawns();
                }
                if (box.structure == "swamp_hut") {
                    if (category == SpawnCategory::Monster) return &swampHutMonsters();
                    if (category == SpawnCategory::Creature) return &swampHutCreatures();
                }
                if (box.structure == "pillager_outpost" && category == SpawnCategory::Monster) return &outpostMonsters();
            }
        }
    }
    if (in.spawns == nullptr || !in.biomeAt) return &fallback(in.dimension, category);
    if (category == SpawnCategory::Monster && in.level != nullptr && in.level->isLoaded(x, z)) {
        for (int down = 0; down < 6 && y - down > kMinY; ++down) {
            const std::string_view below = blockRegistry().type(in.level->block(x, y - down - 1, z)).name;
            if (in.dimension == 1 && below == "nether_bricks") return &fortressMonsters();
            if (in.dimension == 0 && below.find("prismarine") != std::string_view::npos) return &monumentMonsters();
            if (below != "air" && below != "water") break;
        }
    }
    std::string biome;
    if (!in.biomeAt(x, y, z, biome)) return &fallback(in.dimension, category);
    return in.spawns->list(biome, category);
}

void Mobs::naturalSpawning(const MobTick& in) {
    if (!in.spawnMobs) return;
    const Level& level = *in.level;
    const int spawnable = spawnableChunks(in);
    if (spawnable <= 0) return;
    std::array<int, kSpawnCategories> alive{};
    for (const Mob& m : mobs_) {
        if (m.dead() || m.persistent) continue;
        ++alive[static_cast<std::size_t>(spawnCategoryOf(m.species->id))];
    }
    const BlockRegistry& registry = blockRegistry();
    // A place for a pack: a random chunk of the 17x17 round the player, a point in it (the game's ten-block spread), and a random height in the column, kept between 24 and
    // 128 blocks of the player (NaturalSpawner.isRightDistanceToPlayerAndSpawnPoint and isValidSpawnPostitionForType). A water category wants water there.
    const auto pickPos = [&](SpawnCategory category, int& x, int& y, int& z) {
        const bool water = category == SpawnCategory::Water || category == SpawnCategory::WaterAmbient || category == SpawnCategory::UndergroundWater ||
                           category == SpawnCategory::Axolotls;
        const int pcx = chunkOf(fl(in.player[0])), pcz = chunkOf(fl(in.player[2]));
        for (int tries = 0; tries < 4; ++tries) {
            const int cx = pcx + randomInt(2 * kSpawnChunkRadius + 1) - kSpawnChunkRadius;
            const int cz = pcz + randomInt(2 * kSpawnChunkRadius + 1) - kSpawnChunkRadius;
            // (not the frustum: the game spawns behind a player's back as readily as in front; isChunkRendered is the renderer's loaded radius)
            if (in.isChunkRendered && !in.isChunkRendered(cx, cz)) continue;
            if (!level.isLoaded(cx * 16, cz * 16)) continue;
            x = cx * 16 + randomInt(16);
            z = cz * 16 + randomInt(16);
            if (in.dimension == 1) {
                y = 1 + randomInt(120);
            } else if (in.dimension == 2) {
                y = 40 + randomInt(60);
            } else {
                const int top = host_.surfaceY ? host_.surfaceY(x, z) : 80;
                if (category == SpawnCategory::Creature) {
                    y = top;  // Surface animals spawn on the grass/surface layer rather than wasting rolls inside underground stone.
                } else if (category == SpawnCategory::Monster && randomInt(3) == 0) {
                    y = top;  // Give surface night spawns a healthy vanilla share alongside cave spawns.
                } else {
                    y = kMinY + 1 + randomInt(std::max(2, top + 2 - kMinY));
                }
            }
            if (water && !registry.state(level.block(x, y, z)).has(kStateWater)) continue;
            const double dx = x + 0.5 - in.player[0], dy = static_cast<double>(y) - in.player[1], dz = z + 0.5 - in.player[2];
            const double distSq = dx * dx + dy * dy + dz * dz;
            if (distSq <= kNearPlayer * kNearPlayer || distSq > kDespawnDistance * kDespawnDistance) continue;
            return true;
        }
        return false;
    };
    const auto attempt = [&](SpawnCategory category) {
        const int scaledCap = kCategoryCap[static_cast<std::size_t>(category)] * spawnable / kCapAreaChunks;
        if (alive[static_cast<std::size_t>(category)] >= scaledCap) return false;
        int x = 0, y = 0, z = 0;
        if (!pickPos(category, x, y, z)) return false;
        const std::vector<SpawnChoice>* list = spawnList(in, category, x, y, z);
        if (list == nullptr || list->empty()) return false;
        const SpawnChoice& choice = pickChoice(*list, random());
        const int count = choice.minGroup + randomInt(choice.maxGroup - choice.minGroup + 1);
        return spawnGroup(choice.id, count, x, y, z, in, category) > 0;
    };
    // Monsters spawn in Creative too (just like vanilla Minecraft Java) — they only skip aggroing creative players.
    if (in.spawnMonsters && in.difficulty > 0 && tickCount_ % 2 == 0) {
        for (int tries = 0; tries < 3; ++tries) {
            if (attempt(SpawnCategory::Monster)) break;
        }
    }
    // Bats and the water's creatures, one category every few ticks.
    if (tickCount_ % 8 == 1 && in.spawns != nullptr) {  // (only the biomes' data says where these live)
        constexpr SpawnCategory kOthers[5] = {SpawnCategory::Ambient, SpawnCategory::Axolotls, SpawnCategory::UndergroundWater, SpawnCategory::Water, SpawnCategory::WaterAmbient};
        (void)attempt(kOthers[(tickCount_ / 8) % 5]);
    }
    // Animals: the game's second pass, one tick in four hundred, for the occasional herd while the animal cap has room (NaturalSpawner.spawnFriendlies).
    if (randomInt(400) == 0) (void)attempt(SpawnCategory::Creature);
}

// The animals and structure inhabitants a chunk starts with (NaturalSpawner.spawnMobsForChunkGeneration):
// - Every newly populated chunk is scanned for generated structures (villages, witch huts, pillager outposts,
//   woodland mansions, ocean monuments, igloo basements, trial chambers, fortresses, bastions, end cities) so
//   their vanilla mobs spawn reliably once per structure.
// - In the Overworld, each chunk also has the vanilla 1-in-10 chance of a passive animal herd on the surface.
void Mobs::populateChunks(const MobTick& in) {
    if (tickCount_ % 10 != 0 || !in.spawnMobs) return;
    const Level& level = *in.level;
    const BlockRegistry& registry = blockRegistry();
    const int pcx = chunkOf(fl(in.player[0])), pcz = chunkOf(fl(in.player[2]));
    const int r = in.renderDistance > 0 ? std::min(in.renderDistance, 8) : 6;

    const auto countNear = [&](std::string_view speciesId, double wx, double wy, double wz, double radius) {
        const double r2 = radius * radius;
        int n = 0;
        for (const Mob& m : mobs_) {
            if (m.dead() || m.species == nullptr || m.species->id != speciesId) continue;
            const double dx = m.x - wx, dy = m.y - wy, dz = m.z - wz;
            if (dx * dx + dy * dy + dz * dz <= r2) ++n;
        }
        return n;
    };

    const auto findOpenSpot = [&](int bx, int by, int bz, bool water, double& ox, double& oy, double& oz) -> bool {
        const auto okCell = [&](int x, int y, int z) {
            if (y <= kMinY + 1 || y >= kMaxY - 2) return false;
            const Block feet = level.block(x, y, z);
            const Block head = level.block(x, y + 1, z);
            if (water) {
                return registry.state(feet).has(kStateWater) && registry.state(head).has(kStateWater);
            }
            const Block floor = level.block(x, y - 1, z);
            const bool solidFloor = !registry.isAir(floor) && !registry.state(floor).has(kStateWater) && !registry.state(floor).has(kStateLava);
            const bool clearFeet = registry.isAir(feet) || registry.type(feet).name.find("carpet") != std::string::npos;
            return solidFloor && clearFeet && registry.isAir(head);
        };
        if (okCell(bx, by, bz)) {
            ox = bx + 0.5; oy = static_cast<double>(by); oz = bz + 0.5;
            return true;
        }
        for (int rad = 1; rad <= 4; ++rad) {
            for (int tries = 0; tries < 8; ++tries) {
                const int dx = randomInt(rad * 2 + 1) - rad;
                const int dz = randomInt(rad * 2 + 1) - rad;
                for (int dy = -2; dy <= 2; ++dy) {
                    if (okCell(bx + dx, by + dy, bz + dz)) {
                        ox = bx + dx + 0.5;
                        oy = static_cast<double>(by + dy);
                        oz = bz + dz + 0.5;
                        return true;
                    }
                }
            }
        }
        return false;
    };

    const auto spawnStructureMobs = [&](const Chunk& chunk, int cx, int cz, bool onlyHostile) {
        const bool hostileAllowed = in.spawnMonsters && in.difficulty > 0;
        // First consume exact structure template/generator entities when ChunkMetadata recorded them.
        if (chunk.metadata && !chunk.metadata->entities.empty()) {
            bool hasMobEntity = false;
            for (const ChunkEntitySpawn& es : chunk.metadata->entities) {
                std::string sid = es.id;
                if (sid.starts_with("minecraft:")) sid.erase(0, 10);
                // Non-mob entities (item_frame, chest_minecart) are handled by GameSession.
                if (sid == "item_frame" || sid == "glow_item_frame" || sid == "chest_minecart" || sid == "painting") continue;
                const MobSpecies* sp = mobSpecies(sid);
                if (sp == nullptr) continue;
                hasMobEntity = true;
                if (onlyHostile && sp->kind != MobKind::Hostile) continue;
                if (sp->kind == MobKind::Hostile && !hostileAllowed) continue;
                if (countNear(sid, static_cast<int>(std::floor(es.x)), static_cast<int>(std::floor(es.y)), static_cast<int>(std::floor(es.z)), 4.0) > 0) continue;
                const bool persist = es.nbt.getBool("PersistenceRequired", true);
                if (Mob* m = spawn(sid, es.x, es.y, es.z, persist)) {
                    m->yaw = m->yawo = es.yaw;
                    if (sid == "cat" && es.nbt.getString("variant").find("all_black") != std::string::npos) {
                        m->variant = 10;
                    }
                }
            }
            if (hasMobEntity || onlyHostile) return;
        }
        if (onlyHostile) return;
        const int baseX = cx * 16;
        const int baseZ = cz * 16;
        bool hasBell = false;
        std::array<int, 3> bellPos{};
        bool hasVillageSeat = false;
        std::array<int, 3> seatPos{};
        bool hasWitchHut = false;
        std::array<int, 3> witchPos{};
        bool hasOutpost = false;
        std::array<int, 3> outpostPos{};
        bool hasMansion = false;
        std::array<int, 3> mansionPos{};
        bool hasMonument = false;
        std::array<int, 3> monumentPos{};
        bool hasIglooBasement = false;
        std::array<int, 3> iglooPos{};
        bool hasTrial = false;
        std::array<int, 3> trialPos{};
        bool hasFortressSpawner = false;
        std::array<int, 3> fortressPos{};
        bool hasBastion = false;
        std::array<int, 3> bastionPos{};
        bool hasEndCity = false;
        std::array<int, 3> endCityPos{};

        int darkOakCount = 0;
        int prismarineCount = 0;
        int purpurCount = 0;
        int blackstoneBrickCount = 0;

        const auto isInterestingBlock = [&](std::string_view name) {
            if (in.dimension == 0) {
                return name == "bell" || name == "composter" || name == "lectern" || name == "smithing_table" ||
                       name == "blast_furnace" || name == "smoker" || name == "cartography_table" ||
                       name == "fletching_table" || name == "grindstone" || name == "loom" || name == "stonecutter" ||
                       (name.size() > 4 && name.compare(name.size() - 4, 4, "_bed") == 0) ||
                       name == "cauldron" || name == "dark_oak_planks" || name == "dark_oak_log" ||
                       name == "white_banner" || name == "white_wall_banner" || name == "target" ||
                       name == "carved_pumpkin" || name == "red_carpet" || name == "white_carpet" ||
                       name == "sea_lantern" || name == "prismarine" || name == "prismarine_bricks" ||
                       name == "dark_prismarine" || name == "brewing_stand" || name == "trial_spawner";
            }
            if (in.dimension == 1) {
                return name == "spawner" || name == "gilded_blackstone" || name == "polished_blackstone_bricks";
            }
            return name == "purpur_block" || name == "purpur_pillar";
        };

        for (int s = 0; s < kSectionCount; ++s) {
            const SectionPtr& sec = chunk.sections[static_cast<std::size_t>(s)];
            if (!sec || sec->isUniform()) continue;
            if (sec->packing == Packing::Nibble || sec->packing == Packing::Byte) {
                bool anyInteresting = false;
                for (const Block pb : sec->palette) {
                    if (pb != Block::Air && isInterestingBlock(registry.type(pb).name)) {
                        anyInteresting = true;
                        break;
                    }
                }
                if (!anyInteresting) continue;
            }
            const int sy = kMinY + s * kSectionSize;
            for (int ly = 0; ly < kSectionSize; ++ly) {
                const int wy = sy + ly;
                for (int lz = 0; lz < kSectionSize; ++lz) {
                    const int wz = baseZ + lz;
                    for (int lx = 0; lx < kSectionSize; ++lx) {
                        const Block b = sec->at(lx, ly, lz);
                        if (b == Block::Air) continue;
                        const std::string_view name = registry.type(b).name;
                        const int wx = baseX + lx;
                        if (in.dimension == 0) {
                            if (name == "bell" && !hasBell) {
                                hasBell = true;
                                bellPos = {wx, wy, wz};
                            } else if (!hasVillageSeat &&
                                       (name == "composter" || name == "lectern" || name == "smithing_table" ||
                                        name == "blast_furnace" || name == "smoker" || name == "cartography_table" ||
                                        name == "fletching_table" || name == "grindstone" || name == "loom" ||
                                        name == "stonecutter" ||
                                        (name.size() > 4 && name.compare(name.size() - 4, 4, "_bed") == 0))) {
                                hasVillageSeat = true;
                                seatPos = {wx, wy + 1, wz};
                            } else if (name == "cauldron" && !hasWitchHut) {
                                const std::string_view below = registry.type(level.block(wx, wy - 1, wz)).name;
                                if (below == "spruce_planks") {
                                    hasWitchHut = true;
                                    witchPos = {wx, wy, wz};
                                }
                            } else if (name == "dark_oak_planks" || name == "dark_oak_log") {
                                ++darkOakCount;
                            } else if ((name == "white_banner" || name == "white_wall_banner" || name == "target" || name == "carved_pumpkin") && !hasOutpost) {
                                outpostPos = {wx, wy, wz};
                                hasOutpost = true;
                            } else if ((name == "red_carpet" || name == "white_carpet") && !hasMansion) {
                                const std::string_view below = registry.type(level.block(wx, wy - 1, wz)).name;
                                if (below == "dark_oak_planks" || below == "birch_planks" || below == "oak_planks") {
                                    hasMansion = true;
                                    mansionPos = {wx, wy, wz};
                                }
                            } else if (name == "sea_lantern" && !hasMonument) {
                                monumentPos = {wx, wy, wz};
                                hasMonument = true;
                            } else if (name == "prismarine" || name == "prismarine_bricks" || name == "dark_prismarine") {
                                ++prismarineCount;
                            } else if (name == "brewing_stand" && wy < 56 && !hasIglooBasement) {
                                hasIglooBasement = true;
                                iglooPos = {wx, wy, wz};
                            } else if (name == "trial_spawner" && !hasTrial) {
                                hasTrial = true;
                                trialPos = {wx, wy + 1, wz};
                            }
                        } else if (in.dimension == 1) {
                            if (name == "spawner" && !hasFortressSpawner) {
                                const std::string_view below = registry.type(level.block(wx, wy - 1, wz)).name;
                                if (below == "nether_bricks") {
                                    hasFortressSpawner = true;
                                    fortressPos = {wx, wy + 1, wz};
                                }
                            } else if (name == "gilded_blackstone" || name == "polished_blackstone_bricks") {
                                ++blackstoneBrickCount;
                                if (!hasBastion) {
                                    hasBastion = true;
                                    bastionPos = {wx, wy + 1, wz};
                                }
                            }
                        } else if (in.dimension == 2) {
                            if (name == "purpur_block" || name == "purpur_pillar") {
                                ++purpurCount;
                                if (!hasEndCity) {
                                    hasEndCity = true;
                                    endCityPos = {wx, wy + 1, wz};
                                }
                            }
                        }
                    }
                }
            }
        }

        double ox = 0.0, oy = 0.0, oz = 0.0;

        if (hasBell) {
            if (countNear("villager", bellPos[0], bellPos[1], bellPos[2], 40.0) < 10) {
                const int want = 2 + randomInt(2);
                for (int i = 0; i < want; ++i) {
                    if (findOpenSpot(bellPos[0], bellPos[1], bellPos[2], false, ox, oy, oz)) spawn("villager", ox, oy, oz, true);
                }
            }
            if (countNear("iron_golem", bellPos[0], bellPos[1], bellPos[2], 48.0) < 1) {
                if (findOpenSpot(bellPos[0], bellPos[1], bellPos[2], false, ox, oy, oz)) spawn("iron_golem", ox, oy, oz, true);
            }
            if (countNear("cat", bellPos[0], bellPos[1], bellPos[2], 40.0) < 3) {
                if (findOpenSpot(bellPos[0], bellPos[1], bellPos[2], false, ox, oy, oz)) spawn("cat", ox, oy, oz, true);
            }
        }
        if (hasVillageSeat && countNear("villager", seatPos[0], seatPos[1], seatPos[2], 32.0) < 8) {
            const int want = 1 + randomInt(2);
            for (int i = 0; i < want; ++i) {
                if (findOpenSpot(seatPos[0], seatPos[1], seatPos[2], false, ox, oy, oz)) spawn("villager", ox, oy, oz, true);
            }
            if (countNear("iron_golem", seatPos[0], seatPos[1], seatPos[2], 48.0) == 0 && randomInt(4) == 0) {
                if (findOpenSpot(seatPos[0], seatPos[1], seatPos[2], false, ox, oy, oz)) spawn("iron_golem", ox, oy, oz, true);
            }
        }
        if (hasWitchHut) {
            if (hostileAllowed && countNear("witch", witchPos[0], witchPos[1], witchPos[2], 24.0) == 0) {
                if (findOpenSpot(witchPos[0], witchPos[1], witchPos[2], false, ox, oy, oz)) spawn("witch", ox, oy, oz, true);
            }
            if (countNear("cat", witchPos[0], witchPos[1], witchPos[2], 24.0) == 0) {
                if (findOpenSpot(witchPos[0], witchPos[1], witchPos[2], false, ox, oy, oz)) spawn("cat", ox, oy, oz, true);
            }
        }
        if (hasOutpost && darkOakCount >= 12 && hostileAllowed && countNear("pillager", outpostPos[0], outpostPos[1], outpostPos[2], 48.0) < 6) {
            const int want = 3 + randomInt(3);
            for (int i = 0; i < want; ++i) {
                if (findOpenSpot(outpostPos[0], outpostPos[1], outpostPos[2], false, ox, oy, oz)) spawn("pillager", ox, oy, oz, true);
            }
        }
        if (hasMansion && darkOakCount >= 20 && hostileAllowed) {
            if (countNear("vindicator", mansionPos[0], mansionPos[1], mansionPos[2], 32.0) < 6) {
                const int want = 1 + randomInt(2);
                for (int i = 0; i < want; ++i) {
                    if (findOpenSpot(mansionPos[0], mansionPos[1], mansionPos[2], false, ox, oy, oz)) spawn("vindicator", ox, oy, oz, true);
                }
            }
            if (countNear("evoker", mansionPos[0], mansionPos[1], mansionPos[2], 40.0) < 2 && randomInt(3) == 0) {
                if (findOpenSpot(mansionPos[0], mansionPos[1], mansionPos[2], false, ox, oy, oz)) spawn("evoker", ox, oy, oz, true);
            }
        }
        if (hasMonument && prismarineCount >= 16 && hostileAllowed) {
            if (countNear("elder_guardian", monumentPos[0], monumentPos[1], monumentPos[2], 64.0) < 3) {
                if (findOpenSpot(monumentPos[0], monumentPos[1], monumentPos[2], true, ox, oy, oz)) spawn("elder_guardian", ox, oy, oz, true);
            }
            if (countNear("guardian", monumentPos[0], monumentPos[1], monumentPos[2], 48.0) < 8) {
                const int want = 2 + randomInt(2);
                for (int i = 0; i < want; ++i) {
                    if (findOpenSpot(monumentPos[0], monumentPos[1], monumentPos[2], true, ox, oy, oz)) spawn("guardian", ox, oy, oz, false);
                }
            }
        }
        if (hasIglooBasement) {
            if (countNear("villager", iglooPos[0], iglooPos[1], iglooPos[2], 16.0) == 0) {
                if (findOpenSpot(iglooPos[0], iglooPos[1], iglooPos[2], false, ox, oy, oz)) spawn("villager", ox, oy, oz, true);
            }
            if (hostileAllowed && countNear("zombie_villager", iglooPos[0], iglooPos[1], iglooPos[2], 16.0) == 0) {
                if (findOpenSpot(iglooPos[0], iglooPos[1], iglooPos[2], false, ox, oy, oz)) spawn("zombie_villager", ox, oy, oz, true);
            }
        }
        if (hasTrial && hostileAllowed && countNear("breeze", trialPos[0], trialPos[1], trialPos[2], 24.0) < 2) {
            if (findOpenSpot(trialPos[0], trialPos[1], trialPos[2], false, ox, oy, oz)) spawn("breeze", ox, oy, oz, false);
        }
        if (hasFortressSpawner && hostileAllowed) {
            if (countNear("blaze", fortressPos[0], fortressPos[1], fortressPos[2], 32.0) < 4) {
                for (int i = 0; i < 2; ++i) {
                    if (findOpenSpot(fortressPos[0], fortressPos[1], fortressPos[2], false, ox, oy, oz)) spawn("blaze", ox, oy, oz, false);
                }
            }
            if (countNear("wither_skeleton", fortressPos[0], fortressPos[1], fortressPos[2], 32.0) < 3) {
                if (findOpenSpot(fortressPos[0], fortressPos[1], fortressPos[2], false, ox, oy, oz)) spawn("wither_skeleton", ox, oy, oz, false);
            }
        }
        if (hasBastion && blackstoneBrickCount >= 24 && hostileAllowed) {
            if (countNear("piglin", bastionPos[0], bastionPos[1], bastionPos[2], 36.0) < 6) {
                for (int i = 0; i < 2; ++i) {
                    if (findOpenSpot(bastionPos[0], bastionPos[1], bastionPos[2], false, ox, oy, oz)) spawn("piglin", ox, oy, oz, true);
                }
            }
            if (countNear("piglin_brute", bastionPos[0], bastionPos[1], bastionPos[2], 40.0) < 2) {
                if (findOpenSpot(bastionPos[0], bastionPos[1], bastionPos[2], false, ox, oy, oz)) spawn("piglin_brute", ox, oy, oz, true);
            }
        }
        if (hasEndCity && purpurCount >= 18 && hostileAllowed && countNear("shulker", endCityPos[0], endCityPos[1], endCityPos[2], 32.0) < 5) {
            const int want = 1 + randomInt(2);
            for (int i = 0; i < want; ++i) {
                if (findOpenSpot(endCityPos[0], endCityPos[1], endCityPos[2], false, ox, oy, oz)) spawn("shulker", ox, oy, oz, true);
            }
        }
    };

    if (in.spawnMonsters && in.difficulty > 0 && !deferredHostile_.empty()) {
        for (auto it = deferredHostile_.begin(); it != deferredHostile_.end();) {
            const int dcx = it->first, dcz = it->second;
            if (const Chunk* chunk = level.chunk({dcx, dcz}); chunk != nullptr && chunk->light != nullptr) {
                spawnStructureMobs(*chunk, dcx, dcz, true);
                it = deferredHostile_.erase(it);
            } else {
                ++it;
            }
        }
    }

    for (int cx = pcx - r; cx <= pcx + r; ++cx) {
        for (int cz = pcz - r; cz <= pcz + r; ++cz) {
            if (in.isChunkRendered && !in.isChunkRendered(cx, cz)) continue;
            if (populated_.count({cx, cz}) != 0) continue;
            // (every neighbour has to be there too, so the herd's ground and the light are final)
            bool ready = true;
            for (int ox = -1; ox <= 1 && ready; ++ox) {
                for (int oz = -1; oz <= 1 && ready; ++oz) ready = level.chunk({cx + ox, cz + oz}) != nullptr && level.chunk({cx + ox, cz + oz})->light != nullptr;
            }
            if (!ready) continue;
            // Mark populated immediately so passive template mobs never re-spawn; defer only hostile template entities on Peaceful.
            const Chunk* chunk = level.chunk({cx, cz});
            const bool hostileBlocked = !(in.spawnMonsters && in.difficulty > 0);
            bool hasDeferredHostile = false;
            if (hostileBlocked && chunk && chunk->metadata) {
                for (const ChunkEntitySpawn& es : chunk->metadata->entities) {
                    std::string sid = es.id;
                    if (sid.starts_with("minecraft:")) sid.erase(0, 10);
                    if (const MobSpecies* sp = mobSpecies(sid); sp != nullptr && sp->kind == MobKind::Hostile) {
                        hasDeferredHostile = true;
                        break;
                    }
                }
            }
            populated_.emplace(cx, cz);
            if (hasDeferredHostile) deferredHostile_.emplace(cx, cz);
            if (chunk != nullptr) spawnStructureMobs(*chunk, cx, cz, false);
            if (in.dimension != 0 || random() >= 0.1f) continue;
            const int x = cx * 16 + randomInt(16), z = cz * 16 + randomInt(16);
            const int top = host_.surfaceY ? host_.surfaceY(x, z) : 80;
            const std::vector<SpawnChoice>* list = spawnList(in, SpawnCategory::Creature, x, top + 1, z);
            if (list == nullptr || list->empty()) continue;
            const SpawnChoice& choice = pickChoice(*list, random());
            spawnGroup(choice.id, choice.minGroup + randomInt(choice.maxGroup - choice.minGroup + 1), x, top + 2, z, in, SpawnCategory::Creature);
        }
    }
}

}  // namespace falcon
