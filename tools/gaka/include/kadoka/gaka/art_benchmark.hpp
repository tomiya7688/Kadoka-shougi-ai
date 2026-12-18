#pragma once

/* {
  "責務": "Gaka のベンチマークの入口を提供する（Rating の推定、ArtScore の OFF 比較、対照（合法手の一様平均）との比較）",
  "依存": ["gaka の board_art_renderer・art_evaluator・art_selector"]
} */

#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/art_selector.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::gaka {

/* {
  "責務": "GameOutcome: 1 局の結果（Gaka 側の視点）を表す",
  "補足": "Win=1、Draw=0.5、Loss=0 として得点に数える"
} */
enum class GameOutcome : std::uint8_t {
    Win = 0,
    Draw,
    Loss,
};

/* {
  "責務": "OnOffComparison: ArtScore の ON（Gaka の選択）と OFF（比較手の選択）を対応づけた比較の結果を保持する",
  "フィールド": ["mean_on: ON の平均 ArtScore", "mean_off: OFF の平均 ArtScore", "mean_delta: 対応する差（ON - OFF）の平均", "on_better: ON が大きい局面数", "off_better: OFF が大きい局面数", "equal: 同じ局面数"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct OnOffComparison {
    double mean_on{0.0};
    double mean_off{0.0};
    double mean_delta{0.0};
    std::size_t on_better{0};
    std::size_t off_better{0};
    std::size_t equal{0};
};

/* {
  "責務": "ControlEvaluation: 選ばれた手の ArtScore を、合法手を一様に選ぶ対照（期待値）と比べた結果を保持する",
  "フィールド": ["selected_art_score: 選ばれた手の後の ArtScore", "control_art_score: 合法手の後の ArtScore の一様平均（対照）", "gain: 選択の利得（selected - control）", "legal_moves: 合法手の数"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct ControlEvaluation {
    double selected_art_score{0.0};
    double control_art_score{0.0};
    double gain{0.0};
    std::size_t legal_moves{0};
};

/* {
  "責務": "estimate_rating: 対局結果から Gaka の Rating を Elo 式で推定する（対戦相手の Rating からの逆算）",
  "処理": ["1: 結果が空、または相手 Rating が有限でなければ例外にする", "2: 得点率 s =（得点 + 0.5）/（局数 + 1）で 0 と 1 を避ける", "3: Rating = 相手 Rating + 400 * log10(s / (1 - s)) を返す"],
  "引数": ["outcomes: Gaka 側から見た各局の結果", "opponent_rating: 相手の Rating（有限）"],
  "戻り値": "推定 Rating",
  "副作用": "なし",
  "エラー": "結果が空、または相手 Rating が有限でない時は std::invalid_argument"
} */
[[nodiscard]] double estimate_rating(const std::vector<GameOutcome>& outcomes, double opponent_rating);

/* {
  "責務": "compare_on_off: 同じ局面の ON と OFF の ArtScore を対応づけて比べる",
  "処理": ["1: 両者の件数が同じで空でないことを確かめる", "2: 各局面の差を数えて平均する", "3: 平均と勝ち数を返す"],
  "引数": ["on_scores: ON 側の ArtScore（局面順）", "off_scores: OFF 側の ArtScore（局面順）"],
  "戻り値": "OnOffComparison",
  "副作用": "なし",
  "エラー": "件数の不一致・空・有限でない値は std::invalid_argument"
} */
[[nodiscard]] OnOffComparison compare_on_off(const std::vector<double>& on_scores,
                                             const std::vector<double>& off_scores);

/* {
  "責務": "evaluate_against_control: 選ばれた手を、合法手を一様に選ぶ対照と比べる（ArtScore の利得）",
  "処理": ["1: 合法手を生成し、無ければ例外にする", "2: 各合法手の後の ArtScore の平均を対照とする", "3: 選ばれた手の ArtScore との差を利得として返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定", "selection: 選ばれた手の結果（move が無ければ例外）"],
  "戻り値": "ControlEvaluation",
  "副作用": "なし",
  "エラー": "合法手が無い、または選択に手が無い時は std::invalid_argument"
} */
[[nodiscard]] ControlEvaluation evaluate_against_control(const shogi::Position& position, RenderPreset preset,
                                                         const ArtEvaluatorConfig& config,
                                                         const SelectionResult& selection);

} // namespace kadoka::gaka
