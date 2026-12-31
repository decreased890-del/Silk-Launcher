#include "game_session_internal.hpp"
#include "falcon/util/log.hpp"
#include "falcon/world/item_registry.hpp"
#include "falcon/world/loot.hpp"
#include "falcon/world/redstone.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace falcon {

namespace {

bool isSpawnerBlock(const BlockRegistry& registry, Block b) { return registry.type(b).name == "spawner"; }

std::uint32_t hashPos(int x, int y, int z) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x9E3779B1u;
    h ^= static_cast<std::uint32_t>(y) * 0x85EBCA77u;
    h ^= static_cast<std::uint32_t>(z) * 0xC2B2AE3Du;
    h ^= h >> 15;
    return h;
}

}  // namespace

std::string GameSession::defaultSpawnerMob(int x, int y, int z) const {
    if (dimension_ == 1) return "blaze";  // (a fortress's blaze spawner; the Nether has no other natural spawner)
    if (dimension_ == 2) return "endermite";
    // A spawner's mob is the building's own (the game writes it in the block entity): the stronghold's rooms hold
    // silverfish, a mineshaft's cave spiders, and a dungeon's zombie, skeleton or spider is the random one. The
    // structure blocks around it are the clue here, since the chunk's decoration does not carry block entities.
    const Level& level = renderer_.level();
    bool stronghold = false, mineshaft = false;
    for (int dy = -3; dy <= 3 && !(stronghold && mineshaft); ++dy) {
        for (int dz = -4; dz <= 4 && !(stronghold && mineshaft); ++dz) {
            for (int dx = -4; dx <= 4; ++dx) {
                const Block block = level.block(x + dx, y + dy, z + dz);
                if (registry_->isAir(block)) continue;
                const std::string& name = registry_->type(registry_->state(block).block).name;
                if (name.find("stone_bricks") != std::string::npos || name == "iron_bars") {
                    stronghold = true;
                    break;
                }
                if (name == "oak_planks" || name == "oak_fence" || name == "rail" || name == "powered_rail" || name == "detector_rail") mineshaft = true;
            }
        }
    }
    if (stronghold) return "silverfish";
    if (mineshaft || (y < -8 && (hashPos(x, y, z) & 3u) == 0)) return "cave_spider";
    static constexpr const char* kOverworld[] = {"zombie", "skeleton", "spider"};
    return kOverworld[hashPos(x, y, z) % 3];
}

// BaseSpawner: the monster spawner block. Its state lives in the block storages (BlockStorage::spawner), so it is saved
// with the world like a chest's contents. A spawner block that the player has not touched (a fortress's blaze spawner,
// a dungeon's, a stronghold's) gets its mob the first time its chunk is searched for spawners.
// BaseSpawner.clientTick: smoke and flame about the cage while someone is within sixteen blocks.
void GameSession::tickSpawnerFlames() {
    for (const auto& [pos, storage] : storages_.all()) {
        if (storage->kind != StorageKind::Spawner) continue;
        const double dx = pos[0] + 0.5 - player_.x, dy = pos[1] + 0.5 - player_.y, dz = pos[2] + 0.5 - player_.z;
        if (dx * dx + dy * dy + dz * dz > 256.0 || !registry_ || registry_->type(renderer_.level().block(pos[0], pos[1], pos[2])).name != "spawner") continue;
        const double x = pos[0] + randomFloat(), y = pos[1] + randomFloat(), z = pos[2] + randomFloat();
        particles_.spawnNamed("smoke", x, y, z, 0.0, 0.0, 0.0);
        particles_.spawnNamed("flame", x, y, z, 0.0, 0.0, 0.0);
    }
}

