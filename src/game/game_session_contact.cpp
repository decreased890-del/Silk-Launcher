#include "falcon/game/game_session.hpp"
#include "game_session_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

// GameSession: what the blocks the player touches do to them (Block.stepOn and Block.entityInside).

namespace falcon {

using namespace session;

void GameSession::tickContact() {
    if (remote_ || dead_) return;  // (on a server the server does the hurting)
    // RedStoneOreBlock.stepOn: ore walked on without sneaking glows until a random tick puts it out again.
    if (player_.onGround && !player_.sneaking && !player_.spectator) {
        const int x = static_cast<int>(std::floor(player_.x)), y = static_cast<int>(std::floor(player_.y - 0.2)), z = static_cast<int>(std::floor(player_.z));
        const Block under = renderer_.level().block(x, y, z);
        if (registry_->type(under).name.ends_with("redstone_ore") && registry_->get(under, "lit") == "false") setBlock(x, y, z, registry_->with(under, "lit", "true"));
    }
    // SculkShriekerBlock.stepOn: it shrieks under whoever walks on it; one the world itself grew brings the dark with it.
    if (player_.onGround && !player_.spectator) {
        const int x = static_cast<int>(std::floor(player_.x)), y = static_cast<int>(std::floor(player_.y - 0.2)), z = static_cast<int>(std::floor(player_.z));
        const Block under = renderer_.level().block(x, y, z);
        if (registry_->type(under).name == "sculk_shrieker" && registry_->get(under, "shrieking") == "false") {
            setBlock(x, y, z, registry_->with(under, "shrieking", "true"));
            const std::array<double, 3> at = {x + 0.5, y + 0.5, z + 0.5};
            playWorldSound("block.sculk_shrieker.shriek", SoundSource::Blocks, 2.0f, 0.6f + randomFloat() * 0.4f, &at);
            if (registry_->get(under, "can_summon") == "true" && difficulty_ != 0) addEffect("darkness", 260, 0);
        }
    }
    if (!survivalBars()) return;
    const bool fireHurts = gameRuleOn("fire_damage") && !hasEffect("fire_resistance");
    // MC 26.4 Brittle Ice: shatters beneath a walking survival player after standing on it.
    if (player_.onGround && !player_.sneaking) {
        const int bx = static_cast<int>(std::floor(player_.x)), by = static_cast<int>(std::floor(player_.y - 0.1)), bz = static_cast<int>(std::floor(player_.z));
        if (registry_->type(renderer_.level().block(bx, by, bz)).name == "brittle_ice") {
            if (playerAgeTicks_ - std::floor(playerAgeTicks_) < 0.01 && randomInt(25) == 0) {
                breakBlockAt(bx, by, bz, false);
            }
        }
    }
    // MagmaBlock.stepOn: whoever walks on it without sneaking or Frost Walker takes 1 fire damage (normal armor applies).
    if (player_.onGround && !player_.sneaking && fireHurts) {
        const ItemStack& boots = inventory_.item(Inventory::kFeet);
        const bool hasFrostWalker = !boots.isEmpty() && (enchantmentLevel(boots, "minecraft:frost_walker") > 0 || enchantmentLevel(boots, "frost_walker") > 0);
        if (!hasFrostWalker) {
            const int x = static_cast<int>(std::floor(player_.x)), y = static_cast<int>(std::floor(player_.y - 0.2)), z = static_cast<int>(std::floor(player_.z));
            if (registry_->type(renderer_.level().block(x, y, z)).name == "magma_block") hurt(1.0f, false, false, DamageKind::Fire, "hotFloor");
        }
    }
    // LivingEntity.baseTick and Entity.isInWall: a head inside a block that suffocates (a full, solid cube: glass and leaves do not) takes a
    // point a tick, through armour. The box tested is flat, at eye height, and four fifths of the body wide.
    if (!sleeping_) {
        const double half = Player::kWidth * 0.8 / 2.0, eye = player_.eyeY();
        bool buried = false;
        for (int x = static_cast<int>(std::floor(player_.x - half)); x <= static_cast<int>(std::floor(player_.x + half)); ++x) {
            for (int z = static_cast<int>(std::floor(player_.z - half)); z <= static_cast<int>(std::floor(player_.z + half)); ++z) {
                const StateInfo& info = registry_->state(renderer_.level().block(x, static_cast<int>(std::floor(eye)), z));
                buried = buried || (info.has(kStateOpaqueCube) && info.has(kStateFullCollision));
            }
        }
        if (buried) hurt(1.0f, false, true, DamageKind::Generic, "inWall");
    }
    // Entity.checkInsideBlocks: every cell the body overlaps (a hair inside its faces) gets a say.
    const Aabb box = player_.boundingBox().deflated(1.0E-5);
    bool cactus = false;
    float campfire = 0.0f;
    bool berries = false;
    bool witherRose = false;
    for (int y = static_cast<int>(std::floor(box.minY)); y <= static_cast<int>(std::floor(box.maxY)); ++y) {
        for (int x = static_cast<int>(std::floor(box.minX)); x <= static_cast<int>(std::floor(box.maxX)); ++x) {
            for (int z = static_cast<int>(std::floor(box.minZ)); z <= static_cast<int>(std::floor(box.maxZ)); ++z) {
                const Block cell = renderer_.level().block(x, y, z);
                const std::string& name = registry_->type(cell).name;
                if (name == "cactus") cactus = true;
                if (name == "wither_rose") witherRose = true;
                if (name == "sweet_berry_bush" && registry_->get(cell, "age") != "0") berries = true;
                // CampfireBlock.entityInside: a lit one burns, a soul campfire twice as hard.
                if (name.ends_with("campfire") && registry_->get(cell, "lit") == "true") campfire = std::max(campfire, name == "soul_campfire" ? 2.0f : 1.0f);
            }
        }
    }
    if (cactus) hurt(1.0f, false, false, DamageKind::Generic, "cactus");  // CactusBlock.entityInside
    if (witherRose && difficulty_ != 0) addEffect("wither", 40, 0);  // WitherRoseBlock.entityInside (not in peaceful)
    // SweetBerryBushBlock.entityInside: a bush past its first stage scratches whoever moves through it (0.003 of a block a tick is enough).
    const bool moved = std::abs(player_.x - player_.xo) >= 0.003 || std::abs(player_.z - player_.zo) >= 0.003;
    if (berries && moved) hurt(1.0f, false, false, DamageKind::Generic, "sweetBerryBush");
    if (campfire > 0.0f && fireHurts) hurt(campfire, false, true, DamageKind::Fire, "inFire");  // (campfire damage says "went up in flames")
}

}  // namespace falcon
