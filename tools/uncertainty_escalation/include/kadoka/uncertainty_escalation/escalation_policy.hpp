#pragma once

// {
//   責務: [悪手評価の不確実性から追加探索レベル（L0-L3）を決め、budget内で精査し、不確実なら unknown を安全扱いせず least-bad / 最小リスクへ戻す決定的な方針を提供する],
//   依存: [kadoka_shogi_bad_move_evaluator（BadMoveEvaluator・select_safe_move）]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::escalation {

using bad_move::BadMoveEvaluation;
using bad_move::BadMoveEvaluator;
using bad_move::SafetySelectionConfig;
using shogi::Move;
using shogi::Position;

// {
//   責務: [EscalationLevel: 追加探索の段階。L0 は評価器のみ、L1 は浅い応手探索、L2 は worst-case/CVaR の深い探索、L3 は任意の複数評価器],
//   処理: [1: 数値の大きいほど重い探索] [2: 対局時間の budget で上限が決まる],
//   補足: [L3 は EscalationConfig::allow_l3 が真のときだけ要求される]
// }
enum class EscalationLevel : std::uint8_t {
    L0 = 0,
    L1 = 1,
    L2 = 2,
    L3 = 3,
};

// {
//   責務: [EscalationReason: 追加探索へ回す理由。1つの局面で複数の理由が同時に立つことがある],
//   処理: [1: 各理由は UncertaintySignal の値と EscalationConfig の閾値で判定する],
//   補足: [LowConfidence: 最善候補の信頼度が閾値未満] [NearThreshold: 最善候補の badness が安全閾値の近傍]
//         [CloseTop: 上位2候補の badness 差が小さい] [EvaluatorDisagreement: 評価器間の不一致が大きい]
//         [HeadConflict: collapse と badness の判定が矛盾] [AllUnsafe: 全候補が安全閾値以上] [CriticalState: 王手や詰み近傍]
// }
enum class EscalationReason : std::uint8_t {
    LowConfidence,
    NearThreshold,
    CloseTop,
    EvaluatorDisagreement,
    HeadConflict,
    AllUnsafe,
    CriticalState,
};

// {
//   責務: [DecisionKind: 最終判断の種類。telemetry と、呼び出し側の表示・記録に使う],
//   処理: [1: 安全と確認できた手は SafeConfident か SafeAfterEscalation] [2: 全候補危険は LeastBadAllUnsafe]
//         [3: 信頼できる候補が無い時は MinRiskUnknown（unknown は安全扱いしない）] [4: 合法手が無ければ NoLegalMove]
// }
enum class DecisionKind : std::uint8_t {
    NoLegalMove,
    SafeConfident,
    SafeAfterEscalation,
    LeastBadAllUnsafe,
    MinRiskUnknown,
};

// {
//   責務: [UncertaintySignal: 不確実性の入力。悪手評価の列から計算した値と、呼び出し側が与える追加の値を持つ],
//   フィールド: [candidate_count: 合法手の件数]
//              [best_confidence: badness が最小の候補の confidence（同点は入力順で先の候補）]
//              [best_badness: 全候補の最小 badness]
//              [threshold_margin: |best_badness - unsafe_threshold|（近いほど判定が迷う）]
//              [top_gap: badness が小さい上位2候補の差（候補が2件未満なら nullopt）]
//              [evaluator_disagreement: 評価器間の不一致（[0, 1]。単一評価器なら 0）]
//              [head_conflict: collapse と badness が矛盾するか]
//              [all_unsafe: 全候補の badness が安全閾値以上か]
//              [critical_state: 王手や詰み近傍か]
// }
struct UncertaintySignal {
    std::size_t candidate_count = 0;
    double best_confidence = 0.0;
    double best_badness = 0.0;
    double threshold_margin = 0.0;
    std::optional<double> top_gap{};
    double evaluator_disagreement = 0.0;
    bool head_conflict = false;
    bool all_unsafe = false;
    bool critical_state = false;
};

