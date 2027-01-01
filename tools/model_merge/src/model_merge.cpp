#include "kadoka/model_merge/model_merge.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::model_merge {

namespace {

/* {
  "責務": { "require_finite": "値が有限（NaNと無限大でない）ことを検査する" },
  "引数": { "value": "検査する値", "message": "失敗時の理由" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値がNaNまたは無限大" }
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": { "require_all_finite": "パラメータ集合の全要素が有限かを検査する" },
  "引数": { "parameters": "検査する重み" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "NaNまたは無限大を含む" }
} */
void require_all_finite(const ParameterSet& parameters) {
    for (const auto& [name, values] : parameters)
        for (const double value : values)
            require_finite(value, "parameter values must be finite");
}

/* {
  "責務": { "require_same_layout": "2つの重みがパラメータ名と要素数の並びで一致するかを検査する" },
  "処理": ["名前の数を比べる", "名前順に並べた各組の名前と要素数を比べる"],
  "引数": { "base": "基準の重み", "other": "比べる重み" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "名前の数、名前、または要素数が一致しない" }
} */
void require_same_layout(const ParameterSet& base, const ParameterSet& other) {
    if (base.size() != other.size())
        throw std::invalid_argument("parameter names must match the base");
    /* std::mapは名前順のため、先頭から並べて比べる。 */
    auto base_it = base.begin();
    auto other_it = other.begin();
    for (; base_it != base.end(); ++base_it, ++other_it) {
        if (base_it->first != other_it->first)
            throw std::invalid_argument("parameter names must match the base");
        if (base_it->second.size() != other_it->second.size())
            throw std::invalid_argument("parameter sizes must match the base");
    }
}

/* {
  "責務": { "require_coefficient": "係数が0以上1以下の有限値かを検査する" },
  "引数": { "value": "検査する係数" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "NaN、無限大、または範囲外" }
} */
void require_coefficient(const double value) {
    require_finite(value, "coefficient must be finite");
    if (value < 0.0 || value > 1.0)
        throw std::invalid_argument("coefficient must be within [0, 1]");
}

/* {
  "責務": { "require_rate": "勝率が0以上1以下の有限値かを検査する" },
  "引数": { "value": "検査する勝率" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "NaN、無限大、または範囲外" }
} */
void require_rate(const double value) {
    require_finite(value, "benchmark rate must be finite");
    if (value < 0.0 || value > 1.0)
        throw std::invalid_argument("benchmark rate must be within [0, 1]");
}

} /* namespace */

/* {
  "責務": { "task_vector": "specialistの重みからbaseの重みを引いたタスクベクトルを作る" },
  "処理": [
    "baseとspecialistの全値が有限かを検査する",
    "パラメータ名と要素数が一致するかを検査する",
    "要素ごとに specialist - base を計算する"
  ],
  "引数": {
    "base": "同一base由来の基準の重み",
    "specialist": "fine-tune後のspecialistの重み"
  },
  "戻り値": { "vector": "パラメータ名ごとのタスクベクトル" },
  "エラー": { "std::invalid_argument": "NaN・無限大、またはパラメータ名・要素数が一致しない" }
} */
ParameterSet task_vector(const ParameterSet& base, const ParameterSet& specialist) {
    require_all_finite(base);
    require_all_finite(specialist);
    require_same_layout(base, specialist);

    ParameterSet vector;
    for (const auto& [name, base_values] : base) {
        const std::vector<double>& specialist_values = specialist.at(name);
        std::vector<double> diff(base_values.size());
        for (std::size_t i = 0; i < base_values.size(); ++i)
            diff[i] = specialist_values[i] - base_values[i];
        vector.emplace(name, std::move(diff));
    }
    return vector;
}

/* {
  "責務": { "uniform_coefficients": "count個のspecialistに同じ係数1/countを与える既定値を作る" },
  "処理": ["係数を 1 / count で作る"],
  "引数": { "count": "specialistの数（1以上）" },
  "戻り値": { "coefficients": "各specialistの係数。合計は1" },
  "エラー": { "std::invalid_argument": "countが0" },
  "補足": ["係数を1/Nにすると、タスク加算は重みの平均と一致する。1より大きい係数は既定にしない（同じ方向の加算が過大になるため）"]
} */
std::vector<double> uniform_coefficients(const std::size_t count) {
    if (count == 0)
        throw std::invalid_argument("specialist count must be at least 1");
    return std::vector<double>(count, 1.0 / static_cast<double>(count));
}

