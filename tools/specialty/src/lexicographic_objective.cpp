#include "kadoka/specialty/lexicographic_objective.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::specialty {

namespace {

/*
{
  "責務": "finite_in_closed: 値が有限で [lo, hi] に収まるかを否定形で確かめる（NaN も不合格にする）",
  "処理": ["1: 値が lo 以上かつ hi 以下かを確かめ、満たさなければ false を返す", "2: 満たせば true を返す"],
  "引数": {
    "value": "検査する値",
    "lo": "下限",
    "hi": "上限"
  },
  "戻り値": "範囲内なら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool finite_in_closed(const double value, const double lo, const double hi) {
    // 否定形で書き、NaN の比較が偽になることで不合格にする
    return value >= lo && value <= hi;
}

/*
{
  "責務": "indices_within: 候補の添字のうち、値が基準から許容幅以内（基準 - 幅 以上）のものを昇順で集める",
  "処理": ["1: 添字を昇順に走査する", "2: 値が基準から幅を引いた値以上の添字を集める"],
  "引数": {
    "pool": "対象の添字の列（昇順）",
    "value_of": "添字から値を返す関数（大きいほど良い）",
    "best": "基準の最大値",
    "epsilon": "同程度とみなす幅"
  },
  "戻り値": "条件を満たした添字の列（昇順）",
  "副作用": "なし",
  "エラー": "なし"
}
*/
template <typename ValueOf>
std::vector<std::size_t> indices_within(const std::vector<std::size_t>& pool, const ValueOf& value_of,
                                        const double best, const double epsilon) {
    std::vector<std::size_t> kept;
    kept.reserve(pool.size());
    for (const std::size_t index : pool) {
        // 基準の最大値から幅以内なら同程度として残す（連鎖させず基準に対して比べる）
        if (value_of(index) >= best - epsilon)
            kept.push_back(index);
    }
    return kept;
}

} // namespace

/*
{
  "責務": "validate_lexicographic_input: 候補と閾値が辞書順選択の前提（有限・範囲内・空でない）を満たすかを検査する",
  "処理": ["1: 候補が空でないか確かめる", "2: 各候補の成分の範囲と有限性を確かめる", "3: profile の範囲と epsilon の有限性と非負を確かめる"],
  "引数": {
    "candidates": "辞書順で比べる候補の列",
    "profile": "閾値と epsilon"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件を満たさなければ invalid_argument"
}
*/
void validate_lexicographic_input(std::span<const LexicographicCandidate> candidates,
                                  const LexicographicProfile& profile) {
    if (candidates.empty())
        throw std::invalid_argument("select_lexicographic: candidates must not be empty");
    for (const LexicographicCandidate& candidate : candidates) {
        if (!finite_in_closed(candidate.loss_risk, 0.0, 1.0))
            throw std::invalid_argument("select_lexicographic: loss_risk must be in [0,1]");
        if (!finite_in_closed(candidate.win_value, -1.0, 1.0))
            throw std::invalid_argument("select_lexicographic: win_value must be in [-1,1]");
        if (!finite_in_closed(candidate.pressure, 0.0, 1.0))
            throw std::invalid_argument("select_lexicographic: pressure must be in [0,1]");
        if (!std::isfinite(candidate.secondary))
            throw std::invalid_argument("select_lexicographic: secondary must be finite");
    }
    if (!finite_in_closed(profile.risk_gate, 0.0, 1.0))
        throw std::invalid_argument("select_lexicographic: risk_gate must be in [0,1]");
    if (!finite_in_closed(profile.risk_epsilon, 0.0, std::numeric_limits<double>::max()))
        throw std::invalid_argument("select_lexicographic: risk_epsilon must be finite and >= 0");
    if (!finite_in_closed(profile.win_epsilon, 0.0, std::numeric_limits<double>::max()))
        throw std::invalid_argument("select_lexicographic: win_epsilon must be finite and >= 0");
    if (!finite_in_closed(profile.pressure_epsilon, 0.0, std::numeric_limits<double>::max()))
        throw std::invalid_argument("select_lexicographic: pressure_epsilon must be finite and >= 0");
}

