#pragma once

// {
//   責務: [酒酔いアメーバ（#325）の個体数の集計と、個体数を主目的とする評価関数の境界を提供する],
//   依存: [kadoka_shogi_alpha_beta（Evaluator の境界と駒価値の補正）, kadoka_shogi_core（局面）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <string>

namespace kadoka::population {

// 公式AIの識別子と表示名。manifest と League 参加者の名前は、この値と設定の identity で結ぶ。
inline constexpr const char* kSakeyoiAmebaId = "sakeyoi_ameba_v1";
inline constexpr const char* kSakeyoiAmebaName = "酒酔いアメーバ";

// 1個体あたりの既定の重み。#325 仮の値（設計書 doc/ai/SAKEYOI_AMEBA_V1.md の既定値の節を参照）。
inline constexpr int kDefaultPerPieceWeight = 100;

// 評価値の絶対値の上限。#325 仮の値。詰みの基準点（alpha_beta の kMateScore=1000000）より十分小さく、
// 個体数の評価が詰みや勝敗より上位に出ないことを保証する。
inline constexpr int kPopulationScoreLimit = 100000;

// 駒価値による補正の既定値（％）。#325 仮の値。0は純粋な個体数だけの評価を意味する。
inline constexpr int kDefaultPieceValueCorrectionPercent = 0;

/* {
  "責務": "PopulationBreakdown: 1つの陣営の個体数を盤上と持ち駒に分けて保持する",
  "フィールド": {
    "board_count": "盤上の自駒の数（玉は含めない）",
    "hand_count": "持ち駒の数（全種類の合計）",
    "total": "個体数。盤上と持ち駒の和で、同じ駒を二重に数えない"
  },
  "処理": ["1: 盤上と持ち駒を別々に数える", "2: 和を total に入れる"],
  "補足": "玉は捕獲されない駒なので個体数に数えない（#325 仮の値、設計書の既定値の節）"
} */
struct PopulationBreakdown {
    int board_count{0};
    int hand_count{0};
    int total{0};

    friend bool operator==(const PopulationBreakdown&, const PopulationBreakdown&) = default;
};

/* {
  "責務": "PopulationWeights: 個体数評価の重みと駒価値補正の割合を保持する",
  "フィールド": {
    "per_piece": "1個体あたりの重み（1以上1000以下）",
    "piece_value_correction_percent": "駒価値の差を加える割合（％、0以上100以下。0で純粋な個体数）"
  },
  "補足": "既定値は #325 仮の値。変更した場合は config identity が変わる"
} */
struct PopulationWeights {
    int per_piece{kDefaultPerPieceWeight};
    int piece_value_correction_percent{kDefaultPieceValueCorrectionPercent};

    friend bool operator==(const PopulationWeights&, const PopulationWeights&) = default;
};

/* {
  "責務": "count_side_population: 指定した陣営の盤上と持ち駒の個体数を数える",
  "処理": ["1: 盤上の同じ陣営の駒を、玉を除いて数える", "2: 持ち駒を全種類合計する", "3: 2つの和を total に入れる"],
  "引数": {"position": "数える局面（変更しない）", "color": "数える陣営"},
  "戻り値": "盤上と持ち駒に分けた個体数",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] PopulationBreakdown count_side_population(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "population_config_identity: 重みから、チェックポイントと設定を結ぶ identity 文字列を作る",
  "処理": ["1: 公式AIの識別子を先頭に置く", "2: 重みを固定順で連結する"],
  "引数": {"weights": "個体数評価の重み"},
  "戻り値": "同じ重みなら同じ文字列になる identity",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string population_config_identity(const PopulationWeights& weights);

/* {
  "責務": "PopulationEvaluator: 手番側の個体数の差を主目的とする評価関数（Population Objective）",
  "処理": ["1: 手番側と相手側の個体数を数える", "2: 重み付きの個体数の差を求める", "3: 駒価値補正が有効なら割合を加える", "4: 評価値を上限で挟む"],
  "フィールド": {"weights_": "重み（生成時に検証済み）"},
  "補足": "詰みと勝敗は探索側が扱う。この評価は葉の評価だけに使い、評価値は kPopulationScoreLimit 以内に収まる"
} */
class PopulationEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {
      "責務": "PopulationEvaluator: 重みを検証して個体数評価関数を作る",
      "引数": {"weights": "個体数評価の重み"},
      "戻り値": "作った評価関数",
      "副作用": "なし",
      "エラー": "per_piece が1〜1000の外、または補正割合が0〜100の外なら std::invalid_argument"
    } */
    explicit PopulationEvaluator(PopulationWeights weights = {});

    /* {
      "責務": "evaluate: 手番側の個体数の差を、手番側の視点の評価値にする",
      "処理": ["1: 手番側と相手側の個体数を数える", "2: per_piece 倍した差を求める", "3: 補正が有効なら駒価値の差の割合を加える", "4: ±kPopulationScoreLimit で挟む"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": "手番側の視点のスコア（大きいほど手番側に有利）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /* {
      "責務": "weights: 評価関数の重みを返す",
      "処理": ["1: 生成時に検証した重みを返す"],
      "引数": {},
      "戻り値": "重み",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const PopulationWeights& weights() const noexcept {
        return weights_;
    }

  private:
    PopulationWeights weights_{};
    alpha_beta::MaterialEvaluator material_{};
};

// 王の位置の二次的な評価の既定の重み（％）。既定は 0％（無効）。#325 仮の値。0 で個体数の評価と同じになる。
inline constexpr int kDefaultKingSafetyPercent = 0;

/* {
  "責務": "KingAwarePopulationEvaluator: 個体数の評価に、玉の周りの味方の駒（玉安全点）の差を、割合で加える（王の位置の二次的な評価）",
  "処理": ["1: 個体数の評価を求める", "2: 玉安全点の差（alpha_beta::KingSafetyEvaluator と MaterialEvaluator の差）を求める", "3: 割合を掛けて加え、±kPopulationScoreLimit で挟む"],
  "フィールド": {"population_": "個体数の評価", "king_safety_percent_": "玉安全点の差に掛ける割合（0以上100以下）"},
  "補足": "玉の安全は個体数より下位（詰みは探索が優先）。割合は #325 仮の値"
} */
class KingAwarePopulationEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {
      "責務": "KingAwarePopulationEvaluator: 重みと玉安全の割合を検証して評価関数を作る",
      "引数": {"weights": "個体数評価の重み", "king_safety_percent": "玉安全点の割合（0〜100）"},
      "戻り値": "作った評価関数",
      "副作用": "なし",
      "エラー": "割合が範囲外なら std::invalid_argument"
    } */
    explicit KingAwarePopulationEvaluator(PopulationWeights weights = {},
                                          int king_safety_percent = kDefaultKingSafetyPercent);

    /* {
      "責務": "evaluate: 手番側の視点の評価値（個体数の評価＋玉安全の差の割合）を返す",
      "処理": ["1: 個体数の評価を求める", "2: 玉安全点の差を求める", "3: 割合を掛けて加える"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": "手番側の視点のスコア",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    PopulationEvaluator population_{};
    alpha_beta::KingSafetyEvaluator king_safety_{};
    alpha_beta::MaterialEvaluator material_{};
    int king_safety_percent_{kDefaultKingSafetyPercent};
};

} // namespace kadoka::population
