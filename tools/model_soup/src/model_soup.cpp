#include "kadoka/training/model_soup.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::training {
namespace {

/*
{
  "責務": {
    "SplitCandidates": "検査済みの候補を、平均に入れる通常候補とHall of Fame候補に分けて保持する"
  },
  "フィールド": {
    "members": "平均に入れる通常候補。ID順",
    "preserved": "平均から除外してそのまま残すHall of Fame候補。ID順"
  }
}
*/
struct SplitCandidates {
    std::vector<const SoupCandidate*> members;
    std::vector<const SoupCandidate*> preserved;
};

/*
{
  "責務": {
    "split_candidates": "統合候補の不備を検査し、通常候補とHall of Fame候補に分ける"
  },
  "処理": [
    "候補が空でないこと、設定の識別子と要素数が全候補で揃っていることを確認する",
    "IDが空でなく重複しないこと、重みが有限であることを確認する",
    "hall_of_fame の真偽で振り分け、各組をID順に並べる",
    "通常候補が1件以上あることを確認する"
  ],
  "引数": {
    "candidates": "統合候補"
  },
  "戻り値": {
    "split": "検査済みの振り分け結果"
  },
  "エラー": {
    "invalid_argument": "候補が空、config_hashが空、IDが空または重複、設定の識別子が不一致、要素数が不一致または0、値が有限でない、通常候補が0件"
  }
}
*/
SplitCandidates split_candidates(std::span<const SoupCandidate> candidates) {
    if (candidates.empty()) {
        throw std::invalid_argument("model soup candidates must not be empty");
    }
    const std::string& config_hash = candidates.front().config_hash;
    if (config_hash.empty()) {
        throw std::invalid_argument("model soup config_hash must not be empty");
    }
    const std::size_t width = candidates.front().weights.size();
    if (width == 0) {
        throw std::invalid_argument("model soup weights must not be empty");
    }

    std::set<std::string> ids;
    SplitCandidates split;
    for (const SoupCandidate& candidate : candidates) {
        if (candidate.id.empty()) {
            throw std::invalid_argument("model soup candidate id must not be empty");
        }
        if (!ids.insert(candidate.id).second) {
            throw std::invalid_argument("model soup candidate id must be unique: " + candidate.id);
        }
        if (candidate.config_hash != config_hash) {
            throw std::invalid_argument("model soup config_hash must match across candidates: " + candidate.id);
        }
        if (candidate.weights.size() != width) {
            throw std::invalid_argument("model soup weight size must match across candidates: " + candidate.id);
        }
        for (double value : candidate.weights) {
            if (!std::isfinite(value)) {
                throw std::invalid_argument("model soup weights must be finite: " + candidate.id);
            }
        }
        if (candidate.hall_of_fame) {
            split.preserved.push_back(&candidate);
        } else {
            split.members.push_back(&candidate);
        }
    }
    if (split.members.empty()) {
        throw std::invalid_argument("model soup needs at least one non-hall-of-fame candidate");
    }

    /* ID順に並べ、入力の順序に依らない結果にする。 */
    const auto by_id = [](const SoupCandidate* a, const SoupCandidate* b) { return a->id < b->id; };
    std::sort(split.members.begin(), split.members.end(), by_id);
    std::sort(split.preserved.begin(), split.preserved.end(), by_id);
    return split;
}

/*
{
  "責務": {
    "mean_of": "指定した候補の重みを要素ごとに算術平均する"
  },
  "処理": [
    "先頭の候補の要素数を基準に、各要素の総和を指定順に求める",
    "総和を候補数で割る"
  ],
  "引数": {
    "members": "平均を取る候補（空は不可。要素数は全候補で一致していること）"
  },
  "戻り値": {
    "mean": "要素ごとの平均重み"
  }
}
*/
std::vector<double> mean_of(const std::vector<const SoupCandidate*>& members) {
    std::vector<double> mean(members.front()->weights.size(), 0.0);
    for (const SoupCandidate* member : members) {
        for (std::size_t i = 0; i < mean.size(); ++i) {
            mean[i] += member->weights[i];
        }
    }
    const double count = static_cast<double>(members.size());
    for (double& value : mean) {
        value /= count;
    }
    return mean;
}

/*
{
  "責務": {
    "l2_distance": "2つの重みのユークリッド距離を求める"
  },
  "引数": {
    "a": "比較元の重み",
    "b": "比較先の重み（aと要素数が一致していること）"
  },
  "戻り値": {
    "distance": "L2距離"
  }
}
*/
double l2_distance(const std::vector<double>& a, const std::vector<double>& b) {
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const double diff = a[i] - b[i];
        sum += diff * diff;
    }
    return std::sqrt(sum);
}

/*
{
  "責務": {
    "fill_result": "統合後の重みと統合元・Hall of Fame個体の記録を結果へ書き込む"
  },
  "処理": [
    "統合元をID順に並べ、そのIDを記録する",
    "各統合元と統合後の重みとのL2距離を記録する",
    "Hall of Fame候補のIDをID順に記録する"
  ],
  "引数": {
    "result": "書き込み先の結果（weightsは設定済みであること）",
    "ingredients": "統合に使った候補",
    "preserved": "平均から除外して残す候補"
  },
  "副作用": {
    "result": "ingredient_ids・distance_to_soup・preserved_hall_of_fame_idsを書き込む"
  }
}
*/
void fill_result(SoupResult& result, std::vector<const SoupCandidate*> ingredients,
                 const std::vector<const SoupCandidate*>& preserved) {
    std::sort(ingredients.begin(), ingredients.end(),
              [](const SoupCandidate* a, const SoupCandidate* b) { return a->id < b->id; });
    for (const SoupCandidate* ingredient : ingredients) {
        result.ingredient_ids.push_back(ingredient->id);
        result.distance_to_soup.push_back(l2_distance(ingredient->weights, result.weights));
    }
    for (const SoupCandidate* kept : preserved) {
        result.preserved_hall_of_fame_ids.push_back(kept->id);
    }
}

