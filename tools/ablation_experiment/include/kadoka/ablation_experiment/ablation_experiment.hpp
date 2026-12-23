#pragma once

/* {
  "責務": "[Ablation Experiment: 機能（要素）の集合から一つだけ外した条件の列を作り、外した時の性能の低下量を要素ごとに集計して記録する純粋な部品を提供する（#281）]",
  "依存": "[標準ライブラリのみ] [対局の実行・学習の実行・Core への接続は未実装（依存: 対局評価 / 学習基盤。#281）]"
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::ablation_experiment {

/* {
  "責務": "[AblationCondition: 1つの実験条件を表す。基準条件（全要素を残す）か、1要素だけを外した条件のどちらか]",
  "フィールド": "[removed: 外した要素名（空でない）。nullopt は全要素を残す基準条件] [enabled: この条件で有効な要素名（入力順）]"
} */
struct AblationCondition {
    // 外した要素名。nullopt は基準条件（全要素を残す）
    std::optional<std::string> removed;
    // この条件で有効な要素名（定義時の入力順）
    std::vector<std::string> enabled;
};

/* {
  "責務": "[ConditionRun: 1回分の実施結果を表す。どの条件で得たかと、その性能値を持つ]",
  "フィールド": "[removed: 対応する条件の外した要素名（nullopt は基準条件）] [score: 性能値（大きいほど良い。有限値。対局評価の結果を呼び出し側が入れる）]"
} */
struct ConditionRun {
    // 対応する条件の外した要素名（nullopt は基準条件）
    std::optional<std::string> removed;
    // 性能値（大きいほど良い。有限値）
    double score = 0.0;
};

/* {
  "責務": "[ElementEffect: 1要素の集計結果（要素名・低下量・実施回数）を表す。記録の単位]",
  "フィールド": "[element: 要素名] [drop: 低下量 = 基準条件の平均性能 − 外した条件の平均性能（正なら要素が性能に寄与している）] [runs: 外した条件の実施回数]"
} */
struct ElementEffect {
    // 要素名
    std::string element;
    // 低下量（正なら要素が性能に寄与している）
    double drop = 0.0;
    // 外した条件の実施回数
    std::size_t runs = 0;
};

/* {
  "責務": "[make_single_removal_conditions: 要素の集合から、基準条件と「一つだけ外した」条件の列を作る]",
  "処理": "[1: 要素が1つ以上あり、名前が空でなく一意か検査する] [2: 全要素を残す基準条件を先頭に置く] [3: 要素ごとに、その要素だけを外した条件を入力順に追加する]",
  "引数": "[elements: 要素名の列（ablation の対象となる機能の名前）]",
  "戻り値": "[conditions: 基準条件を先頭に、外した要素ごとの条件を入力順に並べた列]",
  "副作用": "[なし]",
  "エラー": "[要素が空・名前が空・名前が重複する場合は std::invalid_argument]",
  "補足": "[2要素以上の組み合わせ（factorial）は対象外。interaction の検出は後続作業（#281）]"
} */
[[nodiscard]] std::vector<AblationCondition> make_single_removal_conditions(std::span<const std::string> elements);

/* {
  "責務": "[summarize_ablation: 実施結果を条件ごとに平均し、外した要素ごとの低下量と実施回数を集計して、低下量の大きい順に並べる]",
  "処理": "[1: 条件を検査する（基準条件は1つ、外した要素名は空でなく重複しない）] [2: 実施結果を検査する（既知の条件に対応し、性能値が有限値）] [3: 基準条件と外した条件の、それぞれの実施回数が1以上か検査する] [4: 基準条件の平均から外した条件の平均を引いて低下量を求める] [5: 低下量の降順、同点は要素名の昇順に並べる]",
  "引数": "[conditions: make_single_removal_conditions が作った条件の列] [runs: 実施結果の列（同じ条件に複数回あってよい）]",
  "戻り値": "[effects: 要素ごとの集計結果。低下量の降順、同点は要素名の昇順]",
  "副作用": "[なし]",
  "エラー": "[基準条件が無い・複数ある、条件の外した要素名が重複または空、実施結果が未知の条件を指す、性能値が非有限、実施されていない条件がある場合は std::invalid_argument]",
  "補足": "[低下量の単位は性能値と同じで、正規化しない。実施回数の既定値は決めず、呼び出し側が指定する（#281）]"
} */
[[nodiscard]] std::vector<ElementEffect> summarize_ablation(std::span<const AblationCondition> conditions,
                                                            std::span<const ConditionRun> runs);

} // namespace kadoka::ablation_experiment
