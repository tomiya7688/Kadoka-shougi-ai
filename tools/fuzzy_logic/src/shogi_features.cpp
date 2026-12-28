#include "kadoka/fuzzy/shogi_features.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"

#include <cstdint>

namespace kadoka::fuzzy {

namespace {

using shogi::Color;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 1色の利きがある升の表。
using AttackMap = std::array<bool, 81>;

// {
//   責務: [map_index: 升を利きの表の番号にする],
//   引数: [file: 筋 1..9] [rank: 段 1..9],
//   戻り値: [0..80]
// }
std::size_t map_index(int file, int rank) {
    return static_cast<std::size_t>((rank - 1) * 9 + (file - 1));
}

// {
//   責務: [make_attack_map: 指定した色の利きがある升を全て求める],
//   引数: [position: 局面] [color: 利きを持つ側],
//   戻り値: [升ごとの利きの有無],
//   処理: [1: 81升それぞれを is_square_attacked で判定する]
// }
AttackMap make_attack_map(const Position& position, Color color) {
    AttackMap map{};
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            map[map_index(file, rank)] = shogi::is_square_attacked(position, square, color);
        }
    }
    return map;
}

/*
{
  "責務": { "KingZone": "1つの玉の周りの危険升数と逃げ場の数を保持する" },
  "フィールド": { "threatened": "玉の升と隣接升のうち相手の利きがある数", "escapes": "隣接升のうち逃げられる数" }
}
*/
struct KingZone {
    int threatened = 0;
    int escapes = 0;
};

// {
//   責務: [king_zone: 指定した色の玉の周りを数える],
//   引数: [position: 局面] [color: 玉の色] [enemy: 相手の利きの表],
//   戻り値: [玉が盤上に無ければ nullopt、あれば KingZone],
//   処理: [1: 玉を探す] [2: 玉の升と盤内の隣接8升を見る] [3: 利きと味方の駒の有無で数える]
// }
std::optional<KingZone> king_zone(const Position& position, Color color, const AttackMap& enemy) {
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Piece king = position.at({static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (king.type != PieceType::King || king.color != color) {
                continue;
            }
            KingZone zone;
            for (int dr = -1; dr <= 1; ++dr) {
                for (int df = -1; df <= 1; ++df) {
                    const int f = file + df;
                    const int r = rank + dr;
                    if (f < 1 || f > 9 || r < 1 || r > 9) {
                        continue;
                    }
                    const bool attacked = enemy[map_index(f, r)];
                    zone.threatened += attacked ? 1 : 0;
                    const Piece piece = position.at({static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)});
                    const bool own = !piece.empty() && piece.color == color;
                    if ((df != 0 || dr != 0) && !attacked && !own) {
                        ++zone.escapes;
                    }
                }
            }
            return zone;
        }
    }
    return std::nullopt;
}

} // namespace

// {
//   責務: [shogi_feature_specs: 固定の特徴仕様の表を返す],
//   引数: [],
//   戻り値: [番号順の FeatureSpec],
//   処理: [1: 静的な表を返す]
// }
const std::vector<FeatureSpec>& shogi_feature_specs() {
    static const std::vector<FeatureSpec> specs = {
        {"own_king_threat", "升", 0.0, 9.0, false, kShogiFeatureVersion},
        {"enemy_king_threat", "升", 0.0, 9.0, false, kShogiFeatureVersion},
        {"own_king_escape", "升", 0.0, 8.0, false, kShogiFeatureVersion},
        {"material_balance", "点", -3000.0, 3000.0, true, kShogiFeatureVersion},
        {"activity_balance", "升", -40.0, 40.0, true, kShogiFeatureVersion},
        {"hand_balance", "枚", -10.0, 10.0, true, kShogiFeatureVersion},
        {"attack_reach", "枚", 0.0, 10.0, false, kShogiFeatureVersion},
        {"defense_link", "割合", 0.0, 1.0, false, kShogiFeatureVersion},
        {"progress", "手", 0.0, 200.0, false, kShogiFeatureVersion},
    };
    return specs;
}

// {
//   責務: [extract_shogi_features: 手番側の視点の特徴を作る],
//   引数: [position: 局面],
//   戻り値: [正規化した特徴。欠損は nullopt],
//   処理: [1: 利きの表を作る] [2: 盤上の駒を走査して攻撃到達と守備連結を数える] [3: 持ち駒と玉周りを数える] [4: 正規化する]
// }
std::array<std::optional<double>, kShogiFeatureCount> extract_shogi_features(const Position& position) {
    const Color own = position.side_to_move();
    const Color enemy = shogi::opposite(own);
    const AttackMap own_map = make_attack_map(position, own);
    const AttackMap enemy_map = make_attack_map(position, enemy);

    int activity = 0;
    int reach = 0;
    int own_pieces = 0;
    int linked = 0;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const std::size_t index = map_index(file, rank);
            activity += (own_map[index] ? 1 : 0) - (enemy_map[index] ? 1 : 0);
            const Piece piece = position.at({static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (piece.empty() || piece.type == PieceType::King) {
                continue;
            }
            if (piece.color == own) {
                ++own_pieces;
                linked += own_map[index] ? 1 : 0;
            } else {
                reach += own_map[index] ? 1 : 0;
            }
        }
    }

    int hand = 0;
    for (const PieceType type : {PieceType::Pawn, PieceType::Lance, PieceType::Knight, PieceType::Silver,
                                 PieceType::Gold, PieceType::Bishop, PieceType::Rook}) {
        hand += static_cast<int>(position.hand_count(own, type)) - static_cast<int>(position.hand_count(enemy, type));
    }

    std::array<std::optional<double>, kShogiFeatureCount> raw{};
    const auto set = [&raw](ShogiFeature feature, double value) { raw[static_cast<std::size_t>(feature)] = value; };
    if (const auto zone = king_zone(position, own, enemy_map)) {
        set(ShogiFeature::OwnKingThreat, zone->threatened);
        set(ShogiFeature::OwnKingEscape, zone->escapes);
    }
    if (const auto zone = king_zone(position, enemy, own_map)) {
        set(ShogiFeature::EnemyKingThreat, zone->threatened);
    }
    set(ShogiFeature::MaterialBalance, alpha_beta::MaterialEvaluator{}.evaluate(position));
    set(ShogiFeature::ActivityBalance, activity);
    set(ShogiFeature::HandBalance, hand);
    set(ShogiFeature::AttackReach, reach);
    if (own_pieces > 0) {
        set(ShogiFeature::DefenseLink, static_cast<double>(linked) / own_pieces);
    }
    set(ShogiFeature::Progress, position.ply());

    const auto& specs = shogi_feature_specs();
    for (std::size_t i = 0; i < kShogiFeatureCount; ++i) {
        raw[i] = normalize_feature(specs[i], raw[i]);
    }
    return raw;
}

} // namespace kadoka::fuzzy
