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
  "補足": "[2要素以上の組み合わせ（factorial）は make_factorial_conditions / summarize_factorial で扱う（#281）]"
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

/* {
  "責務": "[kMaxFactorialFactors: 要因実験（factorial）で扱う要素数の上限。組み合わせ数 2^k が爆発しないための暫定値（#281）]",
  "補足": "[暫定値。上限の根拠は未確定のため、仕様が決まるまでこの値で固定する（#281）]"
} */
inline constexpr std::size_t kMaxFactorialFactors = 8; // 仮の上限: 2^8 = 256 条件（#281）

/* {
  "責務": "[FactorialCondition: 要因実験の1条件を表す。要素ごとに有効か無効かの組み合わせ]",
  "フィールド": "[levels: 要素ごとの有効フラグ（factors の入力順。true は有効）] [enabled: この条件で有効な要素名（factors の入力順）]"
} */
struct FactorialCondition {
    // 要素ごとの有効フラグ（factors の入力順。true は有効）
    std::vector<bool> levels;
    // この条件で有効な要素名（factors の入力順）
    std::vector<std::string> enabled;
};

/* {
  "責務": "[FactorialRun: 要因実験の1回分の実施結果を表す。どの組み合わせで得たかと、その性能値を持つ]",
  "フィールド": "[levels: 要素ごとの有効フラグ（factors の入力順）] [score: 性能値（大きいほど良い。有限値）]"
} */
struct FactorialRun {
    // 要素ごとの有効フラグ（factors の入力順）
    std::vector<bool> levels;
    // 性能値（大きいほど良い。有限値）
    double score = 0.0;
};

/* {
  "責務": "[FactorEffect: 1要素の主効果を表す。有効にした時と無効の時の平均性能の差]",
  "フィールド": "[factor: 要素名] [effect: 主効果 = 有効の条件群の平均 − 無効の条件群の平均（正なら有効にすると性能が上がる）]"
} */
struct FactorEffect {
    // 要素名
    std::string factor;
    // 主効果（正なら有効にすると性能が上がる）
    double effect = 0.0;
};

/* {
  "責務": "[InteractionEffect: 2要素の交互作用を表す。片方の主効果が、もう片方の有効・無効で変わる度合い]",
  "フィールド": "[first: 1つ目の要素名] [second: 2つ目の要素名（factors で first より後）] [effect: 交互作用 = 片方の主効果（もう片方が有効）と（無効）の差の半分]"
} */
struct InteractionEffect {
    // 1つ目の要素名
    std::string first;
    // 2つ目の要素名（factors の順で first より後）
    std::string second;
    // 交互作用（0 なら要素どうしは独立）
    double effect = 0.0;
};

/* {
  "責務": "[FactorialSummary: 要因実験の集計結果（主効果と2要素の交互作用）を表す]",
  "フィールド": "[main_effects: 要素ごとの主効果（factors の順）] [interactions: 2要素の組ごとの交互作用（factors の順の組）]"
} */
struct FactorialSummary {
    // 要素ごとの主効果（factors の順）
    std::vector<FactorEffect> main_effects;
    // 2要素の組ごとの交互作用（factors の順の組）
    std::vector<InteractionEffect> interactions;
};

/* {
  "責務": "[make_factorial_conditions: 選んだ要素の集合から、全組み合わせ（2^k 条件）を標準順に作る]",
  "処理": "[1: 要素数が2以上 kMaxFactorialFactors 以下で、名前が空でなく一意か検査する] [2: 0 から 2^k−1 の番号ごとに、ビット j が 1 なら要素 j を有効にした条件を作る]",
  "引数": "[factors: 要因実験に選んだ要素名の列]",
  "戻り値": "[conditions: 番号順（ビット j が要素 j の有効）に並んだ全組み合わせの列]",
  "副作用": "[なし]",
  "エラー": "[要素数が範囲外・名前が空・名前が重複する場合は std::invalid_argument]",
  "補足": "[要素の選び方は呼び出し側が決める。全組み合わせを作るため、要素数は kMaxFactorialFactors で制限する（#281）]"
} */
[[nodiscard]] std::vector<FactorialCondition> make_factorial_conditions(std::span<const std::string> factors);

