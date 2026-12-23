#pragma once

/* {
  "責務": "探索式（FormulaSpec）の型付きAST・保護演算・検証・正規化ハッシュと、PUCT式による子選択を提供する（#433 の依存なし部分）",
  "依存": ["kadoka_shogi_tree_strategy（ChildStats・PuctStrategy）", "標準ライブラリ"]
} */

#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": "式ノードの演算種別。引数の個数は arity で決まり、値は有限の実数だけを扱う",
  "処理": ["Constant と Feature は葉", "Neg・Abs・Log1p・SafeSqrt は単項", "Add 以下の二項と Clip・Conditional は三項を含む"]
} */
enum class Op {
    Constant,
    Feature,
    Neg,
    Abs,
    Log1p,
    SafeSqrt,
    Add,
    Sub,
    Mul,
    ProtectedDiv,
    Min,
    Max,
    Clip,
    Conditional,
};

/* {
  "責務": "子選択で式に渡す特徴量の添字。スキーマ版 feature-v1 の順序に従う",
  "フィールド": {
    "Q": "子の平均価値（手番視点、未訪問は0）",
    "Prior": "子の事前確率",
    "ParentVisits": "親の訪問数（子の訪問数の合計を1以上に丸めた値）",
    "ChildVisits": "子の訪問回数"
  }
} */
enum class FeatureIndex : std::size_t {
    Q = 0,
    Prior = 1,
    ParentVisits = 2,
    ChildVisits = 3,
};

/* 特徴量の個数（feature-v1 のスキーマ長） */
inline constexpr std::size_t kFeatureCount = 4;

/* 引数が無いことを示す番兵の添字 */
inline constexpr std::size_t kNoNode = std::numeric_limits<std::size_t>::max();

/* {
  "責務": "特徴量の並びを表す固定長の値配列",
  "フィールド": {"要素": "FeatureIndex の順に並ぶ有限の実数"}
} */
using FeatureVector = std::array<double, kFeatureCount>;

/* {
  "責務": "式の1ノード。子は添字で参照し、常に自分より小さい添字だけを指す",
  "フィールド": {
    "op": "演算種別",
    "constant": "Constant の値（有限）",
    "feature": "Feature の添字（FeatureIndex の値）",
    "args": "子ノードの添字。使わない引数は kNoNode"
  }
} */
struct Node {
    Op op = Op::Constant;
    double constant = 0.0;
    std::size_t feature = 0;
    std::array<std::size_t, 3> args{kNoNode, kNoNode, kNoNode};
};

/* {
  "責務": "ノードの配列と根の添字で表す型付きでない実数式（AST）",
  "フィールド": {
    "nodes": "ノードの配列。子の添字は親より小さい",
    "root": "式の根ノードの添字"
  }
} */
struct Expression {
    std::vector<Node> nodes;
    std::size_t root = kNoNode;
};

/* {
  "責務": "式の大きさと定数の上限を保持する。各値は呼び出し側で変更でき、初期値は #433 の初期設定である",
  "フィールド": {
    "max_depth": "根から葉までのノード数の上限（初期値 8）",
    "max_nodes": "ノード数の上限。評価時の実行命令数の上限と一致する（初期値 64）",
    "max_abs_constant": "定数の絶対値の上限（初期値 1e6）"
  }
} */
struct FormulaLimits {
    std::size_t max_depth = 8;     /* #433 初期設定。探索式の大きさの上限 */
    std::size_t max_nodes = 64;    /* #433 初期設定。実行命令数の上限と一致 */
    double max_abs_constant = 1e6; /* #433 初期設定。定数の絶対値の上限 */
};

/* {
  "責務": "式の検証で見つけた最初の不備を表す",
  "フィールド": {
    "None": "不備なし",
    "EmptyExpression": "ノードが1つも無い",
    "TooManyNodes": "ノード数が上限を超える",
    "BadRoot": "根の添字が範囲外",
    "BadArity": "引数の個数が演算種別と合わない",
    "BadReference": "子の添字が範囲外、または自分以上を指す（循環と前方参照を禁止）",
    "BadFeature": "特徴量の添字が範囲外",
    "NonFiniteConstant": "定数が NaN または無限大",
    "ConstantTooLarge": "定数の絶対値が上限を超える",
    "TooDeep": "根の深さが上限を超える"
  }
} */
enum class ValidationError {
    None,
    EmptyExpression,
    TooManyNodes,
    BadRoot,
    BadArity,
    BadReference,
    BadFeature,
    NonFiniteConstant,
    ConstantTooLarge,
    TooDeep,
};

