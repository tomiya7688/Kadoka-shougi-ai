#pragma once

/*
{
  "責務": {"gumbel_root": "根ノードで Gumbel 探索（Gumbel-Top-k・Sequential Halving・completed Q による改善方策）を行う純粋な計算を提供する（Issue #232）"},
  "処理": [
    "Gumbel雑音で候補を選ぶ（Gumbel-Top-k）",
    "候補を半分ずつ減らしながら、予算を配分して訪問する（Sequential Halving）",
    "未訪問の子には混合価値を入れて Q を補完し、改善方策を作る（completed Q）"
  ],
  "依存": ["標準ライブラリと tree_search_strategy.hpp の ChildStats・backup"],
  "補足": [
    "乱数は使わない。Gumbel雑音は呼び出し側が与える（同じ入力なら同じ結果）",
    "対局・NN評価・実時間の比較は含まない。評価は simulate の関数で差し込む（依存: 対局エンジン・固定予算の比較ハーネス）"
  ]
}
*/

#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace kadoka::tree_strategy {

/*
{
  "責務": {"HalvingPhase": "Sequential Halving の1段階の候補数と、候補1つあたりの訪問回数を保持する"},
  "フィールド": {
    "remaining": "この段階で訪問する候補の数",
    "visits_per_candidate": "この段階で候補1つに与える訪問回数（1以上）"
  }
}
*/
struct HalvingPhase {
    std::size_t remaining = 0;
    std::size_t visits_per_candidate = 0;
};

/*
{
  "責務": {"GumbelRootConfig": "根ノードの Gumbel 探索の予算と補完係数を保持する"},
  "フィールド": {
    "budget": "総シミュレーション数 n（1以上）",
    "max_considered": "Gumbel-Top-k で最初に候補にする行動数 m（1以上、n以下）",
    "c_visit": "completed Q の変換で訪問数を補正する係数（0以上の有限値）。既定は mctx の既定値 50",
    "c_scale": "completed Q の変換で価値の強さを決める係数（0以上の有限値）。既定は mctx の既定値 0.1"
  },
  "補足": ["既定値は参照実装 mctx に揃えた。対局での妥当性は比較実験（依存: 対局エンジン）で確かめる"]
}
*/
struct GumbelRootConfig {
    std::size_t budget = 1;
    std::size_t max_considered = 1;
    double c_visit = 50.0;
    double c_scale = 0.1;
};

/*
{
  "責務": {"GumbelRootResult": "根ノードの探索結果（選んだ行動・子の統計・改善方策・使った訪問数）を保持する"},
  "フィールド": {
    "action": "選んだ行動（子の添字）",
    "children": "探索後の子ノードの統計",
    "improved_policy": "改善方策。全行動の確率で、合計は1",
    "simulations_used": "実際に使ったシミュレーション数（予算以下）"
  }
}
*/
struct GumbelRootResult {
    std::size_t action = 0;
    std::vector<ChildStats> children;
    std::vector<double> improved_policy;
    std::size_t simulations_used = 0;
};

/*
{
  "責務": {"gumbel_from_uniform": "一様乱数（開区間(0,1)）からGumbel(0,1)の雑音を作る"},
  "処理": ["開区間(0,1)かを確かめる", "-log(-log(u)) を返す"],
  "引数": {"uniform": "(0,1)の一様乱数"},
  "戻り値": {"gumbel": "Gumbel(0,1)の雑音"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "uniform が0以下、1以上、または非有限"}
}
*/
[[nodiscard]] double gumbel_from_uniform(double uniform);

/*
{
  "責務": {"gumbel_top_k": "logits と Gumbel雑音の和が大きい順に k 個の行動を選ぶ（Gumbel-Top-k）"},
  "処理": ["長さと有限性を確かめる", "logits + gumbel を計算する", "大きい順に並べ、同点は先の添字を優先して k 個を取る"],
  "引数": {
    "logits": "行動ごとの対数事前確率（事前確率0の行動は負の無限大）",
    "gumbel": "行動ごとのGumbel雑音（logits と同じ長さ）",
    "k": "選ぶ個数（logits の長さ以下）"
  },
  "戻り値": {"actions": "選んだ行動の添字（スコアの大きい順）"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "長さが違う、gumbel が非有限、logits が NaN、または k が多すぎる"}
}
*/
[[nodiscard]] std::vector<std::size_t> gumbel_top_k(std::span<const double> logits, std::span<const double> gumbel,
                                                    std::size_t k);

