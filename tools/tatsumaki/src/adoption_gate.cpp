#include "kadoka/tatsumaki/adoption_gate.hpp"

#include "kadoka/tatsumaki/measurement.hpp"

#include <stdexcept>

namespace kadoka::shogi::tatsumaki {

// {
//   責務: [validate_gate_thresholds: 採用ゲートの区切りが使える範囲かを確かめる],
//   処理: [1: min_decided_games が 1 以上か確かめる 2: alpha が 0 より大きく 0.5 以下か確かめる],
//   引数: [thresholds: 確かめる区切り],
//   エラー: [std::invalid_argument: 範囲外の値]
// }
void validate_gate_thresholds(const GateThresholds& thresholds) {
    if (thresholds.min_decided_games == 0) {
        throw std::invalid_argument("min_decided_games は 1 以上にしてください");
    }
    if (!(thresholds.alpha > 0.0 && thresholds.alpha <= 0.5)) {
        throw std::invalid_argument("alpha は 0 より大きく 0.5 以下にしてください");
    }
}

// {
//   責務: [judge_specialist_adoption: 専門領域内の直接対局の集計から、採用・据え置き・不採用を決める],
//   処理: [
//     1: 区切りを確かめる（範囲外は例外）
//     2: 領域外の局面を混ぜていれば Reject
//     3: 予算が違えば Reject
//     4: 安全下限の違反が 1 つでもあれば Reject
//     5: 決着局数が下限に届かなければ Hold
//     6: 専門側が勝ち越し、片側 p 値が alpha 以下なら Adopt
//     7: 汎用対照が勝ち越し、その片側 p 値が alpha 以下なら Reject
//     8: それ以外は Hold
//   ],
//   引数: [evidence: 直接対局の集計と確認結果] [thresholds: 判定の区切り],
//   戻り値: [decision: 判定結果と根拠],
//   エラー: [std::invalid_argument: 区切りが範囲外]
// }
GateDecision judge_specialist_adoption(const AdoptionEvidence& evidence, const GateThresholds& thresholds) {
    validate_gate_thresholds(thresholds);

    GateDecision decision{};
    decision.decided_games = evidence.specialist_wins + evidence.generic_wins;
    decision.specialist_p_value = sign_test_p_value(evidence.specialist_wins, evidence.generic_wins);
    decision.generic_p_value = sign_test_p_value(evidence.generic_wins, evidence.specialist_wins);

    // 領域外の fallback の結果が混ざると、専門領域の成績として読めないため採用しない
    if (!evidence.territory_positions_only) {
        decision.verdict = GateVerdict::Reject;
        decision.reason = "領域外の局面が混ざっている";
        return decision;
    }
    // 予算が違うと強さの差が計算量の差になるため、同予算でなければ比べない
    if (evidence.specialist_node_budget != evidence.generic_node_budget) {
        decision.verdict = GateVerdict::Reject;
        decision.reason = "同予算でない";
        return decision;
    }
    // 安全下限を破る手が 1 つでもあれば、戦法への忠誠が勝利より上になっているため採用しない（#337）
    if (evidence.safety_violations > 0) {
        decision.verdict = GateVerdict::Reject;
        decision.reason = "安全下限の違反";
        return decision;
    }
    // 決着局数が少ない時は p 値が大きく出るため、判断せず据え置く
    if (decision.decided_games < thresholds.min_decided_games) {
        decision.verdict = GateVerdict::Hold;
        decision.reason = "決着局数が不足";
        return decision;
    }
    if (evidence.specialist_wins > evidence.generic_wins && decision.specialist_p_value <= thresholds.alpha) {
        decision.verdict = GateVerdict::Adopt;
        decision.reason = "専門側が有意に勝ち越し";
        return decision;
    }
    if (evidence.generic_wins > evidence.specialist_wins && decision.generic_p_value <= thresholds.alpha) {
        decision.verdict = GateVerdict::Reject;
        decision.reason = "有意に劣る";
        return decision;
    }
    decision.verdict = GateVerdict::Hold;
    decision.reason = "有意差がない";
    return decision;
}

} // namespace kadoka::shogi::tatsumaki
