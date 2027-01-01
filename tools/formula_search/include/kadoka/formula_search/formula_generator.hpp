#pragma once

/* {
  "責務": {"formula_generator": "探索式の候補を乱数で生成し、木の変異で子を作り、正規形で重複を除く系譜つきのarchiveを提供する"},
  "依存": {"formula_spec": "FormulaSpec・Node・Opを使う。乱数は呼び出し側が渡す std::mt19937_64 だけを使う"},
  "補足": [
    "生成と変異は純粋関数で、時刻・I/O・グローバル状態に依存しない",
    "同じ seed と同じ入力なら同じ結果になる",
    "生成・変異の結果は必ず FormulaSpec の検証を通したものだけを返す",
    "重複判定は正規形の文字列で行うため、ハッシュの衝突では誤って除外しない"
  ]
} */

#include "kadoka/formula_search/formula_spec.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": {"kGeneratorVersion": "生成器と変異規則の版。規則を変えたら増やす"},
  "フィールド": {"kGeneratorVersion": "現在の版（1）"}
} */
inline constexpr std::uint32_t kGeneratorVersion = 1;

/* {
  "責務": {"kGenerationAttempts": "乱数生成で検証を通る式を得るまでの試行回数の上限"},
  "フィールド": {"kGenerationAttempts": "200"},
  "補足": ["上限に達したら nullopt を返し、呼び出し側が別の seed で再試行する"]
} */
inline constexpr std::size_t kGenerationAttempts = 200;

/* {
  "責務": {"Lineage": "候補式の系譜。種・生成器の版・親の正規形ハッシュ・変異の記録を保持する"},
  "フィールド": {
    "seed": "候補の生成に使った乱数の種",
    "generator_version": "生成時の kGeneratorVersion",
    "parent_hashes": "直接の親の正規形ハッシュの列。種の候補では空",
    "mutation_log": "適用した変異の記録。例: subtree_replace:3 は根から数えた3番目のノードの置換"
  }
} */
struct Lineage {
    std::uint64_t seed = 0;
    std::uint32_t generator_version = kGeneratorVersion;
    std::vector<std::uint64_t> parent_hashes;
    std::vector<std::string> mutation_log;
};

/* {
  "責務": {"Candidate": "検証済みの探索式と、その系譜の組"},
  "フィールド": {
    "spec": "検証済みの探索式",
    "lineage": "系譜"
  }
} */
struct Candidate {
    FormulaSpec spec;
    Lineage lineage;
};

/* {
  "責務": {"random_formula": "指定の深さ上限の範囲で、検証を通るランダムな実数式を作る"},
  "処理": [
    "根を深さ1の実数ノードとして再帰的に生成する",
    "葉は特徴量か定数、内部ノードは演算子の個数に合わせて子を作る",
    "生成した木を FormulaSpec で検証し、通ったものを返す",
    "検証に通らなければ kGenerationAttempts 回まで生成し直す"
  ],
  "引数": {"rng": "乱数生成器（状態が進む）", "max_depth": "深さの上限（1以上 kMaxDepth 以下）"},
  "戻り値": {"spec": "検証済みの式。上限回数内に得られなければnullopt"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {"std::invalid_argument": "max_depthが範囲外"}
} */
[[nodiscard]] std::optional<FormulaSpec> random_formula(std::mt19937_64& rng, std::size_t max_depth);

/* {
  "責務": {"make_seed_candidate": "既存の参照式（UCT・PUCTなど）を系譜の根をもつ候補にする"},
  "処理": ["系譜の変異記録に起源の名前を1つ入れる", "親は持たない"],
  "引数": {"spec": "種にする検証済みの式", "origin": "起源の名前（例: puct）", "seed": "種の乱数の種"},
  "戻り値": {"candidate": "作った候補"},
  "副作用": {},
  "エラー": {}
} */
[[nodiscard]] Candidate make_seed_candidate(FormulaSpec spec, const std::string& origin, std::uint64_t seed);

