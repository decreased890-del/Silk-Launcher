#include "falcon/world/level_info.hpp"

#include "falcon/assets/nbt.hpp"
#include "falcon/util/text_util.hpp"

#include <fstream>
#include <iterator>

namespace falcon {

std::optional<LevelInfo> readLevelInfo(const std::filesystem::path& worldDir) {
    std::ifstream in(worldDir / "level.dat", std::ios::binary);
    if (!in) return std::nullopt;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto root = parseNbt(bytes);
    if (!root) return std::nullopt;
    const NbtTag* data = root->get("Data");
    if (data == nullptr || data->type != NbtTag::Type::Compound) return std::nullopt;

    LevelInfo info;
    info.folder = utf8FromPath(worldDir.filename());
    info.name = data->getString("LevelName");
    if (info.name.empty()) info.name = info.folder;
    info.gameType = static_cast<int>(data->getInt("GameType", 0));
    if (const NbtTag* player = data->get("Player"); player != nullptr && player->type == NbtTag::Type::Compound) {
        if (player->contains("playerGameType")) {
            const int pg = static_cast<int>(player->getInt("playerGameType", info.gameType));
            if (pg >= 0 && pg <= 3) info.gameType = pg;
        }
    }
    if (const NbtTag* difficulty = data->get("difficulty_settings")) info.hardcore = difficulty->getBool("hardcore");
    if (!info.hardcore && data->contains("hardcore")) info.hardcore = data->getBool("hardcore");
    info.allowCommands = data->get("allowCommands") != nullptr ? data->getBool("allowCommands") : info.gameType == 1;  // (as the world list reads it)

    if (const NbtTag* generation = data->get("WorldGenSettings")) {
        info.seed = generation->getInt("seed", 0);
        // Detect vanilla Superflat / Amplified generator presets on worlds imported from other launchers
        if (const NbtTag* dims = generation->get("dimensions"); dims != nullptr) {
            if (const NbtTag* ow = dims->get("minecraft:overworld"); ow != nullptr) {
                if (const NbtTag* gen = ow->get("generator"); gen != nullptr) {
                    const std::string gType = gen->getString("type");
                    const std::string gSettings = gen->getString("settings");
                    if (gType == "minecraft:flat") {
                        info.style = TerrainStyle::Flat;
                        info.worldPreset = "minecraft:flat";
                    } else if (gSettings == "minecraft:amplified") {
                        info.style = TerrainStyle::Amplified;
                        info.worldPreset = "minecraft:amplified";
                    } else if (gSettings == "minecraft:large_biomes") {
                        info.worldPreset = "minecraft:large_biomes";
                    } else if (const NbtTag* bs = gen->get("biome_source"); bs != nullptr && bs->getString("type") == "minecraft:fixed") {
                        info.worldPreset = "minecraft:single_biome_surface";
                    }
                }
            }
        }
    }
    if (info.seed == 0) info.seed = data->getInt("RandomSeed", 0);
    if (info.style == TerrainStyle::Hills) {
        const std::string legacyGen = data->getString("generatorName");
        if (legacyGen == "flat") {
            info.style = TerrainStyle::Flat;
            info.worldPreset = "minecraft:flat";
        } else if (legacyGen == "amplified") {
            info.style = TerrainStyle::Amplified;
            info.worldPreset = "minecraft:amplified";
        } else if (legacyGen == "largeBiomes") {
            info.worldPreset = "minecraft:large_biomes";
        }
    }

    // The game rules the world was made with and has had changed (the game keeps every one of them here).
    if (const NbtTag* rules = data->get("GameRules"); rules != nullptr && rules->type == NbtTag::Type::Compound) {
        for (const auto& [rule, value] : rules->fields) {
            if (value.type == NbtTag::Type::String) info.gameRules[rule] = value.text;
        }
    }
    // The data packs the world has on (LevelData's DataPacks: what is enabled, in order, and what was turned off).
    if (const NbtTag* packs = data->get("DataPacks"); packs != nullptr) {
        if (const NbtTag* enabled = packs->get("Enabled"); enabled != nullptr && enabled->type == NbtTag::Type::List) {
            for (const NbtTag& item : enabled->items) {
                if (item.type == NbtTag::Type::String) info.dataPacks.push_back(item.text);
            }
        }
        if (const NbtTag* disabled = packs->get("Disabled"); disabled != nullptr && disabled->type == NbtTag::Type::List) {
            for (const NbtTag& item : disabled->items) {
                if (item.type == NbtTag::Type::String) info.disabledDataPacks.push_back(item.text);
            }
        }
    }

    // Falcon's own note: the world type the player picked.
    const NbtTag* own = data->get("Falcon");
    if (own == nullptr) own = data->get("ApexClient");  // (worlds made while the game was still called Apex Client are Falcon's too)
    if (own != nullptr) {
        info.madeByFalcon = true;
        const std::string type = own->getString("world_type");
        if (type == "minecraft:flat") {
            info.style = TerrainStyle::Flat;
            info.worldPreset = "minecraft:flat";
        } else if (type == "minecraft:amplified") {
            info.style = TerrainStyle::Amplified;
            info.worldPreset = "minecraft:amplified";
        } else if (type == "minecraft:large_biomes" || type == "minecraft:single_biome_surface") {
            info.worldPreset = type;
        }
    }
    return info;
}

bool updateLevelDatGameType(const std::filesystem::path& worldDir, int gameType) {
    if (worldDir.empty() || gameType < 0 || gameType > 3) return false;
    const std::filesystem::path levelDat = worldDir / "level.dat";
    std::ifstream in(levelDat, std::ios::binary);
    if (!in) return false;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    auto rootOpt = parseNbt(bytes);
    if (!rootOpt || rootOpt->type != NbtTag::Type::Compound) return false;
    NbtTag* data = nullptr;
    for (auto& [key, value] : rootOpt->fields) {
        if (key == "Data" && value.type == NbtTag::Type::Compound) {
            data = &value;
            break;
        }
    }
    if (data == nullptr) return false;
    data->put("GameType", NbtTag::ofInteger(NbtTag::Type::Int, gameType));
    for (auto& [key, value] : data->fields) {
        if (key == "Player" && value.type == NbtTag::Type::Compound) {
            value.put("playerGameType", NbtTag::ofInteger(NbtTag::Type::Int, gameType));
            break;
        }
    }
    const std::vector<unsigned char> encoded = gzipStored(serializeNbt(*rootOpt));
    const std::filesystem::path tmp = worldDir / "level.dat.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
        out.flush();
        if (!out) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, levelDat, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

std::optional<VanillaPlayerSeed> readVanillaPlayerSeed(const std::filesystem::path& worldDir) {
    if (worldDir.empty()) return std::nullopt;
    std::ifstream in(worldDir / "level.dat", std::ios::binary);
    if (!in) return std::nullopt;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    const auto rootOpt = parseNbt(bytes);
    if (!rootOpt) return std::nullopt;
    const NbtTag* data = rootOpt->get("Data");
    if (data == nullptr || data->type != NbtTag::Type::Compound) return std::nullopt;

    VanillaPlayerSeed seed;
    seed.dayTime = data->getInt("DayTime", 1000);
    seed.gameTime = data->getInt("Time", 0);
    seed.gameType = static_cast<int>(data->getInt("GameType", 0));

    // Check Data.Player first (standard singleplayer Java Edition), else fall back to first playerdata/*.dat
    const NbtTag* player = data->get("Player");
    std::optional<NbtTag> externalPlayer;
    if (player == nullptr || player->type != NbtTag::Type::Compound) {
        std::error_code ec;
        const auto pdDir = worldDir / "playerdata";
        if (std::filesystem::is_directory(pdDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(pdDir, ec)) {
                if (entry.is_regular_file(ec) && entry.path().extension() == ".dat") {
                    std::ifstream pin(entry.path(), std::ios::binary);
                    if (pin) {
                        const std::vector<unsigned char> pb((std::istreambuf_iterator<char>(pin)), std::istreambuf_iterator<char>());
                        externalPlayer = parseNbt(pb);
                        if (externalPlayer && externalPlayer->type == NbtTag::Type::Compound) {
                            player = &(*externalPlayer);
                            break;
                        }
                    }
                }
            }
        }
    }

    if (player != nullptr && player->type == NbtTag::Type::Compound) {
        if (const NbtTag* pos = player->get("Pos"); pos != nullptr && pos->items.size() >= 3) {
            seed.hasPosition = true;
            seed.x = pos->items[0].real;
            seed.y = pos->items[1].real;
            seed.z = pos->items[2].real;
        }
        if (const NbtTag* rot = player->get("Rotation"); rot != nullptr && rot->items.size() >= 2) {
            seed.yaw = static_cast<float>(rot->items[0].real);
            seed.pitch = static_cast<float>(rot->items[1].real);
        }
        if (const NbtTag* ab = player->get("abilities"); ab != nullptr && ab->type == NbtTag::Type::Compound) {
            seed.flying = ab->getBool("flying", false);
        }
        seed.health = static_cast<float>(player->getDouble("Health", 20.0));
        seed.food = static_cast<int>(player->getInt("foodLevel", 20));
        seed.saturation = static_cast<float>(player->getDouble("foodSaturationLevel", 5.0));
        seed.xpLevel = static_cast<int>(player->getInt("XpLevel", 0));
        seed.xpProgress = static_cast<float>(player->getDouble("XpP", 0.0));
        seed.selectedSlot = static_cast<int>(player->getInt("SelectedItemSlot", 0));
        if (player->contains("playerGameType")) {
            const int pg = static_cast<int>(player->getInt("playerGameType", seed.gameType));
            if (pg >= 0 && pg <= 3) seed.gameType = pg;
        }
        if (const NbtTag* dim = player->get("Dimension")) {
            if (dim->type == NbtTag::Type::String) {
                if (dim->text == "minecraft:the_nether") seed.dimension = 1;
                else if (dim->text == "minecraft:the_end") seed.dimension = 2;
                else seed.dimension = 0;
            } else {
                const int d = static_cast<int>(dim->integer);
                seed.dimension = d == -1 ? 1 : (d == 1 ? 2 : 0);
            }
        }
    } else if (data->contains("SpawnX") && data->contains("SpawnZ")) {
        seed.hasPosition = true;
        seed.x = static_cast<double>(data->getInt("SpawnX", 0)) + 0.5;
        seed.y = static_cast<double>(data->getInt("SpawnY", 80));
        seed.z = static_cast<double>(data->getInt("SpawnZ", 0)) + 0.5;
    }

    return seed;
}

}  // namespace falcon