void GameSession::tickSpawners() {
    tickSpawnerFlames();
    if (remote_ || !mobSim_ || !registry_) return;
    const Level& level = renderer_.level();
    const Block spawnerState = registry_->parse("spawner").value_or(Block::Air);
    const Block trialState = registry_->parse("trial_spawner").value_or(Block::Air);
    const std::uint16_t spawnerBlock = spawnerState == Block::Air ? 0 : registry_->state(spawnerState).block;
    const std::uint16_t trialBlock = trialState == Block::Air ? 0 : registry_->state(trialState).block;
    if (spawnerBlock == 0 && trialBlock == 0) return;
    // Search newly loaded chunks a few at a time. Only the heights where structures put spawners are walked.
    if (gameTime_ % 10 == 0) {
        const int pcx = chunkOf(static_cast<int>(std::floor(player_.x))), pcz = chunkOf(static_cast<int>(std::floor(player_.z)));
        const int reach = std::max(2, renderDistance() + 1);
        int scanned = 0;
        for (const auto& [cp, chunk] : level.chunks()) {
            if (scanned >= 8) break;
            if (chunk == nullptr) continue;
            if (std::abs(cp.x - pcx) > reach || std::abs(cp.z - pcz) > reach) continue;
            if (!spawnerScanned_.insert(cp).second) continue;
            ++scanned;
            const int sy0 = dimension_ == 1 ? 4 : (dimension_ == 2 ? 6 : 0);
            const int sy1 = dimension_ == 2 ? 11 : 11;
            std::array<Block, kSectionVolume> decoded{};
            for (int sy = sy0; sy <= sy1; ++sy) {
                const SectionPtr& sec = chunk->sections[static_cast<std::size_t>(sy)];
                if (sec == nullptr || sec->isUniform()) continue;
                sec->decode(decoded.data());
                for (int idx = 0; idx < kSectionVolume; ++idx) {
                    const std::uint16_t bid = registry_->state(decoded[static_cast<std::size_t>(idx)]).block;
                    if (bid != spawnerBlock && bid != trialBlock) continue;
                    const int lx = idx & 15, lz = (idx >> 4) & 15, ly = idx >> 8;
                    const std::array<int, 3> pos{cp.x * 16 + lx, kMinY + sy * 16 + ly, cp.z * 16 + lz};
                    if (spawnerBlock != 0 && bid == spawnerBlock) {
                        BlockStorage& storage = storages_.ensure(pos, StorageKind::Spawner);
                        if (storage.spawner.mob.empty()) storage.spawner.mob = defaultSpawnerMob(pos[0], pos[1], pos[2]);
                    } else if (trialBlock != 0 && bid == trialBlock) {
                        BlockStorage& storage = storages_.ensure(pos, StorageKind::TrialSpawner);
                        if (storage.trialSpawner.mob.empty()) {
                            static constexpr const char* kTrialMobs[] = {"breeze", "zombie", "skeleton", "bogged"};
                            storage.trialSpawner.mob = kTrialMobs[hashPos(pos[0], pos[1], pos[2]) % 4];
                            storage.trialSpawner.ominous = registry_->get(decoded[static_cast<std::size_t>(idx)], "ominous") == "true";
                        }
                    }
                }
            }
        }
    }
    tickTrialSpawners();
    tickEndCityEntities();
    // SculkShrieker warning-level decay (12000 ticks = 10 minutes without shrieking).
    if (shriekerWarningLevel_ > 0 && --shriekerDecayTicks_ <= 0) {
        --shriekerWarningLevel_;
        shriekerDecayTicks_ = shriekerWarningLevel_ > 0 ? 12000 : 0;
    }
    if (!gameRuleOn("spawner_blocks_work") || storages_.size() == 0) return;
    for (auto& [pos, allocation] : storages_.all()) {
        BlockStorage& storage = *allocation;
        if (storage.kind != StorageKind::Spawner) continue;
        if (!level.isLoaded(pos[0], pos[2])) continue;
        if (!isSpawnerBlock(*registry_, level.block(pos[0], pos[1], pos[2]))) continue;
        SpawnerState& sp = storage.spawner;
        static const bool logSpawners = std::getenv("FALCON_SPAWNER_LOG") != nullptr;
        if (sp.mob.empty() || mobSpecies(sp.mob) == nullptr) { sp.delay = 20; continue; }
        const double cx = pos[0] + 0.5, cy = pos[1] + 0.5, cz = pos[2] + 0.5;
        const double pdx = player_.x - cx, pdy = player_.eyeY() - cy, pdz = player_.z - cz;
        const bool near = pdx * pdx + pdy * pdy + pdz * pdz <= static_cast<double>(sp.requiredPlayerRange) * sp.requiredPlayerRange;
        if (logSpawners && gameTime_ % 20 == 0) falcon::log::line("spawner %d %d %d: %s delay %d near %d\n", pos[0], pos[1], pos[2], sp.mob.c_str(), sp.delay, near ? 1 : 0);
        if (!near) { if (sp.delay > 20) sp.delay = 20; continue; }
        if (sp.delay > 0) { --sp.delay; continue; }
        // Count the same kind within the spawner's reach: BaseSpawner.maxNearbyEntities.
        int nearby = 0;
        const double reach = sp.spawnRange + 2.0;
        for (const Mob& m : mobSim_->mobs()) {
            if (m.dead() || m.species == nullptr || sp.mob != m.species->id) continue;
            const double dx = m.x - cx, dy = m.y - cy, dz = m.z - cz;
            if (dx * dx + dy * dy + dz * dz <= reach * reach) ++nearby;
        }
        if (nearby < sp.maxNearby) {
            bool spawnedAny = false;
            for (int attempt = 0; attempt < sp.spawnCount; ++attempt) {
                const double sx = cx + (static_cast<double>(randomFloat()) - randomFloat()) * sp.spawnRange;
                const double sy = static_cast<double>(pos[1]) + (static_cast<double>(randomFloat()) - randomFloat()) * 2.0;
                const double sz = cz + (static_cast<double>(randomFloat()) - randomFloat()) * sp.spawnRange;
                const int bx = static_cast<int>(std::floor(sx)), by = static_cast<int>(std::floor(sy)), bz = static_cast<int>(std::floor(sz));
                if (by <= kMinY || by >= kMaxY - 2) continue;
                const Block feet = level.block(bx, by, bz), head = level.block(bx, by + 1, bz);
                if (!(registry_->isAir(feet) || registry_->state(feet).has(kStateReplaceable)) || !registry_->isAir(head)) continue;
                if (std::abs(sx - player_.x) < 0.8 && std::abs(sz - player_.z) < 0.8 && std::abs(sy - player_.y) < 1.8) continue;
                // Vanilla Monster / Blaze spawner light-level checks.
                int sky = 0, blk = 0;
                renderer_.lightAt(bx, by, bz, sky, blk);
                const bool isBlaze = sp.mob == "blaze";
                const bool isPassive = sp.mob == "pig" || sp.mob == "cow" || sp.mob == "sheep" || sp.mob == "chicken";
                if (!isPassive && (isBlaze ? (blk > 11) : (blk > 0 || sky > 7))) continue;
                Mob* mob = mobSim_->spawn(sp.mob, sx, sy, sz, false);
                if (mob == nullptr) break;
                mob->yaw = mob->yawo = static_cast<float>(randomFloat() * 360.0 - 180.0);
                spawnedAny = true;
                if (logSpawners) falcon::log::line("spawner spawned %s at %.1f %.1f %.1f\n", sp.mob.c_str(), sx, sy, sz);
            }
            if (spawnedAny) {
                const std::array<double, 3> where = {cx, cy, cz};
                playWorldSound("entity." + sp.mob + ".ambient", SoundSource::Hostile, 1.0f, 0.8f + randomFloat() * 0.4f, &where);
                for (int i = 0; i < 8; ++i) {
                    const double ox = (randomFloat() - 0.5) * 1.2, oy = (randomFloat() - 0.5) * 1.2, oz = (randomFloat() - 0.5) * 1.2;
                    particles_.spawnNamed("smoke", cx + ox, cy + oy, cz + oz, ox * 0.1, oy * 0.1, oz * 0.1, true);
                }
            }
        }
        sp.delay = 200 + static_cast<int>(randomFloat() * 601.0f);  // BaseSpawner: minSpawnDelay 200, maxSpawnDelay 800
    }
}

