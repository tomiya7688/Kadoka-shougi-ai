#include "kadoka/ichiki_sennichite/ichiki_sennichite.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::ichiki_sennichite {

namespace {

/* {
  "責務": "[kGoteStrictWinWeight: Strict 方針で後手の勝ちに与える重み（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[千日手の重みより小さくして、千日手を優先する]"
} */
constexpr double kGoteStrictWinWeight = 1.0; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kGoteStrictDrawWeight: Strict 方針で千日手に与える重み（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[kGoteStrictWinWeight より大きいこと（#356 の STRICT: w_draw > w_win）]"
} */
constexpr double kGoteStrictDrawWeight = 2.0; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kGotePracticalWinWeight: Practical 方針で後手の勝ちに与える重み（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[千日手の重みに近い値にして、勝ちが十分明確な時だけ勝ちを選べるようにする]"
} */
constexpr double kGotePracticalWinWeight = 0.8; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kGotePracticalDrawWeight: Practical 方針で千日手に与える重み（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[勝ちの重みより大きくして、それ以外は千日手を優先する]"
} */
constexpr double kGotePracticalDrawWeight = 1.0; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kLossWeight: 負けの確率を効用から引く重み（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[先後共通。負けを避けることを第2優先にする（#356 の Secondary）]"
} */
constexpr double kLossWeight = 1.0; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kPerpetualCheckPenalty: 連続王手の反則と判定されたサイクルの品質から引く値（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[反則のサイクルを千日手として数えないため、十分大きい値にする]"
} */
constexpr double kPerpetualCheckPenalty = 1.0; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kForcedDrawThreshold: 逃げ手が無い時に FORCED と判定する千日手確率の下限（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[0〜1 の値。Core の判定の後に使う]"
} */
constexpr double kForcedDrawThreshold = 0.8; /* 仮の値・設計確認が必要。#356 */
/* {
  "責務": "[kStableCycleThreshold: STABLE と判定する品質値の下限（既定値。仮の値・設計確認が必要。#356）]",
  "補足": "[品質値がこの値未満なら FRAGILE とする]"
} */
constexpr double kStableCycleThreshold = 0.5; /* 仮の値・設計確認が必要。#356 */

/* {
  "責務": "[require_probability: 値が 0 以上 1 以下の有限な数であることを検査する]",
  "処理": "[1: 非有限または範囲外なら例外を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す項目名]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限なら std::invalid_argument]"
} */
void require_probability(double value, std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上 1 以下の有限な値が必要です");
    }
}

/* {
  "責務": "[require_non_negative_weight: 重みが 0 以上の有限な数であることを検査する]",
  "処理": "[1: 非有限または負なら例外を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す項目名]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[負または非有限なら std::invalid_argument]"
} */
void require_non_negative_weight(double value, std::string_view name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限な値が必要です");
    }
}

/* {
  "責務": "[index_of: 側を内部配列の添字へ変換する]",
  "処理": "[1: Side の値をそのまま添字として返す]",
  "引数": "[side: 側]",
  "戻り値": "[index: 添字（0 または 1）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::size_t index_of(Side side) noexcept {
    return static_cast<std::size_t>(side);
}

/* {
  "責務": "[rate_of: 件数を局数で割った率を、局数が 0 なら値なしで返す]",
  "処理": "[1: 局数が 0 なら値なし] [2: 件数 ÷ 局数 を返す]",
  "引数": "[count: 件数] [games: 局数]",
  "戻り値": "[rate: 率。局数が 0 なら値なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<double> rate_of(std::size_t count, std::size_t games) noexcept {
    if (games == 0) {
        return std::nullopt;
    }
    return static_cast<double>(count) / static_cast<double>(games);
}

} /* namespace */

