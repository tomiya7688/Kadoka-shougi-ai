#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::model_merge {

/* パラメータ名から平らな実数の列への対応。std::mapのため走査順は名前の辞書順で固定される。 */
using ParameterSet = std::map<std::string, std::vector<double>>;

/* {
  "責務": { "SpecialistScore": "1つのspecialistについて、単独時と統合後のbenchmark勝率を保持する" },
  "フィールド": {
    "specialist": "specialistの名前（空でないこと）",
    "standalone": "統合前（単独）のbenchmark勝率。0以上1以下の有限値",
    "after_merge": "統合後に再評価したbenchmark勝率。再評価が無い時はnullopt（判定時に拒否される）"
  }
} */
struct SpecialistScore {
    std::string specialist;
    double standalone = 0.0;
    std::optional<double> after_merge;
};

/* {
  "責務": { "InterferenceFinding": "1つのspecialistについて、統合で破壊的な性能低下が起きたかの判定結果を保持する" },
  "フィールド": {
    "specialist": "判定したspecialistの名前",
    "delta": "統合後勝率から単独勝率を引いた差（負なら低下）",
    "destructive": "差が許容幅を下回る時にtrue（破壊的干渉）"
  }
} */
struct InterferenceFinding {
    std::string specialist;
    double delta = 0.0;
    bool destructive = false;
};

/* {
  "責務": { "CombinationMethod": "specialistを組み合わせる3方式（重み統合・出力アンサンブル・Meta-selector）を表す" }
} */
enum class CombinationMethod {
    kMerge,
    kEnsemble,
    kMetaSelector,
};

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
ParameterSet task_vector(const ParameterSet& base, const ParameterSet& specialist);

/* {
  "責務": { "uniform_coefficients": "count個のspecialistに同じ係数1/countを与える既定値を作る" },
  "処理": ["係数を 1 / count で作る"],
  "引数": { "count": "specialistの数（1以上）" },
  "戻り値": { "coefficients": "各specialistの係数。合計は1" },
  "エラー": { "std::invalid_argument": "countが0" },
  "補足": ["係数を1/Nにすると、タスク加算は重みの平均と一致する。1より大きい係数は既定にしない（同じ方向の加算が過大になるため）"]
} */
std::vector<double> uniform_coefficients(std::size_t count);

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
                                   std::span<const double> coefficients);

/* {
  "責務": { "ensemble_average": "複数モデルの出力（policyや評価値）を要素ごとに平均する" },
  "処理": ["出力が1つ以上あり、要素数が揃うかを検査する", "全値が有限かを検査する", "要素ごとに平均する"],
  "引数": { "member_outputs": "各モデルの出力ベクトル" },
  "戻り値": { "average": "要素ごとの平均" },
  "エラー": { "std::invalid_argument": "出力が0、要素数が不一致、またはNaN・無限大" }
} */
std::vector<double> ensemble_average(std::span<const std::vector<double>> member_outputs);

/* {
  "責務": { "select_specialist": "Meta-selectorのスコアが最大のspecialistの位置を返す" },
  "処理": ["スコアが1つ以上あり、全て有限かを検査する", "最大値の位置を求める", "同点なら位置の小さい方を選ぶ"],
  "引数": { "selector_scores": "specialistごとの選択スコア" },
  "戻り値": { "index": "選んだspecialistの位置（0から）" },
  "エラー": { "std::invalid_argument": "スコアが0件、またはNaN・無限大" }
} */
std::size_t select_specialist(std::span<const double> selector_scores);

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
std::size_t forward_passes(CombinationMethod method, std::size_t specialist_count, std::size_t selector_passes);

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
                                                                 double tolerance);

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
                                        std::span<const InterferenceFinding> findings, double step);

} /* namespace kadoka::model_merge */
