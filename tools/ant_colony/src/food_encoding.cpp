#include "kadoka/ant_colony/food_encoding.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace kadoka::ant_colony {

namespace {

// 責務: 署名用の64bitハッシュに値を1つ足し込む
// 引数: hash は現在の値, value は足すべき値
// 戻り値: 更新後の値（FNV-1a 風）
std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
    hash ^= value;
    hash *= 0x100000001b3ULL;
    return hash;
}

// 責務: 格子の一辺を正方形の餌の数から決める
// 引数: count は餌の数
// 戻り値: count 以上で最小の平方数の平方根
std::size_t grid_side(std::size_t count) {
    std::size_t side = 1;
    while (side * side < count) {
        ++side;
    }
    return side;
}

} // namespace

std::vector<FoodSite> FoodMapping::sites() const {
    std::vector<FoodSite> result;
    result.reserve(entries.size());
    for (const FoodEntry& entry : entries) {
        result.push_back(entry.site);
    }
    return result;
}

const kadoka::shogi::Move& FoodMapping::move_of(std::size_t food_id) const {
    if (food_id >= entries.size()) {
        throw std::out_of_range("food_id が範囲外です");
    }
    return entries[food_id].move;
}

bool FoodMapping::is_bijection() const {
    // 餌の添字と合法手の USI 文字列が、どちらも重複なしで1対1に対応しているか。
    std::unordered_set<std::string> usis;
    std::unordered_set<std::size_t> slots;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const FoodEntry& entry = entries[i];
        if (entry.food_id != i || entry.site.food_id != i) {
            return false;
        }
        if (!usis.insert(entry.move_usi).second) {
            return false;
        }
        if (!slots.insert(entry.slot).second) {
            return false;
        }
        if (kadoka::shogi::move_to_usi(entry.move) != entry.move_usi) {
            return false;
        }
    }
    return true;
}

std::uint64_t FoodMapping::signature() const {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    hash = mix(hash, layout_seed);
    for (const FoodEntry& entry : entries) {
        for (const char c : entry.move_usi) {
            hash = mix(hash, static_cast<unsigned char>(c));
        }
        hash = mix(hash, entry.slot);
        hash = mix(hash, 0xffU); // 手の区切り
    }
    return hash;
}

std::array<double, kFoodFeatureCount> encode_move_features(const kadoka::shogi::Position& position,
                                                           const kadoka::shogi::Move& move) {
    std::array<double, kFoodFeatureCount> features{};
    // 着手先の相手の駒は捕獲とみなす。手番の色を基準にする。
    const kadoka::shogi::Piece target = position.at(move.to);
    features[0] = (!target.empty() && target.color == kadoka::shogi::opposite(position.side_to_move())) ? 1.0 : 0.0;
    features[1] = move.promote ? 1.0 : 0.0;
    features[2] = move.is_drop() ? 1.0 : 0.0;
    // 駒種は最大値 Dragon(14) で割って [0,1] にする。
    kadoka::shogi::PieceType moved = kadoka::shogi::PieceType::None;
    if (move.is_drop()) {
        moved = move.drop_piece;
    } else if (move.from.has_value()) {
        moved = position.at(*move.from).type;
    }
    features[3] = static_cast<double>(static_cast<int>(moved)) / 14.0;
    return features;
}

FoodMapping build_food_mapping(const kadoka::shogi::Position& position, std::uint64_t layout_seed,
                               const WorldSpec& spec) {
    std::vector<kadoka::shogi::Move> moves = kadoka::shogi::generate_legal_moves(position);
    if (moves.empty()) {
        throw std::invalid_argument("合法手がありません");
    }

    // USI文字列順に並べて food_id を振る。生成順には依存しない。
    std::vector<std::pair<std::string, kadoka::shogi::Move>> keyed;
    keyed.reserve(moves.size());
    for (const kadoka::shogi::Move& move : moves) {
        keyed.emplace_back(kadoka::shogi::move_to_usi(move), move);
    }
    std::sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 1; i < keyed.size(); ++i) {
        if (keyed[i].first == keyed[i - 1].first) {
            throw std::runtime_error("FOOD_MAPPING_ERROR: 合法手のUSI文字列が重複しています");
        }
    }

    // 格子の位置の順列。layout_seed が 0 なら恒等配置にする。
    const std::size_t count = keyed.size();
    std::vector<std::size_t> slot_of(count);
    std::iota(slot_of.begin(), slot_of.end(), std::size_t{0});
    if (layout_seed != 0) {
        DeterministicRng rng(layout_seed);
        for (std::size_t i = count; i > 1; --i) {
            const auto j = static_cast<std::size_t>(rng.next_u64() % i);
            std::swap(slot_of[i - 1], slot_of[j]);
        }
    }

    // 餌は正方形の格子の中心に置く。到達半径は格子間隔の倍率とする。
    const std::size_t side = grid_side(count);
    const double cell = spec.arena_size / static_cast<double>(side);
    const double radius = spec.food_capture_radius_scale * cell;

    FoodMapping mapping;
    mapping.layout_seed = layout_seed;
    mapping.entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        FoodEntry entry;
        entry.food_id = i;
        entry.move_usi = keyed[i].first;
        entry.move = keyed[i].second;
        entry.slot = slot_of[i];
        entry.features = encode_move_features(position, entry.move);
        const std::size_t column = entry.slot % side;
        const std::size_t row = entry.slot / side;
        entry.site.food_id = i;
        entry.site.position = Vec2{(static_cast<double>(column) + 0.5) * cell, (static_cast<double>(row) + 0.5) * cell};
        entry.site.radius = radius;
        entry.site.features = entry.features;
        mapping.entries.push_back(std::move(entry));
    }
    return mapping;
}

} // namespace kadoka::ant_colony
