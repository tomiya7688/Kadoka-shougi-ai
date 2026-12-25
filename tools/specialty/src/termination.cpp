#include "kadoka/specialty/termination.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

/* {
  "責務": "clamp_unit: 値を [-1,1] に収める",
  "処理": ["1: 値を -1 と 1 の間に収める"],
  "引数": ["value: 収める値（有限であること）"],
  "戻り値": "[-1,1] の値",
  "副作用": "なし",
  "エラー": "なし"
} */
double clamp_unit(double value) {
    return std::clamp(value, -1.0, 1.0);
}

/* {
  "責務": "require_unit_interval: 値が有限かつ [0,1] であることを確かめる",
  "処理": ["1: NaN と Inf を先に除外する", "2: [0,1] の範囲を確かめる"],
  "引数": ["value: 確かめる値", "message: 違反時のメッセージ"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
void require_unit_interval(double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

} /* namespace */

/* {
  "責務": "is_rule_terminal: 終了理由がルール上の終了かを判定する",
  "処理": ["1: Checkmate・NoLegalMoves・Repetition なら true", "2: それ以外は false"],
  "引数": ["reason: 判定する終了理由"],
  "戻り値": "ルール上の終了なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_rule_terminal(TerminalReason reason) noexcept {
    return reason == TerminalReason::Checkmate || reason == TerminalReason::NoLegalMoves ||
           reason == TerminalReason::Repetition;
}

/* {
  "責務": "classify_terminal_reason: canonical core の終局事実を TerminalReason に写す",
  "処理": [
    "1: 局面の終局状態が Checkmate なら Checkmate",
    "2: 局面の終局状態が NoLegalMoves なら NoLegalMoves",
    "3: 千日手・連続王手の判定が None 以外なら Repetition",
    "4: それ以外は Ongoing"
  ],
  "引数": ["status: 局面単独の終局判定の結果", "repetition: 履歴による千日手判定の結果"],
  "戻り値": "終了理由",
  "副作用": "なし",
  "エラー": "なし"
} */
TerminalReason classify_terminal_reason(shogi::TerminalPositionStatus status,
                                        shogi::RepetitionStatus repetition) noexcept {
    if (status == shogi::TerminalPositionStatus::Checkmate)
        return TerminalReason::Checkmate;
    if (status == shogi::TerminalPositionStatus::NoLegalMoves)
        return TerminalReason::NoLegalMoves;
    if (repetition != shogi::RepetitionStatus::None)
        return TerminalReason::Repetition;
    return TerminalReason::Ongoing;
}

/* {
  "責務": "preset_weights: プリセットの重みを返す",
  "処理": [
    "1: Sane は勝敗1・終局性1・Outcome Floor あり",
    "2: Balanced は勝敗1・終局性1",
    "3: EndIt は勝敗0.25・終局性1（初期値。実測後に調整する。#405）",
    "4: PureEndGame は勝敗0・終局性1"
  ],
  "引数": ["preset: プリセット"],
  "戻り値": "重みの組",
  "副作用": "なし",
  "エラー": "なし"
} */
PresetWeights preset_weights(TerminationPreset preset) noexcept {
    switch (preset) {
    case TerminationPreset::Sane:
        return PresetWeights{1.0, 1.0, true};
    case TerminationPreset::Balanced:
        return PresetWeights{1.0, 1.0, false};
    case TerminationPreset::EndIt:
        return PresetWeights{0.25, 1.0, false};
    case TerminationPreset::PureEndGame:
        return PresetWeights{0.0, 1.0, false};
    }
    return PresetWeights{};
}

/* {
  "責務": "validate_termination_config: 設定値が範囲内かを検査する",
  "処理": [
    "1: horizon_ply が 1 以上かを確かめる",
    "2: alpha と beta が有限かつ [0,1] かを確かめる",
    "3: floor_epsilon_cp が有限かつ 0 以上かを確かめる",
    "4: base_cp_scale が有限かつ正かを確かめる"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
void validate_termination_config(const TerminationConfig& config) {
    if (config.horizon_ply == 0)
        throw std::invalid_argument("termination horizon_ply must be at least 1");
    require_unit_interval(config.alpha, "termination alpha must be finite and within [0, 1]");
    require_unit_interval(config.beta, "termination beta must be finite and within [0, 1]");
    if (!std::isfinite(config.floor_epsilon_cp) || config.floor_epsilon_cp < 0.0)
        throw std::invalid_argument("outcome floor epsilon must be finite and non-negative");
    if (!std::isfinite(config.base_cp_scale) || config.base_cp_scale <= 0.0)
        throw std::invalid_argument("base_cp_scale must be finite and positive");
}

/* {
  "責務": "TerminationAnalyzer: 設定を検査して保持する",
  "引数": ["config: 終局性評価の設定"],
  "戻り値": "なし",
  "副作用": "config_ を設定する",
  "エラー": "設定が範囲外なら std::invalid_argument"
} */
TerminationAnalyzer::TerminationAnalyzer(TerminationConfig config) : config_(config) {
    validate_termination_config(config_);
}

