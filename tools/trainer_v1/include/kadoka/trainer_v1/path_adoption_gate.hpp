#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::trainer_v1 {

// {
//   責務: [AdoptionVerdict: 経路付き学習の採用判定の結果を表す],
//   処理: [adopt は採用、reject は不採用、undecided は測定不足で判断保留、not_applicable は非学習型のため判定対象外]
// }
enum class AdoptionVerdict {
    adopt,
    reject,
    undecided,
    not_applicable,
};

// {
//   責務: [PathAdoptionInput: 採用判定に渡す同一条件での測定値と状態を保持する],
//   フィールド: [learning_model: 学習型かどうか] [strength_gain: 未学習評価との棋力差（未測定は nullopt）]
//              [path_contribution_gain: 経路寄与の差（未測定は nullopt）] [constraints_satisfied: 既存制約を満たすか]
//              [sample_count: 評価に使ったsampleの件数]
//   補足: [測定値は本関数の外で得る。本関数は値を受け取って判定するだけで、学習や対局は行わない]
// }
struct PathAdoptionInput {
    bool learning_model{true};
    std::optional<double> strength_gain{};
    std::optional<double> path_contribution_gain{};
    bool constraints_satisfied{true};
    std::uint64_t sample_count{0};
};

// {
//   責務: [PathAdoptionThresholds: 採用判定の閾値を保持する],
//   フィールド: [min_path_contribution_gain: 経路寄与の差がこれを超えたら満たす（仮の既定値、Issue #75）]
//              [min_strength_gain: 棋力差がこれ以上なら満たす（仮の既定値、Issue #75）]
//              [min_sample_count: 判定に必要なsampleの最小件数（仮の既定値、Issue #75）]
//   補足: [既定値は実測前の暫定値（Issue #75）。根拠と退けた案は doc/ai/mine_learning/PATH_ADOPTION_GATE_V1.md に記す]
// }
struct PathAdoptionThresholds {
    double min_path_contribution_gain{0.0};
    double min_strength_gain{0.0};
    std::uint64_t min_sample_count{1000};
};

// {
//   責務: [PathAdoptionResult: 判定結果と、その理由の説明を保持する],
//   フィールド: [verdict: 判定結果] [reason: 判定理由（日本語の短い説明）]
// }
struct PathAdoptionResult {
    AdoptionVerdict verdict{AdoptionVerdict::undecided};
    std::string reason{};

    friend bool operator==(const PathAdoptionResult& lhs, const PathAdoptionResult& rhs) = default;
};

// {
//   責務: [judge_path_adoption: 同一条件の測定値から経路付き学習の採用・不採用を判定する純粋関数],
//   処理: [非学習型は not_applicable。既存制約違反は reject。sample不足や未測定は undecided。
//          経路寄与の差が閾値を超え、かつ棋力差が閾値以上なら adopt、それ以外は reject]
//   引数: [input: 測定値と状態] [thresholds: 判定の閾値]
//   戻り値: [PathAdoptionResult: 判定結果と理由]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 測定値に NaN または無限大が含まれる場合]
// }
PathAdoptionResult judge_path_adoption(const PathAdoptionInput& input, const PathAdoptionThresholds& thresholds = {});

} // namespace kadoka::trainer_v1