// {
//   責務: [UncertaintyExtras: 悪手評価の列だけからは分からない不確実性の入力を、呼び出し側が与える],
//   フィールド: [evaluator_disagreement: 評価器間の不一致（[0, 1]）] [head_conflict: collapse と badness の矛盾]
//              [critical_state: 王手や詰み近傍の局面か]
// }
struct UncertaintyExtras {
    double evaluator_disagreement = 0.0;
    bool head_conflict = false;
    bool critical_state = false;
};

// {
//   責務: [TimeContext: 対局時計から追加 budget を決める入力。Full Engine の time-control からの接続点],
//   フィールド: [remaining_ms: 持ち時間の残り（ミリ秒）] [byoyomi_ms: 秒読みの時間（ミリ秒）] [candidate_count: 候補手の件数]
// }
struct TimeContext {
    std::uint64_t remaining_ms = 0;
    std::uint64_t byoyomi_ms = 0;
    std::size_t candidate_count = 0;
};

// {
//   責務: [EscalationConfig: 追加探索の閾値・時間換算・コストを保持する。数値はリーグ結果で自動調整される入口],
//   処理: [1: 各既定値は仮の値（#300）で、実測後に調整する] [2: 値はすべて有限かつ範囲内であることを検査する],
//   フィールド: [safety: 安全手選択の閾値（unsafe_threshold）。min_confidence は confidence_threshold で上書きする]
//              [confidence_threshold: これ未満の confidence は信頼しない（既定 0.5 は #300 の仮の値）]
//              [near_margin: threshold_margin がこれ未満なら迷いとみなす（既定 0.05 は #300 の仮の値）]
//              [close_gap: top_gap がこれ未満なら迷いとみなす（既定 0.05 は #300 の仮の値）]
//              [disagreement_threshold: evaluator_disagreement がこれ以上なら迷いとみなす（既定 0.3 は #300 の仮の値）]
//              [allow_l3: L3 を使うか（既定 false は #300 の仮の値。複数評価器が無い環境では使わない）]
//              [ms_per_unit: 追加 budget 1 単位に換算する時間（ミリ秒。既定 100 は #300 の仮の値）]
//              [max_units: 1手で使う budget 単位の上限（既定 200 は #300 の仮の値）]
//              [units_per_candidate: 候補1件あたりに許す単位（既定 4 は #300 の仮の値）]
//              [critical_bonus_units: 王手や詰み近傍で加える単位（既定 20 は #300 の仮の値）]
//              [min_time_ms: 残り時間がこれ未満なら追加探索をしない（既定 1000 は #300 の仮の値）]
//              [l1_cost・l2_cost・l3_cost: 各レベルの単位コスト（既定 10・40・80 は #300 の仮の値）]
// }
struct EscalationConfig {
    SafetySelectionConfig safety{};
    double confidence_threshold = 0.5;
    double near_margin = 0.05;
    double close_gap = 0.05;
    double disagreement_threshold = 0.3;
    bool allow_l3 = false;
    std::uint64_t ms_per_unit = 100;
    std::uint64_t max_units = 200;
    std::uint64_t units_per_candidate = 4;
    std::uint64_t critical_bonus_units = 20;
    std::uint64_t min_time_ms = 1000;
    std::uint64_t l1_cost = 10;
    std::uint64_t l2_cost = 40;
    std::uint64_t l3_cost = 80;
};

// {
//   責務: [EscalationBudget: 1手で使ってよい追加探索の単位数と、到達できる最大レベル],
//   フィールド: [units: 使ってよい単位数] [max_level: budget で許される最大レベル]
// }
struct EscalationBudget {
    std::uint64_t units = 0;
    EscalationLevel max_level = EscalationLevel::L0;
};

