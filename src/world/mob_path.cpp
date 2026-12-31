// Falcon's own path finding for walking mobs: A* over the cells a mob can stand in, following the game's PathFinder and WalkNodeEvaluator rules: the block path types and their
// malus, the mob's footprint (floor(width + 1) by floor(height + 1)), wooden doors a villager can open, fence gates, fences, walls and leaves, water and hazards beside a cell,
// stepping up one block and falling up to maxFall, the diagonal corner rules, Manhattan reach and the nearest-node fallback when the goal cannot be reached.
#include "falcon/world/mob.hpp"

#include "falcon/world/player.hpp"  // aabbCollides: the clearance test for stepping up through a corner and around a door or fence

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace falcon {
namespace {

int floorInt(double v) { return static_cast<int>(std::floor(v)); }

// Hazard flags by block, for the creature checks outside the path finder: lava, fire, magma, cactus, berry bushes, campfires, wither roses.
const std::vector<std::uint8_t>& hazardTable() {
    static const std::vector<std::uint8_t> table = [] {
        const BlockRegistry& registry = blockRegistry();
        std::vector<std::uint8_t> t(registry.stateCount(), 0);
        for (std::size_t i = 0; i < t.size(); ++i) {
            const StateInfo& info = registry.state(static_cast<Block>(i));
            const std::string& name = registry.blocks()[info.block].name;
            t[i] = info.has(kStateLava) || name == "fire" || name == "soul_fire" || name == "magma_block" || name == "cactus" || name == "sweet_berry_bush" || name == "campfire" ||
                   name == "soul_campfire" || name == "wither_rose" || name == "powder_snow" || name == "cobweb";
        }
        return t;
    }();
    return table;
}

// WalkNodeEvaluator.getBlockPathTypeRaw returns comparisons against BlockTags.FENCES, WALLS, LEAVES and the like; the exported block names keep those families legible.
bool hasSuffix(std::string_view text, std::string_view suffix) { return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix; }
bool isTrapdoor(std::string_view name) { return hasSuffix(name, "_trapdoor"); }
bool isDoor(std::string_view name) { return hasSuffix(name, "_door") && !isTrapdoor(name); }
// DoorBlock.type().canOpenByHand: BlockSetType.IRON and GOLD are false, every wood, bamboo, copper and stone set is true.
bool doorOpensByHand(std::string_view name) { return name != "iron_door" && name != "gold_door" && name != "golden_door"; }
bool isRail(std::string_view name) { return name == "rail" || name == "powered_rail" || name == "detector_rail" || name == "activator_rail"; }
bool isLeaves(std::string_view name) { return hasSuffix(name, "_leaves"); }
bool isFence(std::string_view name) { return hasSuffix(name, "_fence") && !hasSuffix(name, "_fence_gate"); }
bool isFenceGate(std::string_view name) { return hasSuffix(name, "_fence_gate"); }
bool isWall(std::string_view name) { return hasSuffix(name, "_wall") && !hasSuffix(name, "_wall_sign") && !hasSuffix(name, "_wall_hanging_sign") && !hasSuffix(name, "_wall_head") && !hasSuffix(name, "_wall_skull"); }
bool isSpeleothem(std::string_view name) { return name == "pointed_dripstone" || name == "icicle" || name == "sulfur_spike"; }
bool isCauldronName(std::string_view name) { return name == "cauldron" || name == "water_cauldron" || name == "lava_cauldron" || name == "powder_snow_cauldron"; }
bool isSkullName(std::string_view name) {
    return hasSuffix(name, "_head") || hasSuffix(name, "_skull") || hasSuffix(name, "_wall_head") || hasSuffix(name, "_wall_skull");
}
bool isFlowerPotName(std::string_view name) { return name == "flower_pot" || name.rfind("potted_", 0) == 0; }
bool isCandleCakeName(std::string_view name) { return name == "candle_cake" || hasSuffix(name, "_candle_cake"); }
bool isStairName(std::string_view name) { return hasSuffix(name, "_stairs"); }
bool isShelfName(std::string_view name) { return name == "shelf" || hasSuffix(name, "_shelf"); }
// 26.4.1 families whose classes inherit isPathfindable=false: CrossCollisionBlock (bars, glass panes), RodBlock (end rod, lightning rods),
// ChainBlock (chain, iron_chain, copper_chain variants), LanternBlock (lantern, soul_lantern, copper_lantern variants), ChestBlock
// (chests, trapped_chest, copper_chest variants), EnderChestBlock, and CopperGolemStatueBlock (`*_golem_statue` returns WATER+fluid only).
bool isBarsOrPaneName(std::string_view name) { return hasSuffix(name, "_bars") || hasSuffix(name, "_pane"); }
bool isRodName(std::string_view name) { return hasSuffix(name, "_rod"); }
bool isChainName(std::string_view name) { return name == "chain" || hasSuffix(name, "_chain"); }
bool isLanternName(std::string_view name) { return name == "lantern" || name == "soul_lantern" || hasSuffix(name, "copper_lantern"); }
bool isChestName(std::string_view name) { return name == "chest" || hasSuffix(name, "_chest"); }
bool isCopperGolemStatueName(std::string_view name) { return hasSuffix(name, "_golem_statue"); }

// PathComputationType: the three faces BlockBehaviour.isPathfindable answers for.
enum class PathComputation : std::uint8_t { Land, Water, Air };

// BlockPathTypes: the declaration order matters (WalkNodeEvaluator.getBlockPathType walks an EnumSet in that order when picking the worst type of a footprint).
enum class PathType : std::uint8_t {
    Blocked,
    Open,
    Walkable,
    WalkableDoor,
    DropDown,
    PowderSnow,
    OnTopOfPowderSnow,
    Fence,
    Lava,
    Water,
    WaterBorder,
    Rail,
    UnpassableRail,
    FireInNeighbor,
    Fire,
    DamagingInNeighbor,
    Damaging,
    DoorOpen,
    DoorWoodClosed,
    DoorIronClosed,
    Breach,
    Leaves,
    Sticky,
    AvoidInAir,
    DamageCautious,
    OnTopOfDropDown,
    BigMobsCloseToDanger,
    Count,
};
constexpr int kPathTypeCount = static_cast<int>(PathType::Count);

// PathType.getMalus in 26.4.1 (declaration order).
float pathMalus(PathType t) {
    static constexpr float kMalus[kPathTypeCount] = {
        -1.0f,  // BLOCKED
        0.0f,   // OPEN
        0.0f,   // WALKABLE
        0.0f,   // WALKABLE_DOOR
        0.0f,   // DROP_DOWN
        -1.0f,  // POWDER_SNOW
        0.0f,   // ON_TOP_OF_POWDER_SNOW
        -1.0f,  // FENCE
        -1.0f,  // LAVA
        8.0f,   // WATER
        8.0f,   // WATER_BORDER
        0.0f,   // RAIL
        -1.0f,  // UNPASSABLE_RAIL
        8.0f,   // FIRE_IN_NEIGHBOR
        16.0f,  // FIRE
        8.0f,   // DAMAGING_IN_NEIGHBOR
        -1.0f,  // DAMAGING
        0.0f,   // DOOR_OPEN
        -1.0f,  // DOOR_WOOD_CLOSED
        -1.0f,  // DOOR_IRON_CLOSED
        4.0f,   // BREACH
        -1.0f,  // LEAVES
        8.0f,   // STICKY
        0.0f,   // AVOID_IN_AIR
        0.0f,   // DAMAGE_CAUTIOUS
        0.0f,   // ON_TOP_OF_DROP_DOWN
        4.0f,   // BIG_MOBS_CLOSE_TO_DANGER
    };
    return kMalus[static_cast<int>(t)];
}

bool partialCollision(PathType t) { return t == PathType::Fence || t == PathType::DoorWoodClosed || t == PathType::DoorIronClosed; }

// BlockBehaviour.isSolid() (legacySolid) in 26.4.1: forceSolidOn, forceSolidOff, dynamic shape (no cache), then collision-shape tests.
bool legacySolid(const BlockRegistry& reg, const CollisionShapes& shapes, Block b) {
    const StateInfo& s = reg.state(b);
    if (s.has(kStateForceSolidOn)) return true;
    if (s.has(kStateForceSolidOff)) return false;
    if (s.has(kStateDynamicShape)) return false;
    if (s.has(kStateLegacySolid)) return true;
    if (s.has(kStateFullCollision)) return true;
    const VoxelShape shape = shapes.shape(b);
    if (shape.empty()) return false;
    const Aabb bounds = shape.bounds();
    const double size = ((bounds.maxX - bounds.minX) + (bounds.maxY - bounds.minY) + (bounds.maxZ - bounds.minZ)) / 3.0;
    if (size >= 0.7291666666666666) return true;
    return (bounds.maxY - bounds.minY) >= 1.0;
}

// BlockBehaviour.isPathfindable / the 60 class overrides in 26.4.1, keyed by the exported block name.
bool isPathfindable(const BlockRegistry& reg, const CollisionShapes& shapes, Block b, PathComputation type) {
    const StateInfo& s = reg.state(b);
    const std::string& name = reg.type(b).name;
    const bool water = s.has(kStateWater);
    const bool open = reg.get(b, "open") == "true";
    // Classes that always return false.
    static constexpr const char* kAlwaysFalse[] = {
        "bell", "brewing_stand", "cactus", "campfire", "soul_campfire", "chain", "chorus_plant", "composter", "conduit",
        "decorated_pot", "dragon_egg", "dried_ghast", "enchanting_table", "end_portal_frame", "farmland", "grindstone",
        "heavy_core", "hopper", "lantern", "soul_lantern", "lectern", "mud", "dirt_path", "respawn_anchor",
        "sculk_sensor", "calibrated_sculk_sensor", "sea_pickle", "shelf_mushroom", "sniffer_egg", "soul_sand",
        "stonecutter", "moving_piston", "piston", "sticky_piston", "piston_head",
    };
    if (isCauldronName(name) || isSkullName(name) || isFlowerPotName(name) || isCandleCakeName(name) || isStairName(name) || isSpeleothem(name) ||
        (hasSuffix(name, "_bed") && name != "bedrock") || isFence(name) || isWall(name) || isBarsOrPaneName(name) || isRodName(name) ||
        isChainName(name) || isLanternName(name) || isChestName(name) || name == "anvil" || name == "chipped_anvil" ||
        name == "damaged_anvil" || name == "azalea" || name == "flowering_azalea" || name == "bamboo" || name == "cake" ||
        name == "cocoa" || name == "cactus" || name == "mud" || name == "dirt_path" ||
        name == "sniffer_egg" || name == "shelf_mushroom" || name == "wall_hanging_sign" || hasSuffix(name, "_wall_hanging_sign")) {
        return false;
    }
    for (const char* n : kAlwaysFalse) {
        if (name == n) return false;
    }
    // VegetationBlock: AIR with no collision is true; every other type falls back to the default.
    if (name == "short_grass" || name == "tall_grass" || name == "fern" || name == "large_fern" || name == "dead_bush" ||
        name == "dandelion" || name == "poppy" || name == "blue_orchid" || name == "allium" || name == "azure_bluet" ||
        name == "red_tulip" || name == "orange_tulip" || name == "white_tulip" || name == "pink_tulip" || name == "oxeye_daisy" ||
        name == "cornflower" || name == "lily_of_the_valley" || name == "torchflower" || name == "wither_rose" || name == "sweet_berry_bush" ||
        name == "crimson_roots" || name == "warped_roots" || name == "nether_sprouts" || name == "bush" || name == "short_dry_grass" ||
        name == "tall_dry_grass" || name == "firefly_bush" || name == "cactus_flower" || hasSuffix(name, "_sapling") || hasSuffix(name, "_tulip")) {
        if (type == PathComputation::Air) return true;
    }
    // PowderSnowBlock: always true.
    if (name == "powder_snow") return true;
    // LiquidBlock: WATER fluid is pathfindable, lava is not.
    if (s.has(kStateLiquid) && (name == "water" || name == "lava")) return name == "water";
    // DoorBlock: LAND/AIR = OPEN, WATER = false.
    if (isDoor(name)) return type == PathComputation::Water ? false : open;
    // FenceGateBlock: LAND/AIR = OPEN, WATER = false.
    if (isFenceGate(name)) return type == PathComputation::Water ? false : open;
    // TrapDoorBlock: LAND/AIR = OPEN, WATER = WATERLOGGED.
    if (isTrapdoor(name)) return type == PathComputation::Water ? water : open;
    // SlabBlock: LAND false, WATER water fluid, AIR false.
    if (hasSuffix(name, "_slab")) return type == PathComputation::Water && water;
    // SnowLayerBlock: LAND layers < 5, else false.
    if (name == "snow") {
        if (type != PathComputation::Land) return false;
        const std::string_view layers = reg.get(b, "layers");
        return !layers.empty() && std::atoi(std::string(layers).c_str()) < 5;
    }
    // CopperGolemStatueBlock / ShelfBlock: WATER and water fluid only.
    if (isCopperGolemStatueName(name) || isShelfName(name)) return type == PathComputation::Water && water;
    // Default: LAND/AIR = !isCollisionShapeFullBlock, WATER = water fluid.
    if (type == PathComputation::Water) return water;
    return !shapes.shape(b).isUnitCube();
}

struct Key {
    int x = 0, y = 0, z = 0;
    bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct KeyHash {
    std::size_t operator()(const Key& k) const {
        std::size_t h = static_cast<std::size_t>(static_cast<std::uint32_t>(k.x)) * 73856093u;
        h ^= static_cast<std::size_t>(static_cast<std::uint32_t>(k.y)) * 19349663u;
        h ^= static_cast<std::size_t>(static_cast<std::uint32_t>(k.z)) * 83492791u;
        return h;
    }
};

// One search node (Node.java): coordinates, the heap position, g/h/f, the parent, closed and walked-distance state, its cost malus and block path type.
struct PathNode {
    int x = 0, y = 0, z = 0;
    int heapIdx = -1;
    float g = 0.0f, h = 0.0f, f = 0.0f;
    PathNode* cameFrom = nullptr;
    bool closed = false;
    float walkedDistance = 0.0f;
    float costMalus = 0.0f;
    PathType type = PathType::Blocked;

    bool inOpenSet() const { return heapIdx >= 0; }
    float distanceTo(int tx, int ty, int tz) const {
        const float xd = static_cast<float>(tx - x);
        const float yd = static_cast<float>(ty - y);
        const float zd = static_cast<float>(tz - z);
        return static_cast<float>(std::sqrt(xd * xd + yd * yd + zd * zd));
    }
    float distanceManhattan(int tx, int ty, int tz) const {
        return static_cast<float>(std::abs(tx - x)) + static_cast<float>(std::abs(ty - y)) + static_cast<float>(std::abs(tz - z));
    }
};

// BinaryHeap.java: the open set of PathFinder, a min-heap on f with the game's exact sift and tie behaviour.
class PathOpenHeap {
public:
    PathOpenHeap() : heap_(128, nullptr) {}

    void insert(PathNode* node) {
        if (node->heapIdx >= 0) return;  // (the game throws "OW KNOWS!"; a correct search never inserts a node twice)
        if (size_ == heap_.size()) heap_.resize(heap_.size() << 1, nullptr);
        heap_[size_] = node;
        node->heapIdx = static_cast<int>(size_);
        upHeap(static_cast<int>(size_++));
    }
    void clear() { size_ = 0; }
    bool empty() const { return size_ == 0; }
    PathNode* pop() {
        PathNode* popped = heap_[0];
        heap_[0] = heap_[--size_];
        heap_[size_] = nullptr;
        if (size_ > 0) downHeap(0);
        popped->heapIdx = -1;
        return popped;
    }
    void remove(PathNode* node) {
        const int idx = node->heapIdx;
        heap_[idx] = heap_[--size_];
        heap_[size_] = nullptr;
        if (size_ > idx) {
            if (heap_[idx]->f < node->f) {
                upHeap(idx);
            } else {
                downHeap(idx);
            }
        }
        node->heapIdx = -1;
    }
    void changeCost(PathNode* node, float newCost) {
        const float oldCost = node->f;
        node->f = newCost;
        if (newCost < oldCost) {
            upHeap(node->heapIdx);
        } else {
            downHeap(node->heapIdx);
        }
    }

private:
    void upHeap(int idx) {
        PathNode* node = heap_[idx];
        const float cost = node->f;
        while (idx > 0) {
            const int parentIdx = (idx - 1) >> 1;
            PathNode* parent = heap_[parentIdx];
            if (!(cost < parent->f)) break;
            heap_[idx] = parent;
            parent->heapIdx = idx;
            idx = parentIdx;
        }
        heap_[idx] = node;
        node->heapIdx = idx;
    }
    void downHeap(int idx) {
        PathNode* node = heap_[idx];
        const float cost = node->f;
        while (true) {
            const int leftIdx = 1 + (idx << 1);
            const int rightIdx = leftIdx + 1;
            if (leftIdx >= size_) break;
            PathNode* leftNode = heap_[leftIdx];
            const float leftCost = leftNode->f;
            PathNode* rightNode = nullptr;
            float rightCost = 0.0f;
            if (rightIdx >= size_) {
                rightNode = nullptr;
                rightCost = std::numeric_limits<float>::infinity();
            } else {
                rightNode = heap_[rightIdx];
                rightCost = rightNode->f;
            }
            if (leftCost < rightCost) {
                if (!(leftCost < cost)) break;
                heap_[idx] = leftNode;
                leftNode->heapIdx = idx;
                idx = leftIdx;
                continue;
            }
            if (!(rightCost < cost)) break;
            heap_[idx] = rightNode;
            rightNode->heapIdx = idx;
            idx = rightIdx;
        }
        heap_[idx] = node;
        node->heapIdx = idx;
    }

    std::vector<PathNode*> heap_;
    int size_ = 0;
};

struct PathTarget {
    int x = 0, y = 0, z = 0;
    float bestHeuristic = FLT_MAX;
    PathNode* bestNode = nullptr;
    bool reached = false;

    void updateBest(float heuristic, PathNode* node) {
        if (heuristic < bestHeuristic) {
            bestHeuristic = heuristic;
            bestNode = node;
        }
    }
};

// One search: the caches of WalkNodeEvaluator (raw and static block path types, footprint types), its node map, and PathFinder's open heap.
class PathSearch {
public:
    struct Dir {
        int stepX = 0, stepZ = 0;
    };

    PathSearch(const Level& level, const std::array<int, 3>& origin, const std::array<int, 3>& start, const std::array<int, 3>& goal, float width, float height, int maxFall,
               const MobPathOptions& options, bool hasPos, double mobX, double mobY, double mobZ)
        : level_(level), registry_(blockRegistry()), shapes_(collisionShapes()), origin_(origin), fromCell_(start), goal_(goal), width_(width), height_(height),
          maxFall_(std::max(0, maxFall)), options_(options), hasPos_(hasPos), mobX_(hasPos ? mobX : static_cast<double>(start[0]) + 0.5),
          mobY_(hasPos ? mobY : static_cast<double>(start[1])), mobZ_(hasPos ? mobZ : static_cast<double>(start[2]) + 0.5),
          amphibious_(options.amphibious || options.frog), maxPathLength_(options.maxDistance > 0.0f ? options.maxDistance : 1.0e9f) {
        entityWidth_ = std::max(1, static_cast<int>(std::floor(width + 1.0f)));
        entityHeight_ = std::max(1, static_cast<int>(std::floor(height + 1.0f)));
        entityDepth_ = entityWidth_;
    }

    MobPathResult run(int maxNodes) {
        MobPathResult result;
        result.target = goal_;
        PathNode& startNode = getStartNode(fromCell_[0], fromCell_[1], fromCell_[2]);
        PathTarget target;
        target.x = getTargetCoordinate(goal_[0]);
        target.y = getTargetCoordinateY(goal_[1]);
        target.z = getTargetCoordinate(goal_[2]);

        PathNode* from = &startNode;
        from->g = 0.0f;
        from->f = from->h = getBestH(*from, target);
        open_.clear();
        open_.insert(from);

        int count = 0;
        std::vector<PathTarget*> reachedTargets;
        const int maxVisitedNodesAdjusted = static_cast<int>(static_cast<float>(maxNodes) * options_.maxVisitedNodesMultiplier);
        PathNode* neighbors[32];
        while (!open_.empty() && ++count < maxVisitedNodesAdjusted) {
            PathNode* current = open_.pop();
            current->closed = true;
            if (current->distanceManhattan(target.x, target.y, target.z) <= static_cast<float>(options_.reachRange)) {
                target.reached = true;
                reachedTargets.push_back(&target);
            }
            if (!reachedTargets.empty()) break;
            if (current->distanceTo(from->x, from->y, from->z) >= maxPathLength_) continue;
            const int neighborCount = getNeighbors(neighbors, current);
            for (int i = 0; i < neighborCount; ++i) {
                PathNode* neighbor = neighbors[i];
                const float distance = current->distanceTo(neighbor->x, neighbor->y, neighbor->z);
                neighbor->walkedDistance = current->walkedDistance + distance;
                const float tentativeGScore = current->g + distance + neighbor->costMalus;
                if (!(neighbor->walkedDistance < maxPathLength_) || (neighbor->inOpenSet() && !(tentativeGScore < neighbor->g))) continue;
                neighbor->cameFrom = current;
                neighbor->g = tentativeGScore;
                neighbor->h = getBestH(*neighbor, target) * 1.5f;
                if (neighbor->inOpenSet()) {
                    open_.changeCost(neighbor, neighbor->g + neighbor->h);
                } else {
                    neighbor->f = neighbor->g + neighbor->h;
                    open_.insert(neighbor);
                }
            }
        }

        if (target.bestNode == nullptr) return result;
        std::vector<PathNode*> nodes = reconstructPath(target.bestNode);
        result.cells.reserve(nodes.size());
        result.kinds.reserve(nodes.size());
        for (const PathNode* n : nodes) {
            result.cells.push_back({n->x, n->y, n->z});
            result.kinds.push_back(static_cast<MobPathKind>(static_cast<int>(n->type)));
        }
        return result;
    }

    // The footprint type of a cell for these options (used by getStart / canStartAt).
    PathType footprintAt(int x, int y, int z) { return footprintType(x, y, z); }
    // Mob.getPathfindingMalus for this search's species rules and evaluator prepare() overrides.
    float malusOf(PathType t) const { return malus(t); }

private:
    const Level& level_;
    const BlockRegistry& registry_;
    const CollisionShapes& shapes_;
    std::array<int, 3> origin_{}, fromCell_{}, goal_{};
    float width_ = 0.6f, height_ = 1.8f;
    int maxFall_ = 3;
    MobPathOptions options_;
    bool hasPos_ = false;
    double mobX_ = 0.0, mobY_ = 0.0, mobZ_ = 0.0;
    int entityWidth_ = 1, entityHeight_ = 2, entityDepth_ = 1;
    bool amphibious_ = false;
    float maxPathLength_ = 1.0e9f;

    std::unordered_map<Key, PathType, KeyHash> rawCache_, staticCache_, footprintCache_;
    std::unordered_map<Key, std::unique_ptr<PathNode>, KeyHash> nodes_;
    PathOpenHeap open_;
    PathNode* reusableNeighbors_[4] = {nullptr, nullptr, nullptr, nullptr};

    static constexpr int kHorizontalDx[4] = {0, 1, 0, -1};   // NORTH, EAST, SOUTH, WEST
    static constexpr int kHorizontalDz[4] = {-1, 0, 1, 0};

    int getTargetCoordinate(int v) const { return v; }
    int getTargetCoordinateY(int v) const { return floorInt(static_cast<double>(v) + (amphibious_ ? 0.5 : 0.0)); }

    // Mob.getPathfindingMalus: the default table with the legacy AbstractVillager fire override, the mob's own
    // Mob.setPathfindingMalus map (MobPathOptions::setMalus), then AmphibiousNodeEvaluator.prepare's overrides last.
    float malus(PathType t) const {
        float m = pathMalus(t);
        if (options_.avoidsDamageFire) {
            if (t == PathType::FireInNeighbor) m = 16.0f;
            if (t == PathType::Fire) m = -1.0f;
        }
        static_assert(static_cast<int>(PathType::Count) == kMobPathKindCount, "PathType and MobPathKind must stay in declaration order");
        const int kind = static_cast<int>(t);
        if ((options_.malusMask & (1u << kind)) != 0) m = options_.malus[static_cast<std::size_t>(kind)];
        if (amphibious_) {
            if (t == PathType::Water) m = 0.0f;
            else if (t == PathType::Walkable) m = 6.0f;
            else if (t == PathType::WaterBorder) m = 4.0f;
        }
        return m;
    }

    const std::string& blockName(Block b) const { return registry_.blocks()[registry_.state(b).block].name; }

    PathNode& getNode(int x, int y, int z) {
        const Key key{x, y, z};
        const auto it = nodes_.find(key);
        if (it != nodes_.end()) return *it->second;
        auto node = std::make_unique<PathNode>();
        node->x = x;
        node->y = y;
        node->z = z;
        PathNode* raw = node.get();
        nodes_.emplace(key, std::move(node));
        return *raw;
    }

    PathNode& updateCostToMax(int x, int y, int z, PathType type, float cost) {
        PathNode& n = getNode(x, y, z);
        n.type = type;
        n.costMalus = std::max(n.costMalus, cost);
        return n;
    }

    PathNode& blockedNode(int x, int y, int z) {
        PathNode& n = getNode(x, y, z);
        n.type = PathType::Blocked;
        n.costMalus = -1.0f;
        return n;
    }

    PathNode& closedNode(int x, int y, int z, PathType type) {
        PathNode& n = getNode(x, y, z);
        n.closed = true;
        n.type = type;
        n.costMalus = pathMalus(type);
        return n;
    }

    PathType rawType(int x, int y, int z) {
        const Key key{x, y, z};
        const auto it = rawCache_.find(key);
        if (it != rawCache_.end()) return it->second;
        const PathType type = computeRawType(x, y, z);
        rawCache_.emplace(key, type);
        return type;
    }

    bool burningBlock(Block b, std::string_view name) const {
        const StateInfo& s = registry_.state(b);
        if (name == "fire" || name == "soul_fire" || name == "magma_block" || name == "lava_cauldron" || s.has(kStateLava)) return true;
        if (name == "campfire" || name == "soul_campfire") return registry_.get(b, "lit") == "true";  // (CampfireBlock.isLitCampfire)
        return false;
    }

    // WalkNodeEvaluator.getPathTypeFromState: the 26.4.1 tag and override order.
    PathType computeRawType(int x, int y, int z) const {
        const Block b = level_.block(x, y, z);
        const StateInfo& s = registry_.state(b);
        const std::string& name = registry_.blocks()[s.block].name;
        if (s.has(kStateAir)) return PathType::Open;
        if (isTrapdoor(name) || name == "lily_pad" || name == "big_dripleaf") return PathType::DropDown;
        if (name == "powder_snow") return PathType::PowderSnow;
        if (isRail(name)) return PathType::Rail;
        if (name == "cactus" || name == "sweet_berry_bush") return PathType::Damaging;
        if (isLeaves(name)) return PathType::Leaves;
        if (name == "honey_block") return PathType::Sticky;
        if (name == "cocoa") return PathType::AvoidInAir;
        if (name == "wither_rose" || isSpeleothem(name)) return PathType::DamageCautious;
        if (s.has(kStateLava)) return PathType::Lava;
        if (burningBlock(b, name)) return PathType::Fire;
        if (isDoor(name)) {
            if (registry_.get(b, "open") == "true") return PathType::DoorOpen;
            return doorOpensByHand(name) ? PathType::DoorWoodClosed : PathType::DoorIronClosed;
        }
        if (isFence(name) || isWall(name) || (isFenceGate(name) && registry_.get(b, "open") != "true")) return PathType::Fence;
        if (!isPathfindable(registry_, shapes_, b, PathComputation::Land)) return PathType::Blocked;
        if (s.has(kStateWater)) return PathType::Water;
        return PathType::Open;
    }

    // WalkNodeEvaluator.checkNeighbourBlocks: returns Walkable when no hazard is beside the cell.
    PathType checkNeighbourBlocks(int x, int y, int z) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    if (dx == 0 && dz == 0) continue;
                    const int nx = x + dx, ny = y + dy, nz = z + dz;
                    const PathType neighbor = rawType(nx, ny, nz);
                    if (neighbor == PathType::Damaging) return PathType::DamagingInNeighbor;
                    if (neighbor == PathType::Fire || neighbor == PathType::Lava) return PathType::FireInNeighbor;
                    if (neighbor == PathType::Water) return PathType::WaterBorder;
                    if (neighbor == PathType::DamageCautious) return PathType::DamageCautious;
                }
            }
        }
        return PathType::Walkable;
    }

    // WalkNodeEvaluator.getPathTypeStatic.
    PathType staticType(int x, int y, int z) {
        const Key key{x, y, z};
        const auto it = staticCache_.find(key);
        if (it != staticCache_.end()) return it->second;
        PathType type = rawType(x, y, z);
        if (type == PathType::Open && y >= kMinY + 1) {
            switch (rawType(x, y - 1, z)) {
                case PathType::Open:
                case PathType::Water:
                case PathType::Lava:
                case PathType::Walkable: type = PathType::Open; break;
                case PathType::Fire: type = PathType::Fire; break;
                case PathType::Damaging: type = PathType::Damaging; break;
                case PathType::Sticky: type = PathType::Sticky; break;
                case PathType::PowderSnow: type = PathType::OnTopOfPowderSnow; break;
                case PathType::DamageCautious: type = PathType::DamageCautious; break;
                case PathType::DropDown: type = PathType::OnTopOfDropDown; break;
                default: type = checkNeighbourBlocks(x, y, z); break;
            }
        }
        staticCache_.emplace(key, type);
        return type;
    }

    bool isFrogPreferJumpToBelow(int x, int y, int z) const {
        const std::string& name = blockName(level_.block(x, y - 1, z));
        return name == "lily_pad" || name == "big_dripleaf";
    }

    // WalkNodeEvaluator.getPathType, overridden by AmphibiousNodeEvaluator and Frog$FrogNodeEvaluator.
    PathType getPathType(int x, int y, int z) {
        if (options_.frog && isFrogPreferJumpToBelow(x, y, z)) return PathType::Open;
        if (amphibious_) {
            const PathType raw = rawType(x, y, z);
            if (raw == PathType::Water) {
                static constexpr int kDx[6] = {0, 0, 0, 0, -1, 1};  // Direction.values(): DOWN, UP, NORTH, SOUTH, WEST, EAST
                static constexpr int kDy[6] = {-1, 1, 0, 0, 0, 0};
                static constexpr int kDz[6] = {0, 0, -1, 1, 0, 0};
                for (int i = 0; i < 6; ++i) {
                    if (rawType(x + kDx[i], y + kDy[i], z + kDz[i]) == PathType::Blocked) return PathType::WaterBorder;
                }
                return PathType::Water;
            }
        }
        return staticType(x, y, z);
    }

    // WalkNodeEvaluator.getPathTypeOfMob.
    PathType computeFootprintType(int x, int y, int z) {
        bool present[kPathTypeCount] = {};
        int count = 0;
        PathType only = PathType::Blocked;
        const bool canOpenDoors = options_.canOpenDoors;
        const bool canPassDoors = options_.canPassDoors;
        for (int dx = 0; dx < entityWidth_; ++dx) {
            for (int dy = 0; dy < entityHeight_; ++dy) {
                for (int dz = 0; dz < entityDepth_; ++dz) {
                    const int xx = dx + x, yy = dy + y, zz = dz + z;
                    PathType blockType = getPathType(xx, yy, zz);
                    if (blockType == PathType::DoorWoodClosed && canOpenDoors && canPassDoors) blockType = PathType::WalkableDoor;
                    if (blockType == PathType::DoorOpen && !canPassDoors) blockType = PathType::Blocked;
                    if (blockType == PathType::Rail && getPathType(origin_[0], origin_[1], origin_[2]) != PathType::Rail &&
                        getPathType(origin_[0], origin_[1] - 1, origin_[2]) != PathType::Rail) {
                        blockType = PathType::UnpassableRail;
                    }
                    if (!present[static_cast<int>(blockType)]) {
                        present[static_cast<int>(blockType)] = true;
                        ++count;
                        only = blockType;
                    }
                }
            }
        }
        if (count == 1) return only;
        if (present[static_cast<int>(PathType::Fence)]) return PathType::Fence;
        if (present[static_cast<int>(PathType::UnpassableRail)]) return PathType::UnpassableRail;
        float highestMalus = malus(PathType::Blocked);
        PathType best = PathType::Blocked;
        for (int i = 0; i < kPathTypeCount; ++i) {
            if (!present[i]) continue;
            const PathType type = static_cast<PathType>(i);
            const float m = malus(type);
            if (m < 0.0f) return type;
            if (m >= highestMalus) {
                highestMalus = m;
                best = type;
            }
        }
        const PathType currentNode = getPathType(x, y, z);
        const bool isLargeMob = entityWidth_ > 1;
        if (isLargeMob) {
            const bool isCurrentNodeCheaper = malus(currentNode) < highestMalus;
            const bool capMalusDueToCheapNode = isCurrentNodeCheaper && malus(PathType::BigMobsCloseToDanger) < highestMalus;
            if (capMalusDueToCheapNode) return PathType::BigMobsCloseToDanger;
            return best;
        }
        if (currentNode == PathType::Open && best != PathType::Open && highestMalus == 0.0f) return PathType::Open;
        return best;
    }

    PathType footprintType(int x, int y, int z) {
        const Key key{x, y, z};
        const auto it = footprintCache_.find(key);
        if (it != footprintCache_.end()) return it->second;
        const PathType result = computeFootprintType(x, y, z);
        footprintCache_.emplace(key, result);
        return result;
    }

    bool floatableFluidAt(int x, int y, int z) const { return registry_.state(level_.block(x, y, z)).has(kStateWater); }

    double floorLevel(int x, int y, int z) const {
        if ((options_.canFloat || amphibious_) && floatableFluidAt(x, y, z)) return static_cast<double>(y) + 0.5;
        const int belowY = y - 1;
        const VoxelShape shape = shapes_.shape(level_.block(x, belowY, z));
        return static_cast<double>(belowY) + (shape.empty() ? 0.0 : shape.bounds().maxY);
    }

    bool hasCollisions(const Aabb& box) const { return aabbCollides(level_, box); }

    // WalkNodeEvaluator.canReachWithoutCollision: slides the mob's bounding box from its real feet to the node in equal steps.
    bool canReachWithoutCollision(const PathNode& posTo) const {
        const double half = static_cast<double>(width_) / 2.0;
        Aabb bb{mobX_ - half, mobY_, mobZ_ - half, mobX_ + half, mobY_ + static_cast<double>(height_), mobZ_ + half};
        const double xsize = bb.maxX - bb.minX;
        const double ysize = bb.maxY - bb.minY;
        const double zsize = bb.maxZ - bb.minZ;
        double dx = static_cast<double>(posTo.x) - mobX_ + xsize / 2.0;
        double dy = static_cast<double>(posTo.y) - mobY_ + ysize / 2.0;
        double dz = static_cast<double>(posTo.z) - mobZ_ + zsize / 2.0;
        const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
        const double size = (xsize + ysize + zsize) / 3.0;
        const int steps = static_cast<int>(std::ceil(length / size));
        if (steps <= 0) return true;
        const double scale = static_cast<double>(1.0f / static_cast<float>(steps));
        dx *= scale;
        dy *= scale;
        dz *= scale;
        for (int i = 1; i <= steps; ++i) {
            bb = bb.moved(dx, dy, dz);
            if (hasCollisions(bb)) return false;
        }
        return true;
    }

    // WalkNodeEvaluator.findAcceptedNode.
    PathNode* findAcceptedNode(int x, int y, int z, int jumpSize, double nodeHeight, Dir travelDirection, PathType blockPathTypeCurrent) {
        PathNode* best = nullptr;
        const double maxYTarget = floorLevel(x, y, z);
        if (maxYTarget - nodeHeight > std::max(1.125, static_cast<double>(options_.maxUpStep))) return nullptr;
        const PathType pathType = footprintType(x, y, z);
        const float pathCost = malus(pathType);
        if (pathCost >= 0.0f) best = &updateCostToMax(x, y, z, pathType, pathCost);
        if (partialCollision(blockPathTypeCurrent) && best != nullptr && best->costMalus >= 0.0f && !canReachWithoutCollision(*best)) best = nullptr;
        if (pathType == PathType::Walkable || (amphibious_ && pathType == PathType::Water)) return best;
        if ((best == nullptr || best->costMalus < 0.0f) && jumpSize > 0 && (pathType != PathType::Fence || options_.canWalkOverFences) &&
            pathType != PathType::UnpassableRail && pathType != PathType::DropDown && pathType != PathType::PowderSnow) {
            best = tryJumpOn(x, y, z, jumpSize, nodeHeight, travelDirection, blockPathTypeCurrent);
        } else if (!amphibious_ && pathType == PathType::Water && !options_.canFloat) {
            best = tryFindFirstNonWaterBelow(x, y, z, best);
        } else if (pathType == PathType::Open) {
            best = tryFindFirstGroundNodeBelow(x, y, z);
        } else if (partialCollision(pathType) && best == nullptr) {
            best = &closedNode(x, y, z, pathType);
        }
        return best;
    }

    PathNode* tryJumpOn(int x, int y, int z, int jumpSize, double nodeHeight, Dir travelDirection, PathType blockPathTypeCurrent) {
        PathNode* nodeAbove = findAcceptedNode(x, y + 1, z, jumpSize - 1, nodeHeight, travelDirection, blockPathTypeCurrent);
        if (nodeAbove == nullptr) return nullptr;
        if (width_ >= 1.0f) return nodeAbove;
        if (nodeAbove->type != PathType::Open && nodeAbove->type != PathType::Walkable) return nodeAbove;
        const double centerX = static_cast<double>(x - travelDirection.stepX) + 0.5;
        const double centerZ = static_cast<double>(z - travelDirection.stepZ) + 0.5;
        const double halfWidth = static_cast<double>(width_) / 2.0;
        const double bottom = floorLevel(floorInt(centerX), y + 1, floorInt(centerZ)) + 0.001;
        const double top = static_cast<double>(height_) + floorLevel(nodeAbove->x, nodeAbove->y, nodeAbove->z) - 0.002;
        const Aabb grow{centerX - halfWidth, bottom, centerZ - halfWidth, centerX + halfWidth, top, centerZ + halfWidth};
        return hasCollisions(grow) ? nullptr : nodeAbove;
    }

    PathNode* tryFindFirstNonWaterBelow(int x, int y, int z, PathNode* best) {
        --y;
        while (y > kMinY) {
            const PathType pathType = footprintType(x, y, z);
            if (pathType != PathType::Water) return best;
            best = &updateCostToMax(x, y, z, pathType, malus(pathType));
            --y;
        }
        return best;
    }

    PathNode* tryFindFirstGroundNodeBelow(int x, int y, int z) {
        for (int currentY = y - 1; currentY >= kMinY; --currentY) {
            if (y - currentY > maxFall_) return &blockedNode(x, currentY, z);
            const PathType pathType = footprintType(x, currentY, z);
            const float pathCost = malus(pathType);
            if (pathType == PathType::Open) continue;
            if (pathCost >= 0.0f) return &updateCostToMax(x, currentY, z, pathType, pathCost);
            return &blockedNode(x, currentY, z);
        }
        return &blockedNode(x, y, z);
    }

    bool isNeighborValid(const PathNode* neighbor, const PathNode* current) const {
        return neighbor != nullptr && !neighbor->closed && (neighbor->costMalus >= 0.0f || current->costMalus < 0.0f);
    }

    bool isDiagonalValid(const PathNode* pos, const PathNode* ew, const PathNode* ns) const {
        if (ns == nullptr || ew == nullptr || ns->y > pos->y || ew->y > pos->y) return false;
        if (ew->type == PathType::WalkableDoor || ns->type == PathType::WalkableDoor) return false;
        if (width_ > 1.0f && (ew->costMalus > 0.0f || ns->costMalus > 0.0f)) return false;
        const bool canPassBetweenPosts = ns->type == PathType::Fence && ew->type == PathType::Fence && static_cast<double>(width_) < 0.5;
        return (ns->y < pos->y || ns->costMalus >= 0.0f || canPassBetweenPosts) && (ew->y < pos->y || ew->costMalus >= 0.0f || canPassBetweenPosts);
    }

    bool isDiagonalValid(const PathNode* diagonal) const {
        if (diagonal == nullptr || diagonal->closed) return false;
        if (diagonal->type == PathType::WalkableDoor) return false;
        return diagonal->costMalus >= 0.0f;
    }

    bool isVerticalNeighborValid(const PathNode* vertical, const PathNode* pos) const {
        return isNeighborValid(vertical, pos) && vertical->type == PathType::Water;
    }

    // WalkNodeEvaluator.getNeighbors and AmphibiousNodeEvaluator.getNeighbors.
    int getNeighbors(PathNode** neighbors, PathNode* pos) {
        int p = 0;
        int jumpSize = 0;
        const PathType blockPathTypeAbove = footprintType(pos->x, pos->y + 1, pos->z);
        const PathType blockPathTypeCurrent = footprintType(pos->x, pos->y, pos->z);
        if (malus(blockPathTypeAbove) >= 0.0f && blockPathTypeCurrent != PathType::Sticky) {
            jumpSize = floorInt(std::max(1.0f, options_.maxUpStep));
        }
        const double posHeight = floorLevel(pos->x, pos->y, pos->z);
        for (int i = 0; i < 4; ++i) {
            const Dir dir{kHorizontalDx[i], kHorizontalDz[i]};
            PathNode* node = findAcceptedNode(pos->x + dir.stepX, pos->y, pos->z + dir.stepZ, jumpSize, posHeight, dir, blockPathTypeCurrent);
            reusableNeighbors_[i] = node;
            if (!isNeighborValid(node, pos)) continue;
            neighbors[p++] = node;
        }
        for (int i = 0; i < 4; ++i) {
            const int second = (i + 1) % 4;
            const PathNode* ew = reusableNeighbors_[i];
            const PathNode* ns = reusableNeighbors_[second];
            if (!isDiagonalValid(pos, ew, ns)) continue;
            const Dir first{kHorizontalDx[i], kHorizontalDz[i]};
            PathNode* diagonal = findAcceptedNode(pos->x + first.stepX + kHorizontalDx[second], pos->y, pos->z + first.stepZ + kHorizontalDz[second], jumpSize,
                                                  posHeight, first, blockPathTypeCurrent);
            if (!isDiagonalValid(diagonal)) continue;
            neighbors[p++] = diagonal;
        }
        if (amphibious_) {
            const PathType aboveType = footprintType(pos->x, pos->y + 1, pos->z);
            const PathType currentType = footprintType(pos->x, pos->y, pos->z);
            const int amphibiousJumpSize = malus(aboveType) >= 0.0f && currentType != PathType::Sticky ? floorInt(std::max(1.0f, options_.maxUpStep)) : 0;
            const double amphibiousPosHeight = floorLevel(pos->x, pos->y, pos->z);
            PathNode* upNode = findAcceptedNode(pos->x, pos->y + 1, pos->z, std::max(0, amphibiousJumpSize - 1), amphibiousPosHeight, Dir{0, 0}, currentType);
            PathNode* downNode = findAcceptedNode(pos->x, pos->y - 1, pos->z, amphibiousJumpSize, amphibiousPosHeight, Dir{0, 0}, currentType);
            if (isVerticalNeighborValid(upNode, pos)) neighbors[p++] = upNode;
            if (isVerticalNeighborValid(downNode, pos) && currentType != PathType::DropDown) neighbors[p++] = downNode;
            for (int i = 0; i < p; ++i) {
                PathNode* neighbor = neighbors[i];
                if (neighbor->type == PathType::Water && options_.prefersShallowSwimming && neighbor->y < options_.seaLevel - 10) {
                    neighbor->costMalus += 1.0f;
                }
            }
        }
        return p;
    }

    PathNode& getStartNode(int x, int y, int z) {
        PathNode& node = getNode(x, y, z);
        node.type = footprintType(x, y, z);
        node.costMalus = malus(node.type);
        return node;
    }

    float getBestH(const PathNode& from, PathTarget& target) {
        float bestH = FLT_MAX;
        const float h = from.distanceTo(target.x, target.y, target.z);
        target.updateBest(h, const_cast<PathNode*>(&from));
        bestH = std::min(h, bestH);
        return bestH;
    }

    std::vector<PathNode*> reconstructPath(PathNode* closest) const {
        std::vector<PathNode*> path;
        for (PathNode* node = closest; node != nullptr; node = node->cameFrom) path.push_back(node);
        std::reverse(path.begin(), path.end());
        return path;
    }
};

