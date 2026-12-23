#pragma once

#include "kadoka/confidence/confidence_scorer.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::reevaluation::shogi {

/*
{
  "責務": "SearchObservation: 将棋の探索結果から信頼度の根拠を取り出すための未加工の観測値",
  "フィールド": {
    "search_depth": "探索深さ（ply、任意）",
    "search_nodes": "探索ノード数（任意）",
    "search_time_ms": "探索時間（ミリ秒、任意）",
    "best_score_cp": "最善手の評価値（centipawn、任意）",
    "second_score_cp": "次点手の評価値（centipawn、任意）",
    "policy_probabilities": "候補手の方策確率。合計1。要素数1以下なら entropy の根拠にしない",
    "engine_best_moves": "複数エンジンの最善手（USI文字列）。要素数1以下なら不一致度の根拠にしない",
    "source_rating": "出典個体のrating（信頼度には使わない）",
    "source_uncertainty": "出典個体のrating deviation",
    "result_consistency": "結果との整合度（0から1、任意）"
  },
  "補足": "Core の Position や探索結果からこの構造体を作る変換は未接続（後続）"
}
*/
struct SearchObservation {
    std::optional<std::uint32_t> search_depth;
    std::optional<std::uint64_t> search_nodes;
    std::optional<std::uint64_t> search_time_ms;
    std::optional<std::int32_t> best_score_cp;
    std::optional<std::int32_t> second_score_cp;
    std::vector<double> policy_probabilities;
    std::vector<std::string> engine_best_moves;
    std::optional<double> source_rating;
    std::optional<double> source_uncertainty;
    std::optional<double> result_consistency;
};

/*
{
  "責務": "to_confidence_inputs: 将棋の探索観測値を共通のConfidenceInputsへ変換する",
  "処理": [
    "1: 最善手と次点の評価値から候補間の差（cp）を作る。次点が最善を上回る入力は拒否する",
    "2: 方策確率が2件以上なら正規化エントロピーを作る",
    "3: 複数エンジンの最善手が2件以上なら不一致度を作る",
    "4: 探索量・出典情報・整合度をそのまま写す"
  ],
  "引数": ["observation: 将棋の探索観測値"],
  "戻り値": "ConfidenceInputs（根拠が無い場合は値を持たない項目のみ）",
  "副作用": "なし",
  "エラー": "次点が最善を上回る、方策確率や不一致度の計算が不正なら std::invalid_argument"
}
*/
[[nodiscard]] confidence::ConfidenceInputs to_confidence_inputs(const SearchObservation& observation);

} // namespace kadoka::reevaluation::shogi

namespace kadoka::reevaluation::tetris {

/*
{
  "責務": "PlacementObservation: テトリスの配置候補の得点見込みと繰り返し推定値を保持する未加工の観測値",
  "フィールド": {
    "placement_scores": "候補配置の得点見込み（高いほど良い）。差を候補間の確信度に使う",
    "rollout_scores": "同じ配置を複数のrolloutや評価者で推定した得点。散らばりを不一致度に使う",
    "reference_points": "100 cp相当とみなす得点差（正の有限値）。ゲームの設定から呼び出し側が与える",
    "source_rating": "出典個体のrating（信頼度には使わない）",
    "source_uncertainty": "出典個体のrating deviation"
  },
  "補足": "テトリスは勝敗ではなく得点を持つため、評価の意味を得点差で定める。乱数の七種袋などの隠れ情報は未対応（後続）"
}
*/
struct PlacementObservation {
    std::vector<double> placement_scores;
    std::vector<double> rollout_scores;
    double reference_points = 0.0;
    std::optional<double> source_rating;
    std::optional<double> source_uncertainty;
};

/*
{
  "責務": "to_confidence_inputs: テトリスの配置観測値を共通のConfidenceInputsへ変換する",
  "処理": [
    "1: referenceが正の有限値であることを検証する",
    "2: 配置得点の上位2件の差を100 cp相当へ換算する",
    "3: 推定値が2件以上なら、その散らばりを基準幅で不一致度にする",
    "4: 出典情報を写す"
  ],
  "引数": ["observation: テトリスの配置観測値"],
  "戻り値": "ConfidenceInputs（根拠が無い場合は値を持たない項目のみ）",
  "副作用": "なし",
  "エラー": "referenceや得点が不正なら std::invalid_argument"
}
*/
[[nodiscard]] confidence::ConfidenceInputs to_confidence_inputs(const PlacementObservation& observation);

} // namespace kadoka::reevaluation::tetris

namespace kadoka::reevaluation::mahjong {

/*
{
  "責務": "DecisionObservation: 麻雀の打牌判断の方策・期待点・隠れ情報の標本を保持する未加工の観測値",
  "フィールド": {
    "action_probabilities": "打牌候補の方策確率。合計1。要素数1以下なら entropy の根拠にしない",
    "expected_points": "打牌候補の期待点（高いほど良い）。上位2件の差を候補間の確信度に使う",
    "reference_points": "100 cp相当とみなす点差（正の有限値）。呼び出し側が与える",
    "sampled_world_best_actions": "隠れ情報の各標本世界での最善打牌。要素数1以下なら不一致度の根拠にしない",
    "source_rating": "出典個体のrating（信頼度には使わない）",
    "source_uncertainty": "出典個体のrating deviation"
  },
  "補足": "麻雀は非公開情報を持つため、不一致度は標本世界ごとの最善打牌の割れ方で表す。牌山の標本化そのものは未接続（後続）"
}
*/
struct DecisionObservation {
    std::vector<double> action_probabilities;
    std::vector<double> expected_points;
    double reference_points = 0.0;
    std::vector<std::string> sampled_world_best_actions;
    std::optional<double> source_rating;
    std::optional<double> source_uncertainty;
};

/*
{
  "責務": "to_confidence_inputs: 麻雀の打牌観測値を共通のConfidenceInputsへ変換する",
  "処理": [
    "1: referenceが正の有限値であることを検証する",
    "2: 方策確率が2件以上なら正規化エントロピーを作る",
    "3: 期待点の上位2件の差を100 cp相当へ換算する",
    "4: 標本世界の最善打牌が2件以上なら不一致度を作る",
    "5: 出典情報を写す"
  ],
  "引数": ["observation: 麻雀の打牌観測値"],
  "戻り値": "ConfidenceInputs（根拠が無い場合は値を持たない項目のみ）",
  "副作用": "なし",
  "エラー": "referenceや確率・点数が不正なら std::invalid_argument"
}
*/
[[nodiscard]] confidence::ConfidenceInputs to_confidence_inputs(const DecisionObservation& observation);

} // namespace kadoka::reevaluation::mahjong