/* {
  "責務": "[SplitMetrics::record: 1局の結果を、指定した側の内訳へ数える]",
  "処理": "[1: 指定した側の局数を1増やす] [2: 勝ち・負けを先後に応じて数える（SenteWin は先手の勝ち、GoteWin は後手の勝ち）] [3: 千日手と千日手以外の引き分けを数える]",
  "引数": "[side: 集計する側] [outcome: 1局の結果]",
  "戻り値": "[なし]",
  "副作用": "[内訳を更新する]",
  "エラー": "[なし]"
} */
void SplitMetrics::record(Side side, GameOutcome outcome) noexcept {
    SideTally& tally = tallies_[index_of(side)];
    ++tally.games;
    const bool won = (side == Side::Sente && outcome == GameOutcome::SenteWin) ||
                     (side == Side::Gote && outcome == GameOutcome::GoteWin);
    const bool lost = (side == Side::Sente && outcome == GameOutcome::GoteWin) ||
                      (side == Side::Gote && outcome == GameOutcome::SenteWin);
    if (won) {
        ++tally.wins;
    } else if (lost) {
        ++tally.losses;
    } else if (outcome == GameOutcome::Sennichite) {
        ++tally.sennichite;
    } else {
        ++tally.other_draws;
    }
}

/* {
  "責務": "[SplitMetrics::tally: 指定した側の内訳を返す]",
  "処理": "[1: 内部の内訳への参照を返す]",
  "引数": "[side: 側]",
  "戻り値": "[tally: 内訳への参照]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
const SideTally& SplitMetrics::tally(Side side) const noexcept {
    return tallies_[index_of(side)];
}

/* {
  "責務": "[SplitMetrics::win_rate: 指定した側の勝率を返す]",
  "処理": "[1: 局数が 0 なら値なし] [2: 勝ち ÷ 局数 を返す]",
  "引数": "[side: 側]",
  "戻り値": "[rate: 勝率。局数が 0 なら値なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<double> SplitMetrics::win_rate(Side side) const noexcept {
    const SideTally& t = tallies_[index_of(side)];
    return rate_of(t.wins, t.games);
}

/* {
  "責務": "[SplitMetrics::sennichite_rate: 指定した側の千日手率を返す]",
  "処理": "[1: 局数が 0 なら値なし] [2: 千日手 ÷ 局数 を返す]",
  "引数": "[side: 側]",
  "戻り値": "[rate: 千日手率。局数が 0 なら値なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<double> SplitMetrics::sennichite_rate(Side side) const noexcept {
    const SideTally& t = tallies_[index_of(side)];
    return rate_of(t.sennichite, t.games);
}

/* {
  "責務": "[SplitMetrics::loss_rate: 指定した側の負け率を返す]",
  "処理": "[1: 局数が 0 なら値なし] [2: 負け ÷ 局数 を返す]",
  "引数": "[side: 側]",
  "戻り値": "[rate: 負け率。局数が 0 なら値なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<double> SplitMetrics::loss_rate(Side side) const noexcept {
    const SideTally& t = tallies_[index_of(side)];
    return rate_of(t.losses, t.games);
}

/* {
  "責務": "[side_name: 手番の側を表示用の機械名へ変換する]",
  "処理": "[1: 先手は Sente、後手は Gote を返す]",
  "引数": "[side: 側]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::string_view side_name(Side side) noexcept {
    return side == Side::Sente ? "Sente" : "Gote";
}

/* {
  "責務": "[cycle_quality_name: サイクルの品質を表示用の機械名へ変換する]",
  "処理": "[1: 品質ごとの固定の文字列を switch で返す]",
  "引数": "[quality: サイクルの品質]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::string_view cycle_quality_name(CycleQuality quality) noexcept {
    switch (quality) {
    case CycleQuality::Forced:
        return "FORCED";
    case CycleQuality::Stable:
        return "STABLE";
    case CycleQuality::Fragile:
        return "FRAGILE";
    case CycleQuality::LosingCycle:
        return "LOSING_CYCLE";
    case CycleQuality::IllegalPerpetualCheck:
        return "ILLEGAL_PERPETUAL_CHECK";
    }
    return "";
}

/* {
  "責務": "[objective_for_side: 手番の側と後手の方針から、評価で使う目的の重みを求める（先後非対称の切替）]",
  "処理": "[1: 先手は千日手の項を無効にし、重みを 0 にする（通常の評価に任せる）] [2: 後手の Strict と Practical で定数の重みを選ぶ]",
  "引数": "[side: 手番の側] [policy: 後手の千日手方針（先手では使わない）]",
  "戻り値": "[objective: 先後別の重み]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
SideObjective objective_for_side(Side side, GoteDrawPolicy policy) noexcept {
    if (side == Side::Sente) {
        /* 先手は通常の強さを追求し、千日手の項で評価を汚さない（#356 の 14） */
        return SideObjective{false, 1.0, 0.0, kLossWeight};
    }
    if (policy == GoteDrawPolicy::Practical) {
        return SideObjective{true, kGotePracticalWinWeight, kGotePracticalDrawWeight, kLossWeight};
    }
    return SideObjective{true, kGoteStrictWinWeight, kGoteStrictDrawWeight, kLossWeight};
}

