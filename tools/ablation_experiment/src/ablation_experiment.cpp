#include "kadoka/ablation_experiment/ablation_experiment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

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

namespace {

/* {
  "責務": "[require_factors: 要因実験の要素集合が2以上・上限以下で、名前が空でなく一意か検査する]",
  "処理": "[1: 要素数が 2 以上 kMaxFactorialFactors 以下か確かめる] [2: 各名前が空でないか確かめる] [3: 名前が重複しないか確かめる]",
  "引数": "[factors: 検査する要因の名前の列]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外・空の名前・重複は std::invalid_argument]"
} */
void require_factors(std::span<const std::string> factors) {
    if (factors.size() < 2 || factors.size() > kMaxFactorialFactors)
        throw std::invalid_argument("要因実験の要素数は2以上かつ上限以下である必要があります");
    std::set<std::string> seen;
    for (const std::string& factor : factors) {
        require_name(factor);
        if (!seen.insert(factor).second)
            throw std::invalid_argument("要素名が重複しています: " + factor);
    }
}

/* {
  "責務": "[cell_index: 有効フラグの列を、組み合わせの番号に変換する（ビット j が要素 j の有効）]",
  "処理": "[1: 先頭から順に、有効な要素の桁のビットを立てる]",
  "引数": "[levels: 要素ごとの有効フラグ（入力順）]",
  "戻り値": "[index: 組み合わせの番号]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::size_t cell_index(const std::vector<bool>& levels) {
    std::size_t index = 0;
    for (std::size_t j = 0; j < levels.size(); ++j) {
        if (levels[j])
            index |= (std::size_t{1} << j);
    }
    return index;
}

/* {
  "責務": "[sign: 組み合わせ番号の要素 j が有効なら +1、無効なら −1 を返す（対比の符号）]",
  "処理": "[1: 番号のビット j を見て符号を決める]",
  "引数": "[index: 組み合わせの番号] [j: 要素の番号]",
  "戻り値": "[sign: +1 または −1]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double sign(const std::size_t index, const std::size_t j) {
    return ((index >> j) & 1U) != 0 ? 1.0 : -1.0;
}

} // namespace

/* {
  "責務": "[make_factorial_conditions: 選んだ要素の集合から、全組み合わせ（2^k 条件）を標準順に作る]",
  "処理": "[1: 要素数と名前を検査する] [2: 0 から 2^k−1 の番号ごとに、ビット j が 1 なら要素 j を有効にした条件を作る]",
  "引数": "[factors: 要因実験に選んだ要素名の列]",
  "戻り値": "[conditions: 番号順に並んだ全組み合わせの列]",
  "副作用": "[なし]",
  "エラー": "[要素数が範囲外・名前が空・名前が重複する場合は std::invalid_argument]"
} */
std::vector<FactorialCondition> make_factorial_conditions(std::span<const std::string> factors) {
    require_factors(factors);

    const std::size_t cells = std::size_t{1} << factors.size();
    std::vector<FactorialCondition> conditions;
    conditions.reserve(cells);
    for (std::size_t index = 0; index < cells; ++index) {
        FactorialCondition condition;
        condition.levels.resize(factors.size());
        for (std::size_t j = 0; j < factors.size(); ++j) {
            const bool on = ((index >> j) & 1U) != 0;
            condition.levels[j] = on;
            if (on)
                condition.enabled.push_back(factors[j]);
        }
        conditions.push_back(std::move(condition));
    }
    return conditions;
}

/* {
  "責務": "[summarize_factorial: 要因実験の実施結果を組み合わせごとに平均し、主効果と2要素の交互作用を求める]",
  "処理": "[1: 要素を検査する] [2: 実施結果を検査する（有効フラグ数が一致し、性能値が有限値）] [3: 組み合わせごとに平均を求め、欠測があれば拒否する] [4: 主効果を、符号付きの対比の和を 2^(k−1) で割って求める] [5: 2要素の交互作用を、同じ対比で積の符号を使って求める]",
  "引数": "[factors: 要因実験に選んだ要素名の列] [runs: 実施結果の列（同じ組み合わせに複数回あってよい）]",
  "戻り値": "[summary: 主効果と交互作用の集計結果]",
  "副作用": "[なし]",
  "エラー": "[要素が範囲外・重複・空、有効フラグ数の不一致、性能値が非有限、実施されていない組み合わせがある場合は std::invalid_argument]"
} */
FactorialSummary summarize_factorial(std::span<const std::string> factors, std::span<const FactorialRun> runs) {
    require_factors(factors);
    const std::size_t k = factors.size();
    const std::size_t cells = std::size_t{1} << k;

    // 実施結果の検査と、組み合わせごとの集計
    std::vector<Sum> by_cell(cells);
    for (const FactorialRun& run : runs) {
        require_finite(run.score);
        if (run.levels.size() != k)
            throw std::invalid_argument("有効フラグの数が要素数と一致しません");
        by_cell[cell_index(run.levels)].add(run.score);
    }

    // 欠測の防止: 全組み合わせに実施結果が1件以上必要
    std::vector<double> means(cells, 0.0);
    for (std::size_t index = 0; index < cells; ++index) {
        if (by_cell[index].count == 0)
            throw std::invalid_argument("実施されていない組み合わせがあります");
        means[index] = by_cell[index].mean();
    }

    // 対比の正規化: 2^(k−1)（有効と無効の各半分の差）
    const double scale = 1.0 / static_cast<double>(cells / 2);

    FactorialSummary summary;
    // 主効果 = 有効の組み合わせ群と無効の組み合わせ群の平均差
    for (std::size_t j = 0; j < k; ++j) {
        double contrast = 0.0;
        for (std::size_t index = 0; index < cells; ++index)
            contrast += sign(index, j) * means[index];
        summary.main_effects.push_back(FactorEffect{factors[j], contrast * scale});
    }

    // 交互作用 = 符号の積の対比（片方の主効果の差の半分に相当）
    for (std::size_t a = 0; a < k; ++a) {
        for (std::size_t b = a + 1; b < k; ++b) {
            double contrast = 0.0;
            for (std::size_t index = 0; index < cells; ++index)
                contrast += sign(index, a) * sign(index, b) * means[index];
            summary.interactions.push_back(InteractionEffect{factors[a], factors[b], contrast * scale});
        }
    }
    return summary;
}

namespace {

/* {
  "責務": "[kLoopOrder: loop の段階の順序（Issue #281 の loop の並び）]",
  "補足": "[hypothesis/config から result registry まで。順序の変更は仕様変更として扱う（#281）]"
} */
constexpr std::array<LoopStage, kLoopStageCount> kLoopOrder = {
    LoopStage::HypothesisConfig, LoopStage::TrainBuild,     LoopStage::FixedBenchmark,
    LoopStage::LeagueMatches,    LoopStage::ComputeLatency, LoopStage::ConfidenceCalibration,
    LoopStage::ResultRegistry,
};

} // namespace

bool is_valid_loop_progress(std::span<const LoopStage> completed) {
    // 1: 段階数を超える列は不正
    if (completed.size() > kLoopStageCount)
        return false;
    // 2: 各位置の段階が loop の順序と一致するか
    for (std::size_t i = 0; i < completed.size(); ++i) {
        if (completed[i] != kLoopOrder[i])
            return false;
    }
    return true;
}

std::optional<LoopStage> next_loop_stage(std::span<const LoopStage> completed) {
    if (!is_valid_loop_progress(completed))
        throw std::invalid_argument("loop の段階の順序が不正です");
    // 全段階が完了している
    if (completed.size() == kLoopStageCount)
        return std::nullopt;
    return kLoopOrder[completed.size()];
}

} // namespace kadoka::ablation_experiment