/* {
  "責務": {"mutate_candidate": "親の式に1つの変異を加えた子候補を作る"},
  "処理": [
    "親の木のノードを先行順で数え、乱数で1つ選ぶ",
    "定数は値を小さくずらし、特徴量は別の特徴量に変える",
    "同じ arity と型の演算子の組に限って演算子を入れ替える",
    "それ以外は同じ型の部分木を生成し直して置き換える",
    "結果を FormulaSpec で検証し、通らなければ nullopt を返す"
  ],
  "引数": {"parent": "親の候補", "rng": "乱数生成器（状態が進む）", "seed": "子の系譜に記録する種"},
  "戻り値": {"candidate": "子候補。検証に通らなければnullopt"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {}
} */
[[nodiscard]] std::optional<Candidate> mutate_candidate(const Candidate& parent, std::mt19937_64& rng,
                                                        std::uint64_t seed);

/* {
  "責務": {"LineageArchive": "正規形で重複を除きながら候補を系譜つきで保存する"},
  "フィールド": {
    "entries_": "保存した候補の列。挿入順",
    "texts_": "保存済みの正規形の文字列の集合（重複判定用）"
  },
  "補足": ["同じ正規形の候補は2回目以降は保存しない", "保存後の候補は変更しない"]
} */
class LineageArchive {
  public:
    /* {
      "責務": {"insert": "正規形が未保存の候補だけを保存する"},
      "処理": ["正規形の文字列が既にあれば保存せずfalseを返す", "無ければ保存してtrueを返す"],
      "引数": {"candidate": "保存する候補"},
      "戻り値": {"inserted": "保存したならtrue、重複ならfalse"},
      "副作用": {"entries_": "未保存なら追加する", "texts_": "未保存なら追加する"},
      "エラー": {}
    } */
    [[nodiscard]] bool insert(Candidate candidate);

    /* {
      "責務": {"contains": "同じ正規形の候補が保存済みかを返す"},
      "引数": {"spec": "調べる式"},
      "戻り値": {"found": "保存済みならtrue"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] bool contains(const FormulaSpec& spec) const;

    /* {
      "責務": {"size": "保存済みの候補数を返す"},
      "引数": {},
      "戻り値": {"count": "候補数"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::size_t size() const noexcept;

    /* {
      "責務": {"entries": "保存済みの候補の列を挿入順に返す"},
      "引数": {},
      "戻り値": {"entries": "候補の列への参照"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const std::vector<Candidate>& entries() const noexcept;

  private:
    std::vector<Candidate> entries_;
    std::unordered_set<std::string> texts_;
};

/* {
  "責務": {"kMaxInitialRandom": "初期集団に入れる乱数生成の式の数の上限。生成の計算量を有界にする"},
  "フィールド": {"kMaxInitialRandom": "1000"},
  "補足": ["上限を超える指定は std::invalid_argument で拒否する"]
} */
inline constexpr std::size_t kMaxInitialRandom = 1000;

/* {
  "責務": {"build_initial_population": "UCT・PUCT・PUCTの定数変異・ランダム小ASTからなる初期集団を、同じ正規形を除いて決定的に作る"},
  "処理": [
    "UCT（係数c）、PUCT（係数c）、PUCT（係数c/2）、PUCT（係数2c）の順に種の候補を作る（係数2cが kMaxConstantAbs を超える場合は作らない）",
    "乱数の種から std::mt19937_64 を作り、random_formula で random_count 個のランダム式を作る（生成できなかったものは飛ばす）",
    "全候補を LineageArchive に入れ、正規形が重複するものを除く",
    "挿入順を保つ"
  ],
  "引数": {
    "exploration": "基準の探索係数c（0以上の有限値、kMaxConstantAbs以下）",
    "random_count": "乱数で作る式の数（0以上 kMaxInitialRandom 以下）",
    "max_depth": "乱数式の深さの上限（1以上 kMaxDepth 以下）",
    "seed": "初期集団の乱数の種（系譜の seed に記録する）"
  },
  "戻り値": {"population": "重複のない候補の列。種の候補が先、乱数式が後"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "exploration・random_count・max_depthのいずれかが範囲外"},
  "補足": [
    "係数の半分と2倍は、定数変異の固定規則（対数スケールの隣接値）であり、調整済みの値ではない",
    "乱数式の数は重複除去の後に減りうるため、戻り値の件数は random_count + 4 以下になる",
    "同じ引数なら同じ結果になる"
  ]
} */
[[nodiscard]] std::vector<Candidate> build_initial_population(double exploration, std::size_t random_count,
                                                              std::size_t max_depth, std::uint64_t seed);

} // namespace kadoka::formula_search
