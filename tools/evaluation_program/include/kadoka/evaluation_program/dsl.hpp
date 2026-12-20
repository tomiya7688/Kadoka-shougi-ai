#pragma once

/*
{
  "責務": {
    "dsl": "Evaluation DSL v1: 型付きの整数・真偽値の式（AST）を、検査・正準形・hash・有限予算の評価で扱う"
  },
  "補足": [
    "依存: [feature_library.hpp（特徴量の添字と名前）]"
  ]
}
*/

#include "kadoka/evaluation_program/feature_library.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// DSL の版。hash の入力に含める。
inline constexpr std::string_view kDslVersion = "dsl_v1";

// 式の値の絶対値の上限（2^40）。結果はこの範囲へ飽和させる。#319 仮の値。
inline constexpr std::int64_t kValueLimit = std::int64_t{1} << 40;

// 比率の尺度（a / (a + b) を千分率で表す）。#319 仮の値。
inline constexpr std::int64_t kRatioScale = 1000;

// 有界ループの反復数の上限。#319 仮の値。
inline constexpr int kMaxLoopCount = 16;

// 定数の絶対値の上限。#319 仮の値。
inline constexpr std::int64_t kMaxConstant = 100000;

/*
{
  "責務": {
    "DslLimits": "式の検査の上限（木の深さと費用）を保持する"
  },
  "フィールド": {
    "max_depth": "木の深さの上限（既定8）",
    "max_ops": "費用の上限（節点数と有界ループの反復の和。既定512）"
  },
  "補足": [
    "既定値は #319 仮の値。実測後に設計書の仮の値の表で版を上げて決める"
  ]
}
*/
struct DslLimits {
    int max_depth = 8;
    std::int64_t max_ops = 512;
};

// 式の演算子。
enum class Op : std::uint8_t {
    Const,   // 整数定数（value）
    Feature, // 特徴量（value は特徴量の添字）
    Add,
    Sub,
    Mul,
    Div,
    Min,
    Max,
    Abs,
    Clamp,    // clamp(x, lo, hi) = min(max(x, lo), hi)
    Log2,     // 0以下は0、床の対数
    Sqrt,     // 負は0、整数平方根の床
    Ratio,    // a / (a + b) * kRatioScale、分母0は0
    SumRange, // 特徴量 value から count 個の和（有界ループ）
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    And,
    Or,
    Not,
    If, // if(cond, then, else)
};

/*
{
  "責務": {
    "Node": "式の木の1節点（演算子・値・子）を保持する"
  },
  "フィールド": {
    "op": "演算子",
    "value": "定数値か特徴量の添字",
    "count": "SumRange の反復数",
    "children": "子の節点（演算子の引数の順）"
  }
}
*/
struct Node {
    Op op = Op::Const;
    std::int64_t value = 0;
    int count = 0;
    std::vector<Node> children{};
};

// 式の型。
enum class Type : std::uint8_t {
    Int,
    Bool,
};

/*
{
  "責務": {
    "make_const": "定数の節点を作る"
  },
  "処理": [
    "1: 値を入れた Const 節点を返す"
  ],
  "引数": {
    "value": "定数値"
  },
  "戻り値": {
    "node": "定数の節点"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] Node make_const(std::int64_t value);

/*
{
  "責務": {
    "make_feature": "特徴量の節点を作る"
  },
  "処理": [
    "1: 添字を入れた Feature 節点を返す"
  ],
  "引数": {
    "index": "特徴量の添字"
  },
  "戻り値": {
    "node": "特徴量の節点"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] Node make_feature(std::size_t index);

/*
{
  "責務": {
    "make_op": "演算子の節点を子つきで作る"
  },
  "処理": [
    "1: 演算子と子を入れた節点を返す"
  ],
  "引数": {
    "op": "演算子",
    "children": "子の節点"
  },
  "戻り値": {
    "node": "演算子の節点"
  },
  "副作用": {},
  "エラー": [
    "なし（引数の個数は check_program で検査する）"
  ]
}
*/
[[nodiscard]] Node make_op(Op op, std::vector<Node> children);

/*
{
  "責務": {
    "node_type": "検査済みの節点の型（Int か Bool）を返す"
  },
  "処理": [
    "1: 演算子ごとに結果の型を返す",
    "2: If は両枝の型を返す"
  ],
  "引数": {
    "node": "検査済みの節点"
  },
  "戻り値": {
    "type": "節点の型"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の木では結果が不定。呼び出し前に check_program を通す）"
  ]
}
*/
[[nodiscard]] Type node_type(const Node& node);

/*
{
  "責務": {
    "check_program": "式が型・arity・木の深さ・費用・値の範囲の規則を満たすかを検査する"
  },
  "処理": [
    "1: 特徴量の添字と有界ループの範囲を確かめる",
    "2: 子の個数と型を確かめる",
    "3: 木の深さと費用（節点数＋反復の和）を確かめる",
    "4: 根が Int であることを確かめる"
  ],
  "引数": {
    "root": "検査する式",
    "limits": "検査の上限"
  },
  "戻り値": {
    "error": "違反の説明。問題が無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::optional<std::string> check_program(const Node& root, const DslLimits& limits);

/*
{
  "責務": {
    "program_cost": "式の費用（節点数と有界ループの反復の和）を返す"
  },
  "処理": [
    "1: 節点を数える",
    "2: SumRange は反復数を足す"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "cost": "費用"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::int64_t program_cost(const Node& root);

/*
{
  "責務": {
    "to_canonical_text": "式の正準テキストを返す（可換な演算の子は辞書順）"
  },
  "処理": [
    "1: 子を再帰的に正準化する",
    "2: 可換な演算の子を並べ替える",
    "3: S式の形で連結する"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "text": "正準テキスト（例: (add $own_pawn 3)）"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string to_canonical_text(const Node& root);

/*
{
  "責務": {
    "parse_program": "正準テキスト（S式）を式の木へ読み込む"
  },
  "処理": [
    "1: 字句へ分ける",
    "2: S式を木にする",
    "3: 余りの字句が無いことを確かめる"
  ],
  "引数": {
    "text": "式のテキスト"
  },
  "戻り値": {
    "root": "式の木"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "形式が不正、未知の演算・特徴量、余りの字句は"
  }
}
*/
[[nodiscard]] Node parse_program(std::string_view text);

/*
{
  "責務": {
    "program_hash": "式の正準テキストと DSL の版から64bitのhash（16桁の16進）を作る"
  },
  "処理": [
    "1: 版と正準テキストを連結する",
    "2: FNV-1a 64bit で畳み込む",
    "3: 16桁の16進にする"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "hash": "16桁の16進文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string program_hash(const Node& root);

/*
{
  "責務": {
    "evaluate_program": "検査済みの式を特徴量の値で評価する（真偽値は0か1）"
  },
  "処理": [
    "1: 節点を再帰的に評価する",
    "2: 演算結果を ±kValueLimit に飽和させる",
    "3: 0除算は0とする"
  ],
  "引数": {
    "root": "検査済みの式",
    "features": "特徴量ベクトル"
  },
  "戻り値": {
    "value": "式の値"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の式は不定。呼び出し前に check_program を通す）"
  ]
}
*/
[[nodiscard]] std::int64_t evaluate_program(const Node& root, const FeatureVector& features);

} // namespace kadoka::evaluation_program