/*
{
  "責務": {"completed_q": "全行動の Q を作る。訪問済みは平均価値、未訪問は混合価値（v_mix）で補う"},
  "処理": [
    "正規化した事前確率で、訪問済み行動の重み付き平均 Q を求める",
    "v_mix = (根の価値 + 総訪問数 × 重み付き平均) / (総訪問数 + 1) を求める",
    "訪問済みは平均価値、未訪問は v_mix を返す"
  ],
  "引数": {
    "children": "子ノードの統計（prior は事前確率）",
    "root_value": "根の価値（手番視点。評価器の値）"
  },
  "戻り値": {"q": "行動ごとの補完済み Q"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "根の価値が非有限、または事前確率が負か非有限"},
  "補足": ["総訪問数が0なら v_mix は根の価値に等しい", "訪問済みの事前確率の合計が0なら重み付き平均は根の価値とする"]
}
*/
[[nodiscard]] std::vector<double> completed_q(std::span<const ChildStats> children, double root_value);

/*
{
  "責務": {"improved_policy": "改善方策（softmax(log 事前確率 + σ(completed Q))）を作る"},
  "処理": [
    "completed Q を計算する",
    "σ(q) = (c_visit + 最大訪問数) × c_scale × q を各行動に適用する",
    "log 事前確率と足し、事前確率0の行動を除いて softmax を取る"
  ],
  "引数": {
    "children": "子ノードの統計",
    "root_value": "根の価値（手番視点）",
    "config": "c_visit と c_scale を使う設定"
  },
  "戻り値": {"policy": "行動ごとの改善方策（合計1）"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "係数が負か非有限、または事前確率が全て0"}
}
*/
[[nodiscard]] std::vector<double> improved_policy(std::span<const ChildStats> children, double root_value,
                                                  const GumbelRootConfig& config);

/*
{
  "責務": {"halving_plan": "Sequential Halving の段階ごとの候補数と訪問回数を作る"},
  "処理": [
    "候補数 m を2で切り上げながら1になるまでの段階数 P（= ceil(log2 m)）を求める",
    "段階 p の候補数 k で、候補1つの訪問回数を max(1, floor(n / (P × k))) にする",
    "次の段階の候補数は ceil(k / 2)（1未満にしない）",
    "総訪問数が n を超えたら拒否する"
  ],
  "引数": {
    "considered": "最初の候補数 m（1以上）",
    "budget": "総シミュレーション数 n"
  },
  "戻り値": {"phases": "段階の一覧。候補が1つだけなら空"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "m が0、または予算が足りず総訪問数が n を超える"}
}
*/
[[nodiscard]] std::vector<HalvingPhase> halving_plan(std::size_t considered, std::size_t budget);

/*
{
  "責務": {"run_gumbel_root": "根ノードで Gumbel 探索を1回行い、行動と改善方策を返す"},
  "処理": [
    "入力と設定を検証する",
    "事前確率が正の行動から m 個の候補を Gumbel-Top-k で選ぶ",
    "halving_plan の段階ごとに、残りの候補を simulate で訪問し backup する",
    "段階の終わりに、g + log 事前確率 + σ(completed Q) の大きい順に半分を残す",
    "残った1つを選び、改善方策を作って返す"
  ],
  "引数": {
    "priors": "行動ごとの事前確率（0以上の有限値。全て0は不可）",
    "gumbel": "行動ごとのGumbel雑音（priors と同じ長さ）",
    "root_value": "根の価値（有限値。手番視点）",
    "config": "予算と補完係数",
    "simulate": "行動を1回訪問したときの価値（手番視点）を返す関数"
  },
  "戻り値": {"result": "選んだ行動・子の統計・改善方策・使った訪問数"},
  "副作用": "simulate を予算の回数まで呼び、子の統計を更新する",
  "エラー": {"invalid_argument": "入力や設定が不正、または予算が足りない。simulate が非有限値を返すと backup が拒否する"},
  "補足": ["候補が1つだけなら simulate は呼ばれない", "事前確率が0の行動は候補にならない"]
}
*/
[[nodiscard]] GumbelRootResult run_gumbel_root(std::span<const double> priors, std::span<const double> gumbel,
                                               double root_value, const GumbelRootConfig& config,
                                               const std::function<double(std::size_t)>& simulate);

} // namespace kadoka::tree_strategy