void GameSession::triggerSculkShrieker(int x, int y, int z) {
    if (remote_ || !registry_) return;
    const Block b = renderer_.level().block(x, y, z);
    if (registry_->type(b).name != "sculk_shrieker" || registry_->get(b, "shrieking") == "true") return;
    setBlock(x, y, z, registry_->with(b, "shrieking", "true"));
    const std::array<double, 3> at = {x + 0.5, y + 0.5, z + 0.5};
    playWorldSound("block.sculk_shrieker.shriek", SoundSource::Blocks, 2.0f, 0.6f + randomFloat() * 0.4f, &at);
    particles_.spawnNamed("shriek", at[0], at[1] + 0.4, at[2], 0.0, 0.05, 0.0);
    if (registry_->get(b, "can_summon") != "true" || difficulty_ == 0) return;
    addEffect("darkness", 260, 0);
    shriekerWarningLevel_ = std::min(4, shriekerWarningLevel_ + 1);
    shriekerDecayTicks_ = 12000;
    if (shriekerWarningLevel_ >= 4 && gameRuleOn("spawn_wardens") && mobSim_) {
        bool alreadyNear = false;
        for (const Mob& m : mobSim_->mobs()) {
            if (m.dead() || m.species == nullptr || std::string_view(m.species->id) != "warden") continue;
            const double dx = m.x - at[0], dy = m.y - at[1], dz = m.z - at[2];
            if (dx * dx + dy * dy + dz * dz <= 48.0 * 48.0) {
                alreadyNear = true;
                break;
            }
        }
        if (!alreadyNear) {
            for (int tries = 0; tries < 20; ++tries) {
                const int sx = x + randomInt(11) - 5;
                const int sz = z + randomInt(11) - 5;
                const int sy = y + randomInt(5) - 2;
                if (sy <= kMinY || sy >= kMaxY - 3) continue;
                const Block ground = renderer_.level().block(sx, sy - 1, sz);
                const Block feet = renderer_.level().block(sx, sy, sz);
                const Block head = renderer_.level().block(sx, sy + 1, sz);
                if (!registry_->state(ground).has(kStateFullCollision) || !registry_->isAir(feet) || !registry_->isAir(head)) continue;
                if (Mob* w = mobSim_->spawn("warden", sx + 0.5, sy, sz + 0.5, true)) {
                    w->angry = true;
                    w->target = 1;
                    playWorldSound("entity.warden.emerge", SoundSource::Hostile, 5.0f, 1.0f, &at);
                    shriekerWarningLevel_ = 0;
                    shriekerDecayTicks_ = 0;
                }
                break;
            }
        }
    }
}

