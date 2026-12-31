#pragma once

// Player.attack's damage arithmetic and the mace's rules, ported from the 26.3 bytecode: one implementation for the game and its tests.

#include "falcon/world/collision_shapes.hpp"

#include <string_view>

namespace falcon {

// The attacker's side of Player.attack. The attribute values are already the final ones (the held item's modifiers and the strength effect
// included), as LivingEntity.getAttributeValue returns them.
struct MeleeAttacker {
    float attackDamage = 1.0f;        // ATTACK_DAMAGE
    float attackSpeed = 4.0f;         // ATTACK_SPEED (20 / speed is the cooldown in ticks)
    int ticksSinceAttack = 100;       // tickCount - lastAttackedTicks
    double fallDistance = 0.0;
    bool onGround = false;
    bool onClimbable = false;
    bool inWater = false;
    bool mobilityRestricted = false;  // isMobilityRestricted (blindness)
    bool passenger = false;           // isPassenger (riding a boat, a cart, a mob)
    bool sprinting = false;
    bool fallFlying = false;          // isFallFlying (elytra glide)
    bool mainHandSword = false;       // the main-hand item is in #minecraft:swords
    double horizontalSpeedSqr = 0.0;  // getKnownMovement().horizontalDistanceSqr()
    float movementSpeed = 0.1f;       // Entity.getSpeed()
};

// The weapon's enchantment terms. attackBonus is EnchantmentHelper.modifyDamage(level, weapon, target, source, base) - base (sharpness,
// smite, bane of arthropods); smashPerBlock is EnchantmentHelper.modifyFallBasedDamage(level, weapon, target, source, 0) (density).
struct MeleeEnchantments {
    float attackBonus = 0.0f;
    float smashPerBlock = 0.0f;
};

struct MeleeWeapon {
    bool mace = false;  // Item.getAttackDamageBonus is MaceItem's
};

// What Player.attack has worked out before hurtOrSimulate.
struct MeleeResult {
    float damage = 0.0f;          // the amount passed to hurtOrSimulate / hurtServer
    float base = 0.0f;            // after cooldown scaling, mace bonus and crit: doSweepAttack's base
    float enchantedBonus = 0.0f;  // f = strength * attackBonus, added after the crit
    float strength = 0.0f;        // getAttackStrengthScale(0.5f)
    bool strong = false;          // strength > 0.9f
    bool crit = false;
    bool sprintKnockback = false; // strong and sprinting
    bool sweep = false;           // isSweepAttack
    bool smash = false;           // mace and canSmashAttack
    bool skipped = false;         // base <= 0 && f <= 0 before the mace bonus: Player.attack returns before any sound, hit or wear
};

// What Player.attack's attackVisualEffects asks the client to show and plays on the server.
struct MeleeVisualEffects {
    bool crit = false;        // crit(victim): ClientboundAnimatePacket action 1
    bool magicCrit = false;   // magicCrit(victim): action 2, whenever f > 0
    std::string_view sound;   // sound event id, empty when neither crit nor sweep and no strong/weak sound is played
};

// Where doSweepAttack puts its one sweep_attack particle, and the zero-count offset it sends with it.
struct SweepParticleOrigin {
    double x = 0.0, y = 0.0, z = 0.0;
    double dx = 0.0, dy = 0.0, dz = 0.0;
};

// One damage_indicator particle as Player.damageStatsAndHearts' sendParticles creates it (count > 0): x/z scattered by gaussian * 0.1,
// y at victim.getY(0.5) = feet + height * 0.5, and each velocity component gaussian * 0.2.
struct MeleeParticleSpawn {
    double x = 0.0, y = 0.0, z = 0.0;
    double vx = 0.0, vy = 0.0, vz = 0.0;
};

// ParticleUtils.spawnSmashAttackParticles (level event 2013, the mace's shockwave): the block's centre half a block up, and the counts of its
// two loops. The first loop scatters dust_pillar particles around the centre (i < data / 3.0f); the second rings them 3.5 blocks out, one
// particle per radian of the circle (i < data / 1.5f).
struct SmashAttackBurst {
    double x = 0.0, y = 0.0, z = 0.0;  // Vec3.atCenterOf(pos).add(0, 0.5, 0)
    int pillarCount = 0;
    int ringCount = 0;
};

// The push MaceItem.knockback passes to LivingEntity.push: x and z are the normalised direction from the struck victim to the nearby body times
// the power, y is a fixed 0.7.
struct MaceKnockback {
    bool pushes = false;  // power > 0
    double x = 0.0, y = 0.0, z = 0.0;
};

// getAttackStrengthScale(partialTick): (ticksSinceAttack + partialTick) / (20 / attackSpeed), clamped to 0..1.
[[nodiscard]] float meleeStrengthScale(int ticksSinceAttack, float attackSpeed, float partialTick = 0.5f);
// MaceItem.canSmashAttack: fallDistance > 1.5 && !isFallFlying().
[[nodiscard]] bool maceCanSmashAttack(double fallDistance, bool fallFlying);
// MaceItem.getAttackDamageBonus: the piecewise curve (4 a block to 3, 2 a block from 3 to 8, 1 a block past 8) plus smashPerBlock times the
// whole fall distance (density), as float.
[[nodiscard]] float maceSmashDamage(double fallDistance, float smashPerBlock = 0.0f);
// Player.attack's damage: f = strength * attackBonus; base = attackDamage * (0.2 + strength^2 * 0.8); base += mace bonus (before the
// crit); crit (strong && canCriticalAttack) multiplies base by 1.5; damage = base + f. Also resolves sprint knockback, the sweep test.
[[nodiscard]] MeleeResult computeMeleeAttack(const MeleeAttacker& attacker, const MeleeEnchantments& enchants, const MeleeWeapon& weapon,
                                             bool targetLiving);
// doSweepAttack: 1 + sweeping_damage_ratio attribute * the post-crit base.
[[nodiscard]] float sweepBaseDamage(float baseAfterCrit, float sweepingDamageRatio);
// doSweepAttack's damage for one victim: getEnchantedDamage(victim, sweepDamage, source) * strengthScale.
[[nodiscard]] float sweepVictimDamage(float sweepBase, float attackBonusForVictim, float strength);
// MaceItem.knockback for one target at (dx, dy, dz) from the struck victim: power = (3.5 - length) * 0.7 * (fall > 5 ? 2 : 1) * (1 - resistance).
[[nodiscard]] MaceKnockback maceKnockbackFor(double dx, double dy, double dz, double attackerFallDistance, double knockbackResistance);
// doSweepAttack's per-body test (after the search box has found it): not the victim, not allied to the attacker, not a marker armor stand, and
// within 3 blocks of the attacker (distanceToSqr < 9).
[[nodiscard]] bool sweepTargetEligible(bool isVictim, bool alliedToAttacker, bool markerArmorStand, double distanceToAttackerSqr);
// MaceItem.knockback's predicate: not a spectator, not the attacker or victim, not allied to the attacker, not a tamed animal owned by the victim,
// not a marker armor stand, within 3.5 blocks of the victim (distanceToSqr <= 12.25), and not a creative flying player.
[[nodiscard]] bool maceKnockbackTargetEligible(bool spectator, bool isAttacker, bool isVictim, bool alliedToAttacker, bool tamedOwnedByVictim,
                                              bool markerArmorStand, bool creativeFlying, double distanceToVictimSqr);
// ClientPacketListener.handleExplosion's explosion sound pitch: (1 + (randomA - randomB) * 0.2) * 0.7.
[[nodiscard]] float explosionSoundPitch(float randomA, float randomB);
// Player.attack's attackVisualEffects(target, crit, sweep, strong, false, f): crit sound + crit particles; strong/weak sound only when
// neither crit nor sweep; magic crit particles whenever f > 0.
[[nodiscard]] MeleeVisualEffects meleeVisualEffects(const MeleeResult& result);
// Player.causeExtraKnockback's amount: getKnockback(target, source) + (sprintKnockback ? 0.5 : 0).
[[nodiscard]] float meleeExtraKnockback(float baseKnockback, bool sprintKnockback);
// EnchantmentHelper.modifyKnockback's scale on the minecraft:knockback effect value: 0.5 a level.
[[nodiscard]] float meleeKnockbackBonus(float effectValue);
// LivingEntity.knockback's KNOCKBACK_RESISTANCE fraction for a species: ravager 0.75, zoglin 0.6, all others none.
[[nodiscard]] float meleeKnockbackResistance(std::string_view species);
// doSweepAttack's victim search box: getBoundingBox().inflate(1.0, 0.25, 1.0).
[[nodiscard]] Aabb sweepReach(const Aabb& victimBox);
// doSweepAttack's sweep_attack particle at attacker.getY(0.5) + ...: y = feet + attackerHeight * 0.5 (Entity.getY(0.5)), x/z one block
// along (-sin(yaw), cos(yaw)), with the same direction as its zero-count offset.
[[nodiscard]] SweepParticleOrigin sweepParticleOrigin(double attackerX, double attackerY, double attackerZ, double attackerHeight,
                                                        float yawDegrees);
// MaceItem.hurtEnemy's smash sound: heavy if the victim is on the ground and the fall is over five blocks, ground if on the ground, else air.
[[nodiscard]] std::string_view maceSmashSound(bool victimOnGround, double fallDistance);
// Player.damageStatsAndHearts: awardStat(DAMAGE_DEALT, Math.round(healthLost * 10)) and the number of damage_indicator particles.
[[nodiscard]] int meleeDamageDealtStat(float healthLost);
[[nodiscard]] int meleeDamageIndicatorCount(float healthLost);
// One damage_indicator particle's position and velocity for the three Gaussian draws (gx, gy, gz) sendParticles makes.
[[nodiscard]] MeleeParticleSpawn meleeDamageIndicator(double x, double y, double z, double victimHeight, double gx, double gy, double gz);
// The smash attack's burst at a block position with the event's data count.
[[nodiscard]] SmashAttackBurst smashAttackBurst(int blockX, int blockY, int blockZ, int data);
// One particle of spawnSmashAttackParticles' first loop: x/z = centre + Gaussian / 2, y = centre.y, speed = each Gaussian * 0.2.
[[nodiscard]] MeleeParticleSpawn smashAttackPillar(const SmashAttackBurst& burst, double gx, double gz, double vxGauss, double vyGauss,
                                                   double vzGauss);
// One particle of the second loop at index i: x/z = centre + 3.5 cos(i) / 3.5 sin(i) + Gaussian / 2, y = centre.y, speed = Gaussian * 0.05.
[[nodiscard]] MeleeParticleSpawn smashAttackRing(const SmashAttackBurst& burst, int index, double gx, double gz, double vxGauss,
                                                 double vyGauss, double vzGauss);

}  // namespace falcon
