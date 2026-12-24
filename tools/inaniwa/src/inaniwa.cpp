#include "kadoka/inaniwa/inaniwa.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace kadoka::inaniwa {

namespace {

/*
{
  "責務": { "require_unit": "値が有限かつ 0〜1 の範囲かを確認する" },
  "処理": ["1: 有限性を確認する", "2: 0〜1 の範囲を確認する"],
  "引数": { "value": "検査する値", "name": "エラー文に出す名前" },
  "エラー": ["範囲外または非有限は invalid_argument"]
}
*/
void require_unit(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は 0〜1 の有限値であること");
}

/*
{
  "責務": { "require_nonnegative": "値が有限かつ 0 以上かを確認する" },
  "処理": ["1: 有限性を確認する", "2: 0 以上かを確認する"],
  "引数": { "value": "検査する値", "name": "エラー文に出す名前" },
  "エラー": ["負または非有限は invalid_argument"]
}
*/
void require_nonnegative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限値であること");
}

/*
{
  "責務": { "require_nonnegative_count": "個数が 0 以上かを確認する" },
  "処理": ["1: 0 以上かを確認する"],
  "引数": { "count": "検査する個数", "name": "エラー文に出す名前" },
  "エラー": ["負の個数は invalid_argument"]
}
*/
void require_nonnegative_count(const int count, const char* name) {
    if (count < 0)
        throw std::invalid_argument(std::string(name) + " は 0 以上であること");
}