void GameSession::onWorldVibration(int x, int y, int z, int frequency) {
    if (remote_ || !registry_ || frequency <= 0) return;
    // Alert nearby Wardens within 16 blocks.
    if (mobSim_) {
        for (Mob& m : mobSim_->mobs()) {
            if (m.dead() || m.species == nullptr || std::string_view(m.species->id) != "warden") continue;
            const double dx = m.x - (x + 0.5), dy = m.y - (y + 0.5), dz = m.z - (z + 0.5);
            if (dx * dx + dy * dy + dz * dz <= 16.0 * 16.0) {
                m.angry = true;
                m.target = 1;
            }
        }
    }
    // Only significant player-like vibrations trigger a nearby sculk shrieker (within 8 blocks).
    if (frequency >= vibration::entityDamage) {
        const Level& lvl = renderer_.level();
        for (int dy = -6; dy <= 6; ++dy) {
            for (int dz = -6; dz <= 6; ++dz) {
                for (int dx = -6; dx <= 6; ++dx) {
                    if (dx * dx + dy * dy + dz * dz > 64) continue;
                    const int bx = x + dx, by = y + dy, bz = z + dz;
                    if (!lvl.isLoaded(bx, bz)) continue;
                    const Block b = lvl.block(bx, by, bz);
                    if (registry_->type(b).name == "sculk_shrieker" && registry_->get(b, "shrieking") == "false") {
                        triggerSculkShrieker(bx, by, bz);
                        return;
                    }
                }
            }
        }
    }
}

