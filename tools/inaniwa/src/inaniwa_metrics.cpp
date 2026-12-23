#include "kadoka/inaniwa/inaniwa_metrics.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace kadoka::inaniwa {

namespace {

/*
{
  "責務": {"require_unit": "値が0以上1以下の有限値であることを確認する"},
  "処理": ["値が非有限でないか確認する", "0以上1以下か確認する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "エラー": {"invalid_argument": "範囲外または非有限"}
}
*/
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は0以上1以下の有限値が必要です");
    }
}

/*
{
  "責務": {"require_non_negative": "値が0以上の有限値であることを確認する"},
  "処理": ["値が非有限でないか確認する", "0以上か確認する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "エラー": {"invalid_argument": "負または非有限"}
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は0以上の有限値が必要です");
    }
}

/*
{
  "責務": {"require_finite": "値が有限であることを確認する"},
  "処理": ["値が非有限でないか確認する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "エラー": {"invalid_argument": "非有限"}
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値が必要です");
    }
}

/*
{
  "責務": {"add_checked": "64ビット符号なし整数の加算がオーバーフローしないことを確認して足す"},
  "処理": ["上限との差を求める", "差より大きければ例外を投げる", "和を返す"],
  "引数": {"sum": "これまでの和", "value": "加える値"},
  "戻り値": {"total": "加算後の和"},
  "エラー": {"invalid_argument": "加算結果が64ビットを超える"}
}
*/
std::uint64_t add_checked(std::uint64_t sum, std::uint64_t value) {
    if (value > std::numeric_limits<std::uint64_t>::max() - sum) {
        throw std::invalid_argument("待機手の合計が64ビットを超えました");
    }
    return sum + value;
}

} /* namespace */

/*
{
  "責務": {"inaniwa_affinity": "特徴量と重みから稲庭らしさ（Inaniwa Territory）を0以上1以下で求める"},
  "処理": [
    "各特徴量を0以上1以下か検証する",
    "重みを検証し、合計が正か確認する",
    "大きいほど良い特徴はそのまま、小さいほど良い特徴は1から引いた値を使う",
    "重み付き平均を求める"
  ],
  "引数": {"features": "局面の特徴量（各値は0以上1以下）", "weights": "各特徴の重み（0以上の有限値、合計は正）"},
  "戻り値": {"affinity": "稲庭らしさ（0以上1以下）。高いほど稲庭らしい"},
  "エラー": {"invalid_argument": "特徴量が範囲外または非有限、重みが負・非有限・合計0"}
}
*/
double inaniwa_affinity(const InaniwaFeatures& features, const AffinityWeights& weights) {
    require_unit(features.pawn_line_preservation, "pawn_line_preservation");
    require_unit(features.low_rank_compactness, "low_rank_compactness");
    require_unit(features.waiting_availability, "waiting_availability");
    require_unit(features.opponent_break_availability, "opponent_break_availability");
    require_unit(features.king_exposure, "king_exposure");
    require_unit(features.long_range_penetration_risk, "long_range_penetration_risk");

    require_non_negative(weights.pawn_line, "pawn_line");
    require_non_negative(weights.low_rank, "low_rank");
    require_non_negative(weights.waiting, "waiting");
    require_non_negative(weights.opponent_break, "opponent_break");
    require_non_negative(weights.king_exposure, "king_exposure");
    require_non_negative(weights.long_range_risk, "long_range_risk");

    const double total_weight = weights.pawn_line + weights.low_rank + weights.waiting + weights.opponent_break +
                                weights.king_exposure + weights.long_range_risk;
    if (total_weight <= 0.0) {
        throw std::invalid_argument("重みの合計は正が必要です");
    }

    /* 小さいほど良い特徴は、良さの側へ変換してから平均を取る。 */
    const double weighted = weights.pawn_line * features.pawn_line_preservation +
                            weights.low_rank * features.low_rank_compactness +
                            weights.waiting * features.waiting_availability +
                            weights.opponent_break * (1.0 - features.opponent_break_availability) +
                            weights.king_exposure * (1.0 - features.king_exposure) +
                            weights.long_range_risk * (1.0 - features.long_range_penetration_risk);
    return weighted / total_weight;
}