/* {
  "責務": "analyze: 探索の証拠から終局性の分析結果を作る",
  "処理": [
    "1: 証拠を検査する（節点数・終局数・手数・応手数の整合）",
    "2: 終局密度と強制応手の割合を求める（合法手が0なら強制応手の割合は0）",
    "3: 終局が見つかれば平均手数を H で打ち切り、見つからなければ H を期待残り手数とする",
    "4: Endability を密度・強制応手の割合・(1 - 手数 / H) の均等平均にする（見つからなければ終局の早さは0）",
    "5: 終局圧力を alpha * 密度 - beta * (期待残り手数 / H) にする"
  ],
  "引数": ["evidence: 探索の証拠"],
  "戻り値": "分析結果",
  "副作用": "なし",
  "エラー": "証拠が不整合なら std::invalid_argument"
} */
TerminationAnalysis TerminationAnalyzer::analyze(const SearchTerminationEvidence& evidence) const {
    if (evidence.searched_nodes == 0)
        throw std::invalid_argument("searched_nodes must be at least 1");
    if (evidence.terminal_nodes > evidence.searched_nodes)
        throw std::invalid_argument("terminal_nodes must not exceed searched_nodes");
    if (evidence.forcing_replies > evidence.legal_replies)
        throw std::invalid_argument("forcing_replies must not exceed legal_replies");

    const double horizon = static_cast<double>(config_.horizon_ply);
    TerminationAnalysis result;
    result.terminal_found = evidence.terminal_nodes > 0;
    result.terminal_density =
        static_cast<double>(evidence.terminal_nodes) / static_cast<double>(evidence.searched_nodes);
    result.forcing_reply_ratio = evidence.legal_replies == 0 ? 0.0
                                                             : static_cast<double>(evidence.forcing_replies) /
                                                                   static_cast<double>(evidence.legal_replies);

    double speed_term = 0.0;
    if (result.terminal_found) {
        const double depth = evidence.mean_terminal_depth_ply;
        if (!std::isfinite(depth) || depth < 0.0 || depth > horizon)
            throw std::invalid_argument("mean_terminal_depth_ply must be finite and within [0, horizon]");
        result.expected_remaining_plies = depth;
        speed_term = 1.0 - depth / horizon;
    } else {
        /* 終局が H 手以内に見つからない時は H を打切り値として使う（真の残り手数ではない） */
        result.expected_remaining_plies = horizon;
    }

    result.endability = (result.terminal_density + result.forcing_reply_ratio + speed_term) / 3.0;
    result.urgency = clamp_unit(config_.alpha * result.terminal_density -
                                config_.beta * (result.expected_remaining_plies / horizon));
    return result;
}

/* {
  "責務": "config: 保持している設定を返す",
  "引数": [],
  "戻り値": "設定への参照",
  "副作用": "なし",
  "エラー": "なし"
} */
const TerminationConfig& TerminationAnalyzer::config() const noexcept {
    return config_;
}

/* {
  "責務": "select_termination_candidate: プリセットに従って候補の添字を1つ選ぶ",
  "処理": [
    "1: 候補が空なら例外にする",
    "2: 勝敗の重みが0より大きい、または Outcome Floor を使う時は、全候補に基準評価が必要かを確かめる",
    "3: Outcome Floor を使う時は、基準評価の最大値から epsilon 以内の候補に絞り、終局圧力が最大のものを選ぶ",
    "4: それ以外は 勝敗重み * clamp(基準評価 / base_cp_scale) + 終局重み * 終局圧力 が最大のものを選ぶ",
    "5: 同点は添字が小さい方を選ぶ"
  ],
  "引数": ["candidates: 候補の一覧", "preset: プリセット", "config: 終局性評価の設定（検査済み）"],
  "戻り値": "選んだ候補の添字",
  "副作用": "なし",
  "エラー": "候補が空、設定が範囲外、必要な基準評価が無い時は std::invalid_argument"
} */
std::size_t select_termination_candidate(const std::vector<TerminationCandidate>& candidates, TerminationPreset preset,
                                         const TerminationConfig& config) {
    if (candidates.empty())
        throw std::invalid_argument("termination candidates must not be empty");
    validate_termination_config(config);

    const PresetWeights weights = preset_weights(preset);
    const bool needs_base = weights.outcome_weight > 0.0 || weights.outcome_floor;
    if (needs_base) {
        for (const TerminationCandidate& candidate : candidates) {
            if (!candidate.base_score_cp.has_value())
                throw std::invalid_argument("base_score_cp is required for this preset");
        }
    }
    for (const TerminationCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.urgency) || candidate.urgency < -1.0 || candidate.urgency > 1.0)
            throw std::invalid_argument("termination urgency must be finite and within [-1, 1]");
    }

    if (weights.outcome_floor) {
        int best_base = std::numeric_limits<int>::min();
        for (const TerminationCandidate& candidate : candidates)
            best_base = std::max(best_base, *candidate.base_score_cp);
        const double floor_value = static_cast<double>(best_base) - config.floor_epsilon_cp;

        std::size_t chosen = candidates.size();
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (static_cast<double>(*candidates[i].base_score_cp) < floor_value)
                continue;
            if (chosen == candidates.size() || candidates[i].urgency > candidates[chosen].urgency)
                chosen = i;
        }
        return chosen;
    }

    std::size_t chosen = 0;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        double outcome_term = 0.0;
        if (weights.outcome_weight > 0.0) {
            const double normalized = static_cast<double>(*candidates[i].base_score_cp) / config.base_cp_scale;
            outcome_term = weights.outcome_weight * clamp_unit(normalized);
        }
        const double score = outcome_term + weights.termination_weight * candidates[i].urgency;
        if (score > best_score) {
            best_score = score;
            chosen = i;
        }
    }
    return chosen;
}