bool GameSession::trySculkCatalystAbsorb(int points, double x, double y, double z) {
    if (remote_ || !registry_ || points <= 0) return false;
    const Level& lvl = renderer_.level();
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y)), cz = static_cast<int>(std::floor(z));
    int bestX = 0, bestY = 0, bestZ = 0;
    int bestD2 = 65;  // strictly within 8 blocks (radius^2 = 64)
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dz = -8; dz <= 8; ++dz) {
            for (int dx = -8; dx <= 8; ++dx) {
                const int d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= bestD2) continue;
                const int bx = cx + dx, by = cy + dy, bz = cz + dz;
                if (!lvl.isLoaded(bx, bz)) continue;
                if (registry_->type(lvl.block(bx, by, bz)).name == "sculk_catalyst") {
                    bestD2 = d2;
                    bestX = bx;
                    bestY = by;
                    bestZ = bz;
                }
            }
        }
    }
    if (bestD2 > 64) return false;
    const Block catalyst = lvl.block(bestX, bestY, bestZ);
    if (registry_->get(catalyst, "bloom") == "false") setBlock(bestX, bestY, bestZ, registry_->with(catalyst, "bloom", "true"));
    const std::array<double, 3> at = {bestX + 0.5, bestY + 0.9, bestZ + 0.5};
    playWorldSound("block.sculk_catalyst.bloom", SoundSource::Blocks, 2.0f, 0.6f + randomFloat() * 0.4f, &at);
    for (int i = 0; i < 6; ++i) particles_.spawnNamed("sculk_soul", at[0] + (randomFloat() - 0.5) * 0.6, at[1], at[2] + (randomFloat() - 0.5) * 0.6, 0.0, 0.06, 0.0);
    // Spread sculk over replaceable blocks around the death point proportional to XP absorbed.
    const Block sculkBlock = registry_->parse("sculk").value_or(Block::Air);
    if (sculkBlock != Block::Air) {
        int remaining = std::clamp(points, 1, 24);
        const auto isSculkReplaceable = [](std::string_view n) {
            return n == "stone" || n == "deepslate" || n == "dirt" || n == "grass_block" || n == "coarse_dirt" ||
                   n == "gravel" || n == "sand" || n == "tuff" || n == "andesite" || n == "diorite" || n == "granite" ||
                   n == "calcite" || n == "netherrack" || n == "soul_sand" || n == "soul_soil" || n == "end_stone" ||
                   n == "mud" || n == "clay";
        };
        for (int tries = 0; tries < remaining * 3 && remaining > 0; ++tries) {
            const int rx = cx + randomInt(5) - 2;
            const int ry = cy + randomInt(3) - 1;
            const int rz = cz + randomInt(5) - 2;
            if (!lvl.isLoaded(rx, rz)) continue;
            if (isSculkReplaceable(registry_->type(lvl.block(rx, ry, rz)).name)) {
                setBlock(rx, ry, rz, sculkBlock);
                --remaining;
            }
        }
    }
    return true;
}