/*
{
  "責務": {"waiting_reserve": "安全な待機手の数を合計し、待機手の余力（WaitingReserve）を求める"},
  "処理": ["3種類の数を合計する", "合計が64ビットを超えないことを確認する"],
  "引数": {
    "safe_reversible_moves": "安全に元へ戻せる手の数",
    "safe_shuffles": "玉・飛・金の安全な往復の数",
    "tempo_neutral_rearrangements": "手番を損なわない組み替えの数"
  },
  "戻り値": {"reserve": "待機手の余力"},
  "エラー": {"invalid_argument": "合計が64ビットを超える"}
}
*/
std::uint64_t waiting_reserve(std::uint64_t safe_reversible_moves, std::uint64_t safe_shuffles,
                              std::uint64_t tempo_neutral_rearrangements) {
    std::uint64_t reserve = add_checked(0, safe_reversible_moves);
    reserve = add_checked(reserve, safe_shuffles);
    return add_checked(reserve, tempo_neutral_rearrangements);
}

/*
{
  "責務": {"is_repetition_farming": "同じ局面が繰り返し現れたかを調べ、単純な無限往復（repetition farming）と判定できるか返す"},
  "処理": ["repeat_limitが2以上か検証する", "各局面キーの出現回数を数える", "出現回数がrepeat_limit以上の局面が1つでもあればtrueを返す"],
  "引数": {
    "position_keys": "着手ごとの局面キーの列（時系列順。Core側で作った値）",
    "repeat_limit": "往復とみなす出現回数の下限（2以上。既定値は #347 で定める）"
  },
  "戻り値": {"farming": "往復とみなせるならtrue"},
  "副作用": [],
  "エラー": {"invalid_argument": "repeat_limitが2未満"},
  "補足": ["既定の repeat_limit は3（#347 実測前）"]
}
*/
bool is_repetition_farming(std::span<const std::uint64_t> position_keys, std::size_t repeat_limit) {
    if (repeat_limit < 2) {
        throw std::invalid_argument("repeat_limit は2以上が必要です");
    }
    std::unordered_map<std::uint64_t, std::size_t> counts;
    counts.reserve(position_keys.size());
    for (const std::uint64_t key : position_keys) {
        /* 同じ局面の出現回数が下限に届いた時点で往復とみなす。 */
        if (++counts[key] >= repeat_limit) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {"estimate_break_responsibility": "手の数から、どちらが局面を動かさなければならないかを推定する（BreakResponsibility）"},
  "処理": [
    "相手の負担を (1 + 不可逆) / (1 + 不可逆 + 相手の待機と改善) で求める",
    "自分の負担を (1 + 構造劣化 + 相手の攻撃準備) / (1 + 構造劣化 + 相手の攻撃準備 + 自分の待機) で求める",
    "負担の差を score として返す"
  ],
  "引数": {"inputs": "両者の手の数"},
  "戻り値": {"result": "負担と打開責任の推定結果。scoreが正なら相手へ押し付けられている"},
  "副作用": [],
  "エラー": {"なし": "入力は非負整数のみのため失敗しない"},
  "補足": ["式の形は Issue #347 の文言からの推定であり、実測後に見直す"]
}
*/
BreakResponsibilityResult estimate_break_responsibility(const BreakInputs& inputs) {
    /* 相手が待機や改善で逃げられる数が少ないほど、相手が動かす負担は大きい。 */
    const double opponent_options =
        static_cast<double>(inputs.opponent_waiting_moves) + static_cast<double>(inputs.opponent_safe_improvements);
    const double opponent_commit = static_cast<double>(inputs.opponent_irreversible_commitments);
    const double opponent_burden = (1.0 + opponent_commit) / (1.0 + opponent_commit + opponent_options);

    /* 相手の攻撃準備は自分の負担を増やし、自分の待機と構造劣化は負担を減らす側に働く。 */
    const double threat = static_cast<double>(inputs.opponent_attack_preparations);
    const double decay = static_cast<double>(inputs.self_structure_decay);
    const double self_options = static_cast<double>(inputs.self_waiting_moves);
    const double self_burden = (1.0 + decay + threat) / (1.0 + decay + threat + self_options);

    BreakResponsibilityResult result;
    result.opponent_burden = opponent_burden;
    result.self_burden = self_burden;
    result.score = opponent_burden - self_burden;
    return result;
}

/*
{
  "責務": {"forced_commitment": "相手が強制されて悪化した量（ForcedCommitment）を、重み付き和で求める"},
  "処理": ["各重みを検証する", "内訳に重みを掛けて合計する"],
  "引数": {"counts": "相手の内訳", "weights": "各内訳の重み（0以上の有限値）"},
  "戻り値": {"amount": "強制された悪化量（0以上）"},
  "エラー": {"invalid_argument": "重みが負または非有限"}
}
*/
double forced_commitment(const ForcedCommitmentCounts& counts, const ForcedCommitmentWeights& weights) {
    require_non_negative(weights.irreversible_pawn_pushes, "irreversible_pawn_pushes");
    require_non_negative(weights.sacrifices, "sacrifices");
    require_non_negative(weights.structure_weakenings, "structure_weakenings");
    require_non_negative(weights.king_exposures, "king_exposures");
    require_non_negative(weights.overextensions, "overextensions");

    return weights.irreversible_pawn_pushes * static_cast<double>(counts.irreversible_pawn_pushes) +
           weights.sacrifices * static_cast<double>(counts.sacrifices) +
           weights.structure_weakenings * static_cast<double>(counts.structure_weakenings) +
           weights.king_exposures * static_cast<double>(counts.king_exposures) +
           weights.overextensions * static_cast<double>(counts.overextensions);
}

/*
{
  "責務": {"evaluate_counterattack": "CounterattackTrigger の式で反撃を起動するかを判定する"},
  "処理": [
    "入力値が非負の有限値か検証する",
    "伸び過ぎ・露出・疲弊・利得の和から代償を引いて起動値を求める",
    "閾値以上なら起動する"
  ],
  "引数": {"inputs": "反撃の材料", "threshold": "起動する起動値の閾値（既定値は #347 で定める）"},
  "戻り値": {"result": "起動値と起動の有無"},
  "エラー": {"invalid_argument": "入力が負または非有限、閾値が非有限"},
  "補足": ["既定の threshold は 1.0（#347 実測前）"]
}
*/
CounterattackResult evaluate_counterattack(const CounterattackInputs& inputs, double threshold) {
    require_non_negative(inputs.opponent_overextension, "opponent_overextension");
    require_non_negative(inputs.exposed_king, "exposed_king");
    require_non_negative(inputs.exhausted_attackers, "exhausted_attackers");
    require_non_negative(inputs.tactical_gain, "tactical_gain");
    require_non_negative(inputs.identity_exit_cost, "identity_exit_cost");
    require_finite(threshold, "threshold");

    CounterattackResult result;
    result.score = inputs.opponent_overextension + inputs.exposed_king + inputs.exhausted_attackers +
                   inputs.tactical_gain - inputs.identity_exit_cost;
    result.triggered = result.score >= threshold;
    return result;
}

/*
{
  "責務": {"decide_exit": "StayValue と ExitValue を比べ、Pwin と TacticalSafety のハードな下限を優先して、稲庭形を維持するか解除するかを決める"},
  "処理": [
    "入力値の範囲と有限性を検証する",
    "Pwin が下限未満なら解除する",
    "TacticalSafety が下限未満なら解除する",
    "維持の価値が解除の価値以上なら維持し、そうでなければ解除する"
  ],
  "引数": {"inputs": "判定に使う値"},
  "戻り値": {"result": "決定と理由"},
  "エラー": {"invalid_argument": "価値が非有限、確率と下限が0以上1以下の範囲外"}
}
*/
ExitResult decide_exit(const ExitInputs& inputs) {
    require_finite(inputs.stay_value, "stay_value");
    require_finite(inputs.exit_value, "exit_value");
    require_unit(inputs.pwin, "pwin");
    require_unit(inputs.tactical_safety, "tactical_safety");
    require_unit(inputs.pwin_floor, "pwin_floor");
    require_unit(inputs.safety_floor, "safety_floor");

    ExitResult result;
    /* ハードな下限は価値の比較より先に適用する。 */
    if (inputs.pwin < inputs.pwin_floor) {
        result.decision = ExitDecision::EXIT;
        result.reason = ExitReason::PWIN_FLOOR;
        return result;
    }
    if (inputs.tactical_safety < inputs.safety_floor) {
        result.decision = ExitDecision::EXIT;
        result.reason = ExitReason::SAFETY_FLOOR;
        return result;
    }
    if (inputs.stay_value >= inputs.exit_value) {
        result.decision = ExitDecision::STAY;
        result.reason = ExitReason::STAY_VALUE_HIGHER;
    } else {
        result.decision = ExitDecision::EXIT;
        result.reason = ExitReason::EXIT_VALUE_HIGHER;
    }
    return result;
}

/*
{
  "責務": {"loss_to_draw_conversion_rate": "負けの局面を引き分けへ変えられた割合（LossToDrawConversion）を求める"},
  "処理": ["converted が losses 以下か検証する", "losses が0なら値を返さない", "converted / losses を返す"],
  "引数": {"losses": "負けの局面の数", "converted": "引き分けへ変えられた数"},
  "戻り値": {"rate": "0以上1以下の割合。負けが無ければ nullopt"},
  "エラー": {"invalid_argument": "converted が losses を超える"}
}
*/
std::optional<double> loss_to_draw_conversion_rate(std::uint32_t losses, std::uint32_t converted) {
    if (converted > losses) {
        throw std::invalid_argument("converted は losses 以下が必要です");
    }
    if (losses == 0) {
        return std::nullopt;
    }
    return static_cast<double>(converted) / static_cast<double>(losses);
}

/*
{
  "責務": {"time_control_key": "持ち時間の種類を Rating の分類に使う安定した英字の名前にする"},
  "処理": ["種類ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"control": "持ち時間の種類"},
  "戻り値": {"key": "分類名（英小文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
std::string_view time_control_key(TimeControl control) {
    switch (control) {
    case TimeControl::NO_INCREMENT:
        return "no_increment";
    case TimeControl::INCREMENT:
        return "increment";
    case TimeControl::BYOYOMI:
        return "byoyomi";
    case TimeControl::FIXED_PER_MOVE:
        return "fixed_per_move";
    case TimeControl::LONG_TIME:
        return "long_time";
    case TimeControl::CON:
        return "con";
    case TimeControl::INFINITE:
        return "infinite";
    }
    throw std::invalid_argument("未知の持ち時間の種類です");
}

/*
{
  "責務": {"provenance_key": "由来の区分を分類名にする"},
  "処理": ["区分ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"provenance": "由来の区分"},
  "戻り値": {"key": "分類名（英小文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
std::string_view provenance_key(Provenance provenance) {
    switch (provenance) {
    case Provenance::SOURCE_CONFIRMED:
        return "source_confirmed";
    case Provenance::RECONSTRUCTED:
        return "reconstructed";
    case Provenance::AI_GENERATED:
        return "ai_generated";
    }
    throw std::invalid_argument("未知の由来の区分です");
}

/*
{
  "責務": {"crop_state_key": "稲庭の状態を内部の英字の名前にする"},
  "処理": ["状態ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"state": "稲庭の状態"},
  "戻り値": {"key": "状態名（大文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
std::string_view crop_state_key(CropState state) {
    switch (state) {
    case CropState::FALLOW_FIELD:
        return "FALLOW_FIELD";
    case CropState::FLAT_FIELD:
        return "FLAT_FIELD";
    case CropState::WAITING:
        return "WAITING";
    case CropState::DRY_SEASON:
        return "DRY_SEASON";
    case CropState::CRACK_APPEARS:
        return "CRACK_APPEARS";
    case CropState::BAD_HARVEST:
        return "BAD_HARVEST";
    case CropState::STORM:
        return "STORM";
    case CropState::COUNTERHARVEST:
        return "COUNTERHARVEST";
    case CropState::ESCAPE_FIELD:
        return "ESCAPE_FIELD";
    case CropState::DESCENDANT:
        return "DESCENDANT";
    case CropState::OUTSIDE:
        return "OUTSIDE";
    }
    throw std::invalid_argument("未知の稲庭の状態です");
}

} /* namespace kadoka::inaniwa */
