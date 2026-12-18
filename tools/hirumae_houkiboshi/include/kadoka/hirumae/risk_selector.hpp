#pragma once

// {
//   責務: [真昼のほうき星（#308）の危険度指標・局面の文脈による方針の選択・根の着手選択を提供する],
//   依存: [kadoka_shogi_core（着手）] [distribution_value（支持点と分布）]
// }

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::hirumae {

// 証明結果（Python の selector.PROVEN_WIN・PROVEN_LOSS と対応）。
enum class ProvenResult : std::uint8_t {
    None,
    Win,
    Loss,
};

// 勝ち・負けの閾値（Python の distribution.WIN_THRESHOLD・LOSS_THRESHOLD と一致）。
inline constexpr double kWinThreshold = 0.5;
inline constexpr double kLossThreshold = -0.5;
// CVaR の下側の割合（Python の DEFAULT_CVAR_ALPHA と一致）。
inline constexpr double kCvarAlpha = 0.1;
// 優勢・劣勢の境界（Python の risk_policy.ADVANTAGE_HIGH・ADVANTAGE_LOW と一致）。
inline constexpr double kAdvantageHigh = 0.25;
inline constexpr double kAdvantageLow = -0.25;
// 残り時間の境界（ミリ秒。Python の SHORT_TIME_MS と一致）。
inline constexpr std::int64_t kShortTimeMs = 1000;

// 方針の名前（Python の POLICY_EV・POLICY_SAFE・POLICY_UPSIDE と一致）。
inline constexpr const char* kPolicyEv = "ev";
inline constexpr const char* kPolicySafe = "safe";
inline constexpr const char* kPolicyUpside = "upside";

// {
//   責務: [RiskMetrics: 根の候補の分布から求めた危険度指標を保持する],
//   フィールド: [expected_value: 期待値] [win_probability: 勝ちの確率（値が 0.5 を超える）] [comeback_probability: 0 を超える確率]
//   [downside_probability: 0 未満の確率] [tail_risk: -0.5 未満の確率] [variance: 分散] [cvar: 下側 10% の平均]
// }
struct RiskMetrics {
    double expected_value = 0.0;
    double win_probability = 0.0;
    double comeback_probability = 0.0;
    double downside_probability = 0.0;
    double tail_risk = 0.0;
    double variance = 0.0;
    double cvar = 0.0;
};

// {
//   責務: [compute_metrics: 支持点の確率から危険度指標を求める],
//   処理: [1: 期待値と分散を求める] [2: 閾値以上・以下の確率を足す] [3: 下側 alpha の質量の平均（CVaR）を求める],
//   引数: [probs: 支持点ごとの確率（根の手番側の視点、合計 1）],
//   戻り値: [metrics: 危険度指標],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] RiskMetrics compute_metrics(const std::array<double, 9>& probs);

// 方針の重み（指標名と重みの組）。負の重みは「小さいほど良い」指標に使う。
struct RiskPolicy {
    std::string name;
    std::vector<std::pair<std::string, double>> weights;
};

// {
//   責務: [get_policy: 名前から固定の方針を取り出す（真昼のほうき星の公式方針だけを持つ）],
//   処理: [1: ev・safe・upside の重みを返す] [2: 他の名前は拒否する],
//   引数: [name: 方針の名前],
//   戻り値: [policy: 方針],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 未定義の名前の時に送出する]
// }
[[nodiscard]] RiskPolicy get_policy(const std::string& name);

// {
//   責務: [score_metrics: 危険度指標に方針の重みを掛けて合計した点数を返す],
//   処理: [1: 重みごとに指標の値を掛ける] [2: 合計する],
//   引数: [metrics: 危険度指標] [policy: 方針],
//   戻り値: [score: 方針の点数],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重みの指標名が未定義の時に送出する]
// }
[[nodiscard]] double score_metrics(const RiskMetrics& metrics, const RiskPolicy& policy);

// {
//   責務: [GameContext: 方針を選ぶための局面の文脈を保持する],
//   フィールド: [advantage: 手番側の期待値（-1〜1）] [remaining_ms: 残り時間（ミリ秒、0 以上）]
//   [ev_only: 真なら期待値だけで選ぶ（Python の objective = ev_only）]
// }
struct GameContext {
    double advantage = 0.0;
    std::int64_t remaining_ms = 0;
    bool ev_only = false;
};

// {
//   責務: [select_policy_name: 局面の文脈から方針の名前を選ぶ（規則的な選択）],
//   処理: [1: ev_only なら ev] [2: 残り時間が 1 秒未満なら ev] [3: 優勢（0.25 以上）なら safe] [4: 劣勢（-0.25 以下）なら upside] [5: それ以外は ev],
//   引数: [context: 局面の文脈],
//   戻り値: [name: 方針の名前],
//   副作用: [なし],
//   エラー: [std::invalid_argument: advantage が -1〜1 の外、または残り時間が負の時に送出する]
// }
[[nodiscard]] std::string select_policy_name(const GameContext& context);

// {
//   責務: [Candidate: 根の合法手一つの候補（着手・証明結果・根の視点の分布）を保持する],
//   フィールド: [move: 着手] [proven: 証明結果] [probs: 根の手番側の視点の支持点の確率]
// }
struct Candidate {
    shogi::Move move{};
    ProvenResult proven = ProvenResult::None;
    std::array<double, 9> probs{};
};

// {
//   責務: [SelectionResult: 着手選択の結果（選んだ候補の位置・方針・点数・理由）を保持する],
//   フィールド: [index: 候補の位置] [policy: 使った方針の名前（証明で決まった時は forced）] [score: 点数（証明で決まった時は空）] [reason: 理由]
// }
struct SelectionResult {
    std::size_t index = 0;
    std::string policy;
    std::optional<double> score{};
    std::string reason;
};

// {
//   責務: [select_root_move: 根の候補から、証明結果と方針の点数で一手を選ぶ],
//   処理: [1: 候補が空なら拒否する] [2: 証明された勝ちがあれば最初のものを選ぶ] [3: 証明された負けを除く] [4: 残った候補を方針で採点し、最大の最初の候補を選ぶ],
//   引数: [candidates: 根の合法手の候補] [context: 局面の文脈] [policy_name: 方針の名前（空なら規則的な選択）],
//   戻り値: [result: 選んだ候補と理由],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 候補が空、または方針名が未定義の時に送出する]
// }
[[nodiscard]] SelectionResult select_root_move(const std::vector<Candidate>& candidates, const GameContext& context,
                                               const std::optional<std::string>& policy_name);

} // namespace kadoka::hirumae
