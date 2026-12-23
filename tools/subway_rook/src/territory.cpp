#include "kadoka/subway/territory.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace kadoka::shogi::subway {

namespace {

// 初期値（Issue #338）。affinity の重み。対局試験で変える時は設定 hash も変える
constexpr int kUndergroundAffinity = 100;   // 初期値 #338
constexpr int kDescentAffinity = 50;        // 初期値 #338
constexpr int kReachAffinityPerSquare = 20; // 初期値 #338
constexpr int kReachAffinityCap = 4;        // 初期値 #338
constexpr int kBlockerAffinityPenalty = 10; // 初期値 #338
// 初期値（Issue #338）。行き先の薄さの重み
constexpr int kWeaknessDefenseTarget = 6;      // 初期値 #338
constexpr int kWeaknessPerMissingDefender = 2; // 初期値 #338
constexpr int kWeaknessEdgeBonus = 2;          // 初期値 #338

/*
{
  "責務": { "make_square": "筋と段から升を作る" },
  "引数": { "file": "筋（1〜9）", "rank": "段（1〜9）" },
  "戻り値": { "square": "升" }
}
*/
Square make_square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

/*
{
  "責務": { "home_rank_of": "色の自陣最下段を返す" },
  "引数": { "color": "手番側の色" },
  "戻り値": { "rank": "先手は9、後手は1" }
}
*/
int home_rank_of(Color color) {
    return color == Color::Black ? 9 : 1;
}

/*
{
  "責務": { "enemy_camp_contains": "段が相手陣（相手の3段）にあるかを判定する" },
  "引数": { "color": "自分の色", "rank": "段" },
  "戻り値": { "inside": "相手陣なら true" }
}
*/
bool enemy_camp_contains(Color color, int rank) {
    return color == Color::Black ? rank <= 3 : rank >= 7;
}

/*
{
  "責務": { "find_rook": "手番側の成っていない飛車の升を探す" },
  "引数": { "position": "局面", "color": "探す側の色" },
  "戻り値": { "found": "見つかった升（無ければ空）" }
}
*/
std::optional<Square> find_rook(const Position& position, Color color) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square square = make_square(file, rank);
            const Piece& piece = position.at(square);
            if (piece.type == PieceType::Rook && piece.color == color) {
                return square;
            }
        }
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "extract_territory": "局面から手番側の地下鉄飛車の特徴量を作る" },
  "処理": [
    "手番側の成っていない飛車を探す。無ければ has_rook を偽にして返す",
    "最下段・降下路の空き・最下段の横の到達幅・自駒の数を数える",
    "affinity_cp を 100*地下 + 50*降下路空き + 20*min(到達幅,4) - 10*自駒 で作り、0 未満は 0 にする（初期値 #338）"
  ],
  "引数": {
    "position": "評価する局面（変更しない）",
    "color": "地下鉄飛車を見る側"
  },
  "戻り値": { "features": "特徴量" }
}
*/
TerritoryFeatures extract_territory(const Position& position, Color color) {
    TerritoryFeatures features;
    features.home_rank = home_rank_of(color);
    const std::optional<Square> rook = find_rook(position, color);
    if (!rook) {
        return features;
    }
    features.has_rook = true;
    features.rook = *rook;
    features.distance_to_home = std::abs(static_cast<int>(rook->rank) - features.home_rank);
    features.underground = rook->rank == features.home_rank;
    features.rook_in_enemy_camp = enemy_camp_contains(color, rook->rank);

    // 降下路（飛車の筋で飛車と最下段の間。最下段は空か敵駒のみ可）が空いているか
    const int step = features.home_rank > rook->rank ? 1 : -1;
    bool clear = true;
    for (int rank = rook->rank + step; features.distance_to_home > 0 && clear; rank += step) {
        const Piece& piece = position.at(make_square(rook->file, rank));
        if (rank == features.home_rank) {
            clear = piece.empty() || piece.color != color;
        } else {
            clear = piece.empty();
        }
        if (rank == features.home_rank) {
            break;
        }
    }
    features.descent_clear = clear;

    // 最下段で横へ進める升数（空升と最初の駒まで。敵駒は終点に含む）と自駒の数
    int reach = 0;
    for (const int direction : {-1, 1}) {
        for (int file = rook->file + direction; file >= 1 && file <= 9; file += direction) {
            const Piece& piece = position.at(make_square(file, features.home_rank));
            if (piece.empty()) {
                ++reach;
                continue;
            }
            if (piece.color != color) {
                ++reach;
            }
            break;
        }
    }
    features.horizontal_reach = reach;
    for (int file = 1; file <= 9; ++file) {
        const Piece& piece = position.at(make_square(file, features.home_rank));
        if (file != rook->file && !piece.empty() && piece.color == color) {
            ++features.own_blockers_on_home_rank;
        }
    }

    const int raw = (features.underground ? kUndergroundAffinity : 0) +
                    (features.descent_clear ? kDescentAffinity : 0) +
                    kReachAffinityPerSquare * std::min(features.horizontal_reach, kReachAffinityCap) -
                    kBlockerAffinityPenalty * features.own_blockers_on_home_rank;
    features.affinity_cp = std::max(0, raw);
    return features;
}

