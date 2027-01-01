#include "kadoka/formula_search/screening.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace kadoka::formula_search {

/* {
  "責務": "successive halving の段階計画を作る",
  "処理": [
    "candidates・keep・eta・base_budget_nodes の範囲を検証する",
    "最初の段階を登録し、候補数が keep を超える間は候補数と予算を更新して段階を追加する"
  ],
  "引数": {"config": "候補数・残す数・縮小率・基準予算"},
  "戻り値": "段階の列",
  "副作用": {},
  "エラー": {"std::invalid_argument": "範囲外の入力、または予算のオーバーフロー"}
} */
std::vector<ScreeningRound> plan_successive_halving(const SuccessiveHalvingConfig& config) {
    if (config.candidates < 1)
        throw std::invalid_argument("candidates は1以上である必要があります");
    if (config.keep < 1 || config.keep > config.candidates)
        throw std::invalid_argument("keep は1以上かつ candidates 以下である必要があります");
    if (config.eta < 2)
        throw std::invalid_argument("eta は2以上である必要があります");
    if (config.base_budget_nodes < 1)
        throw std::invalid_argument("base_budget_nodes は1以上である必要があります");

    std::vector<ScreeningRound> rounds;
    std::size_t count = config.candidates;
    std::size_t budget = config.base_budget_nodes;
    rounds.push_back({count, budget});
    while (count > config.keep) {
        // 候補数は eta で割るが、keep を下回らないようにする。
        count = std::max(config.keep, count / config.eta);
        if (budget > std::numeric_limits<std::size_t>::max() / config.eta)
            throw std::invalid_argument("予算の乗算がオーバーフローします");
        budget *= config.eta;
        rounds.push_back({count, budget});
    }
    return rounds;
}

/* {
  "責務": "固定局面スコアの上位 keep 件の式IDを決まった順で返す",
  "処理": [
    "keep の範囲、各スコアの有限性、式IDの非空と非重複を検証する",
    "スコアの降順、同点は式IDの昇順で並べ、先頭 keep 件を返す"
  ],
  "引数": {
    "scores": "候補ごとのスコア",
    "keep": "残す件数"
  },
  "戻り値": "残す式IDの列",
  "副作用": {},
  "エラー": {"std::invalid_argument": "範囲外・非有限・空または重複したIDがあるとき"}
} */
std::vector<std::string> select_survivors(const std::span<const ScreeningScore> scores, const std::size_t keep) {
    if (keep < 1 || keep > scores.size())
        throw std::invalid_argument("keep は1以上かつスコア件数以下である必要があります");

    std::unordered_set<std::string> seen;
    for (const ScreeningScore& item : scores) {
        if (!std::isfinite(item.score))
            throw std::invalid_argument("スコアは有限値である必要があります");
        if (item.formula_id.empty())
            throw std::invalid_argument("式IDは空であってはいけません");
        if (!seen.insert(item.formula_id).second)
            throw std::invalid_argument("式IDが重複しています");
    }

    std::vector<ScreeningScore> sorted(scores.begin(), scores.end());
    // 同点は式IDの昇順にして、実行順や並び順に依存しない結果にする。
    std::sort(sorted.begin(), sorted.end(), [](const ScreeningScore& a, const ScreeningScore& b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.formula_id < b.formula_id;
    });

    std::vector<std::string> survivors;
    survivors.reserve(keep);
    for (std::size_t i = 0; i < keep; ++i)
        survivors.push_back(sorted[i].formula_id);
    return survivors;
}

/* {
  "責務": "段階の結果が昇格の根拠として足りるかを判定する",
  "処理": ["stage が kPairedLeague 以上なら true を返す"],
  "引数": {"stage": "根拠として示す段階"},
  "戻り値": "昇格の根拠に使えるなら true",
  "副作用": {},
  "エラー": {}
} */
bool is_promotion_evidence(const EvaluationStage stage) {
    return static_cast<int>(stage) >= static_cast<int>(EvaluationStage::kPairedLeague);
}

} // namespace kadoka::formula_search