void GameSession::unpackContainerLoot(int x, int y, int z, BlockStorage& storage) {
    if (remote_ || storage.looted || !loot_ || !registry_) return;
    // Never populate player-placed chests/barrels (WorldEdits records every player placement).
    if (edits_ && edits_->get(x, y, z, Block::Air) != Block::Air) {
        storage.looted = true;
        return;
    }
    for (int i = 0; i < storage.items.size(); ++i) {
        if (!storage.items.item(i).isEmpty()) {
            storage.looted = true;
            return;
        }
    }
    // Scan surrounding blocks (radius 4) to identify the structure this container belongs to.
    const Level& lvl = renderer_.level();
    bool purpur = false, netherBrick = false, blackstone = false, sandstone = false, mossy = false;
    bool stoneBricks = false, darkOak = false, spawner = false, snow = false, deepslate = false;
    bool copper = false, wool = false, sandAbove = false, prismarine = false;
    for (int dy = -2; dy <= 3; ++dy) {
        for (int dz = -4; dz <= 4; ++dz) {
            for (int dx = -4; dx <= 4; ++dx) {
                if (!lvl.isLoaded(x + dx, z + dz)) continue;
                const std::string& n = registry_->type(lvl.block(x + dx, y + dy, z + dz)).name;
                if (n == "air" || n == "cave_air" || n == "water") continue;
                if (dx == 0 && dz == 0 && dy > 0 && n == "sand") sandAbove = true;
                if (n == "purpur_block" || n == "purpur_pillar") purpur = true;
                else if (n == "nether_bricks") netherBrick = true;
                else if (n == "polished_blackstone_bricks" || n == "gilded_blackstone") blackstone = true;
                else if (n == "cut_sandstone" || n == "chiseled_sandstone") sandstone = true;
                else if (n == "mossy_cobblestone") mossy = true;
                else if (n == "stone_bricks" || n == "cracked_stone_bricks") stoneBricks = true;
                else if (n == "dark_oak_planks") darkOak = true;
                else if (n == "spawner") spawner = true;
                else if (n == "snow_block") snow = true;
                else if (n == "reinforced_deepslate" || n == "polished_deepslate" || n == "deepslate_bricks") deepslate = true;
                else if (n.find("copper") != std::string::npos || n == "tuff_bricks") copper = true;
                else if (n.ends_with("_wool") || n == "campfire") wool = true;
                else if (n == "prismarine_bricks") prismarine = true;
            }
        }
    }
    const char* table = nullptr;
    if (dimension_ == 2 && purpur) table = "chests/end_city_treasure";
    else if (dimension_ == 1 && blackstone) table = "chests/bastion_treasure";
    else if (dimension_ == 1 && netherBrick) table = "chests/nether_bridge";
    else if (dimension_ == 0) {
        if (copper && y < 40) table = "chests/trial_chambers/supply";
        else if (deepslate && y < -20) table = "chests/ancient_city";
        else if (spawner) table = "chests/simple_dungeon";
        else if (sandAbove && y >= 55 && y <= 66) table = "chests/buried_treasure";
        else if (sandstone && y >= 58) table = "chests/desert_pyramid";
        else if (mossy && y >= 60) table = "chests/jungle_temple";
        else if (darkOak && y >= 60) table = "chests/woodland_mansion";
        else if (stoneBricks && y < 50) table = "chests/stronghold_corridor";
        else if (snow && y >= 50) table = "chests/igloo_chest";
        else if (wool && y >= 60) table = "chests/village/village_plains_house";
        else if (prismarine) table = "chests/underwater_ruin_big";
    }
    storage.looted = true;
    if (table == nullptr) return;
    loot_->setEnchantments(enchantments());
    std::mt19937 gen(static_cast<std::mt19937::result_type>(static_cast<std::uint64_t>(info_.seed) ^ hashPos(x, y, z)));
    std::vector<ItemStack> rolled = loot_->roll(table, gen, lootLuck());
    if (rolled.empty()) return;
    std::vector<int> slots;
    slots.reserve(static_cast<std::size_t>(storage.items.size()));
    for (int i = 0; i < storage.items.size(); ++i) slots.push_back(i);
    std::shuffle(slots.begin(), slots.end(), gen);
    std::size_t cursor = 0;
    for (ItemStack& st : rolled) {
        if (st.isEmpty() || cursor >= slots.size()) continue;
        storage.items.item(slots[cursor++]) = std::move(st);
    }
}

bool GameSession::useVault(int x, int y, int z) {
    if (remote_ || !registry_ || !loot_) return false;
    const Block b = renderer_.level().block(x, y, z);
    if (registry_->type(b).name != "vault") return false;
    const bool ominous = registry_->get(b, "ominous") == "true";
    const char* keyName = ominous ? "ominous_trial_key" : "trial_key";
    ItemStack& held = inventory_.item(inventory_.selected);
    const std::array<double, 3> at = {x + 0.5, y + 0.6, z + 0.5};
    if (held.isEmpty() || held.type().name != keyName) {
        playWorldSound("block.vault.reject_rewarded_player", SoundSource::Blocks, 1.0f, 1.0f, &at);
        return true;
    }
    BlockStorage& st = storages_.ensure({x, y, z}, StorageKind::Vault);
    st.vault.ominous = ominous;
    if (st.vault.rewarded) {
        playWorldSound("block.vault.reject_rewarded_player", SoundSource::Blocks, 1.0f, 1.0f, &at);
        return true;
    }
    if (!creative()) {
        --held.count;
        if (held.count <= 0) held = ItemStack();
    }
    st.vault.rewarded = true;
    setBlock(x, y, z, registry_->with(b, "vault_state", "inactive"));
    playWorldSound("block.vault.open_shutter", SoundSource::Blocks, 1.0f, 1.0f, &at);
    loot_->setEnchantments(enchantments());
    std::mt19937 gen(static_cast<std::mt19937::result_type>(static_cast<std::uint64_t>(info_.seed) ^ hashPos(x, y, z)));
    const char* table = ominous ? "chests/trial_chambers/reward_ominous" : "chests/trial_chambers/reward";
    for (ItemStack& reward : loot_->roll(table, gen, lootLuck())) {
        if (reward.isEmpty()) continue;
        itemEntities_.spawn(std::move(reward), at[0], at[1] + 0.5, at[2], (randomFloat() - 0.5) * 0.15, 0.25, (randomFloat() - 0.5) * 0.15, 10, randomFloat() * 6.2831855f);
    }
    playWorldSound("block.vault.eject_item", SoundSource::Blocks, 1.0f, 0.9f + randomFloat() * 0.2f, &at);
    return true;
}

