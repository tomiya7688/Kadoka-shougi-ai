#pragma once

// {
//   責務: [願いの大樹の自動チューニング: 探索設定とデータ源の重みの候補を作り、現在の公式設定と同条件で比べ、評価ゲートで promote/reject を決める],
//   依存: [kadoka_shogi_tree_training の同条件比較と木、kadoka_auto_tuning の探索空間と候補生成、kadoka_shogi_champion_gate の昇格判定]
// }

#include "kadoka/tree_training/source_stats.hpp"
#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tree_autotune {

// {
//   責務: [kAutotuneMinScoreRate: 昇格に必要な候補の得点率の下限を与える],
//   補足: [仮の値。Issue #197 の閾値は実測後に定める。#428 の評価セットで決める]
// }
inline constexpr double kAutotuneMinScoreRate = 0.5; // 仮の値: #197

// {
//   責務: [kAutotuneMinRatingMargin: 昇格に必要な候補と公式の rating 差の下限を与える],
//   補足: [仮の値。Issue #197 の閾値は実測後に定める]
// }
inline constexpr double kAutotuneMinRatingMargin = 0.0; // 仮の値: #197

// {
//   責務: [kAutotuneBaseRating: 評価ゲートに渡す公式の基準 rating を与える],
//   補足: [rating は得点率から作る相対値。基準は固定の 1500 とする]
// }
inline constexpr double kAutotuneBaseRating = 1500.0;

// {
//   責務: [TreeCandidate: 願いの大樹の1つの設定（Tuned の探索係数と、データ源の重み）を保持する],
//   フィールド: [uct_exploration: UCT の参照係数（チューニング対象外）] [puct_exploration: Tuned（PUCT）の探索係数] [league_weight: リーグ由来の重み] [external_weight: 外部由来の重み]
//   補足: [self の重みは1に固定し、human_kifu と imported_model の重みは 0 とする（対応するデータ源が未取り込みのため）]
// }
struct TreeCandidate {
    double uct_exploration{1.0};
    double puct_exploration{1.0};
    double league_weight{1.0};
    double external_weight{1.0};
};

// {
//   責務: [source_weights_of: 候補の設定から、データ源ごとの重み（5種）を作る],
//   処理: [1: 全データ源を0にした配列を作る] [2: self を1、league と external を候補の値にする],
//   引数: [candidate: 候補の設定],
//   戻り値: [weights: データ源の重み],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::tree_training::SourceWeights source_weights_of(const TreeCandidate& candidate) noexcept;

// {
//   責務: [TreeAutotuneSpec: 自動チューニングの条件（seed・候補数・比較条件・昇格条件）を保持する],
//   フィールド: [seed: 候補生成の乱数の種] [candidates: 候補数] [plan: 同条件比較の条件] [min_games: 評価ゲートが要求する最少局数（各側）。0なら比較の局数（2 × 組数）を使う] [min_score_rate: 昇格に必要な得点率] [min_rating_margin: 昇格に必要な rating 差]
// }
struct TreeAutotuneSpec {
    std::uint64_t seed{0};
    std::size_t candidates{0};
    kadoka::tree_training::ComparePlan plan{};
    std::uint64_t min_games{0};
    double min_score_rate{kAutotuneMinScoreRate};
    double min_rating_margin{kAutotuneMinRatingMargin};
};

// {
//   責務: [TreeAutotuneReport: 自動チューニングの結果（候補・目的値・最良・評価ゲートの決定）を保持する],
//   フィールド: [candidates: 生成した候補の一覧] [objectives: 候補ごとの、公式に対する得点率] [best_index: 最良候補の添字（候補が無ければ空）] [best_comparison: 最良候補と公式の同条件比較の結果] [promoted: 昇格したか] [gate_decision_json: 評価ゲートの決定 JSON（判定できなければ空）] [tuning_state_json: 配布パッケージの tuning_state.json に書く内容]
// }
struct TreeAutotuneReport {
    std::vector<TreeCandidate> candidates{};
    std::vector<double> objectives{};
    std::optional<std::size_t> best_index{};
    kadoka::tree_training::ComparisonResult best_comparison{};
    bool promoted{false};
    std::string gate_decision_json{};
    std::string tuning_state_json{};
};

// {
//   責務: [run_tree_autotune: 候補を生成し、公式の設定と同条件で比べ、最良候補を評価ゲートで promote/reject する],
//   処理: [1: 探索空間（PUCT の係数と league・external の重み）を作り、ランダム探索で候補を生成する] [2: 候補ごとに、公式の設定と同条件比較して得点率を目的値にする] [3: 目的値が最大の候補を select_best で選ぶ] [4: 最良候補と公式の対局結果から評価ゲートの入力を作り、判定する] [5: 判定結果と試行履歴を JSON にする],
//   引数: [model: 統計を持つ木] [champion: 公式の設定] [spec: 自動チューニングの条件],
//   戻り値: [report: 結果一式],
//   副作用: [なし（木と配布物は変えない。書き出しは呼び出し側が行う）],
//   エラー: [探索空間・候補の検証に失敗、または評価ゲートの入力が不正なら invalid_argument]
// }
[[nodiscard]] TreeAutotuneReport run_tree_autotune(const kadoka::tree_training::TreeTrainingBaseModel& model,
                                                   const TreeCandidate& champion, const TreeAutotuneSpec& spec);

} // namespace kadoka::tree_autotune
