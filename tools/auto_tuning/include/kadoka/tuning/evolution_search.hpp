#pragma once

#include "kadoka/tuning/auto_tuning.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::tuning {

/* {
  "責務": "FitnessComponents: 1候補の評価を league rating・robustness・diversity の3指標で保持する",
  "フィールド": {
    "rating": "league rating を呼び出し側が0から1に正規化した値",
    "robustness": "複数の対局条件・局面集合での最悪側の成績（0から1）",
    "diversity": "他の候補と振る舞いが異なる度合い（0から1）"
  },
  "補足": "3指標の尺度を揃えるのは呼び出し側の責務。範囲外の値は combine_fitness が拒否する"
} */
struct FitnessComponents {
    double rating = 0.0;
    double robustness = 0.0;
    double diversity = 0.0;
};

/* {
  "責務": "FitnessWeights: 3指標を合成する重みを保持する（0以上で、合計が正であること）",
  "フィールド": {
    "rating": "league rating の重み",
    "robustness": "robustness の重み",
    "diversity": "diversity の重み"
  },
  "補足": "重みに既定値は置かない。呼び出し側が実験の目的に応じて決める"
} */
struct FitnessWeights {
    double rating = 0.0;
    double robustness = 0.0;
    double diversity = 0.0;
};

/* {
  "責務": "combine_fitness: 3指標を重みの平均で合成し、0から1の適応度を求める（大きいほど良い）",
  "処理": ["1: 指標が有限で0以上1以下か確かめる", "2: 重みが有限で0以上、合計が正か確かめる", "3: 重み付き和を重みの合計で割る"],
  "引数": {"components": "合成する3指標", "weights": "3指標の重み"},
  "戻り値": "適応度（0から1）",
  "副作用": "なし",
  "エラー": "指標または重みが不正なら std::invalid_argument"
} */
double combine_fitness(const FitnessComponents& components, const FitnessWeights& weights);

/* {
  "責務": "robustness_from_scores: 複数の対局条件・局面集合での成績から、最悪側の成績を robustness として求める",
  "処理": ["1: 成績が空でないか確かめる", "2: 各成績が有限で0以上1以下か確かめる", "3: 最小値を返す"],
  "引数": {"scores": "対局条件ごと・局面集合ごとの成績（0から1）"},
  "戻り値": "robustness（0から1。最悪側の成績）",
  "副作用": "なし",
  "エラー": "成績が空、または範囲外・非有限なら std::invalid_argument"
} */
double robustness_from_scores(std::span<const double> scores);

/* {
  "責務": "EvolutionTarget: Issue #249 の対象の7項目（進化で最適化する構成の種類）を表す",
  "補足": "型は対象の選定を強制しない。読み込み経路（#205 の manifest、#213 の Orchestrator）が未実装のため、値の接続は行わない"
} */
enum class EvolutionTarget {
    EvaluationWeights,
    SearchConstants,
    MoveOrderingWeights,
    OrchestratorThresholds,
    Randomizer,
    OpeningSelectionMixture,
    SpecialistRouting,
};

/* {
  "責務": "evolution_target_name: 進化の対象を表示用の名前に変える",
  "処理": ["1: 対象ごとの名前を返す"],
  "引数": {"target": "対象"},
  "戻り値": "Issue #249 の表記に合わせた名前（英語）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view evolution_target_name(EvolutionTarget target);

/* {
  "責務": "EvolutionOptions: 進化探索の個体数・子の数・突然変異幅・交叉率を保持する",
  "フィールド": {
    "population_size": "親の個体数 mu（1以上）",
    "offspring_count": "1世代で作る子の数 lambda（1以上）",
    "initial_step": "初期の突然変異幅（正規化空間の単位。0より大きく1以下）",
    "min_step": "突然変異幅の下限（0より大きく、initial_step 以下）",
    "max_step": "突然変異幅の上限（initial_step 以上、1以下）",
    "crossover_rate": "各遺伝子を第2親から取る確率（0以上1以下）"
  },
  "補足": "既定値は持たない。0のままだと検証で拒否されるため、呼び出し側が必ず決める"
} */
struct EvolutionOptions {
    std::size_t population_size = 0;
    std::size_t offspring_count = 0;
    double initial_step = 0.0;
    double min_step = 0.0;
    double max_step = 0.0;
    double crossover_rate = 0.0;
};

/* {
  "責務": "EvolutionResult: 探索中に得た最良の候補と、その適応度を表す",
  "フィールド": {
    "candidate": "最良候補（values はパラメータの実際の単位。index は試行全体で一意）",
    "objective": "適応度（combine_fitness の値。大きいほど良い）"
  }
} */
struct EvolutionResult {
    CandidateConfig candidate;
    double objective = 0.0;
};

/* {
  "責務": "validate_evolution_options: 進化探索の設定が有効か確認する",
  "処理": ["1: 個体数と子の数が1以上か確かめる", "2: 突然変異幅が 0 < min_step <= initial_step <= max_step <= 1 の有限値か確かめる", "3: 交叉率が0以上1以下か確かめる"],
  "引数": {"options": "検査する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら std::invalid_argument"
} */
void validate_evolution_options(const EvolutionOptions& options);