/* {
  "責務": "[summarize_factorial: 要因実験の実施結果を組み合わせごとに平均し、主効果と2要素の交互作用を求める]",
  "処理": "[1: 要素を検査する（数と名前）] [2: 実施結果を検査する（有効フラグの数が要素数と一致し、性能値が有限値）] [3: 組み合わせごとに平均を求め、実施されていない組み合わせがあれば拒否する] [4: 主効果を、有効と無効の組み合わせの平均差（2^(k−1) で正規化した対比）として求める] [5: 2要素の交互作用を、片方の主効果の差の半分として求める]",
  "引数": "[factors: 要因実験に選んだ要素名の列] [runs: 実施結果の列（同じ組み合わせに複数回あってよい）]",
  "戻り値": "[summary: 主効果と交互作用の集計結果]",
  "副作用": "[なし]",
  "エラー": "[要素が範囲外・重複・空、有効フラグの数が不一致、性能値が非有限、実施されていない組み合わせがある場合は std::invalid_argument]",
  "補足": "[全組み合わせが同じ回数ずつ実施されている必要はない。組み合わせごとの平均を同じ重みで扱う。低下量ではなく有効化の効果として符号を定める（#281）]"
} */
[[nodiscard]] FactorialSummary summarize_factorial(std::span<const std::string> factors,
                                                   std::span<const FactorialRun> runs);

/* {
  "責務": "[LoopStage: 自動 ablation の loop の段階を表す。hypothesis/config から result registry までの順に並ぶ（#281）]",
  "補足": "[段階の順序は Issue #281 の loop（hypothesis/config → train/build → fixed benchmark → league matches → compute/latency → confidence/calibration → result registry）に従う。失敗時の扱いは本文に記載がないため、この型では表さない（仕様不足。#281）]"
} */
enum class LoopStage {
    // hypothesis（検証する命題）と設定の定義
    HypothesisConfig,
    // 学習と build
    TrainBuild,
    // 固定ベンチマーク
    FixedBenchmark,
    // league 対局
    LeagueMatches,
    // 計算量と遅延の計測
    ComputeLatency,
    // 信頼度と校正
    ConfidenceCalibration,
    // 結果の台帳への記録
    ResultRegistry,
};

/* {
  "責務": "[kLoopStageCount: loop の段階の総数（LoopStage の要素数）]",
  "補足": "[LoopStage の段階数と一致させる（#281）]"
} */
inline constexpr std::size_t kLoopStageCount = 7;

/* {
  "責務": "[is_valid_loop_progress: 完了した段階の列が、loop の順序どおりの先頭部分か判定する]",
  "処理": "[1: 列の長さが段階数以下か検査する] [2: 各要素が loop の順序の同じ位置の段階と一致するか検査する]",
  "引数": "[completed: 完了した段階の列（実行した順）]",
  "戻り値": "[valid: 順序どおりの先頭部分なら true。空の列も true]",
  "副作用": "[なし]",
  "エラー": "[なし（不正な列は false を返す）]",
  "補足": "[段階を飛ばす・順序を入れ替える・同じ段階を重ねる列は false（#281）]"
} */
[[nodiscard]] bool is_valid_loop_progress(std::span<const LoopStage> completed);

/* {
  "責務": "[next_loop_stage: 完了した段階の列から、次に実行すべき段階を求める]",
  "処理": "[1: 列が順序どおりの先頭部分か検査する] [2: 全段階が完了していれば nullopt を返す] [3: 未完了の先頭の段階を返す]",
  "引数": "[completed: 完了した段階の列（実行した順）]",
  "戻り値": "[next: 次に実行する段階。全段階が完了していれば nullopt]",
  "副作用": "[なし]",
  "エラー": "[列の順序が不正（段階の飛ばし・入れ替え・重複・超過）な場合は std::invalid_argument]",
  "補足": "[実際の段階の実行（学習・対局など）と結果の記録は、この関数の範囲外（依存: 学習基盤 / 対局評価。#281）]"
} */
[[nodiscard]] std::optional<LoopStage> next_loop_stage(std::span<const LoopStage> completed);

} // namespace kadoka::ablation_experiment