/*
{
  "責務": { "clamp_unit": "実数を 0〜1 に丸める（検査済みの値の境界用）" },
  "処理": ["1: 0 未満なら 0 にする", "2: 1 を超えるなら 1 にする"],
  "引数": { "value": "丸める値" },
  "戻り値": { "double": "0〜1 の値" }
}
*/
double clamp_unit(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

/*
{
  "責務": { "crop_state_name": "作物状態の名前（Issue #347 の表記）を返す" },
  "処理": ["1: 状態に対応する名前を返す"],
  "引数": { "state": "作物状態" },
  "戻り値": { "string_view": "状態の名前" }
}
*/
std::string_view crop_state_name(const CropState state) {
    switch (state) {
    case CropState::FallowField:
        return "FALLOW_FIELD";
    case CropState::FlatField:
        return "FLAT_FIELD";
    case CropState::Waiting:
        return "WAITING";
    case CropState::DrySeason:
        return "DRY_SEASON";
    case CropState::CrackAppears:
        return "CRACK_APPEARS";
    case CropState::BadHarvest:
        return "BAD_HARVEST";
    case CropState::Storm:
        return "STORM";
    case CropState::Counterharvest:
        return "COUNTERHARVEST";
    case CropState::EscapeField:
        return "ESCAPE_FIELD";
    case CropState::Descendant:
        return "DESCENDANT";
    case CropState::Outside:
        return "OUTSIDE";
    }
    throw std::invalid_argument("未知の作物状態");
}

/*
{
  "責務": { "is_inside_inaniwa": "作物状態が稲庭領域の内側かを判定する" },
  "処理": ["1: ESCAPE_FIELD・DESCENDANT・OUTSIDE は外側とする", "2: それ以外は内側とする"],
  "引数": { "state": "作物状態" },
  "戻り値": { "bool": "内側なら true" },
  "エラー": ["未知の状態は invalid_argument"]
}
*/
bool is_inside_inaniwa(const CropState state) {
    switch (state) {
    case CropState::FallowField:
    case CropState::FlatField:
    case CropState::Waiting:
    case CropState::DrySeason:
    case CropState::CrackAppears:
    case CropState::BadHarvest:
    case CropState::Storm:
    case CropState::Counterharvest:
        return true;
    case CropState::EscapeField:
    case CropState::Descendant:
    case CropState::Outside:
        return false;
    }
    throw std::invalid_argument("未知の作物状態");
}

/*
{
  "責務": { "historical_bucket_name": "歴史 bucket の名前（Issue #347 の表記）を返す" },
  "処理": ["1: bucket に対応する名前を返す"],
  "引数": { "bucket": "歴史 bucket" },
  "戻り値": { "string_view": "bucket の名前" },
  "エラー": ["未知の bucket は invalid_argument"]
}
*/
std::string_view historical_bucket_name(const HistoricalBucket bucket) {
    switch (bucket) {
    case HistoricalBucket::Original:
        return "ORIGINAL";
    case HistoricalBucket::MaruyamaSpecial:
        return "MARUYAMA_SPECIAL";
    case HistoricalBucket::InaniwaShogi:
        return "INANIWA_SHOGI";
    case HistoricalBucket::WaitingPatterns:
        return "WAITING_PATTERNS";
    case HistoricalBucket::HistoricalCounters:
        return "HISTORICAL_COUNTERS";
    case HistoricalBucket::ModernCounters:
        return "MODERN_COUNTERS";
    case HistoricalBucket::RepairedBranches:
        return "REPAIRED_BRANCHES";
    case HistoricalBucket::Counterattack:
        return "COUNTERATTACK";
    case HistoricalBucket::Exit:
        return "EXIT";
    case HistoricalBucket::LongGame:
        return "LONG_GAME";
    case HistoricalBucket::Clockless:
        return "CLOCKLESS";
    case HistoricalBucket::Descendant:
        return "DESCENDANT";
    }
    throw std::invalid_argument("未知の歴史 bucket");
}

/*
{
  "責務": { "failure_kind_name": "修復ループの失敗の種類の名前（Issue #347 の表記）を返す" },
  "処理": ["1: 失敗の種類に対応する名前を返す"],
  "引数": { "kind": "失敗の種類" },
  "戻り値": { "string_view": "失敗の種類の名前" },
  "エラー": ["未知の失敗の種類は invalid_argument"]
}
*/
std::string_view failure_kind_name(const FailureKind kind) {
    switch (kind) {
    case FailureKind::StructuralHole:
        return "STRUCTURAL_HOLE";
    case FailureKind::WaitingReserveExhaustion:
        return "WAITING_RESERVE_EXHAUSTION";
    case FailureKind::UnavoidableBreak:
        return "UNAVOIDABLE_BREAK";
    case FailureKind::KingTrap:
        return "KING_TRAP";
    case FailureKind::MaterialConcession:
        return "MATERIAL_CONCESSION";
    case FailureKind::RepetitionLossOrDraw:
        return "REPETITION_LOSS_OR_DRAW";
    case FailureKind::ClockFailure:
        return "CLOCK_FAILURE";
    case FailureKind::LateCounterattack:
        return "LATE_COUNTERATTACK";
    case FailureKind::NoEscapeRoute:
        return "NO_ESCAPE_ROUTE";
    }
    throw std::invalid_argument("未知の失敗の種類");
}

/*
{
  "責務": { "classify_failures": "修復ループの兆候を失敗の種類へ1対1で対応づける。優先順位は付けない" },
  "処理": [
    "1: 兆候のフィールドを、対応する失敗の種類の順に確認する",
    "2: 真の兆候だけを一覧へ追加する"
  ],
  "引数": { "signals": "観測された失敗の兆候" },
  "戻り値": { "vector<FailureKind>": "観測された失敗の種類（種類の順）。兆候が無ければ空" }
}
*/
std::vector<FailureKind> classify_failures(const FailureSignals& signals) {
    std::vector<FailureKind> kinds;
    if (signals.structural_hole)
        kinds.push_back(FailureKind::StructuralHole);
    if (signals.waiting_reserve_exhausted)
        kinds.push_back(FailureKind::WaitingReserveExhaustion);
    if (signals.unavoidable_break)
        kinds.push_back(FailureKind::UnavoidableBreak);
    if (signals.king_trap)
        kinds.push_back(FailureKind::KingTrap);
    if (signals.material_concession)
        kinds.push_back(FailureKind::MaterialConcession);
    if (signals.repetition_loss_or_draw)
        kinds.push_back(FailureKind::RepetitionLossOrDraw);
    if (signals.clock_failure)
        kinds.push_back(FailureKind::ClockFailure);
    if (signals.late_counterattack)
        kinds.push_back(FailureKind::LateCounterattack);
    if (signals.no_escape_route)
        kinds.push_back(FailureKind::NoEscapeRoute);
    return kinds;
}

/*
{
  "責務": { "exploiter_attack_name": "exploiter の攻め方の名前（Issue #347 の表記）を返す" },
  "処理": ["1: 攻め方に対応する名前を返す"],
  "引数": { "attack": "exploiter の攻め方" },
  "戻り値": { "string_view": "攻め方の名前" },
  "エラー": ["未知の攻め方は invalid_argument"]
}
*/
std::string_view exploiter_attack_name(const ExploiterAttack attack) {
    switch (attack) {
    case ExploiterAttack::CentralBuildup:
        return "CENTRAL_BUILDUP";
    case ExploiterAttack::PawnSacrifice:
        return "PAWN_SACRIFICE";
    case ExploiterAttack::KnightConcentration:
        return "KNIGHT_CONCENTRATION";
    case ExploiterAttack::LongRangePenetration:
        return "LONG_RANGE_PENETRATION";
    case ExploiterAttack::EdgeKingHeadBreak:
        return "EDGE_KING_HEAD_BREAK";
    case ExploiterAttack::WaitingMoveSuperiority:
        return "WAITING_MOVE_SUPERIORITY";
    case ExploiterAttack::ZugzwangPressure:
        return "ZUGZWANG_PRESSURE";
    case ExploiterAttack::RepetitionControl:
        return "REPETITION_CONTROL";
    case ExploiterAttack::SlowImprovement:
        return "SLOW_IMPROVEMENT";
    case ExploiterAttack::ClocklessBreak:
        return "CLOCKLESS_BREAK";
    case ExploiterAttack::ForcedStructuralConcession:
        return "FORCED_STRUCTURAL_CONCESSION";
    }
    throw std::invalid_argument("未知の exploiter の攻め方");
}

/*
{
  "責務": { "pure_reference_name": "Pure / Reference の参照実装の名前（Issue #347 の表記）を返す" },
  "処理": ["1: 参照実装に対応する名前を返す"],
  "引数": { "reference": "参照実装の名前" },
  "戻り値": { "string_view": "参照実装の名前" },
  "エラー": ["未知の参照実装は invalid_argument"]
}
*/
std::string_view pure_reference_name(const PureReference reference) {
    switch (reference) {
    case PureReference::InaniwaHistoricalV1:
        return "pure_inaniwa_historical_v1";
    case PureReference::WaitingMoveEconomyV1:
        return "pure_waiting_move_economy_v1";
    case PureReference::BreakResponsibilityV1:
        return "pure_break_responsibility_v1";
    case PureReference::LowStructureDefenseV1:
        return "pure_low_structure_defense_v1";
    case PureReference::ForcedCommitmentV1:
        return "pure_forced_commitment_v1";
    }
    throw std::invalid_argument("未知の参照実装");
}

/*
{
  "責務": { "validate_preference": "稲庭領域の適合度の重みと閾値が有効かを検査する" },
  "処理": [
    "1: 各重みが 0 以上の有限値かを確認する",
    "2: 重みの合計が 0 より大きいかを確認する",
    "3: 閾値が 0〜1 かを確認する"
  ],
  "引数": { "preference": "検査する設定" },
  "エラー": ["無効な重み・閾値は invalid_argument"]
}
*/
void validate_preference(const InaniwaPreference& preference) {
    double total = 0.0;
    for (const double weight : preference.feature_weights) {
        require_nonnegative(weight, "feature_weights");
        total += weight;
    }
    if (total <= 0.0)
        throw std::invalid_argument("feature_weights の合計は 0 より大きいこと");
    require_unit(preference.territory_threshold, "territory_threshold");
}

/*
{
  "責務": { "inaniwa_affinity": "稲庭領域の適合度（InaniwaAffinity）を、重み付き平均として 0〜1 で返す" },
  "処理": [
    "1: 設定を検査する",
    "2: 各特徴量が 0〜1 かを確認する",
    "3: 重みの合計で割った重み付き和を返す"
  ],
  "引数": { "features": "稲庭領域の特徴量", "preference": "重みと閾値" },
  "戻り値": { "double": "InaniwaAffinity（0〜1）" },
  "エラー": ["無効な特徴量・設定は invalid_argument"]
}
*/
double inaniwa_affinity(const InaniwaFeatures& features, const InaniwaPreference& preference) {
    validate_preference(preference);
    const std::array<double, 8> values{
        features.pawn_line_preservation,    features.low_rank_compactness, features.own_camp_hole_freedom,
        features.waiting_availability,      features.reversibility,        features.opponent_break_scarcity,
        features.opponent_forcing_scarcity, features.king_safety,
    };
    double weighted = 0.0;
    double total = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        require_unit(values[i], "InaniwaFeatures");
        weighted += preference.feature_weights[i] * values[i];
        total += preference.feature_weights[i];
    }
    return clamp_unit(weighted / total);
}

