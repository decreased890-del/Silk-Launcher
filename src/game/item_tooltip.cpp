#include "falcon/game/item_tooltip.hpp"

#include "falcon/game/item_names.hpp"
#include "falcon/world/books.hpp"
#include "falcon/world/bundle.hpp"
#include "falcon/world/components.hpp"
#include "falcon/world/dye.hpp"
#include "falcon/world/potions.hpp"
#include "falcon/world/projectile_rules.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace falcon {
namespace {

constexpr std::uint32_t kTooltipRed = 0xFFFF5555u;

// Replaces the first placeholder ("%s", "%1$s", "%2$s") of each kind in turn with the values.
std::string formatTooltip(std::string pattern, const std::string& a, const std::string& b = {}) {
    const std::string* values[2] = {&a, &b};
    std::size_t next = 0;
    for (std::size_t at = pattern.find('%'); at != std::string::npos; at = pattern.find('%', at)) {
        std::size_t length = 0;
        std::size_t index = next;
        if (pattern.compare(at, 2, "%s") == 0) {
            length = 2;
            ++next;
        } else if (at + 3 < pattern.size() && pattern[at + 2] == '$' && pattern[at + 3] == 's' && (pattern[at + 1] == '1' || pattern[at + 1] == '2')) {
            length = 4;
            index = static_cast<std::size_t>(pattern[at + 1] - '1');
        }
        if (length == 0 || index > 1) {
            ++at;
            continue;
        }
        pattern.replace(at, length, *values[index]);
        at += values[index]->size();
    }
    return pattern;
}

// MobEffectCategory.HARMFUL: red in a tooltip; the beneficial and the neutral ones are blue.
bool isHarmful(const std::string& id) {
    static const char* const kHarmful[] = {"slowness", "mining_fatigue", "instant_damage", "nausea", "blindness", "hunger", "weakness", "poison",
                                           "wither", "levitation", "unluck", "darkness", "wind_charged", "weaving", "oozing", "infested"};
    return std::any_of(std::begin(kHarmful), std::end(kHarmful), [&](const char* name) { return id == name; });
}

// MobEffects' attribute modifiers: the amount a level adds, and whether it is a part of the total (shown as a percentage).
struct EffectAttribute {
    const char* effect;
    const char* attribute;
    double amount;
    bool percent;
};
constexpr EffectAttribute kEffectAttributes[] = {
    {"speed", "movement_speed", 0.2, true},        {"slowness", "movement_speed", -0.15, true},  {"haste", "attack_speed", 0.1, true},
    {"mining_fatigue", "attack_speed", -0.1, true}, {"strength", "attack_damage", 3.0, false},    {"weakness", "attack_damage", -4.0, false},
    {"jump_boost", "safe_fall_distance", 1.0, false}, {"invisibility", "waypoint_transmit_range", -1.0, true},
    {"health_boost", "max_health", 4.0, false},     {"absorption", "max_absorption", 4.0, false}, {"luck", "luck", 1.0, false},
    {"unluck", "luck", -1.0, false},
};

std::string effectName(const MobEffectSpec& spec, const Language& language) {
    std::string name = language.get("effect.minecraft." + spec.id);
    if (spec.amplifier > 0) name = formatTooltip(language.get("potion.withAmplifier"), name, language.get("potion.potency." + std::to_string(spec.amplifier)));
    return name;
}

// PotionContents.addPotionTooltip: a line an effect with its time, "No Effects" for none, and under "When Applied:" what the effects
// change. `durationScale` is the item's potion_duration_scale.
void addPotionLines(std::vector<TooltipLine>& lines, const std::vector<MobEffectSpec>& effects, float durationScale, const Language& language) {
    if (effects.empty()) {
        lines.push_back({language.get("effect.none"), kTooltipGray});
        return;
    }
    for (const MobEffectSpec& spec : effects) {
        std::string line = effectName(spec, language);
        const int ticks = static_cast<int>(std::floor(static_cast<float>(spec.duration) * durationScale));
        if (spec.duration < 0) {
            line = formatTooltip(language.get("potion.withDuration"), line, language.get("effect.duration.infinite"));
        } else if (spec.duration > 20) {
            line = formatTooltip(language.get("potion.withDuration"), line, formatTickDuration(ticks));
        }
        lines.push_back({std::move(line), isHarmful(spec.id) ? kTooltipRed : kTooltipBlue});
    }
    bool headed = false;
    for (const MobEffectSpec& spec : effects) {
        for (const EffectAttribute& a : kEffectAttributes) {
            if (spec.id != a.effect) continue;
            if (!headed) {
                lines.push_back({"", kTooltipGray});
                lines.push_back({language.get("potion.whenDrank"), kTooltipDarkPurple});
                headed = true;
            }
            const double amount = a.amount * (spec.amplifier + 1);
            const double shown = std::abs(a.percent ? amount * 100.0 : amount);
            const std::string key = std::string("attribute.modifier.") + (amount > 0.0 ? "plus." : "take.") + (a.percent ? "2" : "0");
            lines.push_back({formatTooltip(language.get(key), formatTooltipNumber(shown), language.get(std::string("attribute.name.") + a.attribute)),
                             amount > 0.0 ? kTooltipBlue : kTooltipRed});
        }
    }
}

// SmithingTemplateItem.appendHoverText: what a template is for and what it takes.
void addTemplateLines(std::vector<TooltipLine>& lines, const std::string& kind, const Language& language) {
    const std::string key = "item.minecraft.smithing_template.";
    lines.push_back({language.get("item.minecraft.smithing_template"), kTooltipGray});
    lines.push_back({"", kTooltipGray});
    lines.push_back({language.get(key + "applies_to"), kTooltipGray});
    lines.push_back({" " + language.get(key + kind + ".applies_to"), kTooltipBlue});
    lines.push_back({language.get(key + "ingredients"), kTooltipGray});
    lines.push_back({" " + language.get(key + kind + ".ingredients"), kTooltipBlue});
}

// The firework colours of a component's "[I;1,2]" list by the dye they came from ("Red, Custom").
std::string colorNames(std::string_view list, const Language& language) {
    std::string out;
    const std::size_t semicolon = list.find(';');
    std::size_t at = semicolon == std::string_view::npos ? 1 : semicolon + 1;
    while (at < list.size() && list[at] != ']') {
        const long value = std::strtol(std::string(list.substr(at, 16)).c_str(), nullptr, 10);
        std::string name = language.get("item.minecraft.firework_star.custom_color");
        for (int i = 0; i < 16; ++i) {
            if (dye::kFireworkColor[i] == static_cast<std::uint32_t>(value)) name = language.get(std::string("item.minecraft.firework_star.") + dye::kNames[i]);
        }
        out += out.empty() ? name : ", " + name;
        const std::size_t comma = list.find(',', at);
        if (comma == std::string_view::npos) break;
        at = comma + 1;
    }
    return out;
}

std::string shapeName(std::string_view explosion, const Language& language) {
    std::string_view shape = compoundField(explosion, "shape");
    if (shape.size() >= 2 && (shape.front() == '"' || shape.front() == '\'')) shape = shape.substr(1, shape.size() - 2);
    return language.get("item.minecraft.firework_star.shape." + std::string(shape.empty() ? "small_ball" : shape));
}

// FireworkExplosion.addAdditionalTooltip: its colours, what it fades to, and whether it trails and twinkles.
void addExplosionDetails(std::vector<TooltipLine>& lines, std::string_view explosion, const std::string& indent, const Language& language) {
    const std::string_view colors = compoundField(explosion, "colors");
    if (const std::string names = colorNames(colors, language); !names.empty()) lines.push_back({indent + names, kTooltipGray});
    if (const std::string names = colorNames(compoundField(explosion, "fade_colors"), language); !names.empty()) {
        lines.push_back({indent + language.get("item.minecraft.firework_star.fade_to") + " " + names, kTooltipGray});
    }
    const auto set = [&](const char* key) {
        const std::string_view value = compoundField(explosion, key);
        return !value.empty() && value != "0b" && value != "false";
    };
    if (set("has_trail")) lines.push_back({indent + language.get("item.minecraft.firework_star.trail"), kTooltipGray});
    if (set("has_twinkle")) lines.push_back({indent + language.get("item.minecraft.firework_star.flicker"), kTooltipGray});
}

}  // namespace