// WalkNodeEvaluator.getStart / AmphibiousNodeEvaluator.getStart / Frog$FrogNodeEvaluator.getStart, then canStartAt on the mob's own cell and
// the four corners of its bounding box in the game's order.
std::array<int, 3> resolveStart(PathSearch& search, const Level& level, double x, double y, double z, float width, bool onGround, bool inWater,
                                const MobPathOptions& options) {
    const BlockRegistry& registry = blockRegistry();
    const int bx = floorInt(x), by = floorInt(y), bz = floorInt(z);
    const int sx = floorInt(x), sy = floorInt(y), sz = floorInt(z);
    const double half = static_cast<double>(width) / 2.0;
    // FrogNodeEvaluator.getStart and AmphibiousNodeEvaluator.getStart: in water the start is the bounding box's own corner cell.
    if (options.frog) {
        if (inWater) return {floorInt(x - half), floorInt(y), floorInt(z - half)};
    } else if (options.amphibious) {
        if (inWater) return {floorInt(x - half), floorInt(y + 0.5), floorInt(z - half)};
    }
    const auto waterFluidAt = [&](int yy) { return registry.state(level.block(bx, yy, bz)).has(kStateWater); };
    const auto lavaFluidAt = [&](int yy) { return registry.state(level.block(bx, yy, bz)).has(kStateLava); };
    int startY = by;
    if (options.canStandOnFluid && lavaFluidAt(startY)) {
        while (options.canStandOnFluid && lavaFluidAt(startY)) ++startY;
        --startY;
    } else if (options.canFloat && inWater) {
        while (waterFluidAt(startY)) ++startY;
        --startY;
    } else if (onGround) {
        startY = floorInt(y + 0.5);
    } else {
        int py = floorInt(y + 1.0);
        const CollisionShapes& shapes = collisionShapes();
        while (py > kMinY) {
            startY = py;
            --py;
            const Block b = level.block(bx, py, bz);
            const StateInfo& s = registry.state(b);
            if (s.has(kStateAir) || isPathfindable(registry, shapes, b, PathComputation::Land)) continue;
            break;
        }
    }
    const auto startable = [&](double px, int yy, double pz) {
        const PathType t = search.footprintAt(floorInt(px), yy, floorInt(pz));
        return t != PathType::Open && search.malusOf(t) >= 0.0f;
    };
    if (!startable(sx, startY, sz)) {
        const double minX = x - half, maxX = x + half, minZ = z - half, maxZ = z + half;
        if (startable(minX, startY, minZ)) return {floorInt(minX), startY, floorInt(minZ)};
        if (startable(minX, startY, maxZ)) return {floorInt(minX), startY, floorInt(maxZ)};
        if (startable(maxX, startY, minZ)) return {floorInt(maxX), startY, floorInt(minZ)};
        if (startable(maxX, startY, maxZ)) return {floorInt(maxX), startY, floorInt(maxZ)};
    }
    return {sx, startY, sz};
}

}  // namespace