/*
{
  "責務": { "in_inaniwa_territory": "適合度が稲庭領域の閾値以上かを判定する" },
  "処理": ["1: 設定を検査する", "2: 適合度が閾値以上かを返す"],
  "引数": { "affinity": "適合度（0〜1）", "preference": "閾値を含む設定" },
  "戻り値": { "bool": "領域に入っていれば true" },
  "エラー": ["無効な適合度・設定は invalid_argument"]
}
*/
bool in_inaniwa_territory(const double affinity, const InaniwaPreference& preference) {
    validate_preference(preference);
    require_unit(affinity, "affinity");
    return affinity >= preference.territory_threshold;
}

/*
{
  "責務": { "waiting_reserve": "安全な待機手の余力（WaitingReserve）を、3種類の合計として返す" },
  "処理": [
    "1: 各個数が 0 以上かを確認する",
    "2: 安全な可逆手・往復・手番を失わない再配置を合計する"
  ],
  "引数": { "moves": "待機手の個数" },
  "戻り値": { "int": "WaitingReserve" },
  "エラー": ["負の個数は invalid_argument"]
}
*/
int waiting_reserve(const WaitingMoves& moves) {
    require_nonnegative_count(moves.safe_reversible, "safe_reversible");
    require_nonnegative_count(moves.safe_shuffles, "safe_shuffles");
    require_nonnegative_count(moves.tempo_neutral, "tempo_neutral");
    return moves.safe_reversible + moves.safe_shuffles + moves.tempo_neutral;
}