/* {
  "責務": "summarize_game_lengths: 対局手数の一覧から平均と中央値を求める",
  "処理": [
    "1: 一覧が空なら例外にする",
    "2: 合計を個数で割って平均にする",
    "3: 複製を昇順に並べ、奇数個は中央の値、偶数個は中央2つの平均を中央値にする"
  ],
  "引数": ["lengths: 対局の手数の一覧（終局済みの対局のみ）"],
  "戻り値": "平均と中央値",
  "副作用": "なし",
  "エラー": "一覧が空なら std::invalid_argument"
} */
GameLengthSummary summarize_game_lengths(const std::vector<std::uint32_t>& lengths) {
    if (lengths.empty())
        throw std::invalid_argument("game lengths must not be empty");

    const double total = std::accumulate(lengths.begin(), lengths.end(), 0.0,
                                         [](double sum, std::uint32_t value) { return sum + value; });
    std::vector<std::uint32_t> sorted = lengths;
    std::sort(sorted.begin(), sorted.end());
    const std::size_t middle = sorted.size() / 2;
    const double median = sorted.size() % 2 == 1
                              ? static_cast<double>(sorted[middle])
                              : (static_cast<double>(sorted[middle - 1]) + static_cast<double>(sorted[middle])) / 2.0;

    GameLengthSummary summary;
    summary.average = total / static_cast<double>(lengths.size());
    summary.median = median;
    return summary;
}

/* {
  "責務": "is_earlier_termination: 候補側の対局が基準側より終局が早まっているかを判定する（Buzzer vs Snail の判定の部品。#405）",
  "処理": [
    "1: 両方の一覧について平均手数を求める（空の一覧は summarize_game_lengths が例外にする）",
    "2: 候補側の平均手数が基準側より厳密に小さい時だけ true を返す"
  ],
  "引数": ["candidate_lengths: 候補側の終局済み対局の手数", "baseline_lengths: 基準側の終局済み対局の手数"],
  "戻り値": "候補側の平均手数が基準側より小さければ true",
  "副作用": "なし",
  "エラー": "どちらかの一覧が空なら std::invalid_argument"
} */
bool is_earlier_termination(const std::vector<std::uint32_t>& candidate_lengths,
                            const std::vector<std::uint32_t>& baseline_lengths) {
    const GameLengthSummary candidate = summarize_game_lengths(candidate_lengths);
    const GameLengthSummary baseline = summarize_game_lengths(baseline_lengths);
    return candidate.average < baseline.average;
}

/* {
  "責務": "make_remaining_plies_records: 終局した対局から、各局面の実際の残り手数の記録を作る（#405 の remaining plies telemetry）",
  "処理": [
    "1: 終了理由がルール上の終了でなければ例外にする（探索打切りでは実際の終局ではない）",
    "2: ply_index を 0 から total_plies まで並べ、残り手数を total_plies - ply_index にする",
    "3: 記録の一覧（total_plies + 1 件）を返す"
  ],
  "引数": ["total_plies: 対局の総手数", "reason: 対局の終了理由（ルール上の終了であること）"],
  "戻り値": "各局面の残り手数の記録",
  "副作用": "なし",
  "エラー": "終了理由がルール上の終了でなければ std::invalid_argument"
} */
std::vector<RemainingPliesRecord> make_remaining_plies_records(std::uint32_t total_plies, TerminalReason reason) {
    if (!is_rule_terminal(reason))
        throw std::invalid_argument("remaining plies telemetry requires a rule terminal reason");

    std::vector<RemainingPliesRecord> records;
    records.reserve(static_cast<std::size_t>(total_plies) + 1);
    for (std::uint32_t ply = 0; ply <= total_plies; ++ply) {
        RemainingPliesRecord record;
        record.ply_index = ply;
        record.remaining_plies = total_plies - ply;
        record.terminal_reason = reason;
        records.push_back(record);
    }
    return records;
}

} /* namespace kadoka::specialty */
