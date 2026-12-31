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
                if (name == "oak_planks" || name == "oak_fence" || name == "dark_oak_planks" || name == "dark_oak_fence" ||
                    name == "rail" || name == "powered_rail" || name == "detector_rail") mineshaft = true;
            }
        }
    }
    if (stronghold) return "silverfish";
    if (mineshaft || (y < -8 && (hashPos(x, y, z) & 3u) == 0)) return "cave_spider";
    // Vanilla dungeon weights: 50% zombie, 25% skeleton, 25% spider.
    static constexpr const char* kOverworld[] = {"zombie", "zombie", "skeleton", "spider"};
    return kOverworld[hashPos(x, y, z) & 3u];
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
            // Sync exact structure block-entity NBT (LootTable, SpawnData, TrialSpawner, Vault) into BlockStorages.
            if (chunk->metadata) {
                for (const ChunkBlockEntity& be : chunk->metadata->blockEntities) {
                    const std::array<int, 3> bpos{be.x, be.y, be.z};
                    const Block blk = level.block(be.x, be.y, be.z);
                    const std::string& bname = registry_->type(blk).name;
                    if (bname == "spawner") {
                        BlockStorage& st = storages_.ensure(bpos, StorageKind::Spawner);
                        if (st.spawner.mob.empty()) {
                            if (const NbtTag* sd = be.nbt.get("SpawnData")) {
                                if (const NbtTag* ent = sd->get("entity")) {
                                    std::string mid = ent->getString("id");
                                    if (mid.starts_with("minecraft:")) mid.erase(0, 10);
                                    if (!mid.empty()) st.spawner.mob = std::move(mid);
                                }
                            }
                            if (st.spawner.mob.empty()) st.spawner.mob = defaultSpawnerMob(be.x, be.y, be.z);
                        }
                    } else if (bname == "trial_spawner") {
                        BlockStorage& st = storages_.ensure(bpos, StorageKind::TrialSpawner);
                        st.trialSpawner.ominous = registry_->get(blk, "ominous") == "true";
                        if (const NbtTag* cfg = be.nbt.get(st.trialSpawner.ominous ? "ominous_config" : "normal_config")) {
                            st.trialSpawner.configuredTotal = static_cast<int>(cfg->getInt("total_mobs", st.trialSpawner.configuredTotal));
                            st.trialSpawner.simultaneousMobs = static_cast<int>(cfg->getInt("simultaneous_mobs", st.trialSpawner.simultaneousMobs));
                            if (const NbtTag* sd = cfg->get("spawn_potentials"); sd != nullptr && !sd->items.empty()) {
                                if (const NbtTag* data = sd->items[0].get("data")) {
                                    if (const NbtTag* ent = data->get("entity")) {
                                        std::string mid = ent->getString("id");
                                        if (mid.starts_with("minecraft:")) mid.erase(0, 10);
                                        if (!mid.empty()) st.trialSpawner.mob = std::move(mid);
                                    }
                                }
                            }
                            if (const NbtTag* lts = cfg->get("loot_tables_to_eject"); lts != nullptr && !lts->items.empty()) {
                                const std::string ej = lts->items[0].getString("data");
                                if (!ej.empty()) {
                                    if (st.trialSpawner.ominous) st.trialSpawner.ominousLootTable = ej;
                                    else st.trialSpawner.lootTable = ej;
                                }
                            }
                        }
                    } else if (bname == "vault") {
                        BlockStorage& st = storages_.ensure(bpos, StorageKind::Vault);
                        st.vault.ominous = registry_->get(blk, "ominous") == "true";
                        if (const NbtTag* cfg = be.nbt.get("config")) {
                            if (const std::string lt = cfg->getString("loot_table"); !lt.empty()) st.vault.lootTable = lt;
                        }
                    } else if (const StorageKind sk = storageKindOf(bname); sk == StorageKind::Chest || sk == StorageKind::Barrel || sk == StorageKind::Dispenser || sk == StorageKind::DecoratedPot) {
                        if (const std::string lt = be.nbt.getString("LootTable"); !lt.empty()) {
                            BlockStorage& st = storages_.ensure(bpos, sk);
                            if (!st.looted && st.lootTable.empty()) {
                                st.lootTable = lt;
                                st.lootTableSeed = be.nbt.getInt("LootTableSeed", 0);
                            }
                        }
                    }
                }
                // Spawn non-mob structure entities (Elytra/template item frames, mineshaft chest minecarts).
                for (const ChunkEntitySpawn& es : chunk->metadata->entities) {
                    std::string sid = es.id;
                    if (sid.starts_with("minecraft:")) sid.erase(0, 10);
                    if (sid == "item_frame" || sid == "glow_item_frame") {
                        const int fx = static_cast<int>(std::floor(es.x));
                        const int fy = static_cast<int>(std::floor(es.y));
                        const int fz = static_cast<int>(std::floor(es.z));
                        bool exists = false;
                        for (const LocalHanging& h : localHangings_) {
                            if (h.frame && std::abs(h.x - fx) <= 1 && std::abs(h.y - fy) <= 1 && std::abs(h.z - fz) <= 1) {
                                exists = true;
                                break;
                            }
                        }
                        if (exists) continue;
                        LocalHanging frame;
                        frame.frame = true;
                        frame.glow = (sid == "glow_item_frame");
                        frame.x = fx;
                        frame.y = fy;
                        frame.z = fz;
                        const int nbtFacing = static_cast<int>(es.nbt.getInt("Facing", 3));
                        frame.facing = nbtFacing == 2 ? 2 : nbtFacing == 3 ? 0 : nbtFacing == 4 ? 1 : nbtFacing == 5 ? 3 : 0;
                        frame.rotation = static_cast<int>(es.nbt.getInt("ItemRotation", 0)) & 7;
                        if (const NbtTag* itemTag = es.nbt.get("Item")) {
                            const std::string itemId = itemTag->getString("id");
                            const int count = std::max(1, static_cast<int>(itemTag->getInt("count", itemTag->getInt("Count", 1))));
                            if (const auto item = itemRegistry().find(itemId); item && *item != Item::Air) {
                                frame.item = ItemStack(*item, count);
                            }
                        }
                        frame.id = nextHangingId_++;
                        localHangings_.push_back(std::move(frame));
                    } else if (sid == "chest_minecart") {
                        bool exists = false;
                        for (const LocalMinecart& c : localMinecarts_) {
                            if (std::abs(c.body.x - es.x) <= 2.0 && std::abs(c.body.y - es.y) <= 2.0 && std::abs(c.body.z - es.z) <= 2.0) {
                                exists = true;
                                break;
                            }
                        }
                        if (exists) continue;
                        LocalMinecart cart;
                        cart.type = "chest_minecart";
                        cart.body.x = es.x;
                        cart.body.y = es.y;
                        cart.body.z = es.z;
                        cart.body.yaw = es.yaw;
                        cart.xo = es.x;
                        cart.yo = es.y;
                        cart.zo = es.z;
                        cart.yawo = es.yaw;
                        cart.id = nextMinecartId_++;
                        localMinecarts_.push_back(std::move(cart));
                    }
                }
            }
            const int sy0 = dimension_ == 1 ? 4 : 0;
            const int sy1 = kSectionCount - 1;  // scan full world height (mountain dungeons above Y=127)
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
        const double pdx = player_.x - cx, pdy = player_.y - cy, pdz = player_.z - cz;
        const bool near = pdx * pdx + pdy * pdy + pdz * pdz <= static_cast<double>(sp.requiredPlayerRange) * sp.requiredPlayerRange;
        if (logSpawners && gameTime_ % 20 == 0) falcon::log::line("spawner %d %d %d: %s delay %d near %d\n", pos[0], pos[1], pos[2], sp.mob.c_str(), sp.delay, near ? 1 : 0);
        if (!near) { if (sp.delay > 20) sp.delay = 20; continue; }
        if (sp.delay > 0) { --sp.delay; continue; }
        // BaseSpawner.maxNearbyEntities: AABB (x +- spawnRange, y +- spawnRange, z +- spawnRange).
        int nearby = 0;
        const double reach = static_cast<double>(sp.spawnRange);
        for (const Mob& m : mobSim_->mobs()) {
            if (m.dead() || m.species == nullptr || sp.mob != m.species->id) continue;
            if (std::abs(m.x - cx) <= reach && std::abs(m.y - cy) <= reach && std::abs(m.z - cz) <= reach) ++nearby;
        }
        bool spawnedAny = false;
        if (nearby < sp.maxNearby) {
            for (int attempt = 0; attempt < sp.spawnCount; ++attempt) {
                const double sx = cx + (static_cast<double>(randomFloat()) - randomFloat()) * sp.spawnRange;
                const double sy = static_cast<double>(pos[1] + randomInt(3) - 1);
                const double sz = cz + (static_cast<double>(randomFloat()) - randomFloat()) * sp.spawnRange;
                const int bx = static_cast<int>(std::floor(sx)), by = static_cast<int>(std::floor(sy)), bz = static_cast<int>(std::floor(sz));
                if (by <= kMinY || by >= kMaxY - 2) continue;
                const Block feet = level.block(bx, by, bz), head = level.block(bx, by + 1, bz);
                const bool feetOk = registry_->isAir(feet) || registry_->state(feet).has(kStateReplaceable) || registry_->type(feet).name == "cobweb";
                const bool headOk = registry_->isAir(head) || registry_->type(head).name == "cobweb";
                if (!feetOk || !headOk) continue;
                if (std::abs(sx - player_.x) < 0.8 && std::abs(sz - player_.z) < 0.8 && std::abs(sy - player_.y) < 1.8) continue;
                int sky = 0, blk = 0;
                renderer_.lightAt(bx, by, bz, sky, blk);
                const bool lightRelaxed = sp.mob == "blaze" || sp.mob == "silverfish";
                const bool nonDarkMob = sp.mob == "pig" || sp.mob == "cow" || sp.mob == "sheep" || sp.mob == "chicken" ||
                                        sp.mob == "slime" || sp.mob == "magma_cube" || sp.mob == "ghast" || sp.mob == "bat" ||
                                        sp.mob == "squid" || sp.mob == "glow_squid" || sp.mob == "mooshroom" || sp.mob == "axolotl";
                if (!nonDarkMob && (lightRelaxed ? (blk > 11) : (blk > 0 || sky > 7))) continue;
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
        sp.delay = 200 + randomInt(600);  // BaseSpawner: minSpawnDelay 200, maxSpawnDelay 800 (exclusive)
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
                const Block topHead = renderer_.level().block(sx, sy + 2, sz);
                if (!registry_->state(ground).has(kStateFullCollision) || !registry_->isAir(feet) || !registry_->isAir(head) || !registry_->isAir(topHead)) continue;
                if (Mob* w = mobSim_->spawn("warden", sx + 0.5, sy, sz + 0.5, false)) {
                    w->angry = 1200;
                    w->target = 1;
                    playWorldSound("entity.warden.emerge", SoundSource::Hostile, 5.0f, 1.0f, &at);
                    // Vanilla keeps warning level at 4 (decays over 12000 ticks) rather than resetting to 0.
                    shriekerDecayTicks_ = 12000;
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
                m.angry = 1200;
                m.target = 1;
            }
        }
    }
    // Any non-occluded vibration within 8 blocks triggers a nearby sculk shrieker.
    const Level& lvl = renderer_.level();
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dz = -8; dz <= 8; ++dz) {
            for (int dx = -8; dx <= 8; ++dx) {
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
    // Priority 1: exact LootTable NBT from structure templates/generators (works for Chest, Barrel, Dispenser, DecoratedPot).
    const Level& lvl = renderer_.level();
    std::string exactTable = storage.lootTable;
    std::int64_t exactSeed = storage.lootTableSeed;
    if (exactTable.empty()) {
        if (const Chunk* ch = lvl.chunk({chunkOf(x), chunkOf(z)}); ch != nullptr && ch->metadata) {
            if (const ChunkBlockEntity* be = ch->metadata->findBlockEntity(x, y, z)) {
                exactTable = be->nbt.getString("LootTable");
                exactSeed = be->nbt.getInt("LootTableSeed", 0);
            }
        }
    }
    std::string chosenTable = exactTable;
    if (chosenTable.empty()) {
        // Priority 2: exact ChunkStructureBox match (fixes savanna/desert/taiga/snowy villages & other structures lacking BE NBT).
        if (const Chunk* ch = lvl.chunk({chunkOf(x), chunkOf(z)}); ch != nullptr && ch->metadata) {
            for (const ChunkStructureBox& box : ch->metadata->structureBoxes) {
                if (x < box.x0 || x > box.x1 || y < box.y0 || y > box.y1 || z < box.z0 || z > box.z1) continue;
                const std::string& st = box.structure;
                if (st.starts_with("village_")) chosenTable = "chests/village/" + st + "_house";
                else if (st == "desert_pyramid") chosenTable = "chests/desert_pyramid";
                else if (st == "jungle_temple") chosenTable = "chests/jungle_temple";
                else if (st == "woodland_mansion") chosenTable = "chests/woodland_mansion";
                else if (st == "stronghold") chosenTable = "chests/stronghold_corridor";
                else if (st == "ancient_city") chosenTable = "chests/ancient_city";
                else if (st == "trial_chambers") chosenTable = "chests/trial_chambers/supply";
                else if (st == "fortress") chosenTable = "chests/nether_bridge";
                else if (st == "bastion_remnant") chosenTable = "chests/bastion_other";
                else if (st == "end_city") chosenTable = "chests/end_city_treasure";
                else if (st == "pillager_outpost") chosenTable = "chests/pillager_outpost";
                else if (st == "buried_treasure") chosenTable = "chests/buried_treasure";
                else if (st == "igloo") chosenTable = "chests/igloo_chest";
                else if (st == "ruined_portal") chosenTable = "chests/ruined_portal";
                else if (st.starts_with("ocean_ruin")) chosenTable = "chests/underwater_ruin_big";
                if (!chosenTable.empty()) break;
            }
        }
    }
    if (chosenTable.empty()) {
        // Fallback heuristic only for legacy worlds/chunks lacking structure block-entity metadata.
        bool purpur = false, netherBrick = false, blackstone = false, sandstone = false, mossy = false;
        bool stoneBricks = false, darkOak = false, spawner = false, snow = false, deepslate = false;
        bool tuffBricks = false, copperBlock = false, wool = false, sandAbove = false, prismarine = false;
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
                    else if (n == "tuff_bricks" || n == "chiseled_tuff_bricks") tuffBricks = true;
                    else if (n.find("copper_block") != std::string::npos || n.find("chiseled_copper") != std::string::npos || n.find("copper_grate") != std::string::npos) copperBlock = true;
                    else if (n.ends_with("_wool") || n == "campfire") wool = true;
                    else if (n == "prismarine_bricks") prismarine = true;
                }
            }
        }
        if (dimension_ == 2 && purpur) chosenTable = "chests/end_city_treasure";
        else if (dimension_ == 1 && blackstone) chosenTable = "chests/bastion_other";
        else if (dimension_ == 1 && netherBrick) chosenTable = "chests/nether_bridge";
        else if (dimension_ == 0) {
            if ((tuffBricks || copperBlock) && y < 40) chosenTable = "chests/trial_chambers/supply";
            else if (deepslate && y < -20) chosenTable = "chests/ancient_city";
            else if (spawner) chosenTable = "chests/simple_dungeon";
            else if (sandAbove && y >= 55 && y <= 66) chosenTable = "chests/buried_treasure";
            else if (sandstone && y >= 58) chosenTable = "chests/desert_pyramid";
            else if (mossy && y >= 60) chosenTable = "chests/jungle_temple";
            else if (darkOak && y >= 60) chosenTable = "chests/woodland_mansion";
            else if (stoneBricks && y < 50) chosenTable = "chests/stronghold_corridor";
            else if (snow) chosenTable = "chests/igloo_chest";
            else if (wool && y >= 60) chosenTable = "chests/village/village_plains_house";
            else if (prismarine) chosenTable = "chests/underwater_ruin_big";
        }
    }
    if (chosenTable.empty()) {
        storage.looted = true;
        return;
    }
    if (!loot_->hasTable(chosenTable)) {
        static bool warnedMissing = false;
        if (!warnedMissing) {
            warnedMissing = true;
            falcon::log::line("loot: missing loot table '%s' (leaving chest unlooted until data files are available)\n", chosenTable.c_str());
        }
        return;
    }
    storage.looted = true;
    loot_->setEnchantments(enchantments());
    const std::uint64_t seedVal = exactSeed != 0 ? static_cast<std::uint64_t>(exactSeed) : (static_cast<std::uint64_t>(info_.seed) ^ hashPos(x, y, z));
    std::mt19937 gen(static_cast<std::mt19937::result_type>(seedVal));
    std::vector<ItemStack> rolled = loot_->roll(chosenTable, gen, lootLuck());
    falcon::log::line("loot: %d %d %d exact='%s' table='%s' rolled=%zu\n", x, y, z, exactTable.c_str(), chosenTable.c_str(), rolled.size());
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
    const std::string table = !st.vault.lootTable.empty() ? st.vault.lootTable : (ominous ? "chests/trial_chambers/reward_ominous" : "chests/trial_chambers/reward");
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
            if (ts.cooldownTicks == 0) {
                ts.ominous = false;
                Block nb = registry_->with(b, "trial_spawner_state", "waiting_for_players");
                nb = registry_->with(nb, "ominous", "false");
                setBlock(pos[0], pos[1], pos[2], nb);
            }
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
            const bool isBreeze = ts.mob == "breeze";
            ts.totalMobs = ts.configuredTotal > 0 ? ts.configuredTotal : (isBreeze ? 2 : 6);
            ts.simultaneousMobs = ts.simultaneousMobs > 0 ? ts.simultaneousMobs : (isBreeze ? 1 : 2);
            ts.remainingToSpawn = ts.totalMobs;
            ts.spawnDelay = 20;
            setBlock(pos[0], pos[1], pos[2], registry_->with(b, "trial_spawner_state", "active"));
        }
        if (ts.remainingToSpawn > 0 && static_cast<int>(ts.spawnedIds.size()) < std::max(1, ts.simultaneousMobs) && --ts.spawnDelay <= 0) {
            ts.spawnDelay = 40;
            const std::string& mobId = ts.mob.empty() ? std::string("breeze") : ts.mob;
            for (int tries = 0; tries < 8; ++tries) {
                const double sx = cx + (randomFloat() - 0.5) * 6.0;
                const double sz = cz + (randomFloat() - 0.5) * 6.0;
                const int bx = static_cast<int>(std::floor(sx)), by = pos[1], bz = static_cast<int>(std::floor(sz));
                if (!level.isLoaded(bx, bz)) continue;
                const Block ground = level.block(bx, by - 1, bz);
                const Block feet = level.block(bx, by, bz);
                const Block head = level.block(bx, by + 1, bz);
                if (!registry_->state(ground).has(kStateFullCollision) || !registry_->isAir(feet) || !registry_->isAir(head)) continue;
                if (Mob* m = mobSim_->spawn(mobId, sx, pos[1] + 0.05, sz, true)) {
                    ts.spawnedIds.push_back(m->id);
                    --ts.remainingToSpawn;
                    const std::array<double, 3> at = {sx, pos[1] + 0.5, sz};
                    playWorldSound("block.trial_spawner.spawn_mob", SoundSource::Blocks, 1.0f, 1.0f, &at);
                }
                break;
            }
        }
        if (ts.remainingToSpawn == 0 && ts.spawnedIds.empty()) {
            const std::array<double, 3> at = {cx, cy + 0.8, cz};
            bool dropped = false;
            if (loot_) {
                loot_->setEnchantments(enchantments());
                std::mt19937 gen(static_cast<std::mt19937::result_type>(static_cast<std::uint64_t>(info_.seed) ^ hashPos(pos[0], pos[1], pos[2])));
                const std::string& customTable = ts.ominous ? ts.ominousLootTable : ts.lootTable;
                const std::string keyTable = !customTable.empty() ? customTable : (ts.ominous ? "spawners/ominous/trial_chamber/key" : "spawners/trial_chamber/key");
                const std::string conTable = ts.ominous ? "spawners/ominous/trial_chamber/consumables" : "spawners/trial_chamber/consumables";
                const auto rolledKey = loot_->roll(keyTable, gen, lootLuck());
                const auto rolledCon = loot_->roll(conTable, gen, lootLuck());
                for (const ItemStack& reward : (randomFloat() < 0.5f && !rolledKey.empty() ? rolledKey : rolledCon)) {
                    if (!reward.isEmpty()) {
                        itemEntities_.spawn(reward, at[0], at[1], at[2], (randomFloat() - 0.5) * 0.15, 0.25, (randomFloat() - 0.5) * 0.15, 10, 0.0f);
                        dropped = true;
                    }
                }
            }
            if (!dropped) {
                const char* keyId = ts.ominous ? "ominous_trial_key" : "trial_key";
                if (const auto keyItem = itemRegistry().find(keyId)) {
                    itemEntities_.spawn(ItemStack(*keyItem, 1), at[0], at[1], at[2], (randomFloat() - 0.5) * 0.1, 0.25, (randomFloat() - 0.5) * 0.1, 10, 0.0f);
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
        // Skip the legacy brewing-stand heuristic when ChunkMetadata already recorded the ship's Elytra item_frame.
        if (chunk->metadata) {
            bool hasFrameEntity = false;
            for (const ChunkEntitySpawn& es : chunk->metadata->entities) {
                if (es.id == "minecraft:item_frame" || es.id == "item_frame") {
                    hasFrameEntity = true;
                    break;
                }
            }
            if (hasFrameEntity) continue;
        }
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