/* {
  "責務": "EvolutionSearch: 親の集団から子を作り、評価結果で選抜を繰り返す進化探索を提供する。(mu+lambda) の選抜で最良を失わず、1/5成功則で突然変異幅を調整する",
  "処理": [
    "1: ask で、初回は親を一様に抽選し、2回目以降は親から交叉と突然変異で子を作る",
    "2: tell で評価結果を受け取り、1/5成功則で突然変異幅を調整する（初回の評価は除く）",
    "3: 親と子を適応度の高い順に並べ、上位 population_size 個を次の親にする",
    "4: 試行全体の最良を更新する"
  ],
  "引数": {"space": "探索空間（パラメータの範囲）", "options": "進化探索の設定", "seed": "乱数初期値（同じ値なら同じ候補列になる）"},
  "戻り値": "なし（コンストラクタ）",
  "副作用": "ask と tell の状態（乱数、親、突然変異幅）を変える",
  "エラー": "探索空間または設定が不正なら std::invalid_argument"
} */
class EvolutionSearch {
  public:
    EvolutionSearch(ParameterSpace space, EvolutionOptions options, std::uint64_t seed);

    /* {
      "責務": "ask: 次の世代の候補を作り、評価を待つ",
      "処理": ["1: 前の世代の評価が済んでいないか確かめる", "2: 親が無ければ population_size 個を一様に抽選する", "3: 親があれば offspring_count 個の子を作る", "4: 値を実際の単位に写して返す"],
      "引数": {},
      "戻り値": "候補の一覧（index は試行全体で連番）",
      "副作用": "乱数の状態と待機中の候補を変える",
      "エラー": "tell されていない候補が残っている時は std::logic_error"
    } */
    std::vector<CandidateConfig> ask();

    /* {
      "責務": "tell: 直前の ask で作った候補の適応度を受け取り、選抜と突然変異幅の調整を行う",
      "処理": ["1: 待機中の候補があるか確かめる", "2: 結果が待機中の候補と1対1に対応し、適応度が有限か確かめる", "3: 初回以外は1/5成功則で突然変異幅を調整する", "4: 試行全体の最良を更新する", "5: 親と子を適応度順に並べ、上位を次の親にする"],
      "引数": {"results": "待機中の候補それぞれの適応度"},
      "戻り値": "なし",
      "副作用": "親・突然変異幅・最良の状態を変える",
      "エラー": "待機中の候補が無い時は std::logic_error。結果の数・index・適応度が不正なら std::invalid_argument"
    } */
    void tell(std::span<const ObjectiveResult> results);

    /* {
      "責務": "best: これまでの試行で最も適応度が高かった候補を返す",
      "処理": ["1: 最良を保持しているか確かめる", "2: 保持していれば候補と適応度を返す"],
      "引数": {},
      "戻り値": "最良の候補。まだ tell が無ければ nullopt",
      "副作用": "なし",
      "エラー": "なし"
    } */
    std::optional<EvolutionResult> best() const;

    /* {
      "責務": "generation: 完了した世代の数（tell が成功した回数）を返す",
      "処理": ["1: 完了回数を返す"],
      "引数": {},
      "戻り値": "完了した世代数",
      "副作用": "なし",
      "エラー": "なし"
    } */
    std::size_t generation() const;

    /* {
      "責務": "step_size: 現在の突然変異幅（正規化空間の単位）を返す",
      "処理": ["1: 現在の値を返す"],
      "引数": {},
      "戻り値": "突然変異幅",
      "副作用": "なし",
      "エラー": "なし"
    } */
    double step_size() const;

  private:
    /* {
      "責務": "Individual: 1個体の遺伝子（正規化空間の[0,1]の値）と適応度を保持する",
      "フィールド": {
        "index": "試行全体で一意な候補 index",
        "genes": "パラメータ空間の順に並んだ正規化値",
        "objective": "適応度（tell で設定する。未評価の間は0）"
      }
    } */
    struct Individual {
        std::size_t index = 0;
        std::vector<double> genes;
        double objective = 0.0;
    };

    /* {
      "責務": "make_individual: 親から交叉と突然変異で子を1個作る。親が無ければ一様な乱数で作る",
      "処理": ["1: 親が無ければ各遺伝子を[0,1)で抽選する", "2: 親が有れば2つの親を抽選し、遺伝子ごとに交叉率で第2親の値を取る", "3: 各遺伝子に正規分布の突然変異を加え、[0,1]に収める"],
      "引数": {"parents_exist": "親が存在するか"},
      "戻り値": "作った個体（index は未設定。呼び出し側が付ける）",
      "副作用": "乱数の状態を変える",
      "エラー": "なし"
    } */
    Individual make_individual(bool parents_exist);

    /* {
      "責務": "to_candidate: 個体の正規化値を、パラメータの実際の単位に写した候補にする",
      "処理": ["1: 各パラメータの範囲で正規化値を線形に写す"],
      "引数": {"individual": "写す個体"},
      "戻り値": "候補（index は個体の index）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    CandidateConfig to_candidate(const Individual& individual) const;

    /* {
      "責務": "adapt_step: 1/5成功則で、成功率が1/5より高ければ突然変異幅を広げ、低ければ狭める",
      "処理": ["1: 成功数を子の数と比べ、5倍した値で判定する", "2: 高ければ step を 1/0.82 倍（上限 max_step）、低ければ 0.82 倍（下限 min_step）にする"],
      "引数": {"successes": "親の最良を上回った子の数", "trials": "評価した子の数（1以上）"},
      "戻り値": "なし",
      "副作用": "step_ を変える",
      "エラー": "なし"
    } */
    void adapt_step(std::size_t successes, std::size_t trials);

    ParameterSpace space_;
    EvolutionOptions options_;
    std::mt19937_64 engine_;
    std::vector<Individual> parents_;
    std::vector<Individual> pending_;
    bool awaiting_ = false;
    std::size_t next_index_ = 0;
    std::size_t generation_ = 0;
    double step_ = 0.0;
    std::optional<Individual> best_;
};

} /* namespace kadoka::tuning */