/* {
  "責務": "[gote_utility: 後手の千日手志向の効用を求める（#356 の 10. 後手専用評価）]",
  "処理": "[1: 千日手の項が無効なら 0 を返す] [2: 確率の範囲と和を検査する] [3: 重みの範囲を検査する] [4: 項の範囲を検査する] [5: w_draw・p_draw・w_win・p_win の和から w_loss・p_loss と危険項を引いた値を返す]",
  "引数": "[objective: 先後別の重み] [probabilities: 結果確率] [terms: 構造上の項]",
  "戻り値": "[utility: 後手の効用（千日手の項が無効なら 0）]",
  "副作用": "[なし]",
  "エラー": "[確率・項・重みが範囲外、または非有限なら std::invalid_argument]"
} */
double gote_utility(const SideObjective& objective, const GoteProbabilities& probabilities, const GoteTerms& terms) {
    require_probability(probabilities.p_win, "p_win");
    require_probability(probabilities.p_draw, "p_draw");
    require_probability(probabilities.p_loss, "p_loss");
    if (probabilities.p_win + probabilities.p_draw + probabilities.p_loss > 1.0 + 1e-9) {
        throw std::invalid_argument("結果確率の和は 1 以下が必要です");
    }
    require_non_negative_weight(objective.w_win, "w_win");
    require_non_negative_weight(objective.w_draw, "w_draw");
    require_non_negative_weight(objective.w_loss, "w_loss");
    require_probability(terms.funnel_bonus, "funnel_bonus");
    require_probability(terms.cycle_stability, "cycle_stability");
    require_probability(terms.escape_risk, "escape_risk");
    require_probability(terms.perpetual_check_risk, "perpetual_check_risk");

    if (!objective.repetition_enabled) {
        /* 千日手の項を無効にした側は、ここでは寄与を与えない */
        return 0.0;
    }
    return objective.w_draw * probabilities.p_draw + objective.w_win * probabilities.p_win -
           objective.w_loss * probabilities.p_loss + terms.funnel_bonus + terms.cycle_stability - terms.escape_risk -
           terms.perpetual_check_risk;
}

/* {
  "責務": "[cycle_quality_value: サイクルの品質値を求める（#356 の 8. CycleQuality）]",
  "処理": "[1: 確率の範囲を検査する] [2: p_draw から p_loss_after_escape を引く] [3: Core が反則と判定した場合は kPerpetualCheckPenalty を引く]",
  "引数": "[observation: サイクルの観測値]",
  "戻り値": "[value: 品質値（大きいほどよい）]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外、または非有限なら std::invalid_argument]"
} */
double cycle_quality_value(const CycleObservation& observation) {
    require_probability(observation.p_draw, "p_draw");
    require_probability(observation.p_loss_after_escape, "p_loss_after_escape");
    const double penalty = observation.perpetual_check_illegal ? kPerpetualCheckPenalty : 0.0;
    return observation.p_draw - observation.p_loss_after_escape - penalty;
}