/*
{
  "責務": { "classify_waiting_cycle": "待機の循環を、構造変化の有無と反復回数で分類する。単純な無限往復を禁止する" },
  "処理": [
    "1: 反復回数が 1 以上か、閾値が 2 以上かを確認する",
    "2: 構造が変わっていれば生産的とする",
    "3: 構造が変わらず閾値以上の反復なら禁止とする",
    "4: それ以外は中立とする"
  ],
  "引数": { "record": "循環の記録", "policy": "反復の方針" },
  "戻り値": { "CycleVerdict": "生産的・中立・禁止のいずれか" },
  "エラー": ["反復回数が 1 未満、または閾値が 2 未満は invalid_argument"]
}
*/
CycleVerdict classify_waiting_cycle(const WaitingCycleRecord& record, const RepetitionPolicy& policy) {
    if (record.repeated_position_count < 1)
        throw std::invalid_argument("repeated_position_count は 1 以上であること");
    if (policy.farming_repeat_threshold < 2)
        throw std::invalid_argument("farming_repeat_threshold は 2 以上であること");
    require_unit(policy.draw_value, "draw_value");
    if (record.structure_changed)
        return CycleVerdict::Productive;
    if (record.repeated_position_count >= policy.farming_repeat_threshold)
        return CycleVerdict::Forbidden;
    return CycleVerdict::Neutral;
}

