// Player.attack's numbers and MaceItem's rules, from the 26.3 bytecode (Player.attack, canCriticalAttack, isSweepAttack, doSweepAttack,
// MaceItem.canSmashAttack, getAttackDamageBonus, knockback, getKnockbackPower).

#include "falcon/world/melee.hpp"

#include <algorithm>
#include <cmath>

namespace falcon {

float meleeStrengthScale(int ticksSinceAttack, float attackSpeed, float partialTick) {
    if (attackSpeed <= 0.0f) return 0.0f;
    const float delay = 20.0f / attackSpeed;
    const float scale = (static_cast<float>(ticksSinceAttack) + partialTick) / delay;
    return std::clamp(scale, 0.0f, 1.0f);
}

bool maceCanSmashAttack(double fallDistance, bool fallFlying) {
    return fallDistance > 1.5 && !fallFlying;
}

float maceSmashDamage(double fallDistance, float smashPerBlock) {
    const double fallen = fallDistance;
    double bonus = 0.0;
    if (fallen <= 3.0) {
        bonus = 4.0 * fallen;
    } else if (fallen <= 8.0) {
        bonus = 12.0 + 2.0 * (fallen - 3.0);
    } else {
        bonus = 22.0 + fallen - 8.0;
    }
    bonus += static_cast<double>(smashPerBlock) * fallen;
    return static_cast<float>(bonus);
}

MeleeResult computeMeleeAttack(const MeleeAttacker& attacker, const MeleeEnchantments& enchants, const MeleeWeapon& weapon, bool targetLiving) {
    MeleeResult r;
    r.strength = meleeStrengthScale(attacker.ticksSinceAttack, attacker.attackSpeed, 0.5f);
    // f = strengthScale(0.5) * (getEnchantedDamage(target, base, source) - base): the enchantment bonus scales with the charge.
    r.enchantedBonus = r.strength * enchants.attackBonus;
    // base *= baseDamageScaleFactor() = 0.2 + strength^2 * 0.8.
    float base = attacker.attackDamage * (0.2f + r.strength * r.strength * 0.8f);
    // Player.attack returns here (postPiercingAttack) when both the charged base and the enchantment bonus are non-positive: no strong test,
    // no sprint sound, no mace bonus, no hurt, no wear, no exhaustion. The check comes before Item.getAttackDamageBonus.
    if (base <= 0.0f && r.enchantedBonus <= 0.0f) {
        r.skipped = true;
        return r;
    }
    r.strong = r.strength > 0.9f;
    r.sprintKnockback = attacker.sprinting && r.strong;
    // base += Item.getAttackDamageBonus(target, base, source): only MaceItem's is nonzero, and only while canSmashAttack holds.
    r.smash = weapon.mace && maceCanSmashAttack(attacker.fallDistance, attacker.fallFlying);
    if (r.smash) base += maceSmashDamage(attacker.fallDistance, enchants.smashPerBlock);
    // canCriticalAttack: falling, airborne, off ladders, out of water, no blindness, not a passenger, a living target, not sprinting.
    r.crit = r.strong && attacker.fallDistance > 0.0 && !attacker.onGround && !attacker.onClimbable && !attacker.inWater &&
             !attacker.mobilityRestricted && !attacker.passenger && targetLiving && !attacker.sprinting;
    if (r.crit) base *= 1.5f;
    r.base = base;
    r.damage = base + r.enchantedBonus;
    // isSweepAttack(strong, crit, sprintKnockback): the known horizontal speed is under (getSpeed() * 2.5)^2, and a sword is in hand.
    const double reach = static_cast<double>(attacker.movementSpeed) * 2.5;
    r.sweep = r.strong && !r.crit && !r.sprintKnockback && attacker.onGround && attacker.horizontalSpeedSqr < reach * reach && attacker.mainHandSword;
    return r;
}

float sweepBaseDamage(float baseAfterCrit, float sweepingDamageRatio) { return 1.0f + sweepingDamageRatio * baseAfterCrit; }

float sweepVictimDamage(float sweepBase, float attackBonusForVictim, float strength) {
    return (sweepBase + attackBonusForVictim) * strength;
}

MaceKnockback maceKnockbackFor(double dx, double dy, double dz, double attackerFallDistance, double knockbackResistance) {
    MaceKnockback out;
    const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double power = (3.5 - length) * 0.7 * (attackerFallDistance > 5.0 ? 2.0 : 1.0) * (1.0 - knockbackResistance);
    out.pushes = power > 0.0;
    if (!out.pushes) return out;
    // Vec3.normalize: a vector shorter than 1e-4 becomes zero, otherwise scaled by 1 / length.
    double nx = 0.0, nz = 0.0;
    if (length >= 1.0e-4) {
        nx = dx / length;
        nz = dz / length;
    }
    out.x = nx * power;
    out.y = 0.7;
    out.z = nz * power;
    return out;
}

MeleeVisualEffects meleeVisualEffects(const MeleeResult& result) {
    MeleeVisualEffects out;
    if (result.crit) {
        out.crit = true;
        out.sound = "entity.player.attack.crit";
    }
    // The strong/weak sound plays only when the hit was neither a crit nor a sweep. (The sprinting knockback sound is played earlier, before
    // the hit, by Player.attack itself; it does not replace this one.)
    if (!result.crit && !result.sweep) out.sound = result.strong ? "entity.player.attack.strong" : "entity.player.attack.weak";
    out.magicCrit = result.enchantedBonus > 0.0f;
    return out;
}

float meleeExtraKnockback(float baseKnockback, bool sprintKnockback) { return baseKnockback + (sprintKnockback ? 0.5f : 0.0f); }

float meleeKnockbackBonus(float effectValue) { return effectValue * 0.5f; }

float meleeKnockbackResistance(std::string_view species) {
    if (species == "ravager") return 0.75f;
    if (species == "zoglin") return 0.6f;
    return 0.0f;
}

Aabb sweepReach(const Aabb& box) { return {box.minX - 1.0, box.minY - 0.25, box.minZ - 1.0, box.maxX + 1.0, box.maxY + 0.25, box.maxZ + 1.0}; }

bool sweepTargetEligible(bool isVictim, bool alliedToAttacker, bool markerArmorStand, double distanceToAttackerSqr) {
    return !isVictim && !alliedToAttacker && !markerArmorStand && distanceToAttackerSqr < 9.0;
}

bool maceKnockbackTargetEligible(bool spectator, bool isAttacker, bool isVictim, bool alliedToAttacker, bool tamedOwnedByVictim,
                                 bool markerArmorStand, bool creativeFlying, double distanceToVictimSqr) {
    return !spectator && !isAttacker && !isVictim && !alliedToAttacker && !tamedOwnedByVictim && !markerArmorStand &&
           distanceToVictimSqr <= 12.25 && !creativeFlying;
}

float explosionSoundPitch(float randomA, float randomB) { return (1.0f + (randomA - randomB) * 0.2f) * 0.7f; }

SweepParticleOrigin sweepParticleOrigin(double attackerX, double attackerY, double attackerZ, double attackerHeight, float yawDegrees) {
    const float radians = yawDegrees * 0.017453292f;
    const double dx = -static_cast<double>(static_cast<float>(std::sin(static_cast<double>(radians))));
    const double dz = static_cast<double>(static_cast<float>(std::cos(static_cast<double>(radians))));
    // Entity.getY(0.5): position.y + getBbHeight() * 0.5, the middle of the attacker's hitbox.
    return {attackerX + dx, attackerY + attackerHeight * 0.5, attackerZ + dz, dx, 0.0, dz};
}

std::string_view maceSmashSound(bool victimOnGround, double fallDistance) {
    if (victimOnGround) return fallDistance > 5.0 ? "item.mace.smash_ground_heavy" : "item.mace.smash_ground";
    return "item.mace.smash_air";
}

int meleeDamageDealtStat(float healthLost) { return static_cast<int>(std::floor(healthLost * 10.0f + 0.5f)); }

int meleeDamageIndicatorCount(float healthLost) {
    if (!(healthLost > 2.0f)) return 0;
    return static_cast<int>(static_cast<double>(healthLost) * 0.5);
}

MeleeParticleSpawn meleeDamageIndicator(double x, double y, double z, double victimHeight, double gx, double gy, double gz) {
    // ServerLevel.sendParticles: count > 0 scatters x/y/z by gaussian * (xDist/yDist/zDist) and passes gaussian * speed as velocity.
    // damageStatsAndHearts uses (x, victim.getY(0.5), z), offsets (0.1, 0, 0.1), speed 0.2.
    constexpr double kDistXZ = 0.1, kSpeed = 0.2;
    return {x + gx * kDistXZ, y + victimHeight * 0.5 + gy * 0.0, z + gz * kDistXZ, gx * kSpeed, gy * kSpeed, gz * kSpeed};
}

SmashAttackBurst smashAttackBurst(int blockX, int blockY, int blockZ, int data) {
    // The loops count `(float)i < (float)data / n` for n = 3.0f and 1.5f: the least i whose float is not below the limit. Resolve the
    // float boundary directly so a huge data value costs nothing and the last included index is exactly the game's.
    const auto loopCount = [&](float divisor) {
        const float limit = static_cast<float>(data) / divisor;
        if (!(limit > 0.0f)) return 0;
        int count = static_cast<int>(std::ceil(static_cast<double>(limit)));
        while (static_cast<float>(count) < limit) ++count;
        while (count > 0 && static_cast<float>(count - 1) >= limit) --count;
        return count;
    };
    SmashAttackBurst burst;
    burst.x = static_cast<double>(blockX) + 0.5;
    burst.y = static_cast<double>(blockY) + 1.0;  // Vec3.atCenterOf(pos).add(0, 0.5, 0)
    burst.z = static_cast<double>(blockZ) + 0.5;
    burst.pillarCount = loopCount(3.0f);
    burst.ringCount = loopCount(1.5f);
    return burst;
}

MeleeParticleSpawn smashAttackPillar(const SmashAttackBurst& burst, double gx, double gz, double vxGauss, double vyGauss, double vzGauss) {
    // (double)0.2f is the constant the bytecode multiplies the speed Gaussians by.
    const double scale = static_cast<double>(0.2f);
    return {burst.x + gx / 2.0, burst.y, burst.z + gz / 2.0, vxGauss * scale, vyGauss * scale, vzGauss * scale};
}

MeleeParticleSpawn smashAttackRing(const SmashAttackBurst& burst, int index, double gx, double gz, double vxGauss, double vyGauss, double vzGauss) {
    // (double)0.05f likewise.
    const double scale = static_cast<double>(0.05f);
    const double i = static_cast<double>(index);
    return {burst.x + 3.5 * std::cos(i) + gx / 2.0, burst.y, burst.z + 3.5 * std::sin(i) + gz / 2.0, vxGauss * scale, vyGauss * scale,
            vzGauss * scale};
}

}  // namespace falcon
