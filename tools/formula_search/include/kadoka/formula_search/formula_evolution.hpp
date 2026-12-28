#pragma once

/* {"責務": {"formula_evolution": "探索式の生成・変異・交叉・重複排除・系譜archive・定数最適化"},
    "補足": ["乱数はmt19937_64の生の出力だけを使い、処理系が変わっても同じseedで同じ列になる",
      "育成専用であり、実戦では使わない"]} */

#include "kadoka/formula_search/formula_spec.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::formula_search {

/* {"責務": {"kGeneratorVersion": "生成規則の版"}, "フィールド": {"kGeneratorVersion": "1"}} */
inline constexpr std::uint32_t kGeneratorVersion = 1;
/* {"責務": {"kFeatureSchema": "特徴量の組の版"}, "フィールド": {"kFeatureSchema": "Q,P,N_parent,N_child"}} */
inline constexpr std::string_view kFeatureSchema = "Q,P,N_parent,N_child";

/* {"責務": {"parse_formula": "canonical_textの形式から探索式を復元する"},
    "処理": ["前置記法を再帰的に読む（深さはkMaxDepthで打ち切る）", "FormulaSpecの検証を通す"],
    "引数": {"text": "正規形の文字列"}, "戻り値": {"spec": "探索式"},
    "エラー": {"std::invalid_argument": "形式・型・上限の違反"}} */
[[nodiscard]] FormulaSpec parse_formula(std::string_view text);

/* {"責務": {"fold_constants": "子が全て定数の演算を定数にまとめる"},
    "処理": ["同じ評価器で計算するため値は変わらない", "無効値・範囲外になる部分木はそのまま残す"],
    "引数": {"spec": "探索式"}, "戻り値": {"spec": "畳み込んだ探索式"}} */
[[nodiscard]] FormulaSpec fold_constants(const FormulaSpec& spec);

/* {"責務": {"Candidate": "生成した候補式と系譜"},
    "フィールド": {"spec": "探索式", "parents": "親の正規形ハッシュ", "mutation": "適用した操作"}} */
struct Candidate {
    FormulaSpec spec;
    std::vector<std::uint64_t> parents;
    std::string mutation;
};

/* {"責務": {"FormulaGenerator": "seedから決定的に候補式を作る"}, "フィールド": {"rng_": "乱数生成器"}} */
class FormulaGenerator {
  public:
    /* {"責務": {"FormulaGenerator": "seedで初期化する"}, "処理": [], "引数": {"seed": "乱数seed"}, "戻り値": []} */
    explicit FormulaGenerator(std::uint64_t seed);
    /* {"責務": {"initial_population": "UCT・PUCT・定数変異・ランダム小ASTの初期集団"},
        "処理": ["基準式を先頭に置く", "定数変異とランダム式を交互に足し、重複は除く"],
        "引数": {"size": "個数（2以上）"}, "戻り値": {"population": "候補（size以下）"}} */
    [[nodiscard]] std::vector<Candidate> initial_population(std::size_t size);
    /* {"責務": {"random_formula": "完全新規の小さな式"}, "処理": ["深さ4以下の木を作り定数を畳み込む"],
        "引数": {}, "戻り値": {"candidate": "親なしの候補"}} */
    [[nodiscard]] Candidate random_formula();
    /* {"責務": {"mutate": "部分木置換・演算子変更・特徴量の追加削除・定数変異のどれかを適用する"},
        "処理": ["検証に通り正規形が親と違うまで最大64回試す", "失敗したら新規生成する"],
        "引数": {"parent": "親の式"}, "戻り値": {"candidate": "子の候補"}} */
    [[nodiscard]] Candidate mutate(const FormulaSpec& parent);
    /* {"責務": {"crossover": "実数型の部分木を交換する型互換交叉"},
        "処理": ["第2親の部分木を第1親へ移し、型・深さ・個数を再検証する", "失敗したら第1親を変異する"],
        "引数": {"first": "第1親", "second": "第2親"}, "戻り値": {"candidate": "子の候補"}} */
    [[nodiscard]] Candidate crossover(const FormulaSpec& first, const FormulaSpec& second);
    /* {"責務": {"index": "0以上bound未満の整数"}, "処理": ["剰余を取る"], "引数": {"bound": "1以上"},
        "戻り値": {"index": "整数"}} */
    [[nodiscard]] std::size_t index(std::size_t bound);

  private:
    std::mt19937_64 rng_;
};

/* {"責務": {"optimize_constants": "構造を変えず定数だけを別予算で調整する"},
    "処理": ["定数を1つずつ倍・半分・符号そのままの増減で試し、fitnessが上がる時だけ採用する"],
    "引数": {"spec": "元の式", "fitness": "大きいほど良い評価", "budget": "fitnessを呼ぶ回数の上限（元の式の1回を含む）"},
    "戻り値": {"candidate": "最良の式と操作記録 constopt:<呼んだ回数>"}} */