/*
{
  "責務": { "break_responsibility": "どちらが局面を動かさなければならないかを -1〜1 で推定する（BreakResponsibility）" },
  "処理": [
    "1: 入力が 0 以上かを確認する",
    "2: 自分の余力は有用な待機から陣形の劣化を引いて 0 以上に丸める",
    "3: 相手の余力は待機・改善・攻めの準備の和とする",
    "4: 両方が 0 なら 0 を返す",
    "5: (相手の余力 - 自分の余力) / 合計 を返す"
  ],
  "引数": { "inputs": "打開責任の入力" },
  "戻り値": { "double": "正なら自分が動かす責任が大きい。負なら相手が動かす責任が大きい" },
  "エラー": ["負の入力は invalid_argument"]
}
*/
double break_responsibility(const BreakInputs& inputs) {
    require_nonnegative_count(inputs.self_useful_waiting, "self_useful_waiting");
    require_nonnegative_count(inputs.self_structure_decay, "self_structure_decay");
    require_nonnegative_count(inputs.opponent_useful_waiting, "opponent_useful_waiting");
    require_nonnegative_count(inputs.opponent_safe_improvements, "opponent_safe_improvements");
    require_nonnegative_count(inputs.opponent_attack_preparation, "opponent_attack_preparation");
    const double self_spare = std::max(0, inputs.self_useful_waiting - inputs.self_structure_decay);
    const double opponent_spare = static_cast<double>(inputs.opponent_useful_waiting) +
                                  static_cast<double>(inputs.opponent_safe_improvements) +
                                  static_cast<double>(inputs.opponent_attack_preparation);
    const double total = self_spare + opponent_spare;
    if (total <= 0.0)
        return 0.0;
    return (opponent_spare - self_spare) / total;
}

/*
{
  "責務": { "forced_commitment": "相手が何かをせざるを得なかった量（ForcedCommitment）を、各項の和として返す" },
  "処理": [
    "1: 各項が 0 以上の有限値かを確認する",
    "2: 不可逆な歩の前進・犠牲・陣形の弱化・玉の露出・過伸びを加算する"
  ],
  "引数": { "features": "譲歩の入力" },
  "戻り値": { "double": "ForcedCommitment（0 以上）" },
  "エラー": ["負または非有限の項は invalid_argument"]
}
*/
double forced_commitment(const CommitmentFeatures& features) {
    require_nonnegative(features.irreversible_pawn_pushes, "irreversible_pawn_pushes");
    require_nonnegative(features.sacrifices, "sacrifices");
    require_nonnegative(features.structure_weakening, "structure_weakening");
    require_nonnegative(features.king_exposure, "king_exposure");
    require_nonnegative(features.overextension, "overextension");
    return features.irreversible_pawn_pushes + features.sacrifices + features.structure_weakening +
           features.king_exposure + features.overextension;
}

/*
{
  "責務": { "counterattack_trigger": "相手が崩れた後に反撃へ転じるかを判定する（CounterattackTrigger）" },
  "処理": [
    "1: 設定と各特徴量が有効かを確認する",
    "2: 相手の過伸び・玉の露出・疲弊・戦術的利得の和に重みを掛ける",
    "3: 同一性の離脱費用を減点する",
    "4: スコアが閾値以上なら発火とする"
  ],
  "引数": { "features": "反撃の入力", "preference": "重みと閾値" },
  "戻り値": { "CounterattackDecision": "スコアと発火の有無" },
  "エラー": ["無効な特徴量・設定は invalid_argument"]
}
*/
CounterattackDecision counterattack_trigger(const CounterattackFeatures& features,
                                            const CounterattackPreference& preference) {
    require_nonnegative(preference.weight, "weight");
    require_nonnegative(preference.exit_cost_weight, "exit_cost_weight");
    if (!std::isfinite(preference.trigger_threshold))
        throw std::invalid_argument("trigger_threshold は有限値であること");
    require_unit(features.opponent_overextension, "opponent_overextension");
    require_unit(features.exposed_king, "exposed_king");
    require_unit(features.exhausted_attackers, "exhausted_attackers");
    require_unit(features.tactical_gain, "tactical_gain");
    require_unit(features.identity_exit_cost, "identity_exit_cost");
    const double positive =
        features.opponent_overextension + features.exposed_king + features.exhausted_attackers + features.tactical_gain;
    const double score = preference.weight * positive - preference.exit_cost_weight * features.identity_exit_cost;
    return CounterattackDecision{score, score >= preference.trigger_threshold};
}