bool mobBlocks(Block b) {
    if (b == Block::Air) return false;
    const BlockRegistry& registry = blockRegistry();
    if (registry.isAir(b)) return false;
    return legacySolid(registry, collisionShapes(), b);
}

bool mobHazard(Block b) {
    if (b == Block::Air) return false;
    const auto& table = hazardTable();
    const std::size_t i = static_cast<std::size_t>(stateId(b));
    return i < table.size() && table[i] != 0;
}

bool mobDoorOpensByHand(std::string_view blockName) { return doorOpensByHand(blockName); }

std::array<int, 3> mobPathStart(const Level& level, double x, double y, double z, float width, float height, bool onGround, bool inWater, const MobPathOptions& options) {
    const std::array<int, 3> origin{floorInt(x), floorInt(y), floorInt(z)};
    PathSearch probe(level, origin, origin, origin, width, height, 4, options, true, x, y, z);
    return resolveStart(probe, level, x, y, z, width, onGround, inWater, options);
}

std::optional<std::array<int, 3>> mobPathAdjustGoal(const Level& level, const std::array<int, 3>& goal) {
    if (!level.isLoaded(goal[0], goal[2])) return std::nullopt;
    const BlockRegistry& registry = blockRegistry();
    const CollisionShapes& shapes = collisionShapes();
    const int x = goal[0], z = goal[2];
    const auto air = [&](int y) { return registry.state(level.block(x, y, z)).has(kStateAir); };
    const auto solid = [&](int y) { return legacySolid(registry, shapes, level.block(x, y, z)); };
    // GroundPathNavigation.findSurfacePosition, verbatim: inclusive build limits and legacy isSolid().
    int y = goal[1];
    if (air(y)) {
        int columnY = y - 1;
        while (columnY >= kMinY && air(columnY)) --columnY;
        if (columnY >= kMinY) return std::array<int, 3>{x, columnY + 1, z};
        columnY = y + 1;
        while (columnY <= kMaxY && air(columnY)) ++columnY;
        y = columnY;
    }
    if (solid(y)) {
        int columnY = y + 1;
        while (columnY <= kMaxY && solid(columnY)) ++columnY;
        return std::array<int, 3>{x, columnY, z};
    }
    return std::array<int, 3>{x, y, z};
}