// {
//   責務: [EscalationTelemetry: 1手の判断の記録。同じ入力と seed なら同じ値になる],
//   フィールド: [seed: 深い探索へ渡した seed] [required_level: 不確実性から要求されたレベル]
//              [reached_level: 実際に到達したレベル] [budget_units: 与えられた単位数] [spent_units: 使った単位数]
//              [reasons: 最初の評価で立った理由] [signal: 最初の評価の不確実性] [kind: 最終判断の種類]
// }
struct EscalationTelemetry {
    std::uint64_t seed = 0;
    EscalationLevel required_level = EscalationLevel::L0;
    EscalationLevel reached_level = EscalationLevel::L0;
    std::uint64_t budget_units = 0;
    std::uint64_t spent_units = 0;
    std::vector<EscalationReason> reasons{};
    UncertaintySignal signal{};
    DecisionKind kind = DecisionKind::NoLegalMove;
};

// {
//   責務: [EscalationDecision: 追加探索を経た最終の手と、その記録],
//   フィールド: [move: 選んだ手（合法手が無ければ nullopt）] [telemetry: 判断の記録]
// }
struct EscalationDecision {
    std::optional<Move> move{};
    EscalationTelemetry telemetry{};
};

// {
//   責務: [EscalationExecutor: レベルごとの深い評価を行う交換可能なI/F（L1 の浅い応手探索、L2 の CVaR 探索などの接続点）],
//   処理: [1: 同じ局面・候補・seed なら同じ評価を返す] [2: 候補の順序を保って評価を返す],
//   補足: [実装は Full Engine（#200）で接続する。未接続の場合は呼び出し側が nullptr を渡す]
// }
class EscalationExecutor {
  public:
    // {
    //   責務: [~EscalationExecutor: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~EscalationExecutor() = default;

    // {
    //   責務: [deepen: 指定レベルで合法手ごとの悪手評価を深く求める],
    //   処理: [1: 局面を変更せず候補を評価する] [2: 入力と同じ順序で1件ずつ返す],
    //   引数: [level: 深さのレベル（L1 以上）] [position: 評価の基準局面] [legal_moves: 評価対象の合法手] [seed: 決定的な乱数の種],
    //   戻り値: [evaluation: 深い評価],
    //   副作用: [なし],
    //   エラー: [派生クラスが定義する]
    // }
    [[nodiscard]] virtual BadMoveEvaluation deepen(EscalationLevel level, const Position& position,
                                                   std::span<const Move> legal_moves, std::uint64_t seed) const = 0;
};

// {
//   責務: [level_name: 追加探索レベルの表示名を返す（ログ用）],
//   処理: [1: L0 から L3 の名前を返す],
//   引数: [level: 表示するレベル],
//   戻り値: [name: 表示名],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view level_name(EscalationLevel level) noexcept;

// {
//   責務: [reason_name: 理由の表示名を返す（ログ用）],
//   処理: [1: 各理由の名前を返す],
//   引数: [reason: 表示する理由],
//   戻り値: [name: 表示名],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view reason_name(EscalationReason reason) noexcept;

// {
//   責務: [validate_config: 閾値と換算値が有限かつ範囲内か検査する],
//   処理: [1: 確率系の閾値を [0, 1] で検査する] [2: 換算値の 0 と、コストの逆転（l1 > l2 など）を拒否する],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な値なら std::invalid_argument]
// }
void validate_config(const EscalationConfig& config);

// {
//   責務: [make_signal: 合法手ごとの悪手評価と追加の値から不確実性の入力を作る],
//   処理: [1: 設定と評価の値域を検査する] [2: badness の最小と上位2候補の差を求める] [3: 全候補が安全閾値以上かを求める]
//         [4: 追加の値を写す],
//   引数: [evaluation: 悪手評価の列] [config: 閾値の設定] [extras: 追加の不確実性],
//   戻り値: [signal: 不確実性の入力。候補が空なら candidate_count のみ 0 の既定値],
//   副作用: [なし],
//   エラー: [設定・追加の値が不正なら std::invalid_argument]
// }
[[nodiscard]] UncertaintySignal make_signal(const BadMoveEvaluation& evaluation, const EscalationConfig& config,
                                            const UncertaintyExtras& extras);