/*
{
  "責務": { "decide_exit": "稲庭形に留まるか離れるかを、hard floor を優先して判定する（StayValue と ExitValue）" },
  "処理": [
    "1: 設定と入力が有効かを確認する",
    "2: 同一性の度合いが床を下回ったかを記録する",
    "3: Pwin または戦術的安全が床を下回れば、安全のため離脱する",
    "4: 離脱の価値が留まる価値を余裕以上に上回れば、価値のため離脱する",
    "5: それ以外は留まる"
  ],
  "引数": { "values": "判断の入力", "preference": "床と余裕" },
  "戻り値": { "ExitResult": "判断と同一性の記録" },
  "エラー": ["無効な値・床・余裕は invalid_argument"]
}
*/
ExitResult decide_exit(const ExitValues& values, const ExitPreference& preference) {
    if (!std::isfinite(values.stay_value) || !std::isfinite(values.exit_value))
        throw std::invalid_argument("stay_value と exit_value は有限値であること");
    require_unit(values.pwin, "pwin");
    require_unit(values.tactical_safety, "tactical_safety");
    require_unit(values.identity_score, "identity_score");
    require_unit(preference.pwin_floor, "pwin_floor");
    require_unit(preference.tactical_safety_floor, "tactical_safety_floor");
    require_unit(preference.identity_floor, "identity_floor");
    require_nonnegative(preference.exit_margin, "exit_margin");

    ExitResult result;
    result.identity_below_floor = values.identity_score < preference.identity_floor;
    if (values.pwin < preference.pwin_floor || values.tactical_safety < preference.tactical_safety_floor) {
        result.decision = ExitDecision::ExitForSafety;
    } else if (values.exit_value - values.stay_value >= preference.exit_margin) {
        result.decision = ExitDecision::ExitForValue;
    } else {
        result.decision = ExitDecision::Stay;
    }
    return result;
}

/*
{
  "責務": { "loss_to_draw_conversion": "負けの局面から引き分けに持ち込めた割合（LossToDrawConversion）を返す" },
  "処理": [
    "1: 負けの数と引き分けの数が有効かを確認する",
    "2: 負けが 0 なら空を返す",
    "3: 引き分けの数を負けの数で割る"
  ],
  "引数": { "counts": "負けの入力" },
  "戻り値": { "optional<double>": "0〜1 の割合。負けが無い場合は空" },
  "エラー": ["負の数、または引き分けが負けを超える場合は invalid_argument"]
}
*/
std::optional<double> loss_to_draw_conversion(const LossConversionCounts& counts) {
    require_nonnegative_count(counts.losses, "losses");
    require_nonnegative_count(counts.converted_to_draws, "converted_to_draws");
    if (counts.converted_to_draws > counts.losses)
        throw std::invalid_argument("converted_to_draws は losses 以下であること");
    if (counts.losses == 0)
        return std::nullopt;
    return static_cast<double>(counts.converted_to_draws) / static_cast<double>(counts.losses);
}

/*
{
  "責務": { "outcome_score": "対局の結果を価値（0〜1）に変換する。引き分けは勝ちと同じに扱わない（draw != win）" },
  "処理": [
    "1: draw_value が 0〜1 かを確認する",
    "2: 勝ちは 1、負けは 0、引き分けは draw_value とする"
  ],
  "引数": { "outcome": "対局の結果", "policy": "引き分けの価値を含む方針" },
  "戻り値": { "double": "結果の価値（0〜1）" },
  "エラー": ["draw_value が範囲外、または未知の結果は invalid_argument"]
}
*/
double outcome_score(const GameOutcome outcome, const RepetitionPolicy& policy) {
    require_unit(policy.draw_value, "draw_value");
    switch (outcome) {
    case GameOutcome::Win:
        return 1.0;
    case GameOutcome::Draw:
        return policy.draw_value;
    case GameOutcome::Loss:
        return 0.0;
    }
    throw std::invalid_argument("未知の対局結果");
}

