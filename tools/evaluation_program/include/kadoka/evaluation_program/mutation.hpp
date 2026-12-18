#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Program mutation / crossover。乱数は SplitMix64 の自前実装で、処理系に依らず同じ seed から同じ列を得る", "Program の生成・変異・交叉を、決定的な乱数で行う。係数変異と構造変異を別の種類として記録できるようにする", "dsl.hpp（式の木と検査）", "feature_library.hpp（特徴量の番号）"]
}
*/

#include "kadoka/evaluation_program/dsl.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::evaluation_program {

// #319 仮の値: 1回の変異で、制約を満たす子が得られるまでの試行の上限
inline constexpr std::size_t kMutationAttempts = 8;

/*
{
  "責務": {"SplitMix64": "決定的な擬似乱数の生成器"},
  "フィールド": {"state_": "内部状態"},
  "補足": ["同じ seed からは処理系に関係なく同じ列が出る"]
}
*/
class SplitMix64 {
  public:
    /*
    {
      "責務": {"SplitMix64": "seed から内部状態を作る"},
      "引数": {"seed": "乱数の種"},
      "戻り値": {"generator": "作った生成器"},
      "副作用": {},
      "エラー": {}
    }
    */
    explicit SplitMix64(std::uint64_t seed);

    /*
    {
      "責務": {"next": "次の64bitの乱数を返す"},
      "引数": {},
      "戻り値": {"value": "乱数"},
      "副作用": {},
      "エラー": {},
      "補足": ["内部状態を進める"]
    }
    */
    [[nodiscard]] std::uint64_t next();

    /*
    {
      "責務": {"below": "0以上 bound 未満の乱数を返す"},
      "処理": ["next の値を bound で割った余りを返す"],
      "引数": {"bound": "上限（1以上であること）"},
      "戻り値": {"value": "0以上 bound 未満の値"},
      "副作用": {},
      "エラー": {},
      "補足": ["内部状態を進める", "bound が0なら0を返す（呼び出し側で避ける）"]
    }
    */
    [[nodiscard]] std::uint64_t below(std::uint64_t bound);

  private:
    std::uint64_t state_;
};

/*
{
  "責務": {"MutationKind": "変異の種類。係数の変更と構造の変更と交叉を分けて記録する"},
  "補足": ["Coefficient は定数の値だけを変える。Structure は木の形を変える。Crossover は2つの親の部分木を交換する"]
}
*/
enum class MutationKind : std::uint8_t {
    Coefficient,
    Structure,
    Crossover,
};

/*
{
  "責務": {"MutationOutcome": "変異の結果（子・種類・操作名）"},
  "フィールド": {"applied": "制約を満たす子が得られたか", "child": "子の式", "kind": "変異の種類", "op": "操作名（provenance に残す）"}
}
*/
struct MutationOutcome {
    bool applied = false;
    Node child;
    MutationKind kind = MutationKind::Coefficient;
    std::string op;
};

/*
{
  "責務": {"random_program": "制約を満たす根が Int の式を乱数で作る"},
  "処理": ["深さ3までの部分木を作る", "制約を確かめ、違えば作り直す（有限回）"],
  "引数": {"rng": "乱数の生成器（参照で進む）", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"root": "作った式"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める", "有限回の試行で作れなければ std::runtime_error"]
}
*/
[[nodiscard]] Node random_program(SplitMix64& rng, const FeatureLibrary& library, const ProgramLimits& limits);

/*
{
  "責務": {"mutate_program": "親の式から、係数または構造を変えた子を作る"},
  "処理": ["変異の種類に応じた操作を乱数で選ぶ", "子を作る", "制約を確かめ、違えば有限回まで作り直す"],
  "引数": {"parent": "親の式（変更しない）", "kind": "Coefficient か Structure", "rng": "乱数の生成器", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"outcome": "子と操作名。制約を満たす子が得られなければ applied=false で親を返す"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める", "kind が Crossover なら std::invalid_argument（crossover_programs を使う）"]
}
*/
[[nodiscard]] MutationOutcome mutate_program(const Node& parent, MutationKind kind, SplitMix64& rng,
                                             const FeatureLibrary& library, const ProgramLimits& limits);

/*
{
  "責務": {"crossover_programs": "2つの親から、同じ型の部分木を交換した子を作る"},
  "処理": ["親Aの整数の部分木を1つ選ぶ", "親Bの同じ型の部分木を1つ選ぶ", "Aの部分木をBの部分木で置き換える", "制約を確かめる"],
  "引数": {"first": "親A（変更しない）", "second": "親B（変更しない）", "rng": "乱数の生成器", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"outcome": "子と操作名。制約を満たす子が得られなければ applied=false"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める"]
}
*/
[[nodiscard]] MutationOutcome crossover_programs(const Node& first, const Node& second, SplitMix64& rng,
                                                 const FeatureLibrary& library, const ProgramLimits& limits);

} // namespace kadoka::evaluation_program
