#pragma once

/* {
  "責務": {"formula_search": "探索式を型付きASTで表し、検証・有限値評価・正規形ハッシュと、UCT/PUCTに対応する参照式および探索式による子選択を提供する"},
  "依存": {"tree_strategy": "TreeSearchStrategy・ChildStats・PuctStrategyを使う。標準ライブラリのみに依存する"},
  "補足": [
    "探索式は任意コードではなく、有限個の演算子・特徴量・定数だけからなる木である",
    "評価は副作用・乱数・時刻に依存せず、ノード数の上限により実行時間が有界である",
    "保護演算の意味は kSemanticsVersion で版管理する",
    "未訪問の子の扱いは式の外の固定規則（FormulaStrategy の unvisited_first）で与える"
  ]
} */

#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": {"kSemanticsVersion": "保護演算と丸め規則の意味の版。意味を変えたら増やす"},
  "フィールド": {"kSemanticsVersion": "現在の版（1）"}
} */
inline constexpr std::uint32_t kSemanticsVersion = 1;

/* {
  "責務": {"kMaxNodes": "探索式の最大ノード数。評価時間の上限を兼ねる"},
  "フィールド": {"kMaxNodes": "32 仮の値（#433）"}
} */
inline constexpr std::size_t kMaxNodes = 32;

/* {
  "責務": {"kMaxDepth": "探索式の最大深さ（根を1とする）。評価時の再帰深さを有界にする"},
  "フィールド": {"kMaxDepth": "8 仮の値（#433）"}
} */
inline constexpr std::size_t kMaxDepth = 8;

/* {
  "責務": {"kMaxConstantAbs": "探索式に置ける定数の絶対値の上限"},
  "フィールド": {"kMaxConstantAbs": "1.0e6 仮の値（#433）"}
} */
inline constexpr double kMaxConstantAbs = 1.0e6;

/* {
  "責務": {"kDivisionEpsilon": "保護除算で分母を0とみなす絶対値の閾値"},
  "フィールド": {"kDivisionEpsilon": "1.0e-12 仮の値（#433）"},
  "補足": ["分母の絶対値がこの値未満なら除算の結果は1.0とする（版1の規則）"]
} */
inline constexpr double kDivisionEpsilon = 1.0e-12;

/* {
  "責務": {"Feature": "探索式が参照できる子ノード単位の特徴量。観測できないものは含めない"},
  "補足": ["Q: 子の平均価値（手番視点、未訪問は0）", "P: 子の事前確率", "NParent: 親の訪問数の近似（子の訪問数の合計、最低1）", "NChild: 子の訪問回数"]
} */
enum class Feature : std::uint8_t { Q, P, NParent, NChild };

/* {
  "責務": {"Op": "探索式の演算子。実数を返す演算と真偽を返す演算を含む"},
  "補足": ["Constant・Featureは葉", "Add・Mul・Min・Maxは交換可能として正規形で子を並べ替える", "Lessは真偽、Conditionalは真偽で分岐する"]
} */
enum class Op : std::uint8_t {
    Constant,
    Feature,
    Add,
    Sub,
    Mul,
    ProtectedDiv,
    Min,
    Max,
    Abs,
    Log1p,
    SafeSqrt,
    Clip,
    Less,
    Conditional
};

/* {
  "責務": {"ValueType": "AST各ノードの型。実数と真偽の2種類"},
  "補足": ["型の不一致は検証で拒否する"]
} */
enum class ValueType : std::uint8_t { Real, Bool };

/* {
  "責務": {"Node": "型付きASTの1ノード。子は値として保持する"},
  "フィールド": {
    "op": "演算子",
    "constant": "Constantの値（有限値、|値| <= kMaxConstantAbs）",
    "feature": "Featureの参照先",
    "children": "子ノードの列。演算子ごとに個数が決まる"
  }
} */
struct Node {
    Op op = Op::Constant;
    double constant = 0.0;
    Feature feature = Feature::Q;
    std::vector<Node> children;
};

/* {
  "責務": {"FeatureVector": "1つの子ノードを評価するときの特徴量の組"},
  "フィールド": {
    "q": "子の平均価値",
    "p": "子の事前確率",
    "n_parent": "親の訪問数の近似（1以上）",
    "n_child": "子の訪問回数"
  }
} */
struct FeatureVector {
    double q = 0.0;
    double p = 0.0;
    double n_parent = 1.0;
    double n_child = 0.0;
};

/* {
  "責務": {"FormulaSpec": "検証済みの探索式。型付きASTを保持し、有限値評価と正規形ハッシュを提供する"},
  "フィールド": {"root_": "検証済みの根ノード"},
  "補足": ["構築時に型・個数・深さ・ノード数・定数の範囲を検証する", "評価結果が非有限になった場合は nullopt を返す"]
} */
class FormulaSpec {
  public:
    /* {
      "責務": {"FormulaSpec": "根ノードを検証して探索式を作る"},
      "引数": {"root": "探索式の根ノード（実数型であること）"},
      "戻り値": {"spec": "作った探索式"},
      "エラー": {"std::invalid_argument": "型・個数・深さ・ノード数・定数のいずれかが範囲外"},
      "副作用": {"root_": "検証済みのASTを保持する"}
    } */
    explicit FormulaSpec(Node root);