/*
{
  "責務": { "record_game": "時間制御の種類ごとに1局の結果を集計へ加える。時計による勝ちは勝ちの一部として数える" },
  "処理": [
    "1: 時計による勝ちが勝ち以外なら失敗させる",
    "2: 時間制御に対応する集計の対局数を 1 増やす",
    "3: 勝ちなら勝ち数を、時計による勝ちなら時計による勝ち数を増やす"
  ],
  "引数": {
    "matrix": "集計の行列（更新される）",
    "control": "時間制御",
    "outcome": "対局の結果",
    "won_by_clock": "時計（時間切れ）による勝ちなら true"
  },
  "副作用": ["matrix の対応する集計を更新する"],
  "エラー": ["未知の時間制御や結果、勝ち以外の時計勝ちは invalid_argument"]
}
*/
void record_game(TimeControlMatrix& matrix, const TimeControl control, const GameOutcome outcome,
                 const bool won_by_clock) {
    const auto index = static_cast<std::size_t>(control);
    if (index >= kTimeControlCount)
        throw std::invalid_argument("未知の時間制御");
    if (won_by_clock && outcome != GameOutcome::Win)
        throw std::invalid_argument("時計による勝ちは勝ちの結果のみであること");
    TimeControlTally& tally = matrix.tallies[index];
    tally.games += 1;
    if (outcome == GameOutcome::Win) {
        tally.wins += 1;
        if (won_by_clock)
            tally.clock_wins += 1;
    }
}

/*
{
  "責務": { "win_rate": "時間制御ごとの勝率を返す。Rating は扱わない" },
  "処理": ["1: 対局数が 0 なら空を返す", "2: 勝ち数を対局数で割る"],
  "引数": { "matrix": "集計の行列", "control": "時間制御" },
  "戻り値": { "optional<double>": "勝率。対局が無い場合は空" },
  "エラー": ["未知の時間制御は invalid_argument"]
}
*/
std::optional<double> win_rate(const TimeControlMatrix& matrix, const TimeControl control) {
    const auto index = static_cast<std::size_t>(control);
    if (index >= kTimeControlCount)
        throw std::invalid_argument("未知の時間制御");
    const TimeControlTally& tally = matrix.tallies[index];
    if (tally.games == 0)
        return std::nullopt;
    return static_cast<double>(tally.wins) / static_cast<double>(tally.games);
}

/*
{
  "責務": { "clock_independent_win_rate": "時計によらない勝率（盤上で勝った割合）を返す" },
  "処理": [
    "1: 対局数が 0 なら空を返す",
    "2: (勝ち数 - 時計による勝ち数) を対局数で割る"
  ],
  "引数": { "matrix": "集計の行列", "control": "時間制御" },
  "戻り値": { "optional<double>": "時計によらない勝率。対局が無い場合は空" },
  "エラー": ["未知の時間制御は invalid_argument"]
}
*/
std::optional<double> clock_independent_win_rate(const TimeControlMatrix& matrix, const TimeControl control) {
    const auto index = static_cast<std::size_t>(control);
    if (index >= kTimeControlCount)
        throw std::invalid_argument("未知の時間制御");
    const TimeControlTally& tally = matrix.tallies[index];
    if (tally.games == 0)
        return std::nullopt;
    return static_cast<double>(tally.wins - tally.clock_wins) / static_cast<double>(tally.games);
}

/*
{
  "責務": { "split_by_provenance": "歴史データを由来ごとに混ぜずに分ける" },
  "処理": [
    "1: 各件の識別子・bucket・由来を確認する",
    "2: source-confirmed と reconstructed は出典または根拠が空でないことを確認する",
    "3: 由来ごとの一覧へ振り分ける"
  ],
  "引数": { "entries": "歴史データの一覧" },
  "戻り値": { "ProvenanceSplit": "由来ごとの一覧" },
  "エラー": ["識別子が空、未知の bucket や由来、根拠の無い件は invalid_argument"]
}
*/
ProvenanceSplit split_by_provenance(std::span<const HistoricalEntry> entries) {
    ProvenanceSplit split;
    for (const HistoricalEntry& entry : entries) {
        if (entry.id.empty())
            throw std::invalid_argument("歴史データの id は空でないこと");
        if (static_cast<std::size_t>(entry.bucket) >= kHistoricalBucketCount)
            throw std::invalid_argument("未知の歴史 bucket");
        switch (entry.provenance) {
        case Provenance::SourceConfirmed:
            if (entry.source.empty())
                throw std::invalid_argument("source-confirmed は出典が必要");
            split.source_confirmed.push_back(entry);
            break;
        case Provenance::Reconstructed:
            if (entry.source.empty())
                throw std::invalid_argument("reconstructed は根拠が必要");
            split.reconstructed.push_back(entry);
            break;
        case Provenance::AiGenerated:
            split.ai_generated.push_back(entry);
            break;
        default:
            throw std::invalid_argument("未知の由来");
        }
    }
    return split;
}

