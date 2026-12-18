#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Program optimizer baseline / Population / Hall of Fame / Anti-overfit gate。重みの更新は行わない", "Evaluation Program の集団を、変異と交叉と選択で世代ごとに改良する（GP のベースライン）。世代ごとの殿堂と、未見の局面での保留検査を提供する", "dsl.hpp", "mutation.hpp", "feature_library.hpp"]
}
*/

#include "kadoka/evaluation_program/mutation.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {"SearchConfig": "探索の設定（乱数の種・集団の大きさ・世代数・子の数・式の上限・複雑さの罰則）"},
  "フィールド": {"seed": "乱数の種", "population_size": "集団の大きさ（2以上）", "generations": "世代数（0以上）", "offspring_per_generation": "1世代で作る子の試行数（1以上）", "limits": "式の上限", "complexity_penalty": "節点1つあたりの罰則（0なら罰則なし）"},
  "補足": ["#319 仮の値。既定の罰則は0で、式を短くするために勝率を犠牲にしない"]
}
*/
struct SearchConfig {
    std::uint64_t seed = 1;
    std::size_t population_size = 6;           // #319 仮の値
    std::size_t generations = 3;               // #319 仮の値
    std::size_t offspring_per_generation = 12; // #319 仮の値
    ProgramLimits limits{};
    double complexity_penalty = 0.0; // #319 仮の値（A/B の対照として既定は0）
};

// 適応度の関数（式を受け取り、大きいほど良い値を返す）
using FitnessFunction = std::function<double(const Node&)>;

/*
{
  "責務": {"Provenance": "1回の変異・交叉の記録（系譜）"},
  "フィールド": {"generation": "生まれた世代", "kind": "変異の種類", "op": "操作名", "parent_hash": "親の identity", "child_hash": "子の identity"}
}
*/
struct Provenance {
    std::size_t generation = 0;
    MutationKind kind = MutationKind::Coefficient;
    std::string op;
    std::string parent_hash;
    std::string child_hash;
};

/*
{
  "責務": {"Individual": "集団の1個体（式・identity・世代・適応度・系譜）"},
  "フィールド": {"root": "式", "hash": "program_hash", "canonical_text": "正準テキスト", "generation": "生まれた世代", "fitness": "適応度（罰則込み）", "lineage": "系譜"}
}
*/
struct Individual {
    Node root;
    std::string hash;
    std::string canonical_text;
    std::size_t generation = 0;
    double fitness = 0.0;
    std::vector<Provenance> lineage;
};

/*
{
  "責務": {"GenerationRecord": "1世代の要約"},
  "フィールド": {"generation": "世代番号（0は初期集団）", "best": "最良の適応度", "mean": "平均の適応度", "population": "集団の大きさ", "evaluated": "この世代で新しく評価した子の数", "duplicates": "既出の identity として捨てた子の数", "rejected": "制約違反などで得られなかった子の数"}
}
*/
struct GenerationRecord {
    std::size_t generation = 0;
    double best = 0.0;
    double mean = 0.0;
    std::size_t population = 0;
    std::size_t evaluated = 0;
    std::size_t duplicates = 0;
    std::size_t rejected = 0;
};

/*
{
  "責務": {"SearchResult": "探索の結果（最良の個体・世代ごとの要約・殿堂・最終集団・評価回数）"},
  "フィールド": {"champion": "全世代を通した最良の個体", "history": "世代ごとの要約", "hall_of_fame": "各世代の最良個体（消さずに残す）", "population": "最終世代の集団（適応度の高い順）", "evaluations": "適応度の計算回数"}
}
*/
struct SearchResult {
    Individual champion;
    std::vector<GenerationRecord> history;
    std::vector<Individual> hall_of_fame;
    std::vector<Individual> population;
    std::size_t evaluations = 0;
};

/*
{
  "責務": {"run_program_search": "乱数の種から決定的に、集団の変異・交叉・選択を世代数だけ行い、最良の式を返す"},
  "処理": ["設定を検査する", "制約を満たす初期集団を作る", "各世代で親を選び、変異または交叉で子を作る", "identity で重複を捨て、適応度で上位を残す", "世代の最良を殿堂に加える"],
  "引数": {"library": "特徴量の表", "config": "設定", "fitness": "適応度の関数（同じ式には同じ値を返すこと）"},
  "戻り値": {"result": "探索の結果"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（乱数は内部で作る）", "設定の不正は std::invalid_argument。制約を満たす初期式を作れなければ std::runtime_error"]
}
*/
[[nodiscard]] SearchResult run_program_search(const FeatureLibrary& library, const SearchConfig& config,
                                              const FitnessFunction& fitness);

/*
{
  "責務": {"AntiOverfitPolicy": "過適合の判定の閾値。探索の前に決めて、結果と共に保存する"},
  "フィールド": {"min_margin": "参照の保留の値に足して上回る必要のある差（0以上）", "max_gap": "学習の値と保留の値の差の上限（0以上）"},
  "補足": ["#319 仮の値。既定値は対局の得点（0〜1）のスケールで決めた初期値。実測の根拠は設計書に記録する"]
}
*/
struct AntiOverfitPolicy {
    double min_margin = 0.0; // #319 仮の値
    double max_gap = 0.1;    // #319 仮の値（対局の得点の差で10ポイント）
};

/*
{
  "責務": {"HeldoutCheck": "保留（未見の局面・相手）での検査の結果"},
  "フィールド": {"train_fitness": "学習側の適応度", "heldout_score": "保留側の適応度", "reference_score": "参照の保留側の適応度", "gap": "学習と保留の差（学習−保留）", "passes": "閾値を両方満たせば true"}
}
*/
struct HeldoutCheck {
    double train_fitness = 0.0;
    double heldout_score = 0.0;
    double reference_score = 0.0;
    double gap = 0.0;
    bool passes = false;
};

/*
{
  "責務": {"check_heldout": "個体を保留側の適応度で検査し、事前に決めた閾値で通すか判定する（過適合の検知）"},
  "処理": ["保留側の適応度を求める", "学習との差を求める", "参照に min_margin を足した値以上か確かめる", "差が max_gap 以下か確かめる"],
  "引数": {"champion": "検査する個体", "heldout": "保留側の適応度の関数", "reference_score": "参照の保留側の適応度", "train_fitness": "学習側の適応度", "policy": "閾値"},
  "戻り値": {"check": "検査の結果"},
  "副作用": {},
  "エラー": {},
  "補足": ["閾値が負または非有限なら std::invalid_argument"]
}
*/
[[nodiscard]] HeldoutCheck check_heldout(const Individual& champion, const FitnessFunction& heldout,
                                         double reference_score, double train_fitness, const AntiOverfitPolicy& policy);

/*
{
  "責務": {"check_heldout": "既定の閾値（AntiOverfitPolicy の既定値）で保留検査を行う"},
  "引数": {"champion": "検査する個体", "heldout": "保留側の適応度の関数", "reference_score": "参照の値", "train_fitness": "学習側の適応度"},
  "戻り値": {"check": "検査の結果"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] HeldoutCheck check_heldout(const Individual& champion, const FitnessFunction& heldout,
                                         double reference_score, double train_fitness);

} // namespace kadoka::evaluation_program
