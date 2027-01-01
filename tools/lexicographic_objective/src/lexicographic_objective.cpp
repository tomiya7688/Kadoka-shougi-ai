#include "kadoka/lexicographic/lexicographic_objective.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::lexicographic {

namespace {

/*
{
  "責務": { "require_unit": "値が有限かつ [0, 1] の範囲にあるかを検査する" },
  "処理": ["値が有限で 0 以上 1 以下かを確かめる"],
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す値の名前"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が非有限または [0, 1] の範囲外の時" },
  "補足": []
}
*/
void require_unit(const double value, const char* name) {
    // NaN は比較が偽になるため、有限性を先に確かめる
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

/*
{
  "責務": { "require_non_negative": "値が有限かつ 0 以上かを検査する" },
  "処理": ["値が有限で 0 以上かを確かめる"],
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す値の名前"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が非有限または負の時" },
  "補足": []
}
*/
void require_non_negative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
}

/*
{
  "責務": { "index_of_move": "選ばれた手が候補の列の何番目かを、入力順の先頭で求める" },
  "処理": ["候補を先頭から見て同じ着手が最初に現れる位置を返す"],
  "引数": {
    "candidates": "候補の列",
    "move": "探す着手"
  },
  "戻り値": { "index": "見つかった位置。見つからなければ候補数" },
  "副作用": "なし",
  "エラー": {},
  "補足": ["呼び出し側で着手の重複を拒否しているため、先頭の一致が唯一の一致になる"]
}
*/
std::size_t index_of_move(std::span<const ObjectiveCandidate> candidates, const Move& move) {
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (bad_move::same_move(candidates[i].move, move))
            return i;
    }
    return candidates.size();
}

} // namespace

// 同等判定の詳細は宣言側の JSON 風コメントを参照する
bool is_equivalent(const double lhs, const double rhs, const double lhs_uncertainty, const double rhs_uncertainty,
                   const LexicographicConfig& config) {
    require_unit(lhs, "lhs");
    require_unit(rhs, "rhs");
    require_unit(lhs_uncertainty, "lhs_uncertainty");
    require_unit(rhs_uncertainty, "rhs_uncertainty");
    require_non_negative(config.epsilon, "epsilon");
    require_non_negative(config.uncertainty_weight, "uncertainty_weight");
    // 同等の幅 = 基本の幅 + 重み * 両者の不確かさの和
    const double tolerance = config.epsilon + config.uncertainty_weight * (lhs_uncertainty + rhs_uncertainty);
    return std::fabs(lhs - rhs) <= tolerance;
}

// 選択の詳細は宣言側の JSON 風コメントを参照する
std::optional<LexicographicDecision> choose_lexicographic(std::span<const ObjectiveCandidate> candidates,
                                                          const LexicographicConfig& config) {
    require_non_negative(config.epsilon, "epsilon");
    require_non_negative(config.uncertainty_weight, "uncertainty_weight");

    // 候補の値域を検査し、同じ着手の重複を拒否する
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const ObjectiveCandidate& candidate = candidates[i];
        require_unit(candidate.loss_risk, "loss_risk");
        require_unit(candidate.win_value, "win_value");
        require_unit(candidate.opponent_pressure, "opponent_pressure");
        require_unit(candidate.uncertainty, "uncertainty");
        for (std::size_t j = 0; j < i; ++j) {
            if (bad_move::same_move(candidates[j].move, candidate.move))
                throw std::invalid_argument("duplicate move in lexicographic candidates");
        }
    }

    // 段1: 負けにくさは既存の安全手選択に任せる。信頼度は 1 とし、不確かさは同等判定の幅で扱う
    bad_move::BadMoveEvaluation evaluation;
    evaluation.moves.reserve(candidates.size());
    for (const ObjectiveCandidate& candidate : candidates) {
        evaluation.moves.push_back(
            bad_move::BadMoveScore{candidate.move, candidate.loss_risk, std::nullopt, std::nullopt, 1.0});
    }
    const std::optional<Move> chosen = bad_move::select_safe_move(evaluation, config.safety);
    if (!chosen)
        return std::nullopt;

    // 選ばれた手が安全閾値以上なら、全候補が危険であり least-bad として返す（後段の段は通さない）
    const std::size_t reference = index_of_move(candidates, *chosen);
    const ObjectiveCandidate& reference_candidate = candidates[reference];
    if (reference_candidate.loss_risk >= config.safety.unsafe_threshold)
        return LexicographicDecision{reference, *chosen, true, 0, 0};

    // 段1の集合: 安全閾値未満で、最も負けにくい手と同等な候補（入力順を保つ）
    std::vector<std::size_t> loss_set;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const ObjectiveCandidate& candidate = candidates[i];
        if (candidate.loss_risk < config.safety.unsafe_threshold &&
            is_equivalent(candidate.loss_risk, reference_candidate.loss_risk, candidate.uncertainty,
                          reference_candidate.uncertainty, config)) {
            loss_set.push_back(i);
        }
    }

    // 段2の基準: 段1の集合で win_value が最大の候補（同点は入力順で先の候補）
    std::size_t win_reference = loss_set.front();
    for (const std::size_t i : loss_set) {
        if (candidates[i].win_value > candidates[win_reference].win_value)
            win_reference = i;
    }
    const ObjectiveCandidate& win_candidate = candidates[win_reference];

    // 段2の集合: 基準の勝ちへの度合いと同等な候補（入力順を保つ）
    std::vector<std::size_t> win_set;
    for (const std::size_t i : loss_set) {
        const ObjectiveCandidate& candidate = candidates[i];
        if (is_equivalent(candidate.win_value, win_candidate.win_value, candidate.uncertainty,
                          win_candidate.uncertainty, config)) {
            win_set.push_back(i);
        }
    }

    // 段3: 段2の集合で opponent_pressure が最大の候補（同点は入力順で先の候補）
    std::size_t pick = win_set.front();
    for (const std::size_t i : win_set) {
        if (candidates[i].opponent_pressure > candidates[pick].opponent_pressure)
            pick = i;
    }

    return LexicographicDecision{pick, candidates[pick].move, false, loss_set.size(), win_set.size()};
}

} // namespace kadoka::lexicographic
