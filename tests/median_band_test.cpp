#include "kadoka/median_band/median_band.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::median_band;
using kadoka::shogi::Square;
using Indices = std::vector<std::size_t>;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "make: 評価値の列から、互いに異なる手を持つ候補の列を作る", "処理": ["1: 添字から移動元と移動先を決める"], "引数": {"scores": "評価値（81個まで）"}, "戻り値": {"candidates": "候補の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Candidate> make(const std::vector<double>& scores) {
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        Candidate candidate;
        candidate.move.from = Square{1, 1};
        candidate.move.to = Square{static_cast<std::uint8_t>(i % 9 + 1), static_cast<std::uint8_t>(i / 9 + 1)};
        candidate.score = scores[i];
        candidates.push_back(candidate);
    }
    return candidates;
}

/* {"責務": "throws_invalid: 呼び出しがinvalid_argumentになるかを調べる", "処理": ["1: 呼び出して例外の型を確かめる"], "引数": {"action": "呼び出し"}, "戻り値": {"thrown": "送出されればtrue"}, "副作用": "呼び出しに依存", "エラー": "なし"} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {"責務": "test_rank_band: 順位中央値の帯（奇偶・同点・少数・符号反転）を検証する", "処理": ["1: 代表の入力で帯の添字を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_rank_band() {
    const Config config;
    const auto odd = extract_median_band(make({9, 8, 7, 6, 5, 4, 3, 2, 1}), config);
    require(odd.band == Indices{2, 3, 4, 5, 6} && !odd.saturated, "odd rank band");
    const auto even = extract_median_band(make({10, 9, 8, 7, 6, 5, 4, 3, 2, 1}), config);
    require(even.band == Indices{2, 3, 4, 5, 6}, "even count prefers the better side");
    const auto shuffled = extract_median_band(make({1, 9, 3, 7, 5, 6, 4}), config);
    require(shuffled.ranking == Indices{1, 3, 5, 4, 6, 2, 0} && shuffled.band == Indices{3, 5, 4, 6, 2}, "ranking");
    const auto ties = extract_median_band(make({0, 0, 0, 0, 0, 0, 0}), config);
    require(ties.band == Indices{1, 2, 3, 4, 5}, "ties keep input order");
    const auto few = extract_median_band(make({1, 2, 3, 4, 5}), config);
    require(few.band.size() == 5 && few.saturated, "N=K is saturated");
    const auto one = select_median_band(make({3}), config, std::uint64_t{1});
    require(one.selected == std::size_t{0} && one.saturated, "single move");
    // 評価の符号を反転しても、奇数個で同点が無ければ同じ手の集合が帯になる。
    const auto mirrored = extract_median_band(make({-9, -8, -7, -6, -5, -4, -3, -2, -1}), config);
    require(std::set<std::size_t>(mirrored.band.begin(), mirrored.band.end()) ==
                std::set<std::size_t>(odd.band.begin(), odd.band.end()),
            "mirrored scores");
    Config narrow;
    narrow.width = 1;
    require(extract_median_band(make({4, 3, 2, 1}), narrow).band == Indices{1}, "K=1 median move");
    narrow.width = 0;
    require(throws_invalid([&] { (void)extract_median_band(make({1}), narrow); }), "K=0");
    auto duplicated = make({1, 2});
    duplicated[1].move = duplicated[0].move;
    require(throws_invalid([&] { (void)extract_median_band(duplicated, config); }), "duplicate move");
}

/* {"責務": "test_score_band: 評価値中央値の帯が順位中央値と区別されることを検証する", "処理": ["1: 歪んだ分布と偶数個の入力で帯を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_score_band() {
    Config config;
    config.center = BandCenter::ScoreMedian;
    config.width = 3;
    const auto skewed = extract_median_band(make({100, 90, 80, 10, 9, 8, 7}), config);
    require(skewed.band == Indices{3, 4, 5}, "nearest to the median score");
    // 中央値は5。距離は 9:4, 8:3, 2:3, 1:4 なので、距離が同じ組は上位が先になる。
    require(extract_median_band(make({9, 8, 2, 1}), config).band == Indices{0, 1, 2}, "even count and distance tie");
}

/* {"責務": "test_sampling: 乱数源の注入、seed replay、全手への到達、指標、中断と空候補を検証する", "処理": ["1: 固定の乱数源とseedで結果を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_sampling() {
    const Config config;
    const auto candidates = make({9, 8, 7, 6, 5, 4, 3, 2, 1});
    // 帯が5手なら剰余1未満の値（0）は棄却し、次の値を使う。
    std::vector<std::uint64_t> values{0, 7};
    std::size_t calls = 0;
    const auto injected = select_median_band(candidates, config, RandomSource([&] { return values.at(calls++); }));
    require(calls == 2 && injected.selected == std::size_t{4}, "injected source with rejection");
    require(injected.median_regret == 4 && injected.worst_gap == 4 && injected.band_spread == 4, "metrics");

    std::set<std::size_t> reached;
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const auto first = select_median_band(candidates, config, seed);
        require(first.selected == select_median_band(candidates, config, seed).selected, "seed replay");
        reached.insert(*first.selected);
    }
    require(reached == std::set<std::size_t>{2, 3, 4, 5, 6}, "uniform support is exactly the band");

    require(select_median_band(make({}), config, std::uint64_t{0}).status == Status::NoCandidate, "empty");
    auto interrupted = candidates;
    interrupted[8].complete = false;
    const auto stopped = select_median_band(interrupted, config, std::uint64_t{0});
    require(stopped.status == Status::IncompleteEvaluation && !stopped.selected && stopped.band.empty(), "budget stop");
    auto broken = candidates;
    broken[0].score = std::numeric_limits<double>::quiet_NaN();
    require(extract_median_band(broken, config).status == Status::IncompleteEvaluation, "NaN");
    auto unfair = candidates;
    unfair[0].nominal_depth = 2;
    require(extract_median_band(unfair, config).status == Status::UnequalDepth, "unequal depth");
    require(throws_invalid([&] { (void)select_median_band(candidates, config, RandomSource{}); }), "empty source");
}

/* {"責務": "test_safe: SAFE_MEDIANだけが詰みの確定で絞ることを検証する", "処理": ["1: 詰み勝ち・詰み負け・全負けの入力で帯を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_safe() {
    Config official;
    official.width = 1;
    Config safe = official;
    safe.safe = true;
    auto candidates = make({100, 5, 4, -100, -100});
    candidates[0].verdict = Verdict::ForcedWin;
    candidates[3].verdict = Verdict::ForcedLoss;
    candidates[4].verdict = Verdict::ForcedLoss;
    require(extract_median_band(candidates, official).band == Indices{2}, "official ignores verdicts");
    require(extract_median_band(candidates, safe).band == Indices{0}, "safe takes the forced win");
    candidates[0].verdict = Verdict::None;
    require(extract_median_band(candidates, safe).band == Indices{1}, "safe drops forced losses");
    for (auto& candidate : candidates)
        candidate.verdict = Verdict::ForcedLoss;
    require(extract_median_band(candidates, safe).band == Indices{2}, "all losses keep every move");
}

/* {"責務": "test_stability: BandMembershipStabilityとMedianConfidenceを検証する", "処理": ["1: 同じ評価列と逆順の評価列で値を比べる", "2: 手の並びの不一致を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_stability() {
    Config config;
    config.width = 1;
    const std::vector<std::vector<Candidate>> same{make({3, 2, 1}), make({3, 2, 1})};
    require(band_membership_stability(same, config) == 1.0 && median_confidence(same, config) == 1.0, "stable");
    const std::vector<std::vector<Candidate>> reversed{make({3, 2, 1}), make({1, 3, 2})};
    require(band_membership_stability(reversed, config) == 0.0, "band changed");
    require(median_confidence(reversed, config) == 0.5, "half of the pairs around the band kept");
    require(!median_confidence(std::vector<std::vector<Candidate>>{make({1, 2})}, config), "one depth");
    auto other = make({3, 2, 1});
    std::swap(other[0].move, other[1].move);
    const std::vector<std::vector<Candidate>> misaligned{make({3, 2, 1}), other};
    require(throws_invalid([&] { (void)band_membership_stability(misaligned, config); }), "misaligned moves");
}

} // namespace

/* {"責務": "main: 中央帯の全試験を実行する", "処理": ["1: 各試験を呼び、例外を失敗として報告する"], "引数": {}, "戻り値": {"code": "成功0、失敗1"}, "副作用": "失敗理由を標準エラーへ出す", "エラー": "なし"} */
int main() {
    try {
        test_rank_band();
        test_score_band();
        test_sampling();
        test_safe();
        test_stability();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
