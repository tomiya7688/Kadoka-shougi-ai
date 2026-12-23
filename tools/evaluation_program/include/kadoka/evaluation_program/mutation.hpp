#pragma once

/*
{
  "責務": {
    "mutation": "式の生成・変異・交叉: 決定的な乱数（SplitMix64）で型を保つ式を作り、係数変異・構造変異・部分木交叉を区別して記録する"
  },
  "補足": [
    "依存: [dsl.hpp（式の木・型・検査）]"
  ]
}
*/

#include "kadoka/evaluation_program/dsl.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::evaluation_program {

// ランダム生成の定数の絶対値の上限。#319 仮の値。
inline constexpr std::int64_t kRandomConstantLimit = 64;

// 係数変異で1回に変える量の上限。#319 仮の値。
inline constexpr std::int64_t kCoefficientStep = 8;

/*
{
  "責務": {
    "SplitMix64": "種から決定的な64bit乱数列を作る（同じ種なら同じ列）"
  },
  "フィールド": {
    "state_": "内部状態"
  }
}
*/
class SplitMix64 {
  public:
    /*
    {
      "責務": {
        "SplitMix64": "種を与えて乱数器を作る"
      },
      "引数": {
        "seed": "種"
      },
      "戻り値": {
        "rng": "作った乱数器"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    explicit SplitMix64(std::uint64_t seed);

    /*
    {
      "責務": {
        "next": "次の64bit乱数を返す"
      },
      "処理": [
        "1: 内部状態を進める",
        "2: 混ぜて返す"
      ],
      "引数": {},
      "戻り値": {
        "value": "64bit乱数"
      },
      "副作用": [
        "内部状態を進める"
      ],
      "エラー": {}
    }
    */
    [[nodiscard]] std::uint64_t next();

    /*
    {
      "責務": {
        "below": "0以上 n 未満の一様乱数を返す"
      },
      "処理": [
        "1: n が0なら0を返す",
        "2: next の値を n で割った余りを返す"
      ],
      "引数": {
        "n": "上限（含まない）"
      },
      "戻り値": {
        "value": "0以上 n 未満の値"
      },
      "副作用": [
        "内部状態を進める"
      ],
      "エラー": {}
    }
    */
    [[nodiscard]] std::uint64_t below(std::uint64_t n);

  private:
    std::uint64_t state_;
};

// 変異・交叉の種類（provenance に記録する）。
enum class MutationKind : std::uint8_t {
    Generation,  // ランダム生成
    Coefficient, // 定数の変更（係数変異）
    Structure,   // 部分木の差し替え（構造変異）
    Crossover,   // 部分木の交換（交叉）
};

/*
{
  "責務": {
    "kind_name": "変異の種類の名前を返す"
  },
  "処理": [
    "1: 種類ごとの名前を返す"
  ],
  "引数": {
    "kind": "変異の種類"
  },
  "戻り値": {
    "name": "記録に使う名前"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string_view kind_name(MutationKind kind);

/*
{
  "責務": {
    "Provenance": "個体の系譜（種類・親の hash・世代）を保持する"
  },
  "フィールド": {
    "kind": "変異の種類",
    "parent_hash": "親の hash（生成では空）",
    "second_parent_hash": "交叉の相手の hash（無ければ空）",
    "generation": "生まれた世代"
  }
}
*/
struct Provenance {
    MutationKind kind = MutationKind::Generation;
    std::string parent_hash{};
    std::string second_parent_hash{};
    int generation = 0;
};

/*
{
  "責務": {
    "random_program": "型の正しいランダムな式を作る（費用と深さの上限を満たすまで試す）"
  },
  "処理": [
    "1: 根を Int として生成する",
    "2: 上限を満たすか検査する",
    "3: 満たすまで数回再生成し、だめなら定数0を返す"
  ],
  "引数": {
    "rng": "乱数器",
    "limits": "検査の上限"
  },
  "戻り値": {
    "root": "検査を通る式"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": [
    "なし（最後の手段は定数0で、これは常に検査を通る）"
  ]
}
*/
[[nodiscard]] Node random_program(SplitMix64& rng, const DslLimits& limits);

/*
{
  "責務": {
    "mutate_coefficient": "式の定数の1つを変える（係数変異）"
  },
  "処理": [
    "1: 定数の節点を数える",
    "2: 一様に1つ選ぶ",
    "3: ±kCoefficientStep の範囲で値を変え、±kMaxConstant に収める"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "変えた式。定数が無ければ元の式と同じ"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
[[nodiscard]] Node mutate_coefficient(const Node& root, SplitMix64& rng);

/*
{
  "責務": {
    "mutate_constant_random": "式の定数の1つを、±kRandomConstantLimit の一様乱数で置き換える（定数のランダム探索の候補）"
  },
  "処理": [
    "1: 定数の節点を数える",
    "2: 一様に1つ選ぶ",
    "3: -kRandomConstantLimit から kRandomConstantLimit の一様乱数に置き換える"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "変えた式。定数が無ければ元の式と同じ"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
[[nodiscard]] Node mutate_constant_random(const Node& root, SplitMix64& rng);

/*
{
  "責務": {
    "mutate_structure": "式の1つの部分木を、同じ型のランダムな部分木に差し替える（構造変異）"
  },
  "処理": [
    "1: 節点を一様に1つ選ぶ",
    "2: その型の部分木を生成する",
    "3: 差し替えて返す"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器",
    "limits": "生成の上限"
  },
  "戻り値": {
    "child": "差し替えた式（上限の検査は呼び出し側）"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
[[nodiscard]] Node mutate_structure(const Node& root, SplitMix64& rng, const DslLimits& limits);

/*
{
  "責務": {
    "crossover": "2つの式の同じ型の部分木を交換する（部分木交叉）"
  },
  "処理": [
    "1: 片方の節点を一様に選ぶ",
    "2: 同じ型の節点をもう一方から一様に選ぶ",
    "3: 部分木を交換して子を返す"
  ],
  "引数": {
    "a": "1つ目の式",
    "b": "2つ目の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "交叉の子。同じ型の節点が無ければ空"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
[[nodiscard]] std::optional<Node> crossover(const Node& a, const Node& b, SplitMix64& rng);

} // namespace kadoka::evaluation_program