void GameSession::tickTrialSpawners() {
    if (remote_ || !mobSim_ || !registry_ || !gameRuleOn("spawner_blocks_work")) return;
    const Level& level = renderer_.level();
    for (auto& [pos, allocation] : storages_.all()) {
        BlockStorage& storage = *allocation;
        if (storage.kind != StorageKind::TrialSpawner) continue;
        if (!level.isLoaded(pos[0], pos[2])) continue;
        const Block b = level.block(pos[0], pos[1], pos[2]);
        if (registry_->type(b).name != "trial_spawner") continue;
        TrialSpawnerState& ts = storage.trialSpawner;
        const double cx = pos[0] + 0.5, cy = pos[1] + 0.5, cz = pos[2] + 0.5;
        const double dx = player_.x - cx, dy = player_.eyeY() - cy, dz = player_.z - cz;
        const bool inRange = dx * dx + dy * dy + dz * dz <= 14.0 * 14.0;
        if (ts.cooldownTicks > 0) {
            --ts.cooldownTicks;
            if (ts.cooldownTicks == 0) setBlock(pos[0], pos[1], pos[2], registry_->with(b, "trial_spawner_state", "waiting_for_players"));
            continue;
        }
        // Convert Bad Omen -> Trial Omen when entering an active/waiting trial spawner's reach.
        if (inRange && hasEffect("bad_omen")) {
            const int amp = std::max(0, effectAmplifier("bad_omen"));
            removeEffect("bad_omen");
            addEffect("trial_omen", 18000 * (amp + 1), 0);
        }
        if (inRange && hasEffect("trial_omen") && !ts.ominous) {
            ts.ominous = true;
            setBlock(pos[0], pos[1], pos[2], registry_->with(b, "ominous", "true"));
        }
        std::erase_if(ts.spawnedIds, [this](int id) {
            const Mob* m = mobSim_->find(id);
            return m == nullptr || m->dead();
        });
        if (ts.totalMobs == 0) {
            if (!inRange) continue;
            ts.totalMobs = ts.ominous ? 5 : 3;
            ts.remainingToSpawn = ts.totalMobs;
            ts.spawnDelay = 20;
            setBlock(pos[0], pos[1], pos[2], registry_->with(b, "trial_spawner_state", "active"));
        }
        if (ts.remainingToSpawn > 0 && --ts.spawnDelay <= 0) {
            ts.spawnDelay = 40;
            const std::string& mobId = ts.mob.empty() ? std::string("breeze") : ts.mob;
            const double sx = cx + (randomFloat() - 0.5) * 6.0;
            const double sz = cz + (randomFloat() - 0.5) * 6.0;
            if (Mob* m = mobSim_->spawn(mobId, sx, pos[1] + 0.2, sz, true)) {
                ts.spawnedIds.push_back(m->id);
                --ts.remainingToSpawn;
                const std::array<double, 3> at = {sx, pos[1] + 0.5, sz};
                playWorldSound("block.trial_spawner.spawn_mob", SoundSource::Blocks, 1.0f, 1.0f, &at);
            }
        }
        if (ts.remainingToSpawn == 0 && ts.spawnedIds.empty()) {
            const std::array<double, 3> at = {cx, cy + 0.8, cz};
            const char* keyId = ts.ominous ? "ominous_trial_key" : "trial_key";
            if (const auto keyItem = itemRegistry().find(keyId)) {
                itemEntities_.spawn(ItemStack(*keyItem, 1), at[0], at[1], at[2], (randomFloat() - 0.5) * 0.1, 0.25, (randomFloat() - 0.5) * 0.1, 10, 0.0f);
            }
            if (loot_) {
                std::mt19937 gen(static_cast<std::mt19937::result_type>(static_cast<std::uint64_t>(info_.seed) ^ hashPos(pos[0], pos[1], pos[2])));
                for (ItemStack& reward : loot_->roll("spawners/trial_chamber/consumables", gen, lootLuck())) {
                    if (!reward.isEmpty()) itemEntities_.spawn(std::move(reward), at[0], at[1], at[2], (randomFloat() - 0.5) * 0.15, 0.25, (randomFloat() - 0.5) * 0.15, 10, 0.0f);
                }
            }
            playWorldSound("block.trial_spawner.eject_item", SoundSource::Blocks, 1.0f, 1.0f, &at);
            ts.totalMobs = 0;
            ts.cooldownTicks = 36000;  // 30 minutes vanilla cooldown
            setBlock(pos[0], pos[1], pos[2], registry_->with(b, "trial_spawner_state", "cooldown"));
        }
    }
}