/* {
  "責務": { "merge_task_arithmetic": "baseに係数付きのタスクベクトルを加えて、統合した重みを作る（Task Arithmetic）" },
  "処理": [
    "specialistが1つ以上あり、係数の数と一致するかを検査する",
    "係数が0以上1以下の有限値かを検査する",
    "baseを複製し、各specialistのタスクベクトルに係数を掛けて加える"
  ],
  "引数": {
    "base": "同一base由来の基準の重み",
    "specialists": "統合するspecialistの重みの列",
    "coefficients": "specialistごとのタスクベクトルの係数（0以上1以下）"
  },
  "戻り値": { "merged": "統合後の重み" },
  "エラー": { "std::invalid_argument": "specialistが0、係数の数や範囲が不正、またはbaseと層構成が一致しない" },
  "補足": ["統合後の重みは、個々のspecialistの再評価を必ず通す。統合だけで性能を保証しない"]
} */
ParameterSet merge_task_arithmetic(const ParameterSet& base, std::span<const ParameterSet> specialists,
                                   std::span<const double> coefficients) {
    if (specialists.empty())
        throw std::invalid_argument("at least one specialist is required");
    if (coefficients.size() != specialists.size())
        throw std::invalid_argument("coefficient count must match specialist count");
    for (const double coefficient : coefficients)
        require_coefficient(coefficient);

    ParameterSet merged = base;
    for (std::size_t k = 0; k < specialists.size(); ++k) {
        /* task_vectorが基準との層構成と有限性を検査する。 */
        const ParameterSet tau = task_vector(base, specialists[k]);
        for (auto& [name, values] : merged) {
            const std::vector<double>& diff = tau.at(name);
            for (std::size_t i = 0; i < values.size(); ++i)
                values[i] += coefficients[k] * diff[i];
        }
    }
    return merged;
}

/* {
  "責務": { "ensemble_average": "複数モデルの出力（policyや評価値）を要素ごとに平均する" },
  "処理": ["出力が1つ以上あり、要素数が揃うかを検査する", "全値が有限かを検査する", "要素ごとに平均する"],
  "引数": { "member_outputs": "各モデルの出力ベクトル" },
  "戻り値": { "average": "要素ごとの平均" },
  "エラー": { "std::invalid_argument": "出力が0、要素数が不一致、またはNaN・無限大" }
} */
std::vector<double> ensemble_average(std::span<const std::vector<double>> member_outputs) {
    if (member_outputs.empty())
        throw std::invalid_argument("at least one member output is required");
    const std::size_t size = member_outputs.front().size();
    std::vector<double> average(size, 0.0);
    for (const auto& output : member_outputs) {
        if (output.size() != size)
            throw std::invalid_argument("member output sizes must match");
        for (std::size_t i = 0; i < size; ++i) {
            require_finite(output[i], "member output values must be finite");
            average[i] += output[i];
        }
    }
    const double count = static_cast<double>(member_outputs.size());
    for (double& value : average)
        value /= count;
    return average;
}

/* {
  "責務": { "select_specialist": "Meta-selectorのスコアが最大のspecialistの位置を返す" },
  "処理": ["スコアが1つ以上あり、全て有限かを検査する", "最大値の位置を求める", "同点なら位置の小さい方を選ぶ"],
  "引数": { "selector_scores": "specialistごとの選択スコア" },
  "戻り値": { "index": "選んだspecialistの位置（0から）" },
  "エラー": { "std::invalid_argument": "スコアが0件、またはNaN・無限大" }
} */
std::size_t select_specialist(std::span<const double> selector_scores) {
    if (selector_scores.empty())
        throw std::invalid_argument("at least one selector score is required");
    std::size_t best = 0;
    for (std::size_t i = 0; i < selector_scores.size(); ++i) {
        require_finite(selector_scores[i], "selector scores must be finite");
        /* 厳密に大きい時だけ更新するため、同点は先頭の位置を残す。 */
        if (selector_scores[i] > selector_scores[best])
            best = i;
    }
    return best;
}

/* {
  "責務": { "forward_passes": "1回の着手決定でかかるニューラルネットのforward回数を、方式ごとに数える" },
  "処理": [
    "specialistの数と選択器の回数が1以上かを検査する",
    "merge は統合モデルの1回とする",
    "ensemble は specialistの数だけ呼ぶ",
    "meta-selector は選択器の回数と選ばれたspecialistの1回の合計とする"
  ],
  "引数": {
    "method": "組み合わせ方式",
    "specialist_count": "specialistの数",
    "selector_passes": "Meta-selectorの選択器1回あたりのforward回数"
  },
  "戻り値": { "passes": "1回の着手決定に必要なforward回数" },
  "エラー": { "std::invalid_argument": "specialistの数または選択器の回数が0" },
  "補足": ["同一計算量の比較では、この回数を予算として揃える。余った予算の使い方（探索量など）は比較ハーネスの責務で、未実装（依存: 探索ランナー）"]
} */
std::size_t forward_passes(const CombinationMethod method, const std::size_t specialist_count,
                           const std::size_t selector_passes) {
    if (specialist_count == 0)
        throw std::invalid_argument("specialist count must be at least 1");
    if (selector_passes == 0)
        throw std::invalid_argument("selector passes must be at least 1");
    switch (method) {
    case CombinationMethod::kMerge:
        /* 統合後の重みは1つなので、1回のforwardで済む。 */
        return 1;
    case CombinationMethod::kEnsemble:
        return specialist_count;
    case CombinationMethod::kMetaSelector:
        return selector_passes + 1;
    }
    throw std::invalid_argument("unknown combination method");
}