/* {
  "責務": "検証エラーの名前を返す",
  "引数": {"error": "検証結果"},
  "戻り値": "エラー名（英字）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view to_string(ValidationError error) noexcept;

/* {
  "責務": "式を検証する。子の添字は親より小さいことを要求し、循環と前方参照を型の段階で排除する",
  "処理": [
    "1: 空・ノード数・根の範囲を検査する",
    "2: 各ノードの引数の個数・添字・特徴量・定数を検査する",
    "3: 根の深さを計算して上限と比べる"
  ],
  "引数": {
    "expression": "検査する式",
    "limits": "上限"
  },
  "戻り値": "最初に見つけた不備。不備が無ければ None",
  "副作用": "なし",
  "エラー": "なし（不備は戻り値で返す）"
} */
[[nodiscard]] ValidationError validate_expression(const Expression& expression, const FormulaLimits& limits = {});

/* {
  "責務": "式を葉から組み立てる補助。子を先に作るので、子の添字は常に親より小さくなる",
  "処理": ["各メソッドはノードを末尾に追加し、その添字を返す", "build で根を指定して Expression を得る"],
  "フィールド": {"nodes_": "作成中のノード配列"}
} */
class ExpressionBuilder {
  public:
    /* {
      "責務": "定数ノードを追加する",
      "引数": {"value": "定数の値"},
      "戻り値": "追加したノードの添字",
      "副作用": "ノードを1つ追加する",
      "エラー": "なし（値の検査は validate_expression で行う）"
    } */
    std::size_t constant(double value);

    /* {
      "責務": "特徴量ノードを追加する",
      "引数": {"index": "特徴量の添字"},
      "戻り値": "追加したノードの添字",
      "副作用": "ノードを1つ追加する",
      "エラー": "なし"
    } */
    std::size_t feature(FeatureIndex index);

    /* {
      "責務": "単項演算ノードを追加する",
      "引数": {"op": "演算種別", "a": "引数の添字"},
      "戻り値": "追加したノードの添字",
      "副作用": "ノードを1つ追加する",
      "エラー": "なし"
    } */
    std::size_t unary(Op op, std::size_t a);

    /* {
      "責務": "二項演算ノードを追加する",
      "引数": {"op": "演算種別", "a": "第1引数", "b": "第2引数"},
      "戻り値": "追加したノードの添字",
      "副作用": "ノードを1つ追加する",
      "エラー": "なし"
    } */
    std::size_t binary(Op op, std::size_t a, std::size_t b);

    /* {
      "責務": "三項演算ノードを追加する",
      "引数": {"op": "演算種別", "a": "第1引数", "b": "第2引数", "c": "第3引数"},
      "戻り値": "追加したノードの添字",
      "副作用": "ノードを1つ追加する",
      "エラー": "なし"
    } */
    std::size_t ternary(Op op, std::size_t a, std::size_t b, std::size_t c);

    /* {
      "責務": "作成したノードを根つきの式として取り出す",
      "引数": {"root": "根ノードの添字"},
      "戻り値": "式",
      "副作用": "なし",
      "エラー": "なし（不正な根は validate_expression で検出する）"
    } */
    [[nodiscard]] Expression build(std::size_t root) const;

  private:
    std::vector<Node> nodes_;
};

/* {
  "責務": "検証済みの探索式。作成後は変更できず、正規形の文字列とハッシュ（式ID）を持つ",
  "フィールド": {
    "expression_": "検証済みの式",
    "limits_": "作成時の上限",
    "canonical_": "正規形の文字列（前置記法、定数は %.17g、-0 は 0 に統一）",
    "hash_": "正規形の FNV-1a 64 ビットハッシュ",
    "version": "FormulaSpec の版 formula-spec-v1"
  }
} */
class FormulaSpec {
  public:
    /* {
      "責務": "式を検証して FormulaSpec を作る",
      "処理": ["1: validate_expression で検査する", "2: 正規形とハッシュを計算する"],
      "引数": {"expression": "式", "limits": "上限"},
      "戻り値": "検証済みの FormulaSpec",
      "副作用": "なし",
      "エラー": "不備があれば std::invalid_argument（不備の名前を含む）"
    } */
    [[nodiscard]] static FormulaSpec create(Expression expression, const FormulaLimits& limits = {});

    /* 版の名前 */
    static constexpr std::string_view version = "formula-spec-v1";

    /* {
      "責務": "検証済みの式を返す",
      "戻り値": "式への参照",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const Expression& expression() const noexcept;

    /* {
      "責務": "作成時の上限を返す",
      "戻り値": "上限への参照",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const FormulaLimits& limits() const noexcept;

    /* {
      "責務": "正規形の文字列を返す。同じ式は常に同じ文字列になる",
      "戻り値": "正規形の文字列への参照",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const std::string& canonical() const noexcept;

    /* {
      "責務": "正規形のハッシュを返す",
      "戻り値": "FNV-1a 64 ビットのハッシュ",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::uint64_t hash() const noexcept;

    /* {
      "責務": "式IDを返す。ハッシュを16桁の小文字16進数にした文字列",
      "戻り値": "式ID",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string id() const;

  private:
    /* {
      "責務": "検証済みの部品から FormulaSpec を組み立てる（create からだけ呼ぶ）",
      "引数": {"expression": "検証済みの式", "limits": "上限", "canonical": "正規形", "hash": "ハッシュ"},
      "副作用": "メンバを設定する",
      "エラー": "なし"
    } */
    FormulaSpec(Expression expression, FormulaLimits limits, std::string canonical, std::uint64_t hash);