void GameSession::tickEndCityEntities() {
    if (remote_ || dimension_ != 2 || !registry_ || (gameTime_ % 20) != 0) return;
    const auto elytra = itemRegistry().find("elytra");
    if (!elytra) return;
    const Level& level = renderer_.level();
    const Block purpurState = registry_->parse("purpur_block").value_or(Block::Air);
    const Block brewState = registry_->parse("brewing_stand").value_or(Block::Air);
    if (purpurState == Block::Air || brewState == Block::Air) return;
    const std::uint16_t purpurId = registry_->state(purpurState).block;
    const std::uint16_t brewId = registry_->state(brewState).block;
    const int pcx = chunkOf(static_cast<int>(std::floor(player_.x))), pcz = chunkOf(static_cast<int>(std::floor(player_.z)));
    const int reach = std::max(2, renderDistance());
    int scanned = 0;
    for (const auto& [cp, chunk] : level.chunks()) {
        if (scanned >= 4) break;
        if (!chunk || std::abs(cp.x - pcx) > reach || std::abs(cp.z - pcz) > reach) continue;
        if (!endCityScanned_.insert(cp).second) continue;
        ++scanned;
        int purpurCount = 0;
        std::optional<std::array<int, 3>> shipStand;
        std::array<Block, kSectionVolume> decoded{};
        for (int sy = 4; sy < 16; ++sy) {
            const SectionPtr& sec = chunk->sections[static_cast<std::size_t>(sy)];
            if (!sec || sec->isUniform()) continue;
            sec->decode(decoded.data());
            for (int idx = 0; idx < kSectionVolume; ++idx) {
                const std::uint16_t bid = registry_->state(decoded[static_cast<std::size_t>(idx)]).block;
                if (bid == purpurId) ++purpurCount;
                else if (bid == brewId && !shipStand) {
                    const int lx = idx & 15, lz = (idx >> 4) & 15, ly = idx >> 8;
                    shipStand = std::array<int, 3>{cp.x * 16 + lx, kMinY + sy * 16 + ly, cp.z * 16 + lz};
                }
            }
        }
        // End City ships uniquely pair dense purpur blocks with a brewing stand right next to the elytra item frame.
        if (purpurCount < 20 || !shipStand) continue;
        const auto [bx, by, bz] = *shipStand;
        bool exists = false;
        for (const LocalHanging& h : localHangings_) {
            if (std::abs(h.x - bx) <= 10 && std::abs(h.y - by) <= 6 && std::abs(h.z - bz) <= 10) {
                exists = true;
                break;
            }
        }
        if (exists) continue;
        // Find an adjacent wall face beside the ship's treasure room to mount the Elytra item frame cleanly.
        static constexpr int kWallDx[4] = {0, 1, 0, -1};
        static constexpr int kWallDz[4] = {-1, 0, 1, 0};
        for (int facing = 0; facing < 4; ++facing) {
            for (int dist = 1; dist <= 3; ++dist) {
                const int fx = bx - kWallDx[facing] * dist;
                const int fz = bz - kWallDz[facing] * dist;
                const Block cell = level.block(fx, by, fz);
                const Block wall = level.block(fx + kWallDx[facing], by, fz + kWallDz[facing]);
                if (registry_->isAir(cell) && registry_->state(wall).has(kStateFullCollision)) {
                    LocalHanging frame;
                    frame.frame = true;
                    frame.glow = false;
                    frame.x = fx;
                    frame.y = by;
                    frame.z = fz;
                    frame.facing = facing;
                    frame.rotation = 0;
                    frame.item = ItemStack(*elytra, 1);
                    frame.id = nextHangingId_++;
                    localHangings_.push_back(std::move(frame));
                    return;
                }
            }
        }
    }
}

}  // namespace falcon