/*
{
  "責務": "select_lexicographic: 負けない、勝つ、相手に判断を要求するの順で候補を絞り、1手を決定的に選ぶ",
  "処理": [
    "1: validate_lexicographic_input で入力を検査する",
    "2: 最小の loss_risk を求め、risk_gate を超えていれば LeastBad とし、最小の loss_risk の候補（同値は添字の小さい方）を選んで返す",
    "3: 最小の loss_risk から risk_epsilon 以内かつ risk_gate 以下の候補を safe_set とする",
    "4: safe_set の中で最大の win_value から win_epsilon 以内の候補を win_set とする",
    "5: win_set の中で最大の pressure から pressure_epsilon 以内の候補を pressure_set とする",
    "6: pressure_set の中で secondary が最大の候補を選ぶ（同値は添字の小さい方）"
  ],
  "引数": {
    "candidates": "合法手ごとの成分の列（空不可）",
    "profile": "閾値と epsilon"
  },
  "戻り値": "decision: 選んだ添字と各段の生き残り集合",
  "副作用": "なし",
  "エラー": "validate_lexicographic_input の条件を満たさなければ invalid_argument"
}
*/
LexicographicDecision select_lexicographic(std::span<const LexicographicCandidate> candidates,
                                           const LexicographicProfile& profile) {
    validate_lexicographic_input(candidates, profile);

    // 全体の添字を昇順に並べる（以後の段はすべて昇順の列を保つ）
    std::vector<std::size_t> all(candidates.size());
    for (std::size_t i = 0; i < all.size(); ++i)
        all[i] = i;

    // 最も負けにくい値（最小の loss_risk）を求める
    double min_risk = candidates[0].loss_risk;
    std::size_t min_risk_index = 0;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].loss_risk < min_risk) {
            min_risk = candidates[i].loss_risk;
            min_risk_index = i;
        }
    }

    LexicographicDecision decision;

    // 全候補が足切りを超えたら、辞書順の比較へ進まず least-bad（最も負けにくい候補）へ接続する
    if (min_risk > profile.risk_gate) {
        decision.mode = LexicographicMode::LeastBad;
        decision.selected = min_risk_index;
        return decision;
    }

    // 第1段: 負けない。足切りを通り、最小値から risk_epsilon 以内の候補だけを残す
    std::vector<std::size_t> safe_set;
    safe_set.reserve(all.size());
    for (const std::size_t index : all) {
        const double risk = candidates[index].loss_risk;
        if (risk <= profile.risk_gate && risk <= min_risk + profile.risk_epsilon)
            safe_set.push_back(index);
    }

    // 第2段: 勝つ。安全域の中で最大の win_value から win_epsilon 以内を残す
    double best_win = candidates[safe_set[0]].win_value;
    for (const std::size_t index : safe_set)
        best_win = std::max(best_win, candidates[index].win_value);
    const std::vector<std::size_t> win_set = indices_within(
        safe_set, [&](const std::size_t index) { return candidates[index].win_value; }, best_win, profile.win_epsilon);

    // 第3段: 相手に判断を要求する。勝つ段の中で最大の pressure から pressure_epsilon 以内を残す
    double best_pressure = candidates[win_set[0]].pressure;
    for (const std::size_t index : win_set)
        best_pressure = std::max(best_pressure, candidates[index].pressure);
    const std::vector<std::size_t> pressure_set = indices_within(
        win_set, [&](const std::size_t index) { return candidates[index].pressure; }, best_pressure,
        profile.pressure_epsilon);

    // 最後の同点解消: 副次値が最大の候補を選ぶ（同値は添字の小さい方）
    std::size_t selected = pressure_set[0];
    for (const std::size_t index : pressure_set) {
        if (candidates[index].secondary > candidates[selected].secondary)
            selected = index;
    }

    decision.mode = LexicographicMode::Normal;
    decision.selected = selected;
    decision.safe_set = safe_set;
    decision.win_set = win_set;
    decision.pressure_set = pressure_set;
    return decision;
}

} // namespace kadoka::specialty