    Expression expression_;
    FormulaLimits limits_;
    std::string canonical_;
    std::uint64_t hash_;
};

/* {
  "責務": "特徴量の値を有限の実数だけで評価する。途中で非有限値が出たら失敗として nullopt を返す",
  "処理": [
    "1: 入力の特徴量が有限か検査する",
    "2: ノードを添字の順に評価する（子は親より前にあるので順序が正しい）",
    "3: 各ノードの値が有限かを検査し、非有限なら nullopt を返す"
  ],
  "引数": {"spec": "検証済みの探索式", "features": "特徴量"},
  "戻り値": "根の値。失敗時は nullopt",
  "副作用": "なし",
  "エラー": "なし（失敗は戻り値で返す）"
} */
[[nodiscard]] std::optional<double> evaluate(const FormulaSpec& spec, const FeatureVector& features);

/* {
  "責務": "探索係数 c の PUCT 式（Q + c·P·√max(N_parent,1)/(1+N_child)）を FormulaSpec で表す。既存 PuctStrategy と同じ演算順序で組む",
  "処理": ["1: 係数を検査する", "2: 既存 PuctStrategy と同じ順序で式を組む", "3: create で検証する"],
  "引数": {"exploration": "探索係数 c（0以上の有限値）"},
  "戻り値": "PUCT の FormulaSpec",
  "副作用": "なし",
  "エラー": "係数が負または非有限なら std::invalid_argument"
} */
[[nodiscard]] FormulaSpec make_puct_spec(double exploration);

/* {
  "責務": "子ノード統計から、添字の子の特徴量を作る",
  "処理": ["1: 親の訪問数を子の合計から求め、1以上に丸める", "2: 子の Q・P・訪問数を取り出す"],
  "引数": {"children": "子ノードの統計", "index": "子の添字"},
  "戻り値": "特徴量",
  "副作用": "なし",
  "エラー": "添字が範囲外なら std::out_of_range"
} */
[[nodiscard]] FeatureVector extract_features(std::span<const tree_strategy::ChildStats> children, std::size_t index);

/* {
  "責務": "子選択の結果。使ったのが式か、基準 PUCT への fallback かを示す",
  "フィールド": {
    "index": "選んだ子の添字。子が無ければ nullopt",
    "used_fallback": "式が失敗し、基準 PUCT で選んだ時は true"
  }
} */
struct SelectionResult {
    std::optional<std::size_t> index;
    bool used_fallback = false;
};

/* {
  "責務": "探索式で子を選ぶ方策。式が1つの子でも失敗したら、そのノードは基準 PUCT で選び直して失敗を記録する",
  "処理": ["1: 事前確率を検査する", "2: 子ごとに式を評価し、最大の子を選ぶ（同点は先の添字）", "3: 失敗したら基準 PUCT で選ぶ"],
  "フィールド": {
    "spec_": "探索式",
    "fallback_": "基準 PUCT 戦略"
  }
} */
class FormulaPolicy {
  public:
    /* {
      "責務": "探索式と基準 PUCT の係数から方策を作る",
      "引数": {"spec": "探索式", "fallback_exploration": "基準 PUCT の係数 c（0以上の有限値）"},
      "戻り値": "方策",
      "副作用": "なし",
      "エラー": "係数が不正なら std::invalid_argument"
    } */
    FormulaPolicy(FormulaSpec spec, double fallback_exploration);

    /* {
      "責務": "方策の表示名を返す",
      "戻り値": "formula-の後に式IDを続けた名前",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string name() const;

    /* {
      "責務": "次に訪問する子を選ぶ",
      "処理": ["1: 事前確率が有限で非負か検査する", "2: 子ごとに式を評価する", "3: 失敗があれば基準 PUCT で選び直す"],
      "引数": {"children": "子ノードの統計（空でもよい）"},
      "戻り値": "選んだ子と fallback の有無。子が無ければ index は nullopt",
      "副作用": "なし",
      "エラー": "事前確率が負または非有限なら std::invalid_argument"
    } */
    [[nodiscard]] SelectionResult select_child(std::span<const tree_strategy::ChildStats> children) const;

  private:
    FormulaSpec spec_;
    tree_strategy::PuctStrategy fallback_;
};

} /* namespace kadoka::formula_search */
