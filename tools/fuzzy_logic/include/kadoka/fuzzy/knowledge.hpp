#pragma once

// {
//   責務: [長老ピヨルの知識（membership の区切りと規則）を版付きのデータとして保持し、初期規則集・推論・保存復元を提供する（#440）],
//   依存: [kadoka/fuzzy/fuzzy_logic.hpp, kadoka/fuzzy/shogi_features.hpp]
// }

#include "kadoka/fuzzy/fuzzy_logic.hpp"
#include "kadoka/fuzzy/shogi_features.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::fuzzy {

// 出力の概念の数（局面評価・攻撃優先度・防御優先度）。
inline constexpr std::size_t kOutputCount = 3;

// 出力の段階の数（0: 非常に低い 〜 4: 非常に高い）。
inline constexpr std::size_t kOutputLevels = 5;

/*
{
  "責務": { "OutputKind": "独立した出力の概念を区別する" },
  "値": { "Evaluation": "局面評価（探索に使う）", "Attack": "攻撃優先度（記録のみ）", "Defense": "防御優先度（記録のみ）" }
}
*/
enum class OutputKind : std::size_t { Evaluation, Attack, Defense };

/*
{
  "責務": { "KnowledgeKind": "知識の作られ方を区別し、手作り固定版・重み学習版・構造学習版を分ける" }
}
*/
enum class KnowledgeKind { Hand, Parameter, Structure };

/*
{
  "責務": { "InferenceMethod": "推論の方式。Mamdani が参照、Sugeno が高速版の比較対象" }
}
*/
enum class InferenceMethod { Mamdani, Sugeno };

/*
{
  "責務": { "KnowledgeRule": "出力概念・出所・版・保護の有無を持つ規則" },
  "フィールド": {
    "rule": "前件（input_index は ShogiFeature、set_index は 0=低 1=中 2=高）・後件の段階 output_set・重み",
    "output": "後件が属する出力概念",
    "source": "出所（タブ・改行を含まない）",
    "version": "規則の版",
    "protected_rule": "真なら低頻度でも削除・統合しない戦術規則"
  }
}
*/
struct KnowledgeRule {
    Rule rule;
    OutputKind output = OutputKind::Evaluation;
    std::string source = "hand";
    int version = 1;
    bool protected_rule = false;
};

/*
{
  "責務": { "KnowledgeSet": "1世代の知識（版・親・作られ方・membership の区切り・規則）を保持する" },
  "フィールド": {
    "version": "この知識の版の名前",
    "parent": "元にした版の名前（初期版は空）",
    "kind": "作られ方",
    "generation": "世代（初期版は0）",
    "points": "特徴ごとの区切り p0<p1<p2（0以上1以下）。低=台形(0,0,p0,p1)、中=三角(p0,p1,p2)、高=台形(p1,p2,1,1)",
    "rules": "規則の列"
  }
}
*/
struct KnowledgeSet {
    std::string version;
    std::string parent;
    KnowledgeKind kind = KnowledgeKind::Hand;
    int generation = 0;
    std::array<std::array<double, 3>, kShogiFeatureCount> points{};
    std::vector<KnowledgeRule> rules;
};

/*
{
  "責務": { "KnowledgeResult": "3つの出力概念の推論結果（値と trace）を保持する" },
  "フィールド": { "outputs": "OutputKind の順。値は0以上1以下で、発火しなければ中立の0.5" }
}
*/
struct KnowledgeResult {
    std::array<InferenceResult, kOutputCount> outputs{};
};

// {
//   責務: [initial_knowledge: 人間が設計した少数の初期規則集を返す],
//   引数: [],
//   戻り値: [版 piyoru-hand-v1 の知識],
//   処理: [1: 特徴ごとの区切りを置く] [2: 評価・攻撃・防御の規則を置く],
//   補足: ["規則数12・区切り・重みは暫定値で、確定値ではない（#440）"]
// }
KnowledgeSet initial_knowledge();

// {
//   責務: [validate_knowledge: 知識が推論と保存に使える形かを検査する],
//   引数: [knowledge: 検査する知識],
//   戻り値: [使えれば true],
//   処理: [1: 版の文字列を調べる] [2: 区切りの順序と範囲を調べる] [3: 規則の ID・前件・段階・重み・出所を調べる]
// }
bool validate_knowledge(const KnowledgeSet& knowledge);

// {
//   責務: [infer_knowledge: 特徴値から3つの出力を推論する],
//   引数: [knowledge: 知識] [features: 正規化した特徴（欠損は nullopt）] [method: 推論方式],
//   戻り値: [出力ごとの推論結果。不正な知識は InvalidRule と中立値],
//   処理: [1: 知識を検査する] [2: 出力ごとに規則を集めて推論する],
//   副作用: [なし]
// }
KnowledgeResult infer_knowledge(const KnowledgeSet& knowledge,
                                const std::array<std::optional<double>, kShogiFeatureCount>& features,
                                InferenceMethod method);

// {
//   責務: [serialize_knowledge: 知識を決定的なタブ区切りの版付きテキストにする],
//   引数: [knowledge: 保存する知識],
//   戻り値: [kadoka.fuzzy_knowledge.v1 の文書],
//   エラー: [不正な知識は std::invalid_argument]
// }
std::string serialize_knowledge(const KnowledgeSet& knowledge);

// {
//   責務: [deserialize_knowledge: 保存した知識を復元する],
//   引数: [text: serialize_knowledge の文書],
//   戻り値: [知識。形式・特徴の並び・値が不正なら nullopt],
//   処理: [1: 見出しと各行を読む] [2: validate_knowledge で検査する]
// }
std::optional<KnowledgeSet> deserialize_knowledge(std::string_view text);

} // namespace kadoka::fuzzy
