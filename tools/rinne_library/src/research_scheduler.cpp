#include "kadoka/rinne_library/research_scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::rinne_library {
namespace {

/* {"責務": "require: 条件が偽なら不正な入力として例外にする", "引数": {"condition": "満たすべき条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽ならinvalid_argument"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {"責務": "is_unit: 値が有限かつ0以上1以下かを調べる", "引数": {"value": "調べる値"}, "戻り値": {"ok": "範囲内なら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_unit(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {"責務": "is_safe_key: 局面キーが空でなく、制御文字・空白・カンマを含まないかを調べる（保存時の区切りを壊さないため）", "引数": {"key": "調べる局面キー"}, "戻り値": {"ok": "使えるなら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_safe_key(const std::string& key) {
    if (key.empty())
        return false;
    for (const unsigned char c : key) {
        if (c < 0x20 || c == 0x7f || c == ' ' || c == ',')
            return false;
    }
    return true;
}

} // namespace

/* {"責務": "validate_research_factors: 調査候補の要素が式に使える範囲かを確かめる", "処理": ["1: position_key が空でなく制御文字・空白を含まないかを確かめる", "2: 5つの割合が有限かつ0以上1以下かを確かめる", "3: expected_compute が有限かつ0より大きいかを確かめる"], "引数": {"factors": "検査する要素"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外や不正な値なら invalid_argument"} */
void validate_research_factors(const ResearchFactors& factors) {
    require(is_safe_key(factors.position_key), "research position_key must be a non-empty safe token");
    require(is_unit(factors.uncertainty), "uncertainty must be in [0, 1]");
    require(is_unit(factors.importance), "importance must be in [0, 1]");
    require(is_unit(factors.novelty), "novelty must be in [0, 1]");
    require(is_unit(factors.expected_reuse), "expected_reuse must be in [0, 1]");
    require(is_unit(factors.disagreement), "disagreement must be in [0, 1]");
    require(std::isfinite(factors.expected_compute) && factors.expected_compute > 0.0,
            "expected_compute must be finite and positive");
}

/* {"責務": "research_priority: ResearchPriority = uncertainty * importance * novelty * expected_reuse * disagreement / expected_compute を求める", "処理": ["1: validate_research_factors で要素を検査する", "2: 5つの要素の積を求める", "3: expected_compute で割る"], "引数": {"factors": "調査候補の要素"}, "戻り値": {"priority": "優先度（0以上。大きいほど先に調べる）"}, "副作用": "なし", "エラー": "要素が不正なら invalid_argument"} */
double research_priority(const ResearchFactors& factors) {
    validate_research_factors(factors);
    const double product =
        factors.uncertainty * factors.importance * factors.novelty * factors.expected_reuse * factors.disagreement;
    return product / factors.expected_compute;
}

/* {"責務": "select_research_frontier: 調査候補を優先度の高い順に並べ、上位 limit 件を返す（同じ優先度は局面キーの昇順）", "処理": ["1: 全候補を検査し、優先度を求める", "2: 優先度の降順、同じなら局面キーの昇順に並べる", "3: 先頭から limit 件を返す"], "引数": {"candidates": "調査候補の一覧", "limit": "返す件数の上限（0なら空を返す）"}, "戻り値": {"frontier": "優先度の高い順の調査候補"}, "副作用": "なし", "エラー": "いずれかの候補が不正なら invalid_argument"} */
std::vector<ResearchFactors> select_research_frontier(std::vector<ResearchFactors> candidates,
                                                      const std::size_t limit) {
    std::vector<std::pair<double, ResearchFactors>> ranked;
    ranked.reserve(candidates.size());
    for (auto& candidate : candidates) {
        const double priority = research_priority(candidate);
        ranked.emplace_back(priority, std::move(candidate));
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first)
            return a.first > b.first;
        return a.second.position_key < b.second.position_key;
    });

    std::vector<ResearchFactors> frontier;
    const std::size_t count = std::min(limit, ranked.size());
    frontier.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        frontier.push_back(std::move(ranked[i].second));
    return frontier;
}

/* {"責務": "compute_mode_gains: Raw・Library・Full の Rating から LibraryGain と SearchGain を求める", "処理": ["1: 3つの Rating が有限かを確かめる", "2: LibraryGain = Rating(Library) - Rating(Raw) を求める", "3: SearchGain = Rating(Full) - Rating(Library) を求める"], "引数": {"ratings": "Raw・Library・Full の Rating"}, "戻り値": {"gains": "LibraryGain と SearchGain"}, "副作用": "なし", "エラー": "Rating が有限でなければ invalid_argument"} */
ModeGains compute_mode_gains(const ModeRatings& ratings) {
    require(std::isfinite(ratings.raw) && std::isfinite(ratings.library) && std::isfinite(ratings.full),
            "ratings must be finite");
    ModeGains gains;
    gains.library_gain = ratings.library - ratings.raw;
    gains.search_gain = ratings.full - ratings.library;
    return gains;
}

} // namespace kadoka::rinne_library
