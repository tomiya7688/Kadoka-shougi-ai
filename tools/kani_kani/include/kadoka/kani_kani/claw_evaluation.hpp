#pragma once

// {
//   責務: [二枚銀の協調攻撃グラフ（ClawGraph）を、two-claw coordination・中央過負荷・守備駒の排除・攻撃の継続・第二波の資源・捨て駒依存の6項で評価する純粋関数を提供する（仕様 #341 §4）],
//   依存: [specialist_structures.hpp（ClawGraph の検査）] [標準ライブラリのみ]
// }

#include "kadoka/kani_kani/specialist_structures.hpp"

namespace kadoka::kanikani {

/*
{
  "責務": { "ClawWeights": "協調攻撃グラフの評価の各項の重みを保持する。正の項の重みの和は1、捨て駒依存の重みは減点として使う" },
  "フィールド": {
    "two_claw": "two-claw coordination の重み（仮の値 #341）",
    "central_overload": "中央過負荷の重み（仮の値 #341）",
    "defender_removal": "守備駒の排除の重み（仮の値 #341）",
    "attack_continuity": "攻撃の継続の重み（仮の値 #341）",
    "second_wave": "第二波の資源の重み（仮の値 #341）",
    "sacrifice_penalty": "捨て駒依存の減点の重み（仮の値 #341）"
  },
  "補足": ["既定値の正の項の和は1.0。既定値は仮の値 #341 で、League の結果で自動調整する前の初期値"]
}
*/
struct ClawWeights {
    double two_claw = 0.25;          // 仮の値 #341
    double central_overload = 0.20;  // 仮の値 #341
    double defender_removal = 0.20;  // 仮の値 #341
    double attack_continuity = 0.20; // 仮の値 #341
    double second_wave = 0.15;       // 仮の値 #341
    double sacrifice_penalty = 0.10; // 仮の値 #341
};

/*
{
  "責務": { "ClawScore": "協調攻撃グラフの評価の内訳と合計を保持する" },
  "フィールド": {
    "two_claw_coordination": "二枚の銀が互いに支え合う度合い [0,1]",
    "central_overload": "守備駒に複数の役目が集まる過負荷の度合い [0,1]",
    "defender_removal": "交換列で守備駒を排除する道の度合い [0,1]",
    "attack_continuity": "突破への依存で攻撃が続く度合い [0,1]",
    "second_wave": "第二波として攻撃に参加する飛・角・桂の度合い [0,1]",
    "sacrifice_dependency": "捨て駒への依存の度合い [0,1]（減点に使う）",
    "total": "重み付きの合計。正の項の和から捨て駒依存の減点を引いた値。範囲は [-sacrifice_penalty, 1]（既定の重みの時）"
  },
  "補足": ["各項の飽和の基準は仮の値 #341 で、関数の説明に書く"]
}
*/
struct ClawScore {
    double two_claw_coordination = 0.0;
    double central_overload = 0.0;
    double defender_removal = 0.0;
    double attack_continuity = 0.0;
    double second_wave = 0.0;
    double sacrifice_dependency = 0.0;
    double total = 0.0;
};

// {
//   責務: [evaluate_claw_graph: 協調攻撃グラフを6項で評価し、重み付きの合計を求める],
//   処理: [1: validate_claw_graph で辺の端点と自己ループを検査する] [2: 各項を数え、飽和の基準で [0,1] に丸める] [3: 重みで合計する],
//   引数: [graph: 評価するグラフ（変更しない）] [weights: 各項の重み（既定値は仮の値 #341）],
//   戻り値: [score: 内訳と合計],
//   副作用: [なし],
//   エラー: [graph が不正、または重みが NaN・無限大・負の時は invalid_argument]
// }
[[nodiscard]] ClawScore evaluate_claw_graph(const ClawGraph& graph, const ClawWeights& weights = ClawWeights{});

} // namespace kadoka::kanikani
