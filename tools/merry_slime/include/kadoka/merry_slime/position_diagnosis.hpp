#pragma once

// {
//   責務: [賢者メリースライムの局面診断（PositionDiagnosis）を提供する。1次評価と合法手と予算から、追加計算の要否を決める前段の観測値（合法手数・利用可能時間・点推定の上位差・検証済み証明の有無）を返す（Issue #443）],
//   依存: [kadoka/merry_slime/budget_plan.hpp（BudgetRequest）] [kadoka/merry_slime/evidence_fusion.hpp（RootEvidence・ScoreScale）] [標準ライブラリのみ],
//   補足: [閾値は持たない（根拠の無い既定値を置かないため）。追加の専門AIを呼ぶか否かは、実測で定める予算規則の設計で決める。本モジュールは観測値だけを返す]
// }

#include "kadoka/merry_slime/budget_plan.hpp"
#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::merry_slime {

// {
//   責務: [PositionDiagnosis: 1局面の診断結果（観測値）を保持する],
//   フィールド: [legal_move_count: 合法手の数] [forced: 合法手が1手以下か（追加計算の必要が無い）]
//              [available_ms: 残り時間から予約を引いた利用可能時間（ミリ秒）]
//              [top_gap: 手番側から見た点推定の上位2手の差（基準尺度の単位。点推定のある手が2つ未満なら空）]
//              [proof_found: 検証済みの証明主張が1つ以上あるか]
// }
struct PositionDiagnosis {
    std::size_t legal_move_count = 0;
    bool forced = false;
    double available_ms = 0.0;
    std::optional<double> top_gap;
    bool proof_found = false;
};

// {
//   責務: [diagnose_position: 1次評価と合法手と予算から、局面の観測値を作る],
//   処理: [1: 予算の時間とノード数が有限・非負で、予約が残り以下であることを確かめる] [2: 合法手が空欄・重複を含まないことを確かめる]
//         [3: 合法手数と利用可能時間を求める] [4: 完了した評価のうち合法手に属するものを対象に、検証済みの証明主張の有無を求める]
//         [5: 基準尺度と一致し、有限値の点推定（Exact・Estimate）だけを使う。相手視点の値は符号を反転し、手ごとに完了深さが最大のものを採る]
//         [6: 点推定の上位2手の差を求める],
//   引数: [legal_moves: 合法手のUSI列（空欄・重複不可）] [first_pass: 1次評価の根の評価の列] [budget: 予算要求] [reference_scale: 比較する評価値の尺度],
//   戻り値: [diagnosis: 局面の観測値],
//   副作用: [なし],
//   エラー: [予算の不正・予約超過・合法手の空欄や重複は invalid_argument]
// }
[[nodiscard]] PositionDiagnosis diagnose_position(std::span<const std::string> legal_moves,
                                                  std::span<const RootEvidence> first_pass, const BudgetRequest& budget,
                                                  ScoreScale reference_scale);

} // namespace kadoka::merry_slime
