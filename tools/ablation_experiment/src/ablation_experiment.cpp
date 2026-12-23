#include "kadoka/ablation_experiment/ablation_experiment.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::ablation_experiment {

namespace {

/* {
  "責務": "[require_name: 要素名が空でないことを検査する]",
  "処理": "[1: 空なら例外を送出する]",
  "引数": "[name: 検査する要素名]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[空の名前は std::invalid_argument]"
} */
void require_name(const std::string& name) {
    if (name.empty())
        throw std::invalid_argument("要素名は空にできません");
}

/* {
  "責務": "[require_finite: 性能値が有限であることを検査する]",
  "処理": "[1: NaN または無限大なら例外を送出する]",
  "引数": "[score: 検査する性能値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[非有限値は std::invalid_argument]"
} */
void require_finite(const double score) {
    if (!std::isfinite(score))
        throw std::invalid_argument("性能値は有限値である必要があります");
}

/* {
  "責務": "[Sum: 条件ごとの性能値の合計と件数を保持し、平均を返す内部用の集計器]",
  "フィールド": "[total: 性能値の合計] [count: 加えた件数]",
  "処理": "[1: add で合計と件数を更新する] [2: mean で平均を返す（件数が0なら呼ばない前提）]"
} */
struct Sum {
    // 性能値の合計
    double total = 0.0;
    // 加えた件数
    std::size_t count = 0;

    /* {
      "責務": "[add: 性能値を1件加える]",
      "引数": "[score: 加える性能値（有限値）]",
      "戻り値": "[なし]",
      "副作用": "[合計と件数を更新する]",
      "エラー": "[なし]"
    } */
    void add(const double score) {
        total += score;
        ++count;
    }

    /* {
      "責務": "[mean: 加えた性能値の平均を返す]",
      "処理": "[1: 合計を件数で割る]",
      "引数": "[なし]",
      "戻り値": "[平均値]",
      "副作用": "[なし]",
      "エラー": "[件数が0のときは 0 除算になるため、呼び出し側で件数を確かめる]"
    } */
    [[nodiscard]] double mean() const {
        return total / static_cast<double>(count);
    }
};

} // namespace

/* {
  "責務": "[make_single_removal_conditions: 要素の集合から、基準条件と「一つだけ外した」条件の列を作る]",
  "処理": "[1: 要素が1つ以上あり、名前が空でなく一意か検査する] [2: 全要素を残す基準条件を先頭に置く] [3: 要素ごとに、その要素だけを外した条件を入力順に追加する]",
  "引数": "[elements: 要素名の列]",
  "戻り値": "[conditions: 基準条件を先頭に、外した要素ごとの条件を入力順に並べた列]",
  "副作用": "[なし]",
  "エラー": "[要素が空・名前が空・名前が重複する場合は std::invalid_argument]"
} */
std::vector<AblationCondition> make_single_removal_conditions(std::span<const std::string> elements) {
    if (elements.empty())
        throw std::invalid_argument("実験の要素は1つ以上必要です");

    std::set<std::string> seen;
    for (const std::string& element : elements) {
        require_name(element);
        if (!seen.insert(element).second)
            throw std::invalid_argument("要素名が重複しています: " + element);
    }

    std::vector<AblationCondition> conditions;
    conditions.reserve(elements.size() + 1);

    // 基準条件: 全要素を残す
    AblationCondition baseline;
    baseline.enabled.assign(elements.begin(), elements.end());
    conditions.push_back(std::move(baseline));

    // 一つだけ外した条件を、入力順に作る
    for (const std::string& removed : elements) {
        AblationCondition condition;
        condition.removed = removed;
        for (const std::string& element : elements) {
            if (element != removed)
                condition.enabled.push_back(element);
        }
        conditions.push_back(std::move(condition));
    }
    return conditions;
}

/* {
  "責務": "[summarize_ablation: 実施結果を条件ごとに平均し、外した要素ごとの低下量と実施回数を集計して、低下量の大きい順に並べる]",
  "処理": "[1: 条件を検査する（基準条件は1つ、外した要素名は空でなく重複しない）] [2: 実施結果を検査する（既知の条件に対応し、性能値が有限値）] [3: 基準条件と外した条件の、それぞれの実施回数が1以上か検査する] [4: 基準条件の平均から外した条件の平均を引いて低下量を求める] [5: 低下量の降順、同点は要素名の昇順に並べる]",
  "引数": "[conditions: 実験条件の列] [runs: 実施結果の列（同じ条件に複数回あってよい）]",
  "戻り値": "[effects: 要素ごとの集計結果。低下量の降順、同点は要素名の昇順]",
  "副作用": "[なし]",
  "エラー": "[基準条件が無い・複数ある、外した要素名が空または重複、実施結果が未知の条件を指す、性能値が非有限、実施されていない条件がある場合は std::invalid_argument]"
} */
std::vector<ElementEffect> summarize_ablation(std::span<const AblationCondition> conditions,
                                              std::span<const ConditionRun> runs) {
    // 条件の検査: 基準条件は1つ、外した要素名は空でなく重複しない
    std::set<std::string> removable;
    std::size_t baseline_conditions = 0;
    for (const AblationCondition& condition : conditions) {
        if (!condition.removed) {
            ++baseline_conditions;
            continue;
        }
        require_name(*condition.removed);
        if (!removable.insert(*condition.removed).second)
            throw std::invalid_argument("外した要素の条件が重複しています: " + *condition.removed);
    }
    if (baseline_conditions != 1)
        throw std::invalid_argument("基準条件は1つだけ必要です");

    // 実施結果の検査と集計: 基準条件と、外した要素ごとに分ける
    Sum baseline;
    std::map<std::string, Sum> by_element;
    for (const ConditionRun& run : runs) {
        require_finite(run.score);
        if (!run.removed) {
            baseline.add(run.score);
            continue;
        }
        if (removable.count(*run.removed) == 0)
            throw std::invalid_argument("実施結果が未知の条件を指しています: " + *run.removed);
        by_element[*run.removed].add(run.score);
    }

    // 実施されていない条件が無いか確かめる（0 除算と欠測の防止）
    if (baseline.count == 0)
        throw std::invalid_argument("基準条件の実施結果がありません");
    for (const std::string& element : removable) {
        if (by_element.count(element) == 0)
            throw std::invalid_argument("実施されていない条件があります: " + element);
    }

    // 低下量 = 基準の平均 − 外した時の平均（正なら要素が性能に寄与している）
    std::vector<ElementEffect> effects;
    effects.reserve(by_element.size());
    for (const auto& [element, sum] : by_element) {
        ElementEffect effect;
        effect.element = element;
        effect.drop = baseline.mean() - sum.mean();
        effect.runs = sum.count;
        effects.push_back(std::move(effect));
    }

    // 低下量の降順、同点は要素名の昇順（決定的な並び）
    std::sort(effects.begin(), effects.end(), [](const ElementEffect& lhs, const ElementEffect& rhs) {
        if (lhs.drop != rhs.drop)
            return lhs.drop > rhs.drop;
        return lhs.element < rhs.element;
    });
    return effects;
}

} // namespace kadoka::ablation_experiment