[[nodiscard]] Candidate optimize_constants(const FormulaSpec& spec,
                                           const std::function<double(const FormulaSpec&)>& fitness,
                                           std::size_t budget);

/* {"責務": {"FormulaStatus": "候補の段階"}} */
enum class FormulaStatus : std::uint8_t { Generated, Screened, Selected, Champion, Rejected, ImportedUnverified };

/* {"責務": {"FormulaRecord": "保存する式（芋）と系譜（根）"},
    "フィールド": {"text": "正規形", "hash": "正規形ハッシュ", "parents": "親", "mutation": "操作記録",
      "seed": "生成seed", "generator_version": "生成規則の版", "feature_schema": "特徴量の版",
      "cost": "推定費用（ノード数）", "evaluations": "評価記録への参照", "status": "段階",
      "niche": "探索傾向の区分（未評価は空）", "fitness": "区分内の比較値"}} */
struct FormulaRecord {
    std::string text;
    std::uint64_t hash = 0;
    std::vector<std::uint64_t> parents;
    std::string mutation;
    std::uint64_t seed = 0;
    std::uint32_t generator_version = kGeneratorVersion;
    std::string feature_schema{kFeatureSchema};
    std::size_t cost = 0;
    std::vector<std::string> evaluations;
    FormulaStatus status = FormulaStatus::Generated;
    std::string niche;
    double fitness = 0.0;
};

/* {"責務": {"FormulaArchive": "重複排除・失敗式の再生成抑制・系譜・区分ごとの最良・予算上限・checkpoint"},
    "フィールド": {"records_": "ハッシュごとの記録", "capacity_": "生成予算（記録数の上限）"}} */
class FormulaArchive {
  public:
    /* {"責務": {"FormulaArchive": "生成予算を指定して作る"}, "処理": [], "引数": {"capacity": "記録数の上限（1以上）"},
        "戻り値": [], "エラー": {"std::invalid_argument": "0"}} */
    explicit FormulaArchive(std::size_t capacity);
    /* {"責務": {"add": "新しい候補を記録する"}, "処理": ["重複・失敗式・予算超過は記録しない"],
        "引数": {"candidate": "候補", "seed": "生成seed"}, "戻り値": {"added": "記録したらtrue"}} */
    bool add(const Candidate& candidate, std::uint64_t seed);
    /* {"責務": {"find": "記録を探す"}, "処理": [], "引数": {"hash": "正規形ハッシュ"},
        "戻り値": {"record": "記録。無ければnullptr"}} */
    [[nodiscard]] FormulaRecord* find(std::uint64_t hash);
    /* {"責務": {"records": "全記録"}, "処理": [], "引数": {}, "戻り値": {"records": "ハッシュ順の記録"}} */
    [[nodiscard]] const std::map<std::uint64_t, FormulaRecord>& records() const noexcept;
    /* {"責務": {"elites": "区分ごとの最良の記録"}, "処理": ["失敗式と区分なしを除き、区分ごとにfitness最大を取る"],
        "引数": {}, "戻り値": {"elites": "区分名の順の最良ハッシュ"}} */
    [[nodiscard]] std::vector<std::uint64_t> elites() const;
    /* {"責務": {"serialize": "再開用の文書にする"}, "処理": ["ヘッダー行と記録を1行ずつタブ区切りで書く"],
        "引数": {}, "戻り値": {"text": "文書"}, "エラー": {"std::invalid_argument": "文字列欄にタブや改行がある"}} */
    [[nodiscard]] std::string serialize() const;
    /* {"責務": {"deserialize": "再開用の文書を読む"}, "処理": ["各行の式を再検証し、ハッシュの一致を確かめる"],
        "引数": {"text": "文書"}, "戻り値": {"archive": "復元したarchive"},
        "エラー": {"std::invalid_argument": "形式・版・ハッシュの不一致"}} */
    [[nodiscard]] static FormulaArchive deserialize(std::string_view text);

  private:
    std::size_t capacity_;
    std::map<std::uint64_t, FormulaRecord> records_;
};

/* {"責務": {"probe_signature": "固定の特徴量の組に対する順位で、意味が近い式を検出する"},
    "処理": ["固定probeを評価し順位の列を文字列にする", "一致は完全同値の証明ではない"],
    "引数": {"spec": "式"}, "戻り値": {"signature": "順位の文字列"}} */
[[nodiscard]] std::string probe_signature(const FormulaSpec& spec);

/* {"責務": {"split_fields": "区切り文字で分割する"}, "処理": ["空欄も残す"],
    "引数": {"line": "文字列", "separator": "区切り"}, "戻り値": {"fields": "欄の列"}} */
[[nodiscard]] std::vector<std::string> split_fields(std::string_view line, char separator);

} // namespace kadoka::formula_search