// {
//   責務: [detect_reasons: 不確実性の入力から、追加探索へ回す理由を列挙する],
//   処理: [1: 信頼度が閾値未満なら LowConfidence] [2: 閾値近傍なら NearThreshold] [3: 上位差が小さければ CloseTop]
//         [4: 評価器の不一致が閾値以上なら EvaluatorDisagreement] [5: 矛盾なら HeadConflict] [6: 全危険なら AllUnsafe]
//         [7: critical_state なら CriticalState],
//   引数: [signal: 不確実性の入力] [config: 閾値の設定],
//   戻り値: [reasons: 立った理由の列（候補が無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<EscalationReason> detect_reasons(const UncertaintySignal& signal,
                                                           const EscalationConfig& config);

// {
//   責務: [required_level: 理由から要求される追加探索レベルを決める],
//   処理: [1: 理由が無ければ L0] [2: AllUnsafe か HeadConflict か理由が2つ以上なら L2] [3: それ以外は L1]
//         [4: EvaluatorDisagreement があり allow_l3 なら L3。allow_l3 が偽なら L2 までに抑える],
//   引数: [reasons: 立った理由] [config: 設定],
//   戻り値: [level: 要求されるレベル],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] EscalationLevel required_level(const std::vector<EscalationReason>& reasons,
                                             const EscalationConfig& config) noexcept;

// {
//   責務: [unit_cost: レベルの単位コストを返す],
//   処理: [1: L1・L2・L3 の設定コストを返す] [2: L0 は 0],
//   引数: [level: レベル] [config: 設定],
//   戻り値: [cost: 単位数],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::uint64_t unit_cost(EscalationLevel level, const EscalationConfig& config) noexcept;

// {
//   責務: [make_budget: 対局時計・候補数・critical から1手の追加 budget を決める（決定的。時計を読まない）],
//   処理: [1: 残り時間と秒読みの合計が min_time_ms 未満なら 0] [2: 合計を ms_per_unit で単位に換算する]
//         [3: critical なら critical_bonus_units を加える] [4: 候補1件あたりの上限と max_units で頭打ちにする]
//         [5: 単位数から最大レベルを決める（コストを満たす最も重いレベル）],
//   引数: [time] [extras: critical を使う] [config: 設定],
//   戻り値: [budget: 単位数と最大レベル],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] EscalationBudget make_budget(const TimeContext& time, const UncertaintyExtras& extras,
                                           const EscalationConfig& config) noexcept;

// {
//   責務: [decide_with_escalation: 評価器で評価し、不確実なら budget 内で追加探索し、最終の手を決める],
//   処理: [1: 合法手が無ければ NoLegalMove] [2: L0 の評価と不確実性を求める] [3: 要求レベルと budget の小さい方まで順に深める]
//         [4: 深めた後は信頼度が閾値以上の候補だけで安全手を選ぶ] [5: 安全手が無ければ信頼度を問わず最小 badness の手を返す（安全扱いしない）]
//         [6: 全候補が危険なら least-bad を返す] [7: 時計・乱数を使わず、同じ入力と seed なら同じ結果],
//   引数: [position: 局面（変更しない）] [legal_moves: 合法手] [evaluator: L0 の評価器] [executor: 深い評価器（nullptr なら深めない）]
//         [config: 設定] [time: 対局時計の入力] [extras: 追加の不確実性] [seed: 決定的な乱数の種],
//   戻り値: [decision: 選んだ手と記録],
//   副作用: [なし],
//   エラー: [設定・評価が契約違反なら std::invalid_argument。executor の例外はそのまま送出する]
// }
[[nodiscard]] EscalationDecision decide_with_escalation(const Position& position, std::span<const Move> legal_moves,
                                                        const BadMoveEvaluator& evaluator,
                                                        const EscalationExecutor* executor,
                                                        const EscalationConfig& config, const TimeContext& time,
                                                        const UncertaintyExtras& extras, std::uint64_t seed);

} // namespace kadoka::escalation
