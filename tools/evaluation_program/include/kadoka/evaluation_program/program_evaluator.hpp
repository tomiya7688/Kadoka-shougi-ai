#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Search integration / Pure reference。重みの配列は持たず、式と定数だけで評価する", "Evaluation Program を探索の葉の評価関数（alpha_beta::Evaluator）として使う。内訳の記録と、参照用の純粋な記号評価（pure_symbolic_evaluation_v1）を提供する", "alpha_beta_search.hpp（Evaluator の境界）", "dsl.hpp（式の評価）", "feature_library.hpp（特徴量）"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/feature_library.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// 参照用の純粋な記号評価の名前（名前なしの Reference AI として扱う）
inline constexpr std::string_view kPureSymbolicReferenceName = "pure_symbolic_evaluation_v1";

// #319 仮の値: 探索へ渡す評価値の絶対値の上限。詰みの点（alpha_beta の kMateScore）より十分小さくする。
inline constexpr int kMaxEvalScore = 100000;

/*
{
  "責務": {"EvaluationTrace": "1局面の評価の内訳（値・特徴量・節点ごとの記録・費用）"},
  "フィールド": {"score": "探索へ渡す評価値（kMaxEvalScore で飽和）", "raw": "式の根の値", "features": "特徴量の値（FeatureLibrary の順）", "entries": "節点ごとの経路・演算・値（評価の順）", "ops": "数えた演算の数"}
}
*/
struct EvaluationTrace {
    int score = 0;
    std::int64_t raw = 0;
    std::vector<std::int64_t> features;
    std::vector<TraceEntry> entries;
    std::size_t ops = 0;
};

/*
{
  "責務": {"ProgramEvaluator": "検査済みの Evaluation Program を葉の評価関数として使う"},
  "フィールド": {"root_": "検査済みの式", "library_": "特徴量の表（静的寿命）", "limits_": "上限", "hash_": "式の identity"},
  "処理": ["生成時に式の制約を検査する", "局面の特徴量を計算する", "式を評価し、評価値の範囲に飽和させる"],
  "補足": ["予算は max_nodes 以下の式なら超えない（節点は高々1回評価されるため）"]
}
*/
class ProgramEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": {"ProgramEvaluator": "式を検査して評価器を作る"},
      "引数": {"root": "評価する式（所有権を受け取る）", "library": "特徴量の表（静的寿命であること）", "limits": "上限"},
      "戻り値": {"evaluator": "作った評価器"},
      "副作用": {},
      "エラー": {},
      "補足": ["制約違反は std::invalid_argument"]
    }
    */
    ProgramEvaluator(Node root, const FeatureLibrary& library, ProgramLimits limits);

    /*
    {
      "責務": {"evaluate": "局面を手番側の視点の整数評価値にする"},
      "処理": ["特徴量を計算する", "式を評価する", "kMaxEvalScore の範囲に飽和させる"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": {"score": "手番側の視点の評価値"},
      "副作用": {},
      "エラー": {},
      "補足": ["なし（検査済みの式は予算を超えない）"]
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /*
    {
      "責務": {"explain": "局面の評価の内訳を記録する"},
      "処理": ["特徴量を計算する", "記録つきで式を評価する", "評価値を飽和させる"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": {"trace": "内訳"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] EvaluationTrace explain(const shogi::Position& position) const;

    /*
    {
      "責務": {"root": "検査済みの式を返す"},
      "引数": {},
      "戻り値": {"root": "式への参照"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const Node& root() const noexcept {
        return root_;
    }

    /*
    {
      "責務": {"hash": "式の identity（program_hash）を返す"},
      "引数": {},
      "戻り値": {"hash": "16桁の16進"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::string& hash() const noexcept {
        return hash_;
    }

  private:
    Node root_;
    const FeatureLibrary& library_;
    ProgramLimits limits_;
    std::string hash_;
};

/*
{
  "責務": {"make_pure_symbolic_reference": "pure_symbolic_evaluation_v1 の式を作る"},
  "処理": ["盤上と持ち駒の駒数の差を足す", "合法手数の差を足す", "定数を使わず、手番側と相手側の差だけで表す"],
  "引数": {"library": "特徴量の表"},
  "戻り値": {"root": "参照用の式（検査済み）"},
  "副作用": {},
  "エラー": {},
  "補足": ["特徴量の名前が表に無ければ std::logic_error"]
}
*/
[[nodiscard]] Node make_pure_symbolic_reference(const FeatureLibrary& library);

} // namespace kadoka::evaluation_program