/* {
  "責務": "[classify_cycle: サイクルを FORCED・STABLE・FRAGILE・LOSING_CYCLE・ILLEGAL_PERPETUAL_CHECK のいずれかに分類する]",
  "処理": "[1: 反則なら IllegalPerpetualCheck] [2: p_loss_after_escape が p_draw より大きければ LosingCycle] [3: 逃げ手が無く p_draw が kForcedDrawThreshold 以上なら Forced] [4: 品質値が kStableCycleThreshold 以上なら Stable] [5: それ以外は Fragile]",
  "引数": "[observation: サイクルの観測値]",
  "戻り値": "[quality: 分類]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外、または非有限なら std::invalid_argument]"
} */
CycleQuality classify_cycle(const CycleObservation& observation) {
    const double value = cycle_quality_value(observation);
    if (observation.perpetual_check_illegal) {
        return CycleQuality::IllegalPerpetualCheck;
    }
    if (observation.p_loss_after_escape > observation.p_draw) {
        return CycleQuality::LosingCycle;
    }
    if (!observation.has_escape_edge && observation.p_draw >= kForcedDrawThreshold) {
        return CycleQuality::Forced;
    }
    if (value >= kStableCycleThreshold) {
        return CycleQuality::Stable;
    }
    return CycleQuality::Fragile;
}

/* {
  "責務": "[draw_funnel_value: 千日手へ絞る漏斗の値を求める（#356 の 5. Draw Funnel）]",
  "処理": "[1: 各項の範囲を検査する] [2: reachability・cycle_stability・return_pressure の和から escape_quality・tactical_risk を引く]",
  "引数": "[terms: 漏斗の項]",
  "戻り値": "[value: 漏斗の値]",
  "副作用": "[なし]",
  "エラー": "[項が 0〜1 の範囲外、または非有限なら std::invalid_argument]"
} */
double draw_funnel_value(const DrawFunnelTerms& terms) {
    require_probability(terms.reachability, "reachability");
    require_probability(terms.cycle_stability, "cycle_stability");
    require_probability(terms.return_pressure, "return_pressure");
    require_probability(terms.escape_quality, "escape_quality");
    require_probability(terms.tactical_risk, "tactical_risk");
    return terms.reachability + terms.cycle_stability + terms.return_pressure - terms.escape_quality -
           terms.tactical_risk;
}

/* {
  "責務": "[build_repetition_state: 局面の履歴から、現局面の出現回数と直前の同一局面までの手数を求める]",
  "処理": "[1: 履歴が空なら例外] [2: 末尾の鍵と同じ鍵の出現回数を数える（末尾を含む）] [3: 末尾より前で最後に現れた位置との差を cycle_length とし、無ければ 0 とする]",
  "引数": "[history: 局面の鍵の履歴（古い順、末尾が現局面）]",
  "戻り値": "[state: 出現状態]",
  "副作用": "[なし]",
  "エラー": "[履歴が空なら std::invalid_argument]"
} */
RepetitionState build_repetition_state(std::span<const std::uint64_t> history) {
    if (history.empty()) {
        throw std::invalid_argument("履歴が空です");
    }
    const std::size_t last = history.size() - 1;
    RepetitionState state;
    state.occurrence_count = 1;
    bool found_previous = false;
    for (std::size_t i = last; i-- > 0;) {
        if (history[i] == history[last]) {
            ++state.occurrence_count;
            if (!found_previous) {
                state.cycle_length = last - i;
                found_previous = true;
            }
        }
    }
    return state;
}

} /* namespace kadoka::ichiki_sennichite */