MobPathResult findMobPathDetailed(const Level& level, const std::array<int, 3>& from, const std::array<int, 3>& goal, float width, float height, int maxNodes, bool canSwim, int maxFall,
                                  const MobPathOptions& options) {
    MobPathOptions opts = options;
    if (canSwim) opts.canFloat = true;  // (the older flag for a mob that swims: it floats at the surface)
    PathSearch search(level, from, from, goal, width, height, maxFall, opts, false, 0.0, 0.0, 0.0);
    return search.run(maxNodes);
}

std::vector<std::array<int, 3>> findMobPath(const Level& level, const std::array<int, 3>& from, const std::array<int, 3>& goal, float width, float height, int maxNodes, bool canSwim,
                                            int maxFall, const MobPathOptions& options) {
    MobPathResult result = findMobPathDetailed(level, from, goal, width, height, maxNodes, canSwim, maxFall, options);
    // The helper's list is the walk itself: the cell it already stands in is not a step (from == goal is no path at all).
    if (!result.cells.empty() && result.cells.front() == from) result.cells.erase(result.cells.begin());
    return result.cells;
}

MobPathResult findMobPathFrom(const Level& level, double x, double y, double z, bool onGround, bool inWater, float width, float height, const std::array<int, 3>& goal, int maxNodes,
                              const MobPathOptions& options, int maxFall) {
    const std::array<int, 3> origin{floorInt(x), floorInt(y), floorInt(z)};
    PathSearch probe(level, origin, origin, origin, width, height, maxFall, options, true, x, y, z);
    const std::array<int, 3> start = resolveStart(probe, level, x, y, z, width, onGround, inWater, options);
    PathSearch search(level, origin, start, goal, width, height, maxFall, options, true, x, y, z);
    return search.run(maxNodes);
}

// A search is worth as much as the mob can walk: the game bounds its node budget by the mob's follow range (PathNavigation.maxVisitedNodes = floor(followRange * 16)).
int mobPathBudget(const MobSpecies& species) { return static_cast<int>(std::floor(std::max(species.follow, species.requiredPathLength) * 16.0f)); }

}  // namespace falcon
