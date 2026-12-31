#pragma once

// {
//   責務: [決定の確信度（decision confidence）: 完了した深さごとの根の最善手と統合値差から、停止判断用の0..1の確信度を作る],
//   依存: [kadoka_shogi_core（Move）]
// }

#include "kadoka/engine.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace kadoka::merry_slime {

// 確信度の算出規則の版。設定hashに含め、規則が変われば別の値として追跡する。
inline constexpr std::string_view kDecisionConfidenceVersion = "decision_conf_v1";

// {
//   責務: [ConfidenceConfig: 確信度の算出の閾値を保持する],
//   フィールド: [min_depth: 確信度停止を許す最低の完了深さ（1以上。未満は確信度0）]
//   [full_gap: この統合値差で gap 項が1になる（有限で正）] [required_stable_depths: 最善手が連続してこの深さ数一致したら安定項が1（1以上）]
// }
struct ConfidenceConfig {
    int min_depth = 2;
    double full_gap = 1.0;
    int required_stable_depths = 2;
};

// {
//   責務: [DepthSnapshot: 1つの完了した深さでの根の結果の要約を保持する],
//   フィールド: [completed_depth: 完了した探索深さ] [best: 根の最善手（候補が無ければnullopt）]
//   [best_score: 最善手の統合値] [second_score: 2位の統合値（候補が1つ以下ならnullopt）]
// }
struct DepthSnapshot {
    int completed_depth = 0;
    std::optional<shogi::Move> best{};
    double best_score = 0.0;
    std::optional<double> second_score{};
};

// {
//   責務: [ConfidenceEstimator: 深さごとの要約列から決定の確信度を0..1で求める純粋な部品],
//   処理: [1: 最低深さ未満・候補なしは0] [2: 2位が無ければgap項は0（安全側）] [3: 最善手が末尾から連続して一致した深さ数で安定項を作る] [4: gap項と安定項の小さい方を返す],
//   フィールド: [config_: 閾値]
// }
class ConfidenceEstimator {
  public:
    // {
    //   責務: [ConfidenceEstimator: 閾値を検査して作る],
    //   引数: [config: 閾値],
    //   戻り値: [estimator: 作った部品],
    //   エラー: [std::invalid_argument: min_depth・required_stable_depthsが1未満、full_gapが非有限または0以下の場合]
    // }
    explicit ConfidenceEstimator(ConfidenceConfig config);

    // {
    //   責務: [version: 算出規則の版を返す],
    //   戻り値: [version: kDecisionConfidenceVersion]
    // }
    [[nodiscard]] std::string_view version() const noexcept;

    // {
    //   責務: [config: 閾値を返す],
    //   戻り値: [config: 検査済みの閾値の写し]
    // }
    [[nodiscard]] const ConfidenceConfig& config() const noexcept;

    // {
    //   責務: [estimate: 深さごとの要約列から決定の確信度を求める],
    //   処理: [1: 列が空または最新の深さが最低深さ未満なら0を返す] [2: 最善手が無ければ0] [3: gap項と安定項の小さい方を返す],
    //   引数: [history: 完了した深さの要約（深さの昇順）],
    //   戻り値: [confidence: 0以上1以下の確信度],
    //   副作用: [なし]
    // }
    [[nodiscard]] double estimate(const std::vector<DepthSnapshot>& history) const;

  private:
    ConfidenceConfig config_;
};

} // namespace kadoka::merry_slime
