#include "mob_anim.hpp"

#include <cmath>
#include <vector>

namespace falcon {

void animateMobModel(const std::string& type, EntityPart& model, const MobPose& pose) {
    const float age = static_cast<float>(pose.ageTicks);
    const auto turn = [&](const std::string& name, std::size_t axis, float radians) {
        if (EntityPart* part = model.find(name)) part->rotation[axis] += radians;
    };
    if (type == "squid" || type == "glow_squid") {  // SquidModel.setupAnim: the tentacles open and close together
        const float angle = std::abs(std::sin(age * 0.1f)) * 0.8f;
        for (int i = 0; i < 8; ++i) turn("tentacle" + std::to_string(i), 0, angle);
    } else if (type == "dolphin") {  // DolphinModel: the tail beats as it goes
        if (pose.walkSpeed > 0.05f) {
            turn("tail", 0, -0.1f - 0.1f * std::cos(age));
            turn("tail_fin", 0, -0.2f * std::cos(age));
        }
    } else if (type == "frog") {  // FrogModel: the legs go with its walk
        const float swing = std::cos(pose.walkPosition * 0.6662f) * pose.walkSpeed;
        turn("left_leg", 0, swing);
        turn("right_leg", 0, -swing);
        turn("left_arm", 0, -swing);
        turn("right_arm", 0, swing);
    } else if (type == "axolotl") {  // AxolotlModel: the tail sways and the legs paddle
        turn("tail", 1, 0.25f * std::sin(age * 0.2f));
        const float swing = std::cos(pose.walkPosition * 0.6662f) * pose.walkSpeed;
        turn("right_hind_leg", 0, swing);
        turn("left_front_leg", 0, swing);
        turn("left_hind_leg", 0, -swing);
        turn("right_front_leg", 0, -swing);
    } else if (type == "guardian" || type == "elder_guardian") {  // GuardianModel: the three parts of the tail swing
        const float swing = std::sin(age * 0.3f) * 0.2f;
        turn("tail0", 1, swing);
        turn("tail1", 1, swing);
        turn("tail2", 1, swing);
    } else if (type == "shulker") {  // ShulkerModel.setupAnim: the lid rises and turns as it peeks
        const float f = (0.5f + pose.action) * 3.1415927f;
        if (EntityPart* lid = model.find("lid")) {
            lid->offset[1] += (std::sin(f) - 1.0f) * 8.0f;
            if (f > 3.1415927f) lid->rotation[1] = std::pow(-1.0f + std::sin(f), 4.0f) * 3.1415927f * 0.125f;
        }
    } else if (type == "vex") {  // VexModel: the wings beat
        const float flap = std::cos(age * 1.2f) * 0.35f;
        turn("right_wing", 1, flap);
        turn("left_wing", 1, -flap);
    } else if (type == "wither") {  // WitherBossModel: the middle head looks, the other two nod
        turn("center_head", 1, pose.headYaw * 0.017453293f);
        turn("center_head", 0, pose.headPitch * 0.017453293f);
        turn("left_head", 0, std::sin(age * 0.05f) * 0.2f);
        turn("right_head", 0, std::cos(age * 0.05f) * 0.2f);
    } else if (type == "camel") {  // CamelAnimation's sit: the body comes down and the legs fold under it
        const float t = pose.action;
        if (EntityPart* body = model.find("body")) body->offset[1] += 17.0f * t;
        for (const char* leg : {"right_front_leg", "left_front_leg", "right_hind_leg", "left_hind_leg"}) {
            if (EntityPart* part = model.find(leg)) {
                part->offset[1] += 17.0f * t;
                part->rotation[0] = part->rotation[0] * (1.0f - t) - 1.5707964f * t;
            }
        }
    } else if (type == "chicken") {  // ChickenModel.setupAnim: strutting legs and fluttering wings
        const float p = pose.walkPosition * 0.6662f, s = pose.walkSpeed;
        if (EntityPart* leg = model.find("right_leg")) leg->rotation[0] = std::cos(p) * 1.4f * s;
        if (EntityPart* leg = model.find("left_leg")) leg->rotation[0] = std::cos(p + 3.1415927f) * 1.4f * s;
        const float flap = (std::sin(age * 0.6f) + 1.0f) * 0.25f * std::min(1.0f, s + pose.action);
        if (EntityPart* wing = model.find("right_wing")) wing->rotation[2] = flap;
        if (EntityPart* wing = model.find("left_wing")) wing->rotation[2] = -flap;
    } else if (type == "iron_golem") {  // IronGolemModel.setupAnim: heavy rhythmic stride & attack slam
        const float p = pose.walkPosition * 0.6662f, s = pose.walkSpeed;
        const float tri = (std::abs(std::fmod(pose.walkPosition, 13.0f) - 6.5f) - 3.25f) / 3.25f;
        if (EntityPart* leg = model.find("right_leg")) leg->rotation[0] = -1.5f * tri * s;
        if (EntityPart* leg = model.find("left_leg")) leg->rotation[0] = 1.5f * tri * s;
        const float armSwing = pose.action > 0.01f ? (-2.0f + 1.5f * std::sin(pose.action * 3.1415927f)) : (-0.2f + 1.5f * std::cos(p) * s);
        if (EntityPart* arm = model.find("right_arm")) arm->rotation[0] = armSwing;
        if (EntityPart* arm = model.find("left_arm")) arm->rotation[0] = pose.action > 0.01f ? armSwing : (-0.2f - 1.5f * std::cos(p) * s);
    } else if (type == "warden") {  // WardenModel: heavy sway, arms raise during sonic boom / roar (pose.action)
        const float swing = std::cos(pose.walkPosition * 0.6662f) * pose.walkSpeed * 0.6f;
        turn("left_leg", 0, swing);
        turn("right_leg", 0, -swing);
        const float roar = pose.action > 0.01f ? -1.4f * std::sin(pose.action * 3.1415927f) : 0.0f;
        turn("left_arm", 0, -swing * 0.7f + roar);
        turn("right_arm", 0, swing * 0.7f + roar);
        turn("left_tendril", 0, std::sin(age * 0.35f) * 0.25f);
        turn("right_tendril", 0, -std::sin(age * 0.35f) * 0.25f);
    } else if (type == "villager" || type == "wandering_trader" || type == "witch" || type == "pillager" || type == "vindicator" || type == "evoker" || type == "illusioner") {
        // VillagerModel / IllagerModel.setupAnim: vanilla full-amplitude leg stride + illager attack/spell/crossbow poses.
        const float p = pose.walkPosition * 0.6662f, s = pose.walkSpeed;
        if (EntityPart* leg = model.find("right_leg")) leg->rotation[0] = std::cos(p) * 1.4f * s;
        if (EntityPart* leg = model.find("left_leg")) leg->rotation[0] = std::cos(p + 3.1415927f) * 1.4f * s;
        if (type == "vindicator" && pose.action > 0.01f) {
            const float slam = -1.8f + 1.2f * std::sin(pose.action * 3.1415927f);
            if (EntityPart* ra = model.find("right_arm")) ra->rotation[0] = slam;
        } else if ((type == "evoker" || type == "illusioner") && pose.action > 0.01f) {
            if (EntityPart* ra = model.find("right_arm")) { ra->rotation[2] = 2.3561945f; ra->rotation[0] = -0.3f * std::sin(age * 0.6662f); }
            if (EntityPart* la = model.find("left_arm"))  { la->rotation[2] = -2.3561945f; la->rotation[0] = -0.3f * std::sin(age * 0.6662f); }
        } else if (type == "pillager") {
            if (EntityPart* ra = model.find("right_arm")) { ra->rotation[0] = -0.9f + pose.headPitch * 0.0174533f; ra->rotation[1] = -0.3f + pose.headYaw * 0.0174533f; }
            if (EntityPart* la = model.find("left_arm"))  { la->rotation[0] = -0.9f + pose.headPitch * 0.0174533f; la->rotation[1] = 0.6f + pose.headYaw * 0.0174533f; }
        }
    } else if (type == "horse" || type == "donkey" || type == "mule" || type == "skeleton_horse" || type == "zombie_horse" || type == "llama" || type == "trader_llama") {
        // Gentle tail swish & head nod during movement.
        const float s = pose.walkSpeed;
        turn("tail", 0, 0.25f * s + std::sin(age * 0.08f) * 0.08f);
        turn("tail", 2, std::sin(age * 0.06f) * 0.1f);
        if (EntityPart* headParts = model.find("head_parts")) {
            headParts->rotation[0] += std::sin(pose.walkPosition * 0.6662f) * 0.12f * s;
        }
    } else if (type == "wolf" || type == "fox" || type == "cat" || type == "ocelot") {
        // Tail wag while walking and gentle idle sway.
        const float p = pose.walkPosition * 0.6662f, s = pose.walkSpeed;
        turn("tail", 1, std::cos(p) * 0.65f * s + std::sin(age * 0.14f) * 0.12f);
        turn("real_tail", 1, std::cos(p) * 0.65f * s + std::sin(age * 0.14f) * 0.12f);
    } else if (type == "bee") {  // BeeModel.setupAnim: rapid buzzing wings and gentle hover bob
        const float flap = std::cos(age * 2.1f) * 3.1415927f * 0.15f;
        if (EntityPart* w = model.find("right_wing")) w->rotation[2] = flap;
        if (EntityPart* w = model.find("left_wing")) w->rotation[2] = -flap;
        if (EntityPart* b = model.find("bone")) b->offset[1] += std::cos(age * 0.18f) * 0.9f;
    } else if (type == "bat") {  // BatModel: fast flapping wings while flying
        const float flap = std::cos(age * 1.3f) * 3.1415927f * 0.25f;
        if (EntityPart* w = model.find("right_wing")) w->rotation[1] = flap;
        if (EntityPart* w = model.find("left_wing")) w->rotation[1] = -flap;
        if (EntityPart* w = model.find("right_wing_tip")) w->rotation[1] = flap * 0.5f;
        if (EntityPart* w = model.find("left_wing_tip")) w->rotation[1] = -flap * 0.5f;
        if (EntityPart* b = model.find("body")) b->offset[1] += std::sin(age * 0.2f) * 0.5f;
    } else if (type == "phantom") {  // PhantomModel.setupAnim: sweeping nocturnal wing beats & tail undulation
        const float f = age * 0.28f;
        const float wing = std::cos(f) * 0.28f;
        if (EntityPart* w = model.find("left_wing_base")) w->rotation[2] = 0.1f + wing;
        if (EntityPart* w = model.find("right_wing_base")) w->rotation[2] = -(0.1f + wing);
        if (EntityPart* w = model.find("left_wing_tip")) w->rotation[2] = 0.1f + std::cos(f - 0.5f) * 0.28f;
        if (EntityPart* w = model.find("right_wing_tip")) w->rotation[2] = -(0.1f + std::cos(f - 0.5f) * 0.28f);
        if (EntityPart* t = model.find("tail_base")) t->rotation[0] = -(0.08f + std::cos(f * 2.0f) * 0.08f);
        if (EntityPart* t = model.find("tail_tip")) t->rotation[0] = -(0.08f + std::cos(f * 2.0f) * 0.12f);
    } else if (type == "blaze") {  // BlazeModel.setupAnim: 3 concentric rings of orbiting rods
        float angle = age * 3.1415927f * -0.1f;
        for (int i = 0; i < 4; ++i) {
            if (EntityPart* p = model.find("part" + std::to_string(i))) {
                p->offset[0] = std::cos(angle) * 9.0f;
                p->offset[1] = -2.0f + std::cos((static_cast<float>(i * 2) + age) * 0.25f);
                p->offset[2] = std::sin(angle) * 9.0f;
            }
            angle += 1.5707964f;
        }
        angle = 0.7853982f + age * 3.1415927f * 0.03f;
        for (int i = 4; i < 8; ++i) {
            if (EntityPart* p = model.find("part" + std::to_string(i))) {
                p->offset[0] = std::cos(angle) * 7.0f;
                p->offset[1] = 2.0f + std::cos((static_cast<float>(i * 2) + age) * 0.25f);
                p->offset[2] = std::sin(angle) * 7.0f;
            }
            angle += 1.5707964f;
        }
        angle = 0.4712389f + age * 3.1415927f * -0.05f;
        for (int i = 8; i < 12; ++i) {
            if (EntityPart* p = model.find("part" + std::to_string(i))) {
                p->offset[0] = std::cos(angle) * 5.0f;
                p->offset[1] = 11.0f + std::cos((static_cast<float>(i) * 1.5f + age) * 0.5f);
                p->offset[2] = std::sin(angle) * 5.0f;
            }
            angle += 1.5707964f;
        }
    } else if (type == "ghast") {  // GhastModel.setupAnim: undulating tentacles
        for (int i = 0; i < 9; ++i) turn("tentacle" + std::to_string(i), 0, 0.2f * std::sin(age * 0.3f + static_cast<float>(i)) + 0.4f);
    } else if (type == "silverfish" || type == "endermite") {
        for (int i = 0; i < 7; ++i) turn("segment" + std::to_string(i), 1, std::cos(age * 0.9f + static_cast<float>(i) * 0.15f * 3.1415927f) * 3.1415927f * 0.05f * static_cast<float>(1 + std::abs(i - 2)));
    } else if (type == "parrot") {
        const float flap = std::cos(age * 1.1f) * 0.45f;
        turn("right_wing", 2, flap);
        turn("left_wing", 2, -flap);
    } else if (type == "armadillo") {  // ArmadilloModel: rolled up only the ball shows, otherwise everything but it
        const bool rolled = pose.action > 0.5f;
        std::erase_if(model.children, [rolled](const EntityPart& part) { return rolled ? part.name != "cube" : part.name == "cube"; });
    } else if (type == "sniffer") {  // SnifferModel: six legs walking, and the head down while it digs
        const float swing = std::cos(pose.walkPosition * 0.6662f) * pose.walkSpeed;
        turn("right_front_leg", 0, swing);
        turn("right_mid_leg", 0, -swing);
        turn("right_hind_leg", 0, swing);
        turn("left_front_leg", 0, -swing);
        turn("left_mid_leg", 0, swing);
        turn("left_hind_leg", 0, -swing);
        turn("head", 0, 0.9f * pose.action + std::sin(age * 0.5f) * 0.1f * pose.action);
    } else if (type == "allay") {  // AllayModel: the wings beat
        const float flap = std::cos(age * 1.0f) * 0.4f;
        turn("right_wing", 1, -flap);
        turn("left_wing", 1, flap);
    } else if (type == "breeze") {  // BreezeModel: the rods turn about it (the wind is a layer of its own)
        std::erase_if(model.children, [](const EntityPart& part) { return part.name == "wind_body"; });
        turn("rods", 1, age * 0.35f);
    } else if (type == "sheep") {  // SheepModel.setupAnim: smooth grazing head-dip when eating grass
        if (pose.action > 0.001f) {
            if (EntityPart* head = model.find("head")) {
                head->offset[1] += 4.5f * pose.action;
                head->rotation[0] = (0.62831855f + 0.2199115f * std::sin(age * 0.7f)) * pose.action + head->rotation[0] * (1.0f - pose.action);
            }
        }
    } else if (type == "rabbit") {  // RabbitModel.setupAnim: hop legs and twitch ears
        const float hop = std::sin(pose.walkPosition * 0.6662f) * pose.walkSpeed;
        turn("left_haunch", 0, hop * 0.85f);
        turn("right_haunch", 0, hop * 0.85f);
        turn("left_hind_foot", 0, hop * 0.85f);
        turn("right_hind_foot", 0, hop * 0.85f);
        turn("left_front_leg", 0, -hop * 0.7f);
        turn("right_front_leg", 0, -hop * 0.7f);
        const float ear = std::sin(age * 0.14f) * 0.05f;
        turn("left_ear", 0, pose.headPitch * 0.0174533f + ear);
        turn("right_ear", 0, pose.headPitch * 0.0174533f - ear);
        turn("left_ear", 1, pose.headYaw * 0.0174533f);
        turn("right_ear", 1, pose.headYaw * 0.0174533f);
    } else if (type == "tadpole") {  // TadpoleModel: the tail wags
        turn("tail", 1, -0.25f * std::sin(age * 0.3f));
    }
}

}  // namespace falcon