/* {
  "責務": { "detect_destructive_interference": "統合後の再評価結果から、specialistごとの破壊的干渉を判定する" },
  "処理": [
    "許容幅が0以上の有限値かを検査する",
    "各specialistの単独勝率と統合後勝率が0以上1以下かを検査する",
    "統合後の再評価が無いspecialistを拒否する",
    "統合後から単独を引いた差が許容幅を下回るなら破壊的干渉とする"
  ],
  "引数": {
    "scores": "specialistごとの単独勝率と統合後の再評価勝率",
    "tolerance": "許容する性能低下の幅（0以上。呼び出し側が決める）"
  },
  "戻り値": { "findings": "scoresと同じ順の判定結果" },
  "エラー": { "std::invalid_argument": "統合後の再評価が無い、許容幅や勝率が範囲外、またはspecialist名が空" },
  "補足": ["統合後の再評価は必須。再評価が無いまま統合を採用しない"]
} */
std::vector<InterferenceFinding> detect_destructive_interference(std::span<const SpecialistScore> scores,
                                                                 const double tolerance) {
    require_finite(tolerance, "tolerance must be finite");
    if (tolerance < 0.0)
        throw std::invalid_argument("tolerance must be 0 or more");

    std::vector<InterferenceFinding> findings;
    findings.reserve(scores.size());
    for (const SpecialistScore& score : scores) {
        if (score.specialist.empty())
            throw std::invalid_argument("specialist name must not be empty");
        require_rate(score.standalone);
        if (!score.after_merge.has_value())
            throw std::invalid_argument("re-evaluation after merge is required for every specialist");
        require_rate(*score.after_merge);

        const double delta = *score.after_merge - score.standalone;
        findings.push_back(InterferenceFinding{
            .specialist = score.specialist,
            .delta = delta,
            .destructive = delta < -tolerance,
        });
    }
    return findings;
}

/* {
  "責務": { "adjust_coefficients": "破壊的干渉の結果から、次の統合の係数を調整する" },
  "処理": [
    "判定結果と係数の数が一致し、係数が0以上1以下かを検査する",
    "stepが0より大きく1以下かを検査する",
    "破壊的干渉の係数は (1 - step) 倍する",
    "性能が下がらなかった係数は step だけ1へ近づける",
    "低下が許容幅内の係数は変えない"
  ],
  "引数": {
    "coefficients": "現在の係数",
    "findings": "detect_destructive_interferenceの判定結果（係数と同じ順）",
    "step": "1回の調整の大きさ（0より大きく1以下）"
  },
  "戻り値": { "adjusted": "調整後の係数（0以上1以下）" },
  "エラー": { "std::invalid_argument": "係数と判定の数が不一致、係数やstepが範囲外" },
  "補足": ["係数が0のspecialistは、性能が下がらない限り step ずつ1へ近づくため、0から回復できる"]
} */
std::vector<double> adjust_coefficients(std::span<const double> coefficients,
                                        std::span<const InterferenceFinding> findings, const double step) {
    if (coefficients.size() != findings.size())
        throw std::invalid_argument("coefficient count must match finding count");
    require_finite(step, "step must be finite");
    if (step <= 0.0 || step > 1.0)
        throw std::invalid_argument("step must be within (0, 1]");

    std::vector<double> adjusted;
    adjusted.reserve(coefficients.size());
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        require_coefficient(coefficients[i]);
        const InterferenceFinding& finding = findings[i];
        if (finding.destructive) {
            /* 破壊的干渉を起こした係数は小さくする。 */
            adjusted.push_back(coefficients[i] * (1.0 - step));
        } else if (finding.delta >= 0.0) {
            /* 性能が下がらなかった係数は、1へ近づける。 */
            adjusted.push_back(coefficients[i] + step * (1.0 - coefficients[i]));
        } else {
            /* 低下が許容幅内なら、係数は変えない。 */
            adjusted.push_back(coefficients[i]);
        }
    }
    return adjusted;
}

} /* namespace kadoka::model_merge */
