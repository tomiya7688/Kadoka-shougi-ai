#pragma once

// {
//   責務: [対局後の局面から標本を作り、対局単位の分割、制約付きの区切り・重み学習、規則構造の改善、独立評価を対局外で行う（#440）],
//   依存: [kadoka/fuzzy/knowledge.hpp]
// }

#include "kadoka/fuzzy/knowledge.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "Sample": "1局面の特徴と目標値、由来の対局を保持する" },
  "フィールド": { "features": "手番側の特徴", "target": "手番側の目標値（勝ち1・引き分け0.5・負け0）", "game_id": "由来の対局" }
}
*/
struct Sample {
    std::array<std::optional<double>, kShogiFeatureCount> features{};
    double target = 0.5;
    std::string game_id;
};

// {
//   責務: [collect_samples: 1局の局面列と結果から標本を作る],
//   引数: [positions: 局面列] [winner: 勝者（引き分けは nullopt）] [game_id: 対局ID],
//   戻り値: [局面ごとの標本],
//   補足: ["対局記録の収集（失敗局面の抽出）から局面列を受け取る口。目標は勝敗で、所属度や出力を勝率と解釈しない"]
// }
std::vector<Sample> collect_samples(const std::vector<shogi::Position>& positions, std::optional<shogi::Color> winner,
                                    const std::string& game_id);

/*
{
  "責務": { "SampleSplit": "対局単位で分けた学習・選抜・最終評価の標本を保持する" }
}
*/
struct SampleSplit {
    std::vector<Sample> train;
    std::vector<Sample> validation;
    std::vector<Sample> holdout;
};

// {
//   責務: [split_by_game: 同じ対局の標本が別の組に入らないように分ける],
//   引数: [samples: 標本],
//   戻り値: [対局IDの固定hashの10の剰余で 0..5 学習、6..7 選抜、8..9 最終評価（比率は暫定、#440）]
// }
SampleSplit split_by_game(const std::vector<Sample>& samples);

// {
//   責務: [mean_squared_error: 評価出力と目標の平均二乗誤差を求める],
//   引数: [knowledge: 知識] [samples: 標本] [method: 推論方式],
//   戻り値: [誤差。標本が空なら nullopt]
// }
std::optional<double> mean_squared_error(const KnowledgeSet& knowledge, const std::vector<Sample>& samples,
                                         InferenceMethod method = InferenceMethod::Mamdani);

/*
{
  "責務": { "LearningConfig": "学習と構造探索の刻みと上限を保持する" },
  "フィールド": {
    "weight_step": "重みの刻み",
    "point_step": "区切りの刻み",
    "min_gap": "区切りの最小の間隔",
    "max_rounds": "座標ごとの改善を繰り返す上限",
    "max_rules": "規則数の上限",
    "max_antecedents": "前件の数の上限",
    "min_support": "低支持とする発火局面数の下限",
    "min_improvement": "構造変更を採る誤差の改善の下限"
  },
  "補足": ["全ての既定値は暫定で、pilot の後に固定する（#440）"]
}
*/
struct LearningConfig {
    double weight_step = 0.1;
    double point_step = 0.05;
    double min_gap = 0.02;
    std::size_t max_rounds = 5;
    std::size_t max_rules = 32;
    std::size_t max_antecedents = 3;
    std::size_t min_support = 2;
    double min_improvement = 0.001;
};

// {
//   責務: [learn_parameters: 規則の形を変えずに重みと区切りを座標降下で調整する],
//   引数: [base: 元の知識] [train: 学習標本] [config: 刻みと上限] [version: 新しい版名],
//   戻り値: [kind=Parameter の知識。学習誤差は元より大きくならない],
//   処理: [1: 重みを0以上1以下の範囲で上下に動かす] [2: 区切りを順序と間隔を保って動かす] [3: 誤差が下がる変更だけ残す],
//   補足: ["乱数を使わず、同じ入力から同じ結果になる"]
// }
KnowledgeSet learn_parameters(const KnowledgeSet& base, const std::vector<Sample>& train, const LearningConfig& config,
                              const std::string& version);

/*
{
  "責務": { "RulePair": "同じ出力概念で前件が同じ規則の組を示す" },
  "フィールド": { "first": "規則ID", "second": "規則ID", "conflict": "真なら段階が違う矛盾、偽なら重複" }
}
*/
struct RulePair {
    std::string first;
    std::string second;
    bool conflict = false;
};

// {
//   責務: [find_rule_pairs: 重複と矛盾する規則の組を列挙する],
//   引数: [knowledge: 知識],
//   戻り値: [前件の集合が同じ組。推論では上書きせず、監視と構造変更の候補に使う]
// }
std::vector<RulePair> find_rule_pairs(const KnowledgeSet& knowledge);

// {
//   責務: [improve_structure: 規則の削除・統合・追加の候補を作り、選抜標本で改善するものだけ採る],
//   引数: [base: 元の知識] [train: 候補を作る標本] [validation: 採否を決める標本] [config: 上限] [version: 新しい版名],
//   戻り値: [kind=Structure の知識。変更が無ければ規則は元のまま],
//   処理: [1: 低支持の規則の削除、重複・矛盾の片方の削除、1前件の追加、規則の前件の追加を候補にする] [2: 選抜誤差が最も下がる候補を採る] [3: 改善が無くなるまで繰り返す],
//   補足: ["保護した規則は削除しない。規則数と前件数の上限を超える候補は作らない"]
// }
KnowledgeSet improve_structure(const KnowledgeSet& base, const std::vector<Sample>& train,
                               const std::vector<Sample>& validation, const LearningConfig& config,
                               const std::string& version);

/*
{
  "責務": { "KnowledgeReport": "独立標本での知識の測定値を保持する" },
  "フィールド": {
    "loss": "評価の平均二乗誤差（標本が空なら nullopt）",
    "uncovered_ratio": "評価の規則が1つも発火しない局面の割合",
    "fallback_ratio": "評価が fallback した局面の割合",
    "rule_count": "規則数",
    "conflicts": "矛盾する組の数",
    "duplicates": "重複する組の数"
  }
}
*/
struct KnowledgeReport {
    std::optional<double> loss;
    std::optional<double> uncovered_ratio;
    std::optional<double> fallback_ratio;
    std::size_t rule_count = 0;
    std::size_t conflicts = 0;
    std::size_t duplicates = 0;
};

// {
//   責務: [evaluate_knowledge: 独立標本で知識を測る],
//   引数: [knowledge: 知識] [holdout: 学習と選抜に使っていない標本] [method: 推論方式],
//   戻り値: [測定値]
// }
KnowledgeReport evaluate_knowledge(const KnowledgeSet& knowledge, const std::vector<Sample>& holdout,
                                   InferenceMethod method = InferenceMethod::Mamdani);

} // namespace kadoka::fuzzy
