#include "kadoka/fear_lab/courage_ablation.hpp"

#include "kadoka/specialty/fear_state.hpp"
#include "kadoka/specialty/fear_transform.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

namespace kadoka::fear_lab {

/* {
  "責務": "[courage_variant_name: 設定の種類を比較表に出す機械名へ変換する]",
  "処理": "[1: 種類を switch で判定し、対応する固定の文字列を返す]",
  "引数": "[variant: 設定の種類]",
  "戻り値": "[name: 機械名]",
  "副作用": "[なし]",
  "エラー": "[なし（未知の値は FEAR_OFF と同じ扱いにせず、空の文字列を返す）]"
} */
std::string_view courage_variant_name(CourageVariant variant) noexcept {
    switch (variant) {
    case CourageVariant::FearOff:
        return "FEAR_OFF";
    case CourageVariant::NormalRisk:
        return "NORMAL_RISK";
    case CourageVariant::Coward:
        return "COWARD";
    case CourageVariant::ExtremeParanoia:
        return "EXTREME_PARANOIA";
    }
    return "";
}

/* {
  "責務": "[courage_settings: 設定の種類から恐れの強さと重みを求める]",
  "処理": "[1: FEAR_OFF は paranoia 0・weight 0 を返す] [2: NORMAL_RISK・COWARD・EXTREME_PARANOIA は各既定の paranoia と kCourageFearWeight を返す]",
  "引数": "[variant: 設定の種類]",
  "戻り値": "[settings: 恐れの強さと重み]",
  "副作用": "[なし]",
  "エラー": "[未知の種類は invalid_argument]"
} */
CourageSettings courage_settings(CourageVariant variant) {
    switch (variant) {
    case CourageVariant::FearOff:
        return CourageSettings{0.0, 0.0};
    case CourageVariant::NormalRisk:
        return CourageSettings{kNormalRiskParanoia, kCourageFearWeight};
    case CourageVariant::Coward:
        return CourageSettings{kCowardParanoia, kCourageFearWeight};
    case CourageVariant::ExtremeParanoia:
        return CourageSettings{kExtremeParanoiaValue, kCourageFearWeight};
    }
    throw std::invalid_argument("courage_settings: unknown CourageVariant");
}

/* {
  "責務": "[is_unit_value: 値が [-1,1] の有限値かを確かめる内部補助]",
  "処理": "[1: 有限かつ -1 以上 1 以下なら true を返す（NaN は false）]",
  "引数": "[value: 確かめる値]",
  "戻り値": "[ok: 範囲内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
namespace {
bool is_unit_value(double value) {
    return std::isfinite(value) && value >= -1.0 && value <= 1.0;
}
} // namespace

/* {
  "責務": "[choose_courage_move: 1局面の候補手を、恐れの設定で調整した評価の最大で選ぶ]",
  "処理": "[1: 候補が空なら invalid_argument] [2: settings の paranoia・weight が有限で0以上かを否定形で確かめる] [3: 各候補の board_value が [-1,1] の有限値かを確かめる] [4: 応手が空の候補は恐れ0・危険度0とする] [5: 応手がある候補は fear_state_v0 で perceived_fear と objective_risk を求める（paranoia は settings の値で上書き）] [6: fear_adjusted_score で調整後の評価を求める] [7: 最大の評価の添字を選ぶ（同値なら先頭）]",
  "引数": "[candidate_case: 候補手の集合] [settings: 恐れの強さと重み] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値（paranoia は無視して settings を使う）]",
  "戻り値": "[choice: 選んだ候補と判断の値]",
  "副作用": "[なし]",
  "エラー": "[候補が空・評価が範囲外・設定が不正な時は invalid_argument] [方式が値を返さない時は invalid_argument] [部品が送出する invalid_argument はそのまま伝播する]"
} */
CourageChoice choose_courage_move(const CourageCase& candidate_case, const CourageSettings& settings,
                                  const risk_search::RiskSearchStrategy& strategy,
                                  const specialty::FearStateParams& base) {
    // 否定形で書き、NaN や inf も範囲外として扱う
    if (!(std::isfinite(settings.paranoia) && settings.paranoia >= 0.0))
        throw std::invalid_argument("choose_courage_move: paranoia must be finite and non-negative");
    if (!(std::isfinite(settings.fear_weight) && settings.fear_weight >= 0.0))
        throw std::invalid_argument("choose_courage_move: fear_weight must be finite and non-negative");
    if (candidate_case.candidates.empty())
        throw std::invalid_argument("choose_courage_move: candidates must not be empty");

    // 恐れの調整値は base を写し、paranoia だけを設定の値にする
    specialty::FearStateParams params = base;
    params.paranoia = settings.paranoia;

    CourageChoice best;
    std::optional<double> best_score;
    for (std::size_t i = 0; i < candidate_case.candidates.size(); ++i) {
        const CourageCandidate& candidate = candidate_case.candidates[i];
        if (!is_unit_value(candidate.board_value))
            throw std::invalid_argument("choose_courage_move: board_value must be in [-1, 1]");

        double objective_risk = 0.0;
        double perceived_fear = 0.0;
        bool panic = false;
        // 相手の応手がない候補は、危険も恐れもないとして扱う
        if (!candidate.replies.empty()) {
            const auto state = specialty::fear_state_v0(candidate.replies, strategy, params);
            if (!state.has_value())
                throw std::invalid_argument("choose_courage_move: strategy returned no value");
            objective_risk = state->objective_risk;
            perceived_fear = state->perceived_fear;
            panic = state->panic;
        }

        const double score =
            specialty::fear_adjusted_score(candidate.board_value, perceived_fear, settings.fear_weight);
        // 同値なら先に出た候補を保つ（strict な比較）
        if (!best_score.has_value() || score > *best_score) {
            best_score = score;
            best.index = i;
            best.score = score;
            best.objective_risk = objective_risk;
            best.perceived_fear = perceived_fear;
            best.panic = panic;
        }
    }
    return best;
}

/* {
  "責務": "[choose_courage_moves: 局面の列それぞれについて choose_courage_move を行い、同じ base での選択の列を求める]",
  "処理": "[1: 局面ごとに choose_courage_move を呼ぶ] [2: 入力と同じ順に結果を並べる]",
  "引数": "[cases: 局面の列] [settings: 恐れの強さと重み] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値]",
  "戻り値": "[choices: 局面ごとの選択（入力と同じ長さ・同じ順）]",
  "副作用": "[なし]",
  "エラー": "[choose_courage_move の例外をそのまま伝播する]"
} */
std::vector<CourageChoice> choose_courage_moves(std::span<const CourageCase> cases, const CourageSettings& settings,
                                                const risk_search::RiskSearchStrategy& strategy,
                                                const specialty::FearStateParams& base) {
    std::vector<CourageChoice> choices;
    choices.reserve(cases.size());
    for (const CourageCase& candidate_case : cases)
        choices.push_back(choose_courage_move(candidate_case, settings, strategy, base));
    return choices;
}

} // namespace kadoka::fear_lab