std::string formatTickDuration(int ticks) {
    const int seconds = std::max(ticks, 0) / 20;
    char buffer[24];
    if (seconds >= 3600) {
        std::snprintf(buffer, sizeof(buffer), "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%02d:%02d", seconds / 60, seconds % 60);
    }
    return buffer;
}

void appendComponentTooltip(std::vector<TooltipLine>& lines, const ItemStack& stack, const Language& language) {
    const std::string& name = stack.type().name;
    if (isPotionBottle(stack.item) || name == "tipped_arrow") {
        // (the potion_duration_scale of the item: a lingering cloud's share and a tipped arrow's)
        const float scale = name == "tipped_arrow" ? 0.125f : name == "lingering_potion" ? 0.25f : 1.0f;
        PotionContents potion = potionOfStack(stack);
        // (a tipped arrow is no bottle: its potion is on the stack, or written in its components)
        if (potion.isEmpty() && name == "tipped_arrow") potion = stack.potion.isEmpty() ? makePotionContents(potionFromComponents(stack.components)) : stack.potion;
        if (!potion.isEmpty()) addPotionLines(lines, potion.effects, scale, language);
    }
    if (name == "netherite_upgrade_smithing_template") {
        addTemplateLines(lines, "netherite_upgrade", language);
    } else if (name.ends_with("_armor_trim_smithing_template")) {
        addTemplateLines(lines, "armor_trim", language);
    }
    // Fireworks.addToTooltip: how long a rocket flies.
    if (name == "firework_rocket") {
        const int flight = projectiles::rocketFlightDuration(stack.components);
        if (flight > 0) lines.push_back({formatTooltip(language.get("item.minecraft.firework_rocket.flight_duration"), std::to_string(flight)), kTooltipGray});
        // (the bursts, alike ones counted together)
        const std::vector<std::string_view> explosions = compoundsOf(compoundField(componentValue(stack.components, "fireworks"), "explosions"));
        for (std::size_t i = 0; i < explosions.size(); ++i) {
            if (std::find(explosions.begin(), explosions.begin() + static_cast<std::ptrdiff_t>(i), explosions[i]) != explosions.begin() + static_cast<std::ptrdiff_t>(i)) continue;
            const auto count = std::count(explosions.begin(), explosions.end(), explosions[i]);
            const std::string shape = shapeName(explosions[i], language);
            lines.push_back({count == 1 ? formatTooltip(language.get("item.minecraft.firework_rocket.single_star"), shape)
                                        : formatTooltip(language.get("item.minecraft.firework_rocket.multiple_stars"), std::to_string(count), shape),
                             kTooltipGray});
            addExplosionDetails(lines, explosions[i], "  ", language);
        }
    }
    // PotDecorations.addToTooltip: what is on the back, left, right and front of a pot.
    if (name == "decorated_pot") {
        std::string_view list = componentValue(stack.components, "pot_decorations");
        if (!list.empty()) {
            lines.push_back({"", kTooltipGray});
            for (std::size_t at = list.find("minecraft:"); at != std::string_view::npos; at = list.find("minecraft:", at + 10)) {
                std::size_t end = at + 10;
                while (end < list.size() && (std::isalnum(static_cast<unsigned char>(list[end])) != 0 || list[end] == '_')) ++end;
                lines.push_back({language.get("item.minecraft." + std::string(list.substr(at + 10, end - at - 10))), kTooltipGray});
            }
        }
    }
    // BundleItem's tooltip: what it holds and how full it is (the game draws these as a grid and a bar; here they are lines).
    if (bundle::isBundle(stack)) {
        if (stack.contents.empty()) {
            lines.push_back({language.get("item.minecraft.bundle.empty.description"), kTooltipGray});
        } else {
            for (const ItemStack& held : stack.contents) {
                lines.push_back({formatTooltip(language.get("item.container.item_count"), itemDisplayName(held, language), std::to_string(held.count)), 0xFFFFFFFFu});
            }
        }
        const int weight = bundle::contentWeight(stack);
        lines.push_back({formatTooltip(language.get("item.minecraft.bundle.fullness"), std::to_string(weight), std::to_string(bundle::kFull)), kTooltipGray});
    }
    // ItemContainerContents.addToTooltip: the first five stacks of a shulker box, and how many more there are.
    if (name.ends_with("shulker_box") && !stack.contents.empty()) {
        int shown = 0, more = 0;
        for (const ItemStack& held : stack.contents) {
            if (held.isEmpty()) continue;
            if (shown < 5) {
                lines.push_back({formatTooltip(language.get("item.container.item_count"), itemDisplayName(held, language), std::to_string(held.count)), 0xFFFFFFFFu});
                ++shown;
            } else {
                ++more;
            }
        }
        if (more > 0) lines.push_back({formatTooltip(language.get("item.container.more_items"), std::to_string(more)), 0xFFFFFFFFu});
    }
    // (a stack from a server or the creative inventory only has this in its components' text)
    if (const std::vector<std::string_view> held = compoundsOf(componentValue(stack.components, "container")); !held.empty()) {
        constexpr std::size_t kShown = 5;
        for (std::size_t i = 0; i < held.size() && i < kShown; ++i) {
            const std::string_view item = compoundField(held[i], "item");  // ({slot:0,item:{id:..,count:..}})
            const std::string_view entry = item.empty() ? held[i] : item;
            std::string_view id = compoundField(entry, "id");
            if (id.size() >= 2 && id.front() == '"') id = id.substr(1, id.size() - 2);
            if (id.starts_with("minecraft:")) id.remove_prefix(10);
            const auto known = itemRegistry().find(std::string(id));
            if (!known) continue;
            const long count = std::max(1L, std::strtol(std::string(compoundField(entry, "count")).c_str(), nullptr, 10));
            lines.push_back({formatTooltip(language.get("item.container.item_count"), itemDisplayName(ItemStack(*known, 1), language), std::to_string(count)), 0xFFFFFFFFu});
        }
        if (held.size() > kShown) {
            lines.push_back({formatTooltip(language.get("item.container.more_items"), std::to_string(held.size() - kShown)), 0xFFFFFFFFu});
        }
    }
    // FireworkExplosion.addToTooltip: a star's own burst.
    if (name == "firework_star") {
        if (const std::string_view burst = componentValue(stack.components, "firework_explosion"); !burst.empty()) {
            lines.push_back({shapeName(burst, language), kTooltipGray});
            addExplosionDetails(lines, burst, "", language);
        }
    }
    // Item.getTooltipLines: an unbreakable thing says so.
    if (stack.components.find("unbreakable") != std::string::npos) lines.push_back({language.get("item.unbreakable"), kTooltipBlue});
    // MapId.addToTooltip
    if (stack.mapId >= 0) lines.push_back({formatTooltip(language.get("filled_map.id"), std::to_string(stack.mapId)), kTooltipGray});
    // SpawnerBlock.appendHoverText: an empty spawner says how it is set.
    if ((name == "spawner" || name == "trial_spawner") && stack.components.empty()) {
        lines.push_back({"", kTooltipGray});
        lines.push_back({language.get("block.minecraft.spawner.desc1"), kTooltipGray});
        lines.push_back({" " + language.get("block.minecraft.spawner.desc2"), kTooltipBlue});
    }
    // DyedItemColor.addToTooltip
    if (dye::dyedColor(stack.components) >= 0) lines.push_back({language.get("item.dyed"), kTooltipGray});
    // InstrumentComponent.addToTooltip: the call a goat horn blows (ponder unless its components say another).
    if (name == "goat_horn") {
        std::string call = "ponder";
        for (const char* other : {"sing", "seek", "feel", "admire", "call", "yearn", "dream"}) {
            if (stack.components.find(std::string(other) + "_goat_horn") != std::string::npos) call = other;
        }
        lines.push_back({language.get("instrument.minecraft." + call + "_goat_horn"), kTooltipGray});
    }
    // WrittenBookContent.addToTooltip: "by <author>" and which copy it is.
    if (name == "written_book") {
        const BookContent& book = bookOf(stack);
        if (!book.author.empty()) lines.push_back({formatTooltip(language.get("book.byAuthor"), book.author), kTooltipGray});
        if (book.present) lines.push_back({language.get(bookGenerationKey(book.generation)), kTooltipGray});
    }
    // ChargedProjectiles.addToTooltip: what a wound crossbow holds, three of it with multishot.
    if (name == "crossbow" && stack.charged && stack.loadedItem != Item::Air) {
        ItemStack loaded(stack.loadedItem, 1);
        loaded.potion = makePotionContents(stack.loadedPotion);
        const std::string shown = "[" + itemDisplayName(loaded, language) + "]";
        const bool multishot = std::any_of(stack.enchantments.begin(), stack.enchantments.end(), [](const AppliedEnchantment& e) { return e.id == "minecraft:multishot"; });
        lines.push_back({multishot ? formatTooltip(language.get("item.minecraft.crossbow.projectile.multiple"), "3", shown)
                                   : formatTooltip(language.get("item.minecraft.crossbow.projectile.single"), shown),
                         0xFFFFFFFFu});
    }
    // OminousBottleAmplifier.addToTooltip
    if (name == "ominous_bottle") {
        const std::string amplifier(componentValue(stack.components, "ominous_bottle_amplifier"));
        addPotionLines(lines, {{"bad_omen", 120000, static_cast<int>(std::clamp(std::strtol(amplifier.c_str(), nullptr, 10), 0L, 4L)), true, 1.0f}}, 1.0f, language);
    }
    // JukeboxPlayable.addToTooltip: the song of a disc ("C418 - cat"); DiscFragmentItem: which disc the piece is of.
    if (name.starts_with("music_disc_")) lines.push_back({language.get("jukebox_song.minecraft." + name.substr(11)), kTooltipGray});
    if (name == "disc_fragment_5") lines.push_back({language.get("item.minecraft.disc_fragment_5.desc"), kTooltipGray});
}

}  // namespace falcon