/*
{
  "責務": { "destination_weakness": "相手陣の指定の筋の薄さを整数で返す（Destination Weakness Model）" },
  "処理": [
    "相手陣の3段と筋 file-1..file+1 の範囲で相手の駒数 defense を数える",
    "weakness = 2*max(0, 6 - defense) + 端筋なら 2（初期値 #338）"
  ],
  "引数": {
    "position": "評価する局面（変更しない）",
    "color": "攻める側",
    "file": "行き先の筋（1〜9）"
  },
  "戻り値": { "weakness": "薄さの値。大きいほど攻めやすい" }
}
*/
int destination_weakness(const Position& position, Color color, int file) {
    if (file < 1 || file > 9) {
        return 0;
    }
    const Color enemy = opposite(color);
    int defense = 0;
    for (int target = std::max(1, file - 1); target <= std::min(9, file + 1); ++target) {
        for (int rank = 1; rank <= 9; ++rank) {
            if (!enemy_camp_contains(color, rank)) {
                continue;
            }
            const Piece& piece = position.at(make_square(target, rank));
            if (!piece.empty() && piece.color == enemy) {
                ++defense;
            }
        }
    }
    const int missing = std::max(0, kWeaknessDefenseTarget - defense);
    const int edge = (file == 1 || file == 9) ? kWeaknessEdgeBonus : 0;
    return kWeaknessPerMissingDefender * missing + edge;
}

/*
{
  "責務": { "classify_railway_state": "Territory と文脈から Railway State を決める" },
  "処理": [
    "飛車が無ければ Outside",
    "subway_origin が真で文脈が無ければ Descendant",
    "飛車が敵陣にいれば SurfaceAttack、文脈が Rerouting・TerminalApproach なら対応する値",
    "最下段なら横の到達幅が2以上で Underground（転線の文脈なら Transfer）、1以下なら BlockedLine",
    "最下段以外は降下路が空いていれば Descending（転線の文脈なら Transfer）、塞がれていれば StationBuilding"
  ],
  "引数": {
    "features": "局面の特徴量",
    "progress": "探索の文脈による進行",
    "subway_origin": "地下鉄飛車から始まった局面か"
  },
  "戻り値": { "state": "Railway State" }
}
*/
RailwayState classify_railway_state(const TerritoryFeatures& features, RouteProgress progress, bool subway_origin) {
    if (!features.has_rook) {
        return RailwayState::Outside;
    }
    if (subway_origin && progress == RouteProgress::None) {
        return RailwayState::Descendant;
    }
    if (features.rook_in_enemy_camp) {
        return RailwayState::SurfaceAttack;
    }
    if (progress == RouteProgress::Rerouting) {
        return RailwayState::Rerouting;
    }
    if (progress == RouteProgress::TerminalApproach) {
        return RailwayState::TerminalApproach;
    }
    const bool transfer = progress == RouteProgress::Transfer;
    if (features.underground) {
        if (features.horizontal_reach < 2) {
            return RailwayState::BlockedLine;
        }
        return transfer ? RailwayState::Transfer : RailwayState::Underground;
    }
    if (features.descent_clear) {
        return transfer ? RailwayState::Transfer : RailwayState::Descending;
    }
    return RailwayState::StationBuilding;
}

/*
{
  "責務": { "bucket_for_state": "Railway State を学習データの区分に対応させる" },
  "処理": ["StationBuilding→Entry、Descending/Underground→Underground、Transfer→Transfer、TerminalApproach/SurfaceAttack→Attack、BlockedLine→Blocked、Rerouting→Reroute、Descendant→Descendant、Outside→OutsideControl"],
  "引数": { "state": "Railway State" },
  "戻り値": { "bucket": "データ区分" }
}
*/
DatasetBucket bucket_for_state(RailwayState state) {
    switch (state) {
    case RailwayState::StationBuilding:
        return DatasetBucket::Entry;
    case RailwayState::Descending:
    case RailwayState::Underground:
        return DatasetBucket::Underground;
    case RailwayState::Transfer:
        return DatasetBucket::Transfer;
    case RailwayState::TerminalApproach:
    case RailwayState::SurfaceAttack:
        return DatasetBucket::Attack;
    case RailwayState::BlockedLine:
        return DatasetBucket::Blocked;
    case RailwayState::Rerouting:
        return DatasetBucket::Reroute;
    case RailwayState::Descendant:
        return DatasetBucket::Descendant;
    case RailwayState::Outside:
        return DatasetBucket::OutsideControl;
    }
    return DatasetBucket::OutsideControl;
}

} // namespace kadoka::shogi::subway