/*
{
  "責務": { "validate_exploiter_population": "exploiter population の識別子が空でなく、重複しないことを検査する" },
  "処理": [
    "1: 各 exploiter の識別子が空でないかを確認する",
    "2: 識別子が既出でないかを確認する"
  ],
  "引数": { "population": "検査する exploiter の一覧" },
  "エラー": ["空の識別子または重複は invalid_argument"]
}
*/
void validate_exploiter_population(const std::span<const ExploiterSpec> population) {
    std::unordered_set<std::string> seen;
    for (const ExploiterSpec& spec : population) {
        if (spec.id.empty())
            throw std::invalid_argument("exploiter の識別子は空不可");
        if (!seen.insert(spec.id).second)
            throw std::invalid_argument("exploiter の識別子が重複");
    }
}

/*
{
  "責務": { "add_exploiter": "exploiter を population の末尾に加えた新しい一覧を返す。既存の検査（空不可・重複不可）と攻め方の検査を通す" },
  "処理": [
    "1: 攻め方が既知の種類かを確認する",
    "2: population の写しの末尾に spec を加える",
    "3: 写しを validate_exploiter_population で検査する",
    "4: 検査に通った一覧を返す。元の population は変えない"
  ],
  "引数": {
    "population": "現在の exploiter の一覧",
    "spec": "加える exploiter"
  },
  "戻り値": { "vector<ExploiterSpec>": "加えた後の一覧" },
  "エラー": ["未知の攻め方、空の識別子、重複した識別子は invalid_argument（元の一覧は変わらない）"]
}
*/
std::vector<ExploiterSpec> add_exploiter(const std::span<const ExploiterSpec> population, const ExploiterSpec& spec) {
    static_cast<void>(exploiter_attack_name(spec.attack));
    std::vector<ExploiterSpec> next(population.begin(), population.end());
    next.push_back(spec);
    validate_exploiter_population(next);
    return next;
}

/*
{
  "責務": { "pure_reference_value": "Pure / Reference の参照実装の1項だけを評価し、重みを掛けて返す。他の項は評価しない（1項だけ有効）" },
  "処理": [
    "1: 参照に対応する1項の重みが 0 以上の有限値かを確認する",
    "2: 対応する1項だけを計算する（適合度・待機の余力・打開責任・低い陣形の度合い・譲歩量のいずれか）",
    "3: 重みを掛けた値を返す"
  ],
  "引数": {
    "reference": "参照実装の名前",
    "inputs": "各項の入力（使わない項の入力は無視する）",
    "weights": "参照ごとの重み（既定値は 1.0。#347）"
  },
  "戻り値": { "double": "1項だけの重み付きの評価値" },
  "エラー": ["未知の参照、負または非有限の重み、無効な入力は invalid_argument"]
}
*/
double pure_reference_value(const PureReference reference, const PureReferenceInputs& inputs,
                            const PureReferenceWeights& weights) {
    switch (reference) {
    case PureReference::InaniwaHistoricalV1:
        require_nonnegative(weights.inaniwa_historical, "inaniwa_historical");
        return weights.inaniwa_historical * inaniwa_affinity(inputs.features, inputs.preference);
    case PureReference::WaitingMoveEconomyV1:
        require_nonnegative(weights.waiting_move_economy, "waiting_move_economy");
        return weights.waiting_move_economy * static_cast<double>(waiting_reserve(inputs.waiting));
    case PureReference::BreakResponsibilityV1:
        require_nonnegative(weights.break_responsibility, "break_responsibility");
        return weights.break_responsibility * break_responsibility(inputs.break_inputs);
    case PureReference::LowStructureDefenseV1:
        require_nonnegative(weights.low_structure_defense, "low_structure_defense");
        require_unit(inputs.features.low_rank_compactness, "low_rank_compactness");
        return weights.low_structure_defense * inputs.features.low_rank_compactness;
    case PureReference::ForcedCommitmentV1:
        require_nonnegative(weights.forced_commitment, "forced_commitment");
        return weights.forced_commitment * forced_commitment(inputs.commitment);
    }
    throw std::invalid_argument("未知の参照実装");
}

} // namespace kadoka::inaniwa