    /* {
      "責務": {"root": "検証済みの根ノードを返す"},
      "引数": {},
      "戻り値": {"root": "根ノードへの参照"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const Node& root() const noexcept;

    /* {
      "責務": {"node_count": "ノード数を返す"},
      "引数": {},
      "戻り値": {"count": "ノード数"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::size_t node_count() const noexcept;

    /* {
      "責務": {"evaluate": "特徴量を与えて探索式を評価する。途中または結果が非有限ならnulloptを返す"},
      "処理": [
        "各ノードを根から再帰的に評価する",
        "各ノードの結果が非有限なら評価全体を無効にする",
        "保護演算は kDivisionEpsilon と版1の規則で扱う"
      ],
      "引数": {"features": "子ノードの特徴量"},
      "戻り値": {"value": "有限な評価値。無効ならnullopt"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::optional<double> evaluate(const FeatureVector& features) const;

    /* {
      "責務": {"canonical_text": "交換可能な子を並べ替えた正規形の文字列を返す"},
      "処理": ["各ノードを前置記法で書く", "交換可能な演算の子を文字列順に並べる", "定数は17桁で書き、-0.0は0.0とする"],
      "引数": {},
      "戻り値": {"text": "正規形の文字列"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::string canonical_text() const;

    /* {
      "責務": {"canonical_hash": "正規形と意味の版から64bitのハッシュを返す"},
      "処理": ["版番号と正規形の文字列を連結する", "FNV-1a 64bitで畳み込む"],
      "引数": {},
      "戻り値": {"hash": "正規形ハッシュ。同じ正規形なら同じ値"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::uint64_t canonical_hash() const;

  private:
    Node root_;
};

/* {
  "責務": {"make_puct_formula": "PUCTの探索項を式で表した参照式を作る（Q + c * P * sqrt(N_parent) / (1 + N_child)）"},
  "処理": ["定数cを葉にする", "PUCTと同じ演算順で木を組む"],
  "引数": {"exploration": "探索係数c（0以上の有限値、kMaxConstantAbs以下）"},
  "戻り値": {"spec": "PUCT参照式"},
  "エラー": {"std::invalid_argument": "cが範囲外"},
  "副作用": {}
} */
[[nodiscard]] FormulaSpec make_puct_formula(double exploration);

/* {
  "責務": {"make_uct_formula": "UCT型の探索項を式で表した参照式を作る（Q + c * sqrt(ln(N_parent) / N_child)）"},
  "処理": ["ln(N)を log1p(N - 1) で表す（N_parentは1以上）", "未訪問の子の扱いは式に含めず、FormulaStrategyのunvisited_firstで与える"],
  "引数": {"exploration": "探索係数c（0以上の有限値、kMaxConstantAbs以下）"},
  "戻り値": {"spec": "UCT参照式"},
  "エラー": {"std::invalid_argument": "cが範囲外"},
  "副作用": {}
} */
[[nodiscard]] FormulaSpec make_uct_formula(double exploration);

/* {
  "責務": {"SelectTrace": "探索式による子選択の結果と、参照方式へ戻したかの記録"},
  "フィールド": {
    "index": "選んだ子の添字。子が無ければnullopt",
    "fallback_used": "式が無効になり基準式（PUCT）で選んだ場合にtrue"
  }
} */
struct SelectTrace {
    std::optional<std::size_t> index;
    bool fallback_used = false;
};

/* {
  "責務": {"FormulaStrategy": "探索式のスコアで子を選ぶ。式が無効な時は基準のPUCTへ戻して失敗を記録する"},
  "フィールド": {
    "spec_": "評価する探索式",
    "fallback_": "基準式（PUCT）",
    "unvisited_first_": "trueなら未訪問の子を式より先に選ぶ（UCTと同じ固定規則）"
  },
  "処理": ["未訪問優先が有効なら最初の未訪問の子を返す", "全子の式の値を計算し、どれかが無効なら基準式で選ぶ", "同点は先の添字"],
  "補足": ["探索中の状態を持たない（const）", "Championは対局中に固定する前提で、式の差し替えは行わない"]
} */
class FormulaStrategy final : public tree_strategy::TreeSearchStrategy {
  public:
    /* {
      "責務": {"FormulaStrategy": "探索式・基準探索係数・未訪問優先の設定で戦略を作る"},
      "引数": {
        "spec": "評価する探索式",
        "fallback_exploration": "基準式PUCTの探索係数c（0以上の有限値）",
        "unvisited_first": "trueなら未訪問の子を先に選ぶ"
      },
      "戻り値": {"strategy": "作った戦略"},
      "エラー": {"std::invalid_argument": "fallback_explorationが負または非有限"},
      "副作用": {}
    } */
    FormulaStrategy(FormulaSpec spec, double fallback_exploration, bool unvisited_first);

    /* {
      "責務": {"name": "方式の表示名を返す"},
      "引数": {},
      "戻り値": {"name": "formula"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {"select_child": "探索式で次に訪問する子の添字を選ぶ"},
      "引数": {"children": "子ノードの統計（空でもよい）"},
      "戻り値": {"index": "選んだ子の添字。子が無ければnullopt"},
      "エラー": {"std::invalid_argument": "事前確率が負または非有限"},
      "副作用": {}
    } */
    [[nodiscard]] std::optional<std::size_t>
    select_child(std::span<const tree_strategy::ChildStats> children) const override;

    /* {
      "責務": {"select_traced": "子を選び、基準式へ戻したかの記録を一緒に返す"},
      "処理": ["事前確率を検証する", "未訪問優先なら最初の未訪問を返す", "全子の式の値を計算する", "無効な値があれば基準式で選ぶ"],
      "引数": {"children": "子ノードの統計（空でもよい）"},
      "戻り値": {"trace": "選んだ添字と基準式へ戻したかの記録"},
      "エラー": {"std::invalid_argument": "事前確率が負または非有限"},
      "副作用": {}
    } */
    [[nodiscard]] SelectTrace select_traced(std::span<const tree_strategy::ChildStats> children) const;

  private:
    FormulaSpec spec_;
    tree_strategy::PuctStrategy fallback_;
    bool unvisited_first_;
};

} // namespace kadoka::formula_search
