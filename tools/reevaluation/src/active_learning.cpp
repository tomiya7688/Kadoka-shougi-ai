#include "kadoka/reevaluation/active_learning.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <tuple>

namespace kadoka::reevaluation {

/* {
  "責務": "行動が異なる評価器の組の割合を計算する",
  "処理": ["1: 入力を検証して行動ごとに数える", "2: 一致する組の割合を1から引く"],
  "引数": {"actions": "評価器ごとの行動"},
  "戻り値": "0から1の不一致",
  "エラー": "2件未満または空文字はstd::invalid_argument"
} */
double action_disagreement(const std::span<const std::string> actions) {
    if (actions.size() < 2)
        throw std::invalid_argument("disagreement requires at least two actions");
    std::map<std::string, std::size_t> counts;
    for (const std::string& action : actions) {
        if (action.empty())
            throw std::invalid_argument("action must not be empty");
        ++counts[action];
    }
    double agreeing_pairs = 0.0;
    for (const auto& [action, count] : counts)
        agreeing_pairs += static_cast<double>(count) * static_cast<double>(count - 1);
    const double total = static_cast<double>(actions.size()) * static_cast<double>(actions.size() - 1);
    return std::clamp(1.0 - agreeing_pairs / total, 0.0, 1.0);
}

/* {
  "責務": "基準ratingに対するElo期待勝率を重みにする",
  "処理": ["1: 有限性を確かめる", "2: Elo式（尺度400）で計算する"],
  "引数": {"source_rating": "出典rating", "reference_rating": "基準rating"},
  "戻り値": "0から1の重み",
  "エラー": "非有限はstd::invalid_argument"
} */
double source_rating_weight(const double source_rating, const double reference_rating) {
    if (!std::isfinite(source_rating) || !std::isfinite(reference_rating))
        throw std::invalid_argument("ratings must be finite");
    return 1.0 / (1.0 + std::pow(10.0, (reference_rating - source_rating) / 400.0));
}

/* {
  "責務": "優先度順に難例を決定論的に選ぶ",
  "処理": ["1: 依頼と重複を検査する", "2: indexを並べ替える", "3: count件に切り詰める"],
  "引数": {"requests": "候補", "count": "最大選択数"},
  "戻り値": "元配列index",
  "エラー": "契約違反と重複はstd::invalid_argument"
} */
std::vector<std::size_t> select_hard_examples(const std::span<const ReevaluationRequest> requests,
                                              const std::size_t count) {
    /* {
      "責務": "依頼の同一性を判定する順序付きキーを作る",
      "処理": ["1: SampleKeyの4項目を参照の組にする"],
      "引数": {"index": "依頼の元配列index"},
      "戻り値": "比較用の組"
    } */
    const auto key_of = [&requests](const std::size_t index) {
        const SampleKey& key = requests[index].key;
        return std::tie(key.game, key.dataset_id, key.dataset_revision, key.sample_id);
    };
    std::set<std::tuple<std::string, std::string, std::string, std::string>> seen;
    for (std::size_t index = 0; index < requests.size(); ++index) {
        validate_request(requests[index]);
        if (!seen.emplace(key_of(index)).second)
            throw std::invalid_argument("sample keys must be unique");
    }
    std::vector<std::size_t> order(requests.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    /* {
      "責務": "難例の順序を決める",
      "処理": ["1: 優先度の降順で比べる", "2: 同点はキーの昇順にする"],
      "引数": {"left": "左のindex", "right": "右のindex"},
      "戻り値": "左を先にするならtrue"
    } */
    std::sort(order.begin(), order.end(), [&](const std::size_t left, const std::size_t right) {
        if (requests[left].priority != requests[right].priority)
            return requests[left].priority > requests[right].priority;
        return key_of(left) < key_of(right);
    });
    order.resize(std::min(count, order.size()));
    return order;
}

/* {
  "責務": "得点差の割合を信頼度にする",
  "処理": ["1: 有限性と順序を確かめる", "2: 割合を根拠として返す"],
  "引数": {"sample": "候補の得点"},
  "戻り値": "共通の信頼度根拠",
  "エラー": "非有限・順序違反はstd::invalid_argument"
} */
ReevaluationEvidence ScoreMarginConfidenceAdapter::adapt(const ScoreMarginSample& sample) const {
    const double range = sample.best_score - sample.worst_score;
    if (!std::isfinite(sample.second_score) || !std::isfinite(range) || sample.second_score > sample.best_score ||
        sample.second_score < sample.worst_score)
        throw std::invalid_argument("scores must be finite and ordered best >= second >= worst");
    const double confidence = range > 0.0 ? (sample.best_score - sample.second_score) / range : 0.0;
    ReevaluationEvidence evidence{confidence, 1.0 - confidence, std::nullopt, 1};
    validate_evidence(evidence);
    return evidence;
}

/* {
  "責務": "仮定局面の一致割合を信頼度にする",
  "処理": ["1: 件数を確かめる", "2: 継起の法則で推定して返す"],
  "引数": {"sample": "仮定局面の集計"},
  "戻り値": "共通の信頼度根拠",
  "エラー": "件数が不正ならstd::invalid_argument"
} */
ReevaluationEvidence DeterminizationConfidenceAdapter::adapt(const DeterminizationSample& sample) const {
    if (sample.sampled_worlds == 0 || sample.agreeing_worlds > sample.sampled_worlds)
        throw std::invalid_argument("determinization counts are invalid");
    const double confidence =
        (static_cast<double>(sample.agreeing_worlds) + 1.0) / (static_cast<double>(sample.sampled_worlds) + 2.0);
    ReevaluationEvidence evidence{confidence, 1.0 - confidence, std::nullopt, 1};
    validate_evidence(evidence);
    return evidence;
}

} /* namespace kadoka::reevaluation */
