// What a creature does about the other creatures round it: running from them, hunting them, standing by the player against them. Each is a
// short form of one of the game's goals, tried before the species' ordinary brain (world/mob.cpp).
#include "mob_brain.hpp"

#include "falcon/world/block_registry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <string_view>

namespace falcon {
namespace {

// The nearest live creature the test takes, within `range` (and no more than four blocks above or below, as AvoidEntityGoal's box has it).
template <typename Test> Mob* nearest(MobActs& a, double range, Test test) {
    Mob* found = nullptr;
    double best = range * range;
    for (Mob& other : a.mobs.mobs()) {
        if (&other == &a.m || other.dead() || !test(other)) continue;
        const double x = other.x - a.m.x, y = other.y - a.m.y, z = other.z - a.m.z;
        if (std::abs(y) > 4.0 || x * x + y * y + z * z >= best) continue;
        best = x * x + y * y + z * z;
        found = &other;
    }
    return found;
}

// AvoidEntityGoal: a path to a place eight blocks further from what frightens it.
void fleeFrom(MobActs& a, double fromX, double fromZ, float speed) {
    Mob& m = a.m;
    double x = m.x - fromX, z = m.z - fromZ;
    const double length = std::sqrt(x * x + z * z);
    if (length < 1.0e-3) x = 1.0, z = 0.0;
    else x /= length, z /= length;
    a.walkTo(m.x + x * 8.0, m.y, m.z + z * 8.0, speed);
    a.lookAhead();
}

// MeleeAttackGoal against another creature: it walks up and strikes once a second. The prey is the goal's target entity, kept after
// even out of sight (followingTargetEvenIfNotSeen true), as the hunting goals of the game do.
void strike(MobActs& a, Mob& victim, float damage) {
    Mob& m = a.m;
    bool attack = false;
    if (!a.meleeGoal(victim.x, victim.y, victim.z, victim.eyeY(), static_cast<double>(victim.width), static_cast<double>(victim.height), victim.id,
                     a.canSeeMob(victim), true, 1.0f, attack)) {
        return;
    }
    if (!attack) return;
    a.resetAttackCooldown();
    a.mobs.hurt(victim.id, damage, m.x, m.z, 0.4f, false);
}

}  // namespace

// SnowGolem.aiStep: it melts where the biome is too warm for it, and leaves a layer of snow under each of its four corners.
static void snowGolem(MobActs& a) {
    Mob& m = a.m;
    const int y = static_cast<int>(std::floor(m.y));
    std::string biome;
    if (a.in.biomeAt && a.in.biomeAt(static_cast<int>(std::floor(m.x)), y, static_cast<int>(std::floor(m.z)), biome)) {
        const bool warm = a.in.dimension == 1 || biome.find("desert") != std::string::npos || biome.find("savanna") != std::string::npos || biome.find("badlands") != std::string::npos;
        if (warm) {
            if (m.age % 10 == 0) a.mobs.hurt(m.id, 1.0f, m.x, m.z, 0.0f, false, true);
            return;
        }
        if (biome.find("jungle") != std::string::npos) return;  // (too warm for the trail, not warm enough to melt it)
    }
    if (!a.in.mobGriefing || !m.onGround) return;
    const BlockRegistry& registry = blockRegistry();
    const auto snow = registry.find("snow");
    if (!snow) return;
    for (int i = 0; i < 4; ++i) {
        const int x = static_cast<int>(std::floor(m.x + static_cast<double>(i % 2 * 2 - 1) * 0.25));
        const int z = static_cast<int>(std::floor(m.z + static_cast<double>(i / 2 % 2 * 2 - 1) * 0.25));
        if (registry.isAir(a.level.block(x, y, z)) && registry.state(a.level.block(x, y - 1, z)).has(kStateOpaqueCube)) a.setBlock(x, y, z, *snow);
    }
}

// EndermanTakeBlockGoal and EndermanLeaveBlockGoal: now and then it picks a block of #enderman_holdable off the ground near it, and much
// later puts it down again somewhere else.
static void endermanBlocks(MobActs& a) {
    Mob& m = a.m;
    if (!a.in.mobGriefing) return;
    const BlockRegistry& registry = blockRegistry();
    const bool empty = m.carried == Block::Air;
    if (a.randomInt(empty ? 20 : 2000) != 0) return;
    const int x = static_cast<int>(std::floor(m.x - 2.0 + static_cast<double>(a.random()) * (empty ? 4.0 : 2.0) + (empty ? 0.0 : 1.0)));
    const int y = static_cast<int>(std::floor(m.y + static_cast<double>(a.random()) * (empty ? 3.0 : 2.0)));
    const int z = static_cast<int>(std::floor(m.z - 2.0 + static_cast<double>(a.random()) * (empty ? 4.0 : 2.0) + (empty ? 0.0 : 1.0)));
    if (!a.level.isLoaded(x, z)) return;
    const Block there = a.level.block(x, y, z);
    if (empty) {
        const std::string_view name = registry.type(there).name;
        static constexpr std::string_view kHoldable[] = {"dandelion", "torchflower", "poppy", "blue_orchid", "allium", "azure_bluet", "red_tulip", "orange_tulip", "white_tulip", "pink_tulip",
            "oxeye_daisy", "cornflower", "lily_of_the_valley", "wither_rose", "brown_mushroom", "red_mushroom", "grass_block", "dirt", "coarse_dirt", "podzol", "rooted_dirt", "moss_block",
            "mud", "muddy_mangrove_roots", "mycelium", "sand", "red_sand", "gravel", "clay", "cactus", "melon", "pumpkin", "carved_pumpkin", "tnt", "crimson_fungus", "crimson_nylium",
            "crimson_roots", "warped_fungus", "warped_nylium", "warped_roots"};
        if (std::find(std::begin(kHoldable), std::end(kHoldable), name) != std::end(kHoldable) && a.setBlock(x, y, z, Block::Air)) m.carried = there;
    } else if (registry.isAir(there) && registry.state(a.level.block(x, y - 1, z)).has(kStateOpaqueCube) && a.setBlock(x, y, z, m.carried)) {
        m.carried = Block::Air;
    }
}

// VillagerMakeLove's neighbour in the schedule, SleepInBed: from 12000 to the morning a villager makes for a bed within sixteen blocks that no
// other has taken, and stays on it.
static bool villagerRest(MobActs& a) {
    Mob& m = a.m;
    const long long time = ((a.in.dayTime % 24000) + 24000) % 24000;
    if (a.in.dimension != 0 || time < 12000 || time >= 23460) {
        m.bed = {-1, -1, -1};
        return false;
    }
    const BlockRegistry& registry = blockRegistry();
    const auto isBed = [&](int x, int y, int z) {
        const Block b = a.level.block(x, y, z);
        return registry.type(b).name.ends_with("_bed") && registry.get(b, "part") == "head";
    };
    if (m.bed[1] >= 0 && !isBed(m.bed[0], m.bed[1], m.bed[2])) m.bed = {-1, -1, -1};
    if (m.bed[1] < 0) {
        if (m.age % 100 != 0) return false;
        const int bx = static_cast<int>(std::floor(m.x)), by = static_cast<int>(std::floor(m.y)), bz = static_cast<int>(std::floor(m.z));
        int best = 16 * 16 + 1;
        for (int dy = -2; dy <= 3; ++dy) {
            for (int dz = -16; dz <= 16; ++dz) {
                for (int dx = -16; dx <= 16; ++dx) {
                    const int distance = dx * dx + dz * dz;
                    if (distance >= best || !a.level.isLoaded(bx + dx, bz + dz) || !isBed(bx + dx, by + dy, bz + dz)) continue;
                    const std::array<int, 3> at{bx + dx, by + dy, bz + dz};
                    bool taken = false;
                    for (const Mob& other : a.mobs.mobs()) taken = taken || (&other != &m && other.bed == at);
                    if (taken) continue;
                    best = distance;
                    m.bed = at;
                }
            }
        }
        if (m.bed[1] < 0) return false;
    }
    const double x = m.bed[0] + 0.5 - m.x, z = m.bed[2] + 0.5 - m.z;
    if (x * x + z * z < 1.0) a.stop();
    else a.walkTo(m.bed[0] + 0.5, m.bed[1], m.bed[2] + 0.5, 0.5f);
    a.lookAhead();
    return true;
}

bool tickGoals(MobActs& a) {
    Mob& m = a.m;
    const std::string_view id = m.species->id;
    if (id == "snow_golem") snowGolem(a);
    if (id == "enderman" && m.target == 0) endermanBlocks(a);
    // PiglinAi.admireGoldItem: it stands over the ingot for six seconds, then throws something back for it.
    if (id == "piglin" && m.stateTicks > 0) {
        if (m.hurtTime > 0 || m.angry > 0) {
            m.stateTicks = 0;
        } else {
            a.stop();
            m.headPitch = 30.0f;
            if (--m.stateTicks == 0) a.barter();
            return true;
        }
    }
    // Creeper.registerGoals: AvoidEntityGoal for ocelots and cats, at six blocks.
    if (id == "creeper") {
        if (const Mob* cat = nearest(a, 6.0, [](const Mob& o) { const std::string_view s = o.species->id; return s == "cat" || s == "ocelot"; })) {
            m.fuseDir = -1;
            fleeFrom(a, cat->x, cat->z, 1.2f);
            return true;
        }
    }
    // AbstractSkeleton.registerGoals: the skeleton family keeps away from wolves.
    if (id == "skeleton" || id == "stray" || id == "bogged" || id == "wither_skeleton") {
        if (const Mob* wolf = nearest(a, 6.0, [](const Mob& o) { return std::string_view(o.species->id) == "wolf"; })) {
            fleeFrom(a, wolf->x, wolf->z, 1.2f);
            return true;
        }
    }
    // VillagerHostilesSensor: a villager runs from what it can see coming for it, each at the sensor's own distance.
    if (id == "villager" || id == "wandering_trader") {
        const Mob* threat = nullptr;
        double closest = 0.0;
        for (const Mob& other : a.mobs.mobs()) {
            const std::string_view s = other.species->id;
            const double reach = s == "pillager" ? 15.0 : s == "evoker" || s == "illusioner" || s == "ravager" ? 12.0 : s == "vindicator" || s == "zoglin" ? 10.0 :
                                 s == "zombie" || s == "husk" || s == "drowned" || s == "zombie_villager" || s == "vex" ? 8.0 : 0.0;
            if (other.dead() || reach == 0.0) continue;
            const double x = other.x - m.x, y = other.y - m.y, z = other.z - m.z, d2 = x * x + y * y + z * z;
            if (d2 > reach * reach || (threat != nullptr && d2 >= closest)) continue;
            threat = &other;
            closest = d2;
        }
        if (threat != nullptr) {
            // (A villager's panic package walks away from a hostile at f * 1.5 = 0.75; a wandering trader's AvoidEntityGoals all use 0.5.)
            fleeFrom(a, threat->x, threat->z, id == "wandering_trader" ? 0.5f : 0.75f);
            return true;
        }
        if (id == "villager" && villagerRest(a)) return true;
    }
    // Zombie.addBehaviourGoals: with no player to go for, the zombie kind goes for villagers and golems. A villager one kills rises again as a
    // zombie villager on Hard, half the time on Normal (Zombie.killedEntity).
    if ((id == "zombie" || id == "husk" || id == "drowned" || id == "zombie_villager") && m.target == 0 && a.in.difficulty > 0) {
        if (Mob* prey = nearest(a, 16.0, [](const Mob& o) { const std::string_view s = o.species->id; return s == "villager" || s == "wandering_trader" || s == "iron_golem"; })) {
            const float damage = a.in.difficulty >= 3 ? m.species->attack * 1.5f : m.species->attack;
            if (std::string_view(prey->species->id) == "villager" && prey->health <= damage && a.in.difficulty >= 2 && (a.in.difficulty >= 3 || a.randomInt(2) == 0)) {
                const double x = prey->x - m.x, z = prey->z - m.z;
                if (x * x + z * z < 2.0) {
                    a.mobs.convert(*prey, "zombie_villager");
                    prey->persistent = true;
                    a.sound("entity.zombie.infect", 1.0f, 1.0f);
                    return true;
                }
            }
            strike(a, *prey, damage);
            return true;
        }
    }
    // IronGolem.registerGoals: it goes for any monster but a creeper, and its blow (7.5 to 21.5) throws what it hits into the air.
    if (id == "iron_golem" && m.target == 0) {
        if (Mob* foe = nearest(a, 16.0, [](const Mob& o) { return o.species->kind == MobKind::Hostile && std::string_view(o.species->id) != "creeper" && (o.species->traits & (kMobDragon | kMobCrystal)) == 0; })) {
            const int cooldown = m.attackCooldown;
            const int victim = foe->id;
            strike(a, *foe, 7.5f + a.random() * 14.0f);
            if (cooldown <= 1 && m.attackCooldown == 20) {
                if (Mob* thrown = a.mobs.find(victim)) thrown->vy += 0.4;
                a.sound("entity.iron_golem.attack", 1.0f, 1.0f);
            }
            return true;
        }
    }
    // SnowGolem.registerGoals: a snowball a second at any monster within ten blocks (RangedAttackGoal, 1.6 fast and twelve astray).
    if (id == "snow_golem") {
        if (m.shootCooldown > 0) --m.shootCooldown;
        if (const Mob* foe = nearest(a, 10.0, [](const Mob& o) { return o.species->kind == MobKind::Hostile && (o.species->traits & (kMobDragon | kMobCrystal)) == 0; })) {
            a.stop();
            a.turnBody(static_cast<float>(std::atan2(-(foe->x - m.x), foe->z - m.z) * 57.29577951308232), 30.0f);
            a.lookAt(foe->x, foe->eyeY(), foe->z);
            if (m.shootCooldown <= 0) {
                m.shootCooldown = 20;
                const double x = foe->x - m.x, z = foe->z - m.z, y = foe->eyeY() - 1.1 - m.eyeY() + std::sqrt(x * x + z * z) * 0.2;
                const double length = std::max(1.0e-6, std::sqrt(x * x + y * y + z * z));
                const auto spread = [&] { return static_cast<double>(a.random() - a.random()) * 0.0172275 * 12.0; };
                a.mobs.shoot(Projectile::Kind::Snowball, m.x, m.eyeY() - 0.1, m.z, (x / length + spread()) * 1.6, (y / length + spread()) * 1.6, (z / length + spread()) * 1.6, 3.0f, m.id);
                a.sound("entity.snow_golem.shoot", 1.0f, 0.4f / (a.random() * 0.4f + 0.8f));
            }
            return true;
        }
    }
    // OwnerHurtTargetGoal: a tamed wolf that is not sitting goes for what its owner hits.
    if (id == "wolf" && m.tamed && !m.sitting && a.mobs.ownerFoe() != 0) {
        Mob* foe = a.mobs.find(a.mobs.ownerFoe());
        if (foe != nullptr && !foe->dead() && foe != &m) {
            const double x = foe->x - m.x, z = foe->z - m.z;
            if (x * x + z * z < 24.0 * 24.0) {
                strike(a, *foe, 4.0f);
                return true;
            }
        }
    }
    // Rabbit, Fox and Ocelot.registerGoals' AvoidEntityGoals: from the player (unless they hold out its food), and from what preys on it.
    if (id == "rabbit" || id == "fox" || id == "ocelot") {
        const double wary = id == "rabbit" ? 8.0 : id == "fox" ? 16.0 : 10.0;
        const bool offered = a.in.foods != nullptr && (a.in.foods->isFood(id, a.in.playerHolds[0]) || a.in.foods->isFood(id, a.in.playerHolds[1]));
        if (!m.tamed && !offered && a.in.playerTargetable && a.distSq < wary * wary) {
            fleeFrom(a, a.in.player[0], a.in.player[2], 1.6f);
            return true;
        }
        if (const Mob* threat = nearest(a, 10.0, [&](const Mob& o) {
                const std::string_view s = o.species->id;
                return s == "wolf" ? id != "ocelot" : id == "rabbit" && o.species->kind == MobKind::Hostile;
            })) {
            fleeFrom(a, threat->x, threat->z, 1.6f);
            return true;
        }
    }
    // Wolf, Cat, Ocelot and Fox.registerGoals: what each hunts. Every wolf goes for skeletons; the hunting of animals is a wild one's.
    if (id == "wolf" || id == "cat" || id == "ocelot" || id == "fox") {
        if (!m.sitting && !m.baby() && m.target == 0 && m.love == 0) {
            const bool wolf = id == "wolf", fox = id == "fox", wild = !m.tamed;
            Mob* prey = nearest(a, 10.0, [&](const Mob& o) {
                const std::string_view s = o.species->id;
                if (wolf) return s == "skeleton" || s == "stray" || s == "wither_skeleton" || s == "bogged" || (wild && (s == "sheep" || s == "rabbit" || s == "fox"));
                if (fox) return s == "chicken" || s == "rabbit" || s == "cod" || s == "salmon" || s == "tropical_fish";
                return wild && (s == "rabbit" || s == "chicken") && (s != "chicken" || std::string_view(a.m.species->id) == "ocelot");
            });
            if (prey != nullptr) {
                strike(a, *prey, wolf ? 4.0f : 2.0f);
                return true;
            }
        }
    }
    // PiglinAi: it keeps away from the rotting (zombified piglins and zoglins), and with no one else to fight goes for wither skeletons and hoglins.
    if (id == "piglin" || id == "piglin_brute") {
        if (const Mob* rot = nearest(a, 6.0, [](const Mob& o) { const std::string_view s = o.species->id; return s == "zombified_piglin" || s == "zoglin"; }); rot != nullptr && id == "piglin") {
            fleeFrom(a, rot->x, rot->z, 1.0f);
            return true;
        }
        if (m.target == 0 && !m.baby()) {
            const bool brute = id == "piglin_brute";
            if (Mob* foe = nearest(a, 12.0, [&](const Mob& o) { const std::string_view s = o.species->id; return s == "wither_skeleton" || (!brute && s == "hoglin"); })) {
                strike(a, *foe, m.species->attack);
                return true;
            }
        }
    }
    // EatBlockGoal: now and then an unshorn sheep grazes, eating the grass at its feet or turning the grass block under it to dirt; a lamb grazes often
    // and grows a minute each time (Sheep.ate). (A shorn one's wool has its own timer, in world/mob.cpp.)
    if (id == "sheep" && !m.sheared && m.onGround && a.randomInt(m.baby() ? 50 : 1000) == 0 && a.in.mobGriefing) {
        const BlockRegistry& registry = blockRegistry();
        const int x = static_cast<int>(std::floor(m.x)), y = static_cast<int>(std::floor(m.y + 0.1)), z = static_cast<int>(std::floor(m.z));
        const auto dirt = registry.find("dirt");
        bool ate = std::string_view(registry.type(a.level.block(x, y, z)).name) == "short_grass" && a.setBlock(x, y, z, Block::Air);
        if (!ate && dirt && std::string_view(registry.type(a.level.block(x, y - 1, z)).name) == "grass_block") ate = a.setBlock(x, y - 1, z, *dirt);
        if (ate && m.baby()) m.growingAge = std::min(0, m.growingAge + 1200);
        if (ate && m.growingAge == 0) a.mobs.setAge(m.id, 0);
    }
    // Enderman.registerGoals: with nothing else to do it goes for endermites.
    if (id == "enderman" && m.target == 0) {
        if (Mob* mite = nearest(a, 16.0, [](const Mob& o) { return std::string_view(o.species->id) == "endermite"; })) {
            strike(a, *mite, m.species->attack);
            return true;
        }
    }
    // Endermite.aiStep: two minutes and it is gone.
    if (id == "endermite" && !m.persistent && m.age > 2400) a.mobs.hurt(m.id, 1000.0f, m.x, m.z, 0.0f, false, true);
    // Panda.aiStep: a cub sneezes now and then, and once in a long while a slime ball comes of it.
    if (id == "panda" && m.baby() && a.randomInt(6000) == 0) {
        a.sound("entity.panda.sneeze", 1.0f, 1.0f);
        if (a.randomInt(700) == 0) a.drop("slime_ball", 1);
    }
    return false;
}

}  // namespace falcon
