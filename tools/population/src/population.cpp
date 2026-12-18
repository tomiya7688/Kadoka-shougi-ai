#include "kadoka/population/population.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace kadoka::population {

/* {
  "責務": "count_side_population: 指定した陣営の盤上と持ち駒の個体数を数える",
  "処理": ["1: 盤上の同じ陣営の駒を、玉を除いて数える", "2: 持ち駒を全種類合計する", "3: 2つの和を total に入れる"],
  "引数": {"position": "数える局面（変更しない）", "color": "数える陣営"},
  "戻り値": "盤上と持ち駒に分けた個体数",
  "副作用": "なし",
  "エラー": "なし"
} */
PopulationBreakdown count_side_population(const shogi::Position& position, shogi::Color color) {
    int board_count = 0;
    for (const auto& piece : position.board()) {
        if (!piece.empty() && piece.color == color && piece.type != shogi::PieceType::King)
            ++board_count;
    }

    const auto& hands = color == shogi::Color::Black ? position.hands().black : position.hands().white;
    int hand_count = 0;
    for (const std::uint8_t count : hands)
        hand_count += count;

    return PopulationBreakdown{board_count, hand_count, board_count + hand_count};
}

/* {
  "責務": "population_config_identity: 重みから、チェックポイントと設定を結ぶ identity 文字列を作る",
  "処理": ["1: 公式AIの識別子を先頭に置く", "2: 重みを固定順で連結する"],
  "引数": {"weights": "個体数評価の重み"},
  "戻り値": "同じ重みなら同じ文字列になる identity",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string population_config_identity(const PopulationWeights& weights) {
    return std::string(kSakeyoiAmebaId) + "/per_piece=" + std::to_string(weights.per_piece) +
           "/piece_value_correction_percent=" + std::to_string(weights.piece_value_correction_percent);
}

namespace {

/* {
  "責務": "validate_weights: 重みの範囲を確かめ、外れていれば拒否する",
  "処理": ["1: per_piece が1〜1000か確かめる", "2: 補正割合が0〜100か確かめる"],
  "引数": {"weights": "検証する重み"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
void validate_weights(const PopulationWeights& weights) {
    if (weights.per_piece < 1 || weights.per_piece > 1000)
        throw std::invalid_argument("per_piece must be between 1 and 1000");
    if (weights.piece_value_correction_percent < 0 || weights.piece_value_correction_percent > 100)
        throw std::invalid_argument("piece_value_correction_percent must be between 0 and 100");
}

} // namespace

/* {
  "責務": "PopulationEvaluator::PopulationEvaluator: 重みを検証して個体数評価関数を作る",
  "引数": {"weights": "個体数評価の重み"},
  "戻り値": "作った評価関数",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
PopulationEvaluator::PopulationEvaluator(PopulationWeights weights) : weights_(weights) {
    validate_weights(weights_);
}

/* {
  "責務": "PopulationEvaluator::evaluate: 手番側の個体数の差を、手番側の視点の評価値にする",
  "処理": ["1: 手番側と相手側の個体数を数える", "2: per_piece 倍した差を求める", "3: 補正が有効なら駒価値の差の割合を加える", "4: ±kPopulationScoreLimit で挟む"],
  "引数": {"position": "評価する局面（変更しない）"},
  "戻り値": "手番側の視点のスコア（大きいほど手番側に有利）",
  "副作用": "なし",
  "エラー": "なし"
} */
int PopulationEvaluator::evaluate(const shogi::Position& position) const {
    const shogi::Color own = position.side_to_move();
    const std::int64_t own_count = count_side_population(position, own).total;
    const std::int64_t enemy_count = count_side_population(position, shogi::opposite(own)).total;

    std::int64_t score = static_cast<std::int64_t>(weights_.per_piece) * (own_count - enemy_count);
    if (weights_.piece_value_correction_percent > 0) {
        const std::int64_t material = material_.evaluate(position);
        score += material * weights_.piece_value_correction_percent / 100;
    }

    const std::int64_t limit = kPopulationScoreLimit;
    return static_cast<int>(std::clamp<std::int64_t>(score, -limit, limit));
}

/* {
  "責務": "KingAwarePopulationEvaluator::KingAwarePopulationEvaluator: 重みと玉安全の割合を検証して評価関数を作る",
  "引数": {"weights": "個体数評価の重み", "king_safety_percent": "玉安全点の割合（0〜100）"},
  "戻り値": "作った評価関数",
  "副作用": "なし",
  "エラー": "割合が範囲外なら std::invalid_argument"
} */
KingAwarePopulationEvaluator::KingAwarePopulationEvaluator(PopulationWeights weights, int king_safety_percent)
    : population_(weights), king_safety_percent_(king_safety_percent) {
    if (king_safety_percent < 0 || king_safety_percent > 100)
        throw std::invalid_argument("king_safety_percent must be between 0 and 100");
}

/* {
  "責務": "KingAwarePopulationEvaluator::evaluate: 手番側の視点の評価値（個体数の評価＋玉安全の差の割合）を返す",
  "処理": ["1: 個体数の評価を求める", "2: 玉安全点の差（KingSafety − Material）を求める", "3: 割合を掛けて加え、上限で挟む"],
  "引数": {"position": "評価する局面（変更しない）"},
  "戻り値": "手番側の視点のスコア",
  "副作用": "なし",
  "エラー": "なし"
} */
int KingAwarePopulationEvaluator::evaluate(const shogi::Position& position) const {
    const int base = population_.evaluate(position);
    if (king_safety_percent_ == 0)
        return base;
    // 玉安全点の項は、KingSafety の値から駒価値の差を引いて取り出す。
    const int king_term = king_safety_.evaluate(position) - material_.evaluate(position);
    const std::int64_t score =
        static_cast<std::int64_t>(base) + static_cast<std::int64_t>(king_term) * king_safety_percent_ / 100;
    const std::int64_t limit = kPopulationScoreLimit;
    return static_cast<int>(std::clamp<std::int64_t>(score, -limit, limit));
}

} // namespace kadoka::population
