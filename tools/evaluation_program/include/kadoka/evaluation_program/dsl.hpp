#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Evaluation DSL v1。値は整数のみ（NaN・Inf は発生しない）。除算は0除算を0にする。整数の結果は飽和させる", "Evaluation DSL v1: 型付きの式の木（AST）を、有限・決定的・副作用なしに評価する。正準テキストとハッシュを提供する", "feature_library.hpp（特徴量の番号と名前）"]
}
*/

#include "kadoka/evaluation_program/feature_library.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// DSL の版。Evaluation Program の identity に含める。
inline constexpr std::string_view kDslVersion = "dsl_v1";

// #319 仮の値: 整数の飽和範囲（絶対値）。探索の詰み点（1000000）より十分小さい値を選ぶ。
inline constexpr std::int64_t kValueLimit = std::int64_t{1} << 40;

// #319 仮の値: 定数の絶対値の上限。係数として自然な範囲に収める。
inline constexpr std::int64_t kMaxConstant = 1000000;

// #319 仮の値: 正規化比（ratio）の尺度。a / (a + b) を千分率で返す。
inline constexpr std::int64_t kRatioScale = 1000; // #319 仮の値（ratio の千分率の尺度）

// #319 仮の値: 有界ループ（sum_range）の1回の最大の反復数。特徴量の表の大きさ以下にする。
inline constexpr std::int64_t kMaxLoopCount = 16; // #319 仮の値（ループの上限。特徴量の表の大きさ以下）

/*
{
  "責務": {"ValueType": "式の型（整数か真偽値）"},
  "補足": ["Int と Bool は混ぜて演算できない。根の型は Int のみ"]
}
*/
enum class ValueType : std::uint8_t {
    Int,
    Bool,
};

/*
{
  "責務": {"OpKind": "式の演算の種類"},
  "補足": ["Const と Feature と SumRange は葉（SumRange は特徴量の範囲と反復数を持つ）。Abs・Not・Log2・Sqrt は1引数。Clamp と If は3引数。他は2引数"]
}
*/
enum class OpKind : std::uint8_t {
    Const,
    Feature,
    Add,
    Sub,
    Mul,
    Div,
    Min,
    Max,
    Abs,
    Clamp,
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    And,
    Or,
    Not,
    If,
    Log2,
    Sqrt,
    Ratio,
    SumRange,
};

/*
{
  "責務": {"ProgramLimits": "式の大きさと評価の費用の上限を保持する"},
  "フィールド": {"max_depth": "木の深さの上限（根は1）", "max_nodes": "節点数の上限", "max_ops": "1回の評価の費用の上限。費用は節点数と有界ループの反復数の和"},
  "補足": ["#319 仮の値。既定は探索の葉で1回あたりの費用を抑えるための初期値。費用の上限を検査で確かめるため、評価は予算を超えない"]
}
*/
struct ProgramLimits {
    std::size_t max_depth = 12; // #319 仮の値
    std::size_t max_nodes = 64; // #319 仮の値
    std::size_t max_ops = 64;   // #319 仮の値
};

/*
{
  "責務": {"Node": "式の木の1節点。値として扱い、子を所有する"},
  "フィールド": {"op": "演算の種類", "value": "Const の値", "feature": "Feature の番号", "children": "子の式（演算ごとに個数が決まる）"}
}
*/
struct Node {
    OpKind op = OpKind::Const;
    std::int64_t value = 0;
    std::size_t feature = 0;
    std::vector<Node> children;
};

/*
{
  "責務": {"make_const": "定数の葉を作る"},
  "引数": {"value": "定数の値"},
  "戻り値": {"node": "作った節点"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（範囲の確認は check_program で行う）"]
}
*/
[[nodiscard]] Node make_const(std::int64_t value);

/*
{
  "責務": {"make_feature": "特徴量の葉を作る"},
  "引数": {"feature": "特徴量の番号"},
  "戻り値": {"node": "作った節点"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] Node make_feature(std::size_t feature);

/*
{
  "責務": {"make_op": "演算の節点を作る"},
  "引数": {"op": "演算の種類", "children": "子の式（所有権を受け取る）"},
  "戻り値": {"node": "作った節点"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（個数と型の確認は check_program で行う）"]
}
*/
[[nodiscard]] Node make_op(OpKind op, std::vector<Node> children);

/*
{
  "責務": {"check_program": "式が型・個数・範囲・大きさの制約を満たすかを確かめる"},
  "処理": ["各節点の個数・型・特徴量の番号・定数の範囲・反復数を確かめる", "深さと節点数を確かめる", "費用（節点数と反復数の和）が max_ops 以下か確かめる", "根が Int か確かめる"],
  "引数": {"root": "確かめる式", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"type": "根の型（Int）"},
  "副作用": {},
  "エラー": {},
  "補足": ["制約違反は理由つきの std::invalid_argument"]
}
*/
ValueType check_program(const Node& root, const FeatureLibrary& library, const ProgramLimits& limits);

