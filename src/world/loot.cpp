#include "falcon/world/loot.hpp"

#include "falcon/game/effect_rules.hpp"
#include "falcon/world/components.hpp"
#include "falcon/world/enchantments.hpp"
#include "falcon/world/item_registry.hpp"
#include "falcon/world/potions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

namespace falcon {

using json = nlohmann::json;

namespace {

std::string withoutNamespace(std::string name) {
    if (name.rfind("minecraft:", 0) == 0) name.erase(0, 10);
    return name;
}

std::shared_ptr<json> readJson(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return nullptr;
    auto doc = std::make_shared<json>(json::parse(in, nullptr, /*allow_exceptions=*/false));
    if (doc->is_discarded()) return nullptr;
    return doc;
}

bool endsWith(const std::string& s, const char* suffix) {
    const std::size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

}  // namespace

struct BlockLoot::Context {
    Block block;
    const ItemStack& tool;
    std::mt19937& random;
    bool openWater = false;  // the fishing hook's own condition (a bobber waiting over open water, or not)
    float luck = 0.0f;       // LootContextParams luck: the luck effect, plus (for fishing) the luck of the sea on the rod
    // The level of an enchantment on the tool in hand: what the tables' table_bonus chances and apply_bonus formulas are read by
    // (fortune on a pickaxe, luck of the sea and lure on a rod, looting on a weapon). 0 when the tool has it not, or there is none.
    [[nodiscard]] int enchantedLevel(const std::string& id) const {
        if (id.empty() || tool.isEmpty() || tool.enchantments.empty()) return 0;
        return enchantmentLevel(tool, id);
    }
    [[nodiscard]] float unit() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(random); }
    [[nodiscard]] int between(int lo, int hi) { return hi <= lo ? lo : std::uniform_int_distribution<int>(lo, hi)(random); }
};

BlockLoot::BlockLoot(std::filesystem::path dataRoot, const BlockRegistry& registry) : root_(std::move(dataRoot)), registry_(registry) {}
BlockLoot::~BlockLoot() = default;

const json* BlockLoot::table(const std::string& blockName) const {
    auto it = tables_.find(blockName);
    if (it == tables_.end()) it = tables_.emplace(blockName, readJson(root_ / "data" / "minecraft" / "loot_table" / "blocks" / (blockName + ".json"))).first;
    return it->second.get();
}

const json* BlockLoot::tableAt(const std::string& path) const {
    const std::string clean = withoutNamespace(path);
    auto it = pathTables_.find(clean);
    if (it == pathTables_.end()) it = pathTables_.emplace(clean, readJson(root_ / "data" / "minecraft" / "loot_table" / (clean + ".json"))).first;
    return it->second.get();
}

const json* BlockLoot::predicate(const std::string& id) const {
    const std::string path = withoutNamespace(id);
    auto it = predicates_.find(path);
    if (it == predicates_.end()) it = predicates_.emplace(path, readJson(root_ / "data" / "minecraft" / "predicate" / (path + ".json"))).first;
    return it->second.get();
}

// A number, or {"type": "minecraft:uniform" | "constant" | "binomial", ...}: the whole number it stands for this time.
int BlockLoot::sampleCount(const json& provider, Context& c) const {
    if (provider.is_number()) return static_cast<int>(provider.get<double>());
    if (!provider.is_object()) return 1;
    const std::string type = withoutNamespace(provider.value("type", std::string("constant")));
    const auto number = [&](const char* key, int fallback) {
        const auto it = provider.find(key);
        return it != provider.end() ? sampleCount(*it, c) : fallback;
    };
    if (type == "uniform") return c.between(number("min", 0), number("max", 0));
    if (type == "binomial") {
        const int n = number("n", 1);
        const double p = provider.value("p", 0.5);
        int hits = 0;
        for (int i = 0; i < n; ++i) hits += c.unit() < static_cast<float>(p) ? 1 : 0;
        return hits;
    }
    return number("value", 1);
}

bool BlockLoot::allMet(const json& holder, const char* key, Context& c) const {
    auto it = holder.find(key);
    if (it == holder.end() && std::string_view(key) == "condition") it = holder.find("conditions");
    return it == holder.end() || met(*it, c);
}

bool BlockLoot::met(const json& condition, Context& c, int depth) const {
    if (depth > 12) return true;
    if (condition.is_string()) {  // the id of a predicate file, such as minecraft:tool/can_shear
        const json* named = predicate(condition.get<std::string>());
        return named == nullptr || met(*named, c, depth + 1);
    }
    if (condition.is_array()) {
        return std::all_of(condition.begin(), condition.end(), [&](const json& term) { return met(term, c, depth + 1); });
    }
    if (!condition.is_object()) return true;
    const std::string type = withoutNamespace(condition.contains("type") ? condition.value("type", std::string()) : condition.value("condition", std::string()));
    if (type == "reference") {
        const std::string ref = condition.value("name", std::string());
        if (ref.empty()) return false;
        const json* named = predicate(ref);
        return named == nullptr || met(*named, c, depth + 1);
    }
    if (type == "all_of" || type == "any_of") {
        const auto terms = condition.find("terms");
        if (terms == condition.end() || !terms->is_array()) return true;
        if (type == "all_of") return std::all_of(terms->begin(), terms->end(), [&](const json& t) { return met(t, c, depth + 1); });
        return std::any_of(terms->begin(), terms->end(), [&](const json& t) { return met(t, c, depth + 1); });
    }
    if (type == "inverted") {
        const auto term = condition.find("term");
        return term != condition.end() && !met(*term, c, depth + 1);
    }
    if (type == "random_chance") {
        const auto chance = condition.find("chance");
        float p = 1.0f;
        if (chance != condition.end()) {
            if (chance->is_number()) {
                p = chance->get<float>();
            } else if (chance->is_object()) {
                const std::string pt = withoutNamespace(chance->value("type", std::string("constant")));
                if (pt == "uniform") {
                    const float lo = chance->value("min", 0.0f);
                    const float hi = chance->value("max", lo);
                    p = lo + c.unit() * (hi - lo);
                } else {
                    p = chance->value("value", 1.0f);
                }
            }
        }
        return c.unit() < p;
    }
    if (type == "random_chance_with_enchanted_bonus") {
        const int level = c.enchantedLevel(condition.value("enchantment", std::string()));
        float p = condition.value("unenchanted_chance", 0.0f);
        if (level > 0) {
            if (const auto ech = condition.find("enchanted_chance"); ech != condition.end()) {
                if (ech->is_number()) p = ech->get<float>();
                else if (ech->is_object() && withoutNamespace(ech->value("type", std::string())) == "linear") {
                    p = ech->value("base", 0.0f) + ech->value("per_level_above_first", 0.0f) * static_cast<float>(level - 1);
                }
            }
        }
        return c.unit() < p;
    }
    if (type == "table_bonus") {  // chances by enchantment level (fortune on the block's tool)
        const auto chances = condition.find("chances");
        if (chances == condition.end() || !chances->is_array() || chances->empty()) return true;
        const int level = c.enchantedLevel(condition.value("enchantment", std::string()));
        const int last = static_cast<int>(chances->size()) - 1;
        return c.unit() < (*chances)[static_cast<std::size_t>(std::clamp(level, 0, last))].get<float>();
    }
    if (type == "match_block" || type == "block_state_property") {
        const auto blocks = condition.find(type == "match_block" ? "blocks" : "block");
        if (blocks != condition.end()) {
            const std::string name = registry_.type(c.block).name;
            bool found = false;
            if (blocks->is_string()) found = withoutNamespace(blocks->get<std::string>()) == name;
            else if (blocks->is_array()) found = std::any_of(blocks->begin(), blocks->end(), [&](const json& b) { return b.is_string() && withoutNamespace(b.get<std::string>()) == name; });
            if (!found) return false;
        }
        const auto state = condition.find("state");
        if (state != condition.end() && state->is_object()) {
            for (const auto& [key, wanted] : state->items()) {
                const std::string_view have = registry_.get(c.block, key);
                if (wanted.is_string()) {
                    if (have != wanted.get<std::string>()) return false;
                } else if (wanted.is_boolean()) {
                    if (have != (wanted.get<bool>() ? "true" : "false")) return false;
                } else if (wanted.is_object()) {  // {"min": 2, "max": 7}
                    const int value = std::atoi(std::string(have).c_str());
                    if (wanted.contains("min") && value < wanted["min"].get<int>()) return false;
                    if (wanted.contains("max") && value > wanted["max"].get<int>()) return false;
                }
            }
        }
        return true;
    }
    if (type == "match_tool") {
        const auto pred = condition.find("predicate");
        if (pred == condition.end() || !pred->is_object()) return true;
        // The tool's own component predicates. Only the enchantments are kept here (silk touch's whole rule, and the smelts_loot of a
        // kill's equipment): a component Falcon does not copy is not met, as before.
        if (const auto predicates = pred->find("predicates"); predicates != pred->end()) {
            if (!predicates->is_object()) return false;
            bool any = false;
            for (const auto& [key, value] : predicates->items()) {
                if (withoutNamespace(key) != "enchantments" || !value.is_array()) return false;
                for (const json& entry : value) {
                    if (!entry.is_object()) return false;
                    const std::string id = entry.value("enchantments", std::string());
                    if (id.empty() || id.front() == '#') return false;  // an enchantment tag: no registry here resolves it
                    const int level = c.enchantedLevel(id);
                    if (const auto levels = entry.find("levels"); levels != entry.end() && levels->is_object()) {
                        if (levels->contains("min") && level < (*levels)["min"].get<int>()) return false;
                        if (levels->contains("max") && level > (*levels)["max"].get<int>()) return false;
                    } else if (level <= 0) {
                        return false;
                    }
                    any = true;
                }
            }
            if (!any) return false;
        }
        const auto items = pred->find("items");
        if (items == pred->end()) return !c.tool.isEmpty();
        if (c.tool.isEmpty()) return false;
        const std::string tool = c.tool.type().name;
        const auto matches = [&](const std::string& wanted) {
            if (wanted.rfind("#", 0) == 0) {  // the tool tags that block loot asks about
                const std::string tag = withoutNamespace(wanted.substr(1));
                return (tag == "pickaxes" && endsWith(tool, "_pickaxe")) || (tag == "axes" && endsWith(tool, "_axe")) || (tag == "shovels" && endsWith(tool, "_shovel")) ||
                       (tag == "hoes" && endsWith(tool, "_hoe")) || (tag == "swords" && endsWith(tool, "_sword"));
            }
            return withoutNamespace(wanted) == tool;
        };
        if (items->is_string()) return matches(items->get<std::string>());
        if (items->is_array()) return std::any_of(items->begin(), items->end(), [&](const json& i) { return i.is_string() && matches(i.get<std::string>()); });
        return true;
    }
    if (type == "enchantment_active_check") return false;
    // The fishing hook's own condition (gameplay/fishing rolls its treasure only when the bobber waits over open water).
    if (type == "entity_properties") {
        const auto pred = condition.find("predicate");
        if (pred != condition.end() && pred->is_object()) {
            for (const auto& [key, value] : pred->items()) {
                if (key.find("fishing_hook") != std::string::npos && value.is_object() && value.contains("in_open_water")) {
                    return c.openWater == value["in_open_water"].get<bool>();
                }
            }
        }
        return true;
    }
    return true;  // survives_explosion, location_check ... and what is not known
}

void BlockLoot::applyModifiers(const json& modifiers, Context& c, ItemStack& stack) const {
    if (modifiers.is_object()) {
        const json arr = json::array({modifiers});
        applyModifiers(arr, c, stack);
        return;
    }
    if (!modifiers.is_array()) return;
    for (const json& m : modifiers) {
        if (!m.is_object() || !allMet(m, "condition", c)) continue;
        const std::string type = withoutNamespace(m.contains("type") ? m.value("type", std::string()) : m.value("function", std::string()));
        if (type == "sequence") {
            if (const auto seq = m.find("functions"); seq != m.end()) applyModifiers(*seq, c, stack);
            if (const auto seq = m.find("modifiers"); seq != m.end()) applyModifiers(*seq, c, stack);
        } else if (type == "discard") {
            stack.count = 0;
        } else if (type == "set_item") {
            if (const auto item = itemRegistry().find(m.value("item", std::string())); item && *item != Item::Air) {
                ItemStack swapped(*item, stack.count);
                swapped.enchantments = stack.enchantments;
                swapped.components = stack.components;
                swapped.damage = stack.damage;
                stack = std::move(swapped);
            }
        } else if (type == "set_count") {
            const auto count = m.find("count");
            if (count == m.end()) continue;
            const int n = sampleCount(*count, c);
            stack.count = m.value("add", false) ? stack.count + n : n;
        } else if (type == "limit_count") {
            if (const auto limit = m.find("limit"); limit != m.end() && limit->is_object()) {
                if (limit->contains("min")) stack.count = std::max(stack.count, sampleCount((*limit)["min"], c));
                if (limit->contains("max")) stack.count = std::min(stack.count, sampleCount((*limit)["max"], c));
            }
        } else if (type == "set_damage") {  // SetItemDamageFunction: fraction is REMAINING durability (1.0 = full, 0.0 = broken)
            const auto damage = m.find("damage");
            if (damage == m.end() || !stack.isDamageable()) continue;
            const auto sampleFloat = [&](const json& p, float fallback) -> float {
                if (p.is_number()) return p.get<float>();
                if (!p.is_object()) return fallback;
                const std::string provider = withoutNamespace(p.value("type", std::string("constant")));
                if (provider == "uniform") {
                    const float lo = p.contains("min") ? (p["min"].is_number() ? p["min"].get<float>() : 0.0f) : 0.0f;
                    const float hi = p.contains("max") ? (p["max"].is_number() ? p["max"].get<float>() : lo) : lo;
                    return lo + c.unit() * (hi - lo);
                }
                return p.value("value", fallback);
            };
            const float remainingFrac = std::clamp(sampleFloat(*damage, 1.0f), 0.0f, 1.0f);
            const int maxD = stack.maxDamage();
            if (m.value("add", false)) {
                const float curRem = 1.0f - static_cast<float>(stack.damage) / static_cast<float>(std::max(1, maxD));
                const float nextRem = std::clamp(curRem + sampleFloat(*damage, 0.0f), 0.0f, 1.0f);
                stack.damage = static_cast<int>(std::lround((1.0f - nextRem) * static_cast<float>(maxD)));
            } else {
                stack.damage = static_cast<int>(std::lround((1.0f - remainingFrac) * static_cast<float>(maxD)));
            }
            stack.damage = std::clamp(stack.damage, 0, maxD);
        } else if (type == "set_enchantments" && enchantments_ != nullptr) {
            const auto enchMap = m.find("enchantments");
            if (enchMap == m.end() || !enchMap->is_object()) continue;
            const bool add = m.value("add", false);
            if (!add) stack.enchantments.clear();
            for (const auto& [eid, lvlJson] : enchMap->items()) {
                const int lvl = sampleCount(lvlJson, c);
                const std::string cleanId = withoutNamespace(eid);
                auto it = std::find_if(stack.enchantments.begin(), stack.enchantments.end(),
                                       [&](const AppliedEnchantment& e) { return withoutNamespace(e.id) == cleanId; });
                if (it != stack.enchantments.end()) {
                    it->level = add ? (it->level + lvl) : lvl;
                    if (it->level <= 0) stack.enchantments.erase(it);
                } else if (lvl > 0) {
                    stack.enchantments.push_back({eid, lvl});
                }
            }
            if (!stack.enchantments.empty() && stack.type().name == "book") {
                if (const auto enchanted = itemRegistry().find("enchanted_book")) {
                    ItemStack bookStack(*enchanted, stack.count);
                    bookStack.enchantments = std::move(stack.enchantments);
                    bookStack.components = std::move(stack.components);
                    stack = std::move(bookStack);
                }
            }
        } else if ((type == "enchant_with_levels" || type == "enchant_randomly") && enchantments_ != nullptr) {
            const json options = m.contains("options") ? m["options"] : json();
            std::vector<AppliedEnchantment> picked;
            if (type == "enchant_with_levels") {
                const auto levels = m.find("levels");
                const bool allowTreasure = !(options.is_string() && withoutNamespace(options.get<std::string>()).find("in_enchanting_table") != std::string::npos);
                picked = rollEnchantments(levels != m.end() ? sampleCount(*levels, c) : 30, stack.item, *enchantments_, c.random, allowTreasure);
            } else {
                std::vector<const EnchantmentDef*> fit;
                const bool book = stack.type().name == "book";
                const auto matchesOption = [&](const EnchantmentDef& def) {
                    if (options.is_null()) return true;
                    const std::string defClean = withoutNamespace(def.id);
                    if (options.is_string()) {
                        const std::string opt = options.get<std::string>();
                        if (opt.starts_with("#")) {
                            const std::string tag = withoutNamespace(opt.substr(1));
                            if (tag == "in_enchanting_table") return def.inEnchantingTable;
                            if (tag == "on_random_loot") {
                                return defClean != "soul_speed" && defClean != "swift_sneak" && defClean != "wind_burst";
                            }
                            if (tag == "on_traded_equipment" || tag == "on_mob_spawn_equipment" || tag == "tradeable") return true;
                            return false;
                        }
                        return withoutNamespace(opt) == defClean;
                    }
                    if (options.is_array()) {
                        return std::any_of(options.begin(), options.end(), [&](const json& o) {
                            return o.is_string() && withoutNamespace(o.get<std::string>()) == defClean;
                        });
                    }
                    return false;
                };
                for (const EnchantmentDef& def : enchantments_->all()) {
                    if (matchesOption(def) && (book || def.supports(stack.item))) fit.push_back(&def);
                }
                if (!fit.empty()) {
                    const EnchantmentDef& def = *fit[static_cast<std::size_t>(c.between(0, static_cast<int>(fit.size()) - 1))];
                    picked.push_back({def.id, c.between(1, def.maxLevel)});
                }
            }
            if (!picked.empty()) {
                if (stack.type().name == "book") {
                    if (const auto enchanted = itemRegistry().find("enchanted_book")) {
                        ItemStack bookStack(*enchanted, stack.count);
                        bookStack.enchantments = std::move(stack.enchantments);
                        bookStack.components = std::move(stack.components);
                        stack = std::move(bookStack);
                    }
                }
                for (AppliedEnchantment& e : picked) {
                    const std::string cleanId = withoutNamespace(e.id);
                    auto it = std::find_if(stack.enchantments.begin(), stack.enchantments.end(),
                                           [&](const AppliedEnchantment& cur) { return withoutNamespace(cur.id) == cleanId; });
                    if (it != stack.enchantments.end()) it->level = std::max(it->level, e.level);
                    else stack.enchantments.push_back(std::move(e));
                }
            }
        } else if (type == "enchanted_count_increase" || type == "looting_enchant") {
            const int level = c.enchantedLevel(m.value("enchantment", std::string("minecraft:looting")));
            if (level > 0 && m.contains("count")) {
                const json& cnt = m["count"];
                float extra = 0.0f;
                if (cnt.is_number()) extra = cnt.get<float>();
                else if (cnt.is_object() && withoutNamespace(cnt.value("type", std::string())) == "uniform") {
                    const float lo = cnt.value("min", 0.0f), hi = cnt.value("max", lo);
                    extra = lo + c.unit() * (hi - lo);
                }
                stack.count += static_cast<int>(std::lround(extra * static_cast<float>(level)));
                if (m.contains("limit") && m["limit"].is_number()) stack.count = std::min(stack.count, m["limit"].get<int>());
            }
        } else if (type == "apply_bonus") {  // the fortune and looting formulas of the tables
            const std::string formula = withoutNamespace(m.value("formula", std::string()));
            const int level = c.enchantedLevel(m.value("enchantment", std::string()));
            const json parameters = m.contains("parameters") && m["parameters"].is_object() ? m["parameters"] : json::object();
            if (formula == "binomial_with_bonus_count") {
                const int extra = parameters.value("extra", 0);
                const float probability = parameters.value("probability", 0.5f);
                for (int i = 0; i < extra + level; ++i) stack.count += c.unit() < probability ? 1 : 0;
            } else if (formula == "uniform_bonus_count") {
                const double multiplier = parameters.contains("bonusMultiplier") && parameters["bonusMultiplier"].is_number() ? parameters["bonusMultiplier"].get<double>()
                                                                                                                            : parameters.value("multiplier", 1.0);
                stack.count += c.between(0, static_cast<int>(std::lround(multiplier * static_cast<double>(level))));
            } else if (formula == "ore_drops") {
                if (level > 0) stack.count *= 1 + std::max(0, c.between(0, level + 1) - 1);
            }
        } else if (type == "set_potion") {
            if (const std::string potion = withoutNamespace(m.value("id", std::string())); !potion.empty()) {
                stack.potion = makePotionContents(potion);
                if (!stack.potion.isEmpty()) stack.tintColor = stack.potion.color;
            }
        } else if (type == "set_stew_effect") {
            const auto effects = m.find("effects");
            if (effects == m.end() || !effects->is_array() || effects->empty()) continue;
            const json& picked = (*effects)[static_cast<std::size_t>(c.between(0, static_cast<int>(effects->size()) - 1))];
            const std::string id = picked.value("type", std::string());
            const auto length = picked.find("duration");
            const int seconds = length != picked.end() ? sampleCount(*length, c) : 8;
            stack.components = withComponent(stack.components, "suspicious_stew_effects", "[{duration:" + std::to_string(seconds * 20) + ",id:\"" + id + "\"}]");
        } else if (type == "set_ominous_bottle_amplifier") {
            if (const auto amplifier = m.find("amplifier"); amplifier != m.end()) {
                stack.components = withComponent(stack.components, "ominous_bottle_amplifier", std::to_string(std::clamp(sampleCount(*amplifier, c), 0, 4)));
            }
        } else if (type == "set_instrument") {
            static constexpr const char* kRegular[4] = {"ponder", "sing", "seek", "feel"};
            static constexpr const char* kScreaming[4] = {"admire", "call", "yearn", "dream"};
            const std::string opt = m.value("options", std::string());
            const bool screaming = opt.find("screaming") != std::string::npos;
            const bool allHorns = opt.find("goat_horns") != std::string::npos && !screaming && opt.find("regular") == std::string::npos;
            const char* call = (allHorns ? (c.between(0, 1) == 0 ? kRegular[c.between(0, 3)] : kScreaming[c.between(0, 3)])
                                         : (screaming ? kScreaming[c.between(0, 3)] : kRegular[c.between(0, 3)]));
            stack.components = withComponent(stack.components, "instrument", std::string("\"minecraft:") + call + "_goat_horn\"");
        } else if (type == "set_components") {
            if (const auto components = m.find("components"); components != m.end() && components->is_object()) {
                for (const auto& [key, value] : components->items()) {
                    if (!key.empty() && key[0] == '!') continue;
                    stack.components = withComponent(stack.components, withoutNamespace(key), value.dump());
                }
            }
        }
    }
    if (stack.count > 0 && stack.maxStackSize() > 0) stack.count = std::min(stack.count, stack.maxStackSize());
}

void BlockLoot::runEntry(const json& entry, Context& c, std::vector<ItemStack>& out, bool conditionsChecked, int depth) const {
    if (!entry.is_object() || (!conditionsChecked && !allMet(entry, "condition", c))) return;  // (a condition with a chance in it is rolled once, by whoever checks it first)
    const std::string type = withoutNamespace(entry.value("type", std::string()));
    const auto children = entry.find("children");
    if (type == "alternatives") {  // the first child whose conditions hold
        if (children == entry.end() || !children->is_array()) return;
        for (const json& child : *children) {
            if (child.is_object() && allMet(child, "condition", c)) {
                runEntry(child, c, out, true, depth);
                return;
            }
        }
    } else if (type == "group") {
        if (children != entry.end() && children->is_array()) {
            for (const json& child : *children) runEntry(child, c, out, false, depth);
        }
    } else if (type == "sequence") {
        if (children != entry.end() && children->is_array()) {
            for (const json& child : *children) {
                if (!child.is_object() || !allMet(child, "condition", c)) return;
                runEntry(child, c, out, true, depth);
            }
        }
    } else if (type == "loot_table") {  // nested loot table (string id OR inline object)
        const std::size_t before = out.size();
        const auto val = entry.find("value");
        if (depth <= 8 && val != entry.end()) {
            if (val->is_string()) {
                if (const json* nested = tableAt(val->get<std::string>())) runPools(*nested, c, out, depth + 1);
            } else if (val->is_object()) {
                runPools(*val, c, out, depth + 1);
            }
        }
        auto modifiers = entry.find("modifier");
        if (modifiers == entry.end()) modifiers = entry.find("functions");
        if (modifiers != entry.end()) {
            for (std::size_t idx = before; idx < out.size(); ++idx) applyModifiers(*modifiers, c, out[idx]);
            out.erase(std::remove_if(out.begin() + static_cast<std::ptrdiff_t>(before), out.end(),
                                     [](const ItemStack& s) { return s.count <= 0; }),
                      out.end());
        }
    } else if (type == "item") {
        const auto item = itemRegistry().find(entry.value("name", std::string()));
        if (!item || *item == Item::Air) return;
        ItemStack stack(*item, 1);
        auto modifiers = entry.find("modifier");
        if (modifiers == entry.end()) modifiers = entry.find("functions");
        if (modifiers != entry.end()) applyModifiers(*modifiers, c, stack);
        if (stack.count > 0) out.push_back(std::move(stack));
    }
}

void BlockLoot::runPools(const json& doc, Context& c, std::vector<ItemStack>& out, int depth) const {
    if (!doc.is_object()) return;
    const std::size_t tableStart = out.size();
    const auto pools = doc.find("pools");
    if (pools != doc.end() && pools->is_array()) {
        for (const json& pool : *pools) {
            if (!pool.is_object() || !allMet(pool, "condition", c)) continue;
            const auto entries = pool.find("entries");
            if (entries == pool.end() || !entries->is_array()) continue;
            const std::size_t poolStart = out.size();
            const auto rolls = pool.find("rolls");
            int count = rolls == pool.end() ? 1 : sampleCount(*rolls, c);
            if (const auto bonus = pool.find("bonus_rolls"); bonus != pool.end()) {
                float br = 0.0f;
                if (bonus->is_number()) br = bonus->get<float>();
                else if (bonus->is_object() && withoutNamespace(bonus->value("type", std::string())) == "uniform") {
                    const float lo = bonus->value("min", 0.0f), hi = bonus->value("max", lo);
                    br = lo + c.unit() * (hi - lo);
                } else {
                    br = static_cast<float>(sampleCount(*bonus, c));
                }
                count += static_cast<int>(std::floor(br * c.luck));
            }
            for (int roll = 0; roll < count; ++roll) {
                if (entries->size() == 1) {
                    const json& only = (*entries)[0];
                    if (only.is_object() && lootEntryWeight(only.value("weight", 1), only.value("quality", 0), c.luck) > 0) {
                        runEntry(only, c, out, false, depth);
                    }
                    continue;
                }
                std::vector<const json*> candidates;
                int total = 0;
                for (const json& entry : *entries) {
                    if (!entry.is_object() || !allMet(entry, "condition", c)) continue;
                    const int weight = lootEntryWeight(entry.value("weight", 1), entry.value("quality", 0), c.luck);
                    if (weight <= 0) continue;
                    candidates.push_back(&entry);
                    total += weight;
                }
                if (candidates.empty()) continue;
                int pick = c.between(0, total - 1);
                for (const json* entry : candidates) {
                    pick -= lootEntryWeight(entry->value("weight", 1), entry->value("quality", 0), c.luck);
                    if (pick < 0) {
                        runEntry(*entry, c, out, true, depth);
                        break;
                    }
                }
            }
            auto pMod = pool.find("modifier");
            if (pMod == pool.end()) pMod = pool.find("functions");
            if (pMod != pool.end()) {
                for (std::size_t idx = poolStart; idx < out.size(); ++idx) applyModifiers(*pMod, c, out[idx]);
            }
        }
    }
    auto tMod = doc.find("modifier");
    if (tMod == doc.end()) tMod = doc.find("functions");
    if (tMod != doc.end()) {
        for (std::size_t idx = tableStart; idx < out.size(); ++idx) applyModifiers(*tMod, c, out[idx]);
    }
    out.erase(std::remove_if(out.begin() + static_cast<std::ptrdiff_t>(tableStart), out.end(),
                             [](const ItemStack& s) { return s.count <= 0; }),
              out.end());
}

std::vector<ItemStack> BlockLoot::drops(Block block, const ItemStack& tool, std::mt19937& random, float luck) const {
    std::vector<ItemStack> out;
    const json* doc = table(registry_.type(block).name);
    if (doc == nullptr && registry_.type(block).name.find(':') != std::string::npos) {  // a mod's block has no table here: it drops its own item (a tool, when it needs one)
        const Item own = itemRegistry().itemOfBlock(registry_.state(block).block);
        if (own != Item::Air && (!registry_.state(block).has(kStateRequiresTool) || !tool.isEmpty())) out.push_back(ItemStack(own, 1));
        return out;
    }
    Context c{block, tool, random};
    c.luck = luck;
    if (doc != nullptr) runPools(*doc, c, out, 0);
    return out;
}

// A table asked for by its path: the game's fishing table and the fish, junk and treasure tables it rolls.
bool BlockLoot::hasTable(const std::string& path) const { return tableAt(path) != nullptr; }

std::vector<ItemStack> BlockLoot::roll(const std::string& path, std::mt19937& random, float luck, bool openWater, const ItemStack& tool) const {
    std::vector<ItemStack> out;
    const json* doc = tableAt(path);
    if (doc == nullptr) return out;
    Context c{Block::Air, tool, random};
    c.luck = luck;
    c.openWater = openWater;
    runPools(*doc, c, out, 1);
    return out;
}

}  // namespace falcon