/*
{
  "責務": {
    "checked_score": "評価関数の戻り値が有限であることを確認し、評価回数を1増やす"
  },
  "引数": {
    "value": "評価関数の戻り値",
    "count": "評価回数。呼び出しごとに1増やす"
  },
  "戻り値": {
    "score": "検査済みの評価値"
  },
  "エラー": {
    "runtime_error": "評価値が有限でない場合"
  },
  "副作用": {
    "count": "評価回数を1増やす"
  }
}
*/
double checked_score(double value, std::size_t& count) {
    ++count;
    if (!std::isfinite(value)) {
        throw std::runtime_error("model soup evaluation must return a finite score");
    }
    return value;
}

} /* namespace */

/*
{
  "責務": {
    "uniform_soup": "通常候補（Hall of Fame以外）の重みを等しい重みで平均する"
  },
  "処理": [
    "候補を検査し、Hall of Fame個体を平均の対象から外して結果へ残す",
    "残りの候補をID順に並べ、要素ごとに算術平均を取る",
    "各統合元と統合後の重みとのL2距離を求める"
  ],
  "引数": {
    "candidates": "統合候補。空は不可。通常候補は1件以上必要"
  },
  "戻り値": {
    "result": "統合後の重みと統合の記録。soup_scoreは空、evaluation_countは0"
  },
  "エラー": {
    "invalid_argument": "候補が空、IDが空または重複、設定の識別子が空または不一致、要素数が不一致、値が有限でない、通常候補が0件"
  },
  "補足": [
    "入力の順序に依らず同じ結果になる（ID順に平均する）"
  ]
}
*/
SoupResult uniform_soup(std::span<const SoupCandidate> candidates) {
    const SplitCandidates split = split_candidates(candidates);
    SoupResult result;
    result.weights = mean_of(split.members);
    fill_result(result, split.members, split.preserved);
    return result;
}

/*
{
  "責務": {
    "greedy_soup": "評価値の高い順に候補を1つずつ加え、評価値が上がる時だけ平均に残す"
  },
  "処理": [
    "候補を検査し、Hall of Fame個体を平均の対象から外して結果へ残す",
    "通常候補を1件ずつ評価し、評価値の高い順（同点はID順）に並べる",
    "最良の候補を初期の統合集合にする",
    "次の候補を加えた平均を評価し、評価値が現在の統合より大きい時だけ統合集合へ残す",
    "最終的な統合集合の平均と評価値を結果にする"
  ],
  "引数": {
    "candidates": "統合候補。空は不可。通常候補は1件以上必要",
    "evaluate": "重みを受け取り、大きいほど良い有限の評価値を返す関数（検証データ上の評価などを呼び出し側が与える）"
  },
  "戻り値": {
    "result": "統合後の重み、採用した候補、最終評価値、評価回数"
  },
  "エラー": {
    "invalid_argument": "uniform_soupと同じ入力の不備",
    "runtime_error": "評価関数が有限でない値を返した場合"
  },
  "補足": [
    "同点の候補は統合集合に加えない。平均で個性を減らす方向の変更を、評価上の利益がない限り行わないため",
    "評価関数の中身（calibration・league strength・diversity）は呼び出し側の責務である"
  ]
}
*/
SoupResult greedy_soup(std::span<const SoupCandidate> candidates,
                       const std::function<double(std::span<const double>)>& evaluate) {
    const SplitCandidates split = split_candidates(candidates);
    SoupResult result;

    /* 通常候補を1件ずつ評価し、評価値の高い順（同点はID順）に並べる。 */
    std::vector<std::pair<double, const SoupCandidate*>> scored;
    scored.reserve(split.members.size());
    for (const SoupCandidate* member : split.members) {
        scored.emplace_back(checked_score(evaluate(member->weights), result.evaluation_count), member);
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) {
            return a.first > b.first;
        }
        return a.second->id < b.second->id;
    });

    /* 最良の候補から始め、評価が上がる候補だけを統合集合に残す。 */
    std::vector<const SoupCandidate*> selected{scored.front().second};
    double best = scored.front().first;
    for (std::size_t i = 1; i < scored.size(); ++i) {
        std::vector<const SoupCandidate*> trial = selected;
        trial.push_back(scored[i].second);
        const std::vector<double> trial_weights = mean_of(trial);
        const double score = checked_score(evaluate(trial_weights), result.evaluation_count);
        if (score > best) {
            selected = std::move(trial);
            best = score;
        }
    }

    result.weights = mean_of(selected);
    result.soup_score = best;
    fill_result(result, selected, split.preserved);
    return result;
}

DiversityLossVerdict judge_diversity_loss(double before_normalized_entropy, double after_normalized_entropy,
                                          double max_allowed_drop) {
    const auto in_unit_range = [](double value) { return std::isfinite(value) && value >= 0.0 && value <= 1.0; };
    if (!in_unit_range(before_normalized_entropy) || !in_unit_range(after_normalized_entropy)) {
        throw std::invalid_argument("normalized entropy must be finite and within [0, 1]");
    }
    if (!in_unit_range(max_allowed_drop)) {
        throw std::invalid_argument("max_allowed_drop must be finite and within [0, 1]");
    }

    DiversityLossVerdict verdict;
    verdict.drop = before_normalized_entropy - after_normalized_entropy;
    verdict.accepted = verdict.drop <= max_allowed_drop;
    return verdict;
}

} /* namespace kadoka::training */