/*
{
  "責務": {"make_sum_range": "特徴量の範囲（start 以上 start+count 未満）の合計を求める有界ループの葉を作る"},
  "引数": {"start": "最初の特徴量の番号", "count": "反復数（1以上 kMaxLoopCount 以下）"},
  "戻り値": {"node": "作った節点"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（範囲の確認は check_program で行う）"]
}
*/
[[nodiscard]] Node make_sum_range(std::size_t start, std::int64_t count);

/*
{
  "責務": {"type_of": "整合した式の節点の型を返す"},
  "処理": ["演算の種類から型を決める", "If は then 側の型を返す"],
  "引数": {"node": "型を求める節点（整合していること）"},
  "戻り値": {"type": "型"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（整合しない式の結果は未定義。check_program を先に通す）"]
}
*/
[[nodiscard]] ValueType type_of(const Node& node);

/*
{
  "責務": {"node_count": "式の節点数を数える"},
  "引数": {"root": "数える式"},
  "戻り値": {"count": "節点数"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::size_t node_count(const Node& root);

/*
{
  "責務": {"tree_depth": "式の深さを求める（根は1）"},
  "引数": {"root": "求める式"},
  "戻り値": {"depth": "深さ"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::size_t tree_depth(const Node& root);

/*
{
  "責務": {"to_canonical_text": "式を正準テキストにする（可換な演算の子は正準テキストの辞書順に並べる）"},
  "処理": ["葉は定数 \"-12\" と特徴量 \"$name\" にする", "演算は \"(op 子 子)\" にする", "可換な演算の子を並べ替える"],
  "引数": {"root": "変換する式", "library": "特徴量の名前を引く表"},
  "戻り値": {"text": "正準テキスト"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（整合した式を前提とする）"]
}
*/
[[nodiscard]] std::string to_canonical_text(const Node& root, const FeatureLibrary& library);

/*
{
  "責務": {"parse_program": "正準テキストの式を読み込み、制約を確かめる"},
  "処理": ["深さの上限を超える前に打ち切る", "括弧・演算名・特徴量名・定数を読む", "check_program で検査する"],
  "引数": {"text": "式のテキスト", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"root": "読み込んだ式"},
  "副作用": {},
  "エラー": {},
  "補足": ["形式の誤り・未知の名前・制約違反は std::invalid_argument"]
}
*/
[[nodiscard]] Node parse_program(std::string_view text, const FeatureLibrary& library, const ProgramLimits& limits);

/*
{
  "責務": {"program_hash": "式の identity を16桁の16進のハッシュにする（DSL の版を含む）"},
  "処理": ["\"dsl_v1\" と改行と正準テキストをつなぐ", "FNV-1a 64 bit で求める", "16桁の小文字の16進にする"],
  "引数": {"root": "式", "library": "特徴量の表"},
  "戻り値": {"hash": "16桁の16進の文字列"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string program_hash(const Node& root, const FeatureLibrary& library);

/*
{
  "責務": {"TraceEntry": "評価中の1節点の記録（経路・演算・値）"},
  "フィールド": {"path": "根からの経路（根は \"r\"、子は \"r.0\" のように番号を続ける）", "op": "演算名", "value": "その節点の値"}
}
*/
struct TraceEntry {
    std::string path;
    std::string op;
    std::int64_t value = 0;
};

/*
{
  "責務": {"EvalOutcome": "評価の結果と費用"},
  "フィールド": {"ok": "予算内で完了したか", "value": "根の値（ok が偽なら0）", "ops": "数えた演算の数"}
}
*/
struct EvalOutcome {
    bool ok = true;
    std::int64_t value = 0;
    std::size_t ops = 0;
};

/*
{
  "責務": {"evaluate_program": "特徴量の列を入力に式を評価する。副作用のない決定的な評価"},
  "処理": ["節点を子から順に評価する", "演算ごとに飽和・0除算の規則を適用する", "予算を超えたら評価を止める", "trace が有効なら節点ごとに記録する"],
  "引数": {"root": "評価する式（check_program 済み）", "features": "特徴量の値（FeatureLibrary::compute と同じ順）", "max_ops": "演算の上限", "trace": "記録先（空ならnullptr）"},
  "戻り値": {"outcome": "値と費用"},
  "副作用": {},
  "エラー": {},
  "補足": ["trace が有効なら記録先に追記する", "予算超過は ok=false で返す。例外は投げない"]
}
*/
[[nodiscard]] EvalOutcome evaluate_program(const Node& root, const std::vector<std::int64_t>& features,
                                           std::size_t max_ops, std::vector<TraceEntry>* trace);

} // namespace kadoka::evaluation_program
