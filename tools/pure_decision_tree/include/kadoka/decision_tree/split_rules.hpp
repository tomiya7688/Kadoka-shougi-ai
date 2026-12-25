#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::shogi::decision_tree::split_rules {

/*
{
  "責務": { "KnownRow": "欠損でない 1 行の特徴値・目標値・行番号を保持する" },
  "フィールド": {
    "value": "分岐に使う特徴値（NaN は含めない）",
    "target": "手番視点の勝敗期待値 y ∈ [-1, 1]",
    "row": "学習データ上の行番号（同じ値の並びを決めるために使う）"
  },
  "補足": ["行番号は並べ替えの同点を決めるためだけに使う（#476）"]
}
*/
struct KnownRow {
    double value{0.0};
    double target{0.0};
    std::size_t row{0};
};

/*
{
  "責務": { "Candidate": "1 つの分岐候補（閾値・欠損の向き・利得・左右の件数）を保持する" },
  "フィールド": {
    "threshold": "閾値。x <= 閾値 を左へ送る",
    "missing_left": "欠損を左へ送るなら true",
    "gain": "平方和の減少量（不純度の減少量）",
    "left_count": "左へ送る行の件数（欠損を含む）",
    "right_count": "右へ送る行の件数（欠損を含む）"
  },
  "補足": ["件数は葉の最小件数を満たした候補だけが入る（#476）"]
}
*/
struct Candidate {
    double threshold{0.0};
    bool missing_left{false};
    double gain{0.0};
    std::size_t left_count{0};
    std::size_t right_count{0};
};

/*
{
  "責務": { "node_sum_of_squares": "ノードの目標値の平方和の基準（sum^2 / count）を返す" },
  "処理": ["合計の 2 乗を件数で割る。件数 0 は基準 0 とする（空のノードを使わない前提だが、安全側の値）"],
  "引数": {
    "sum": "ノードに属する目標値の合計",
    "count": "ノードに属する行の件数"
  },
  "戻り値": { "base": "平方和の基準値" },
  "補足": ["分岐の利得は、子の基準の和から親の基準を引いた値になる（#476 の CART 回帰の不純度）"]
}
*/
[[nodiscard]] double node_sum_of_squares(double sum, std::size_t count);

/*
{
  "責務": { "split_gain": "左右の分割による平方和の減少量（不純度の減少量）を返す" },
  "処理": [
    "左の基準と右の基準の和から、親の基準を引く",
    "分岐が良いほど値が大きい（分散の減少と同じ順位になる）"
  ],
  "引数": {
    "left_sum": "左へ送る行の目標値の合計（欠損を含む）",
    "left_count": "左へ送る行の件数（1 以上）",
    "right_sum": "右へ送る行の目標値の合計（欠損を含む）",
    "right_count": "右へ送る行の件数（1 以上）",
    "total_sum": "親ノードの目標値の合計",
    "total_count": "親ノードの行の件数（1 以上）"
  },
  "戻り値": { "gain": "平方和の減少量。0 以上とは限らない（浮動小数点の誤差を含む）" },
  "エラー": { "std::invalid_argument": "件数が 0 の時（呼び出し側で葉の最小件数を確かめてから使う）" }
}
*/
[[nodiscard]] double split_gain(double left_sum, std::size_t left_count, double right_sum, std::size_t right_count,
                                double total_sum, std::size_t total_count);

/*
{
  "責務": { "candidate_threshold": "隣り合う 2 つの異なる特徴値の中点を閾値にする" },
  "処理": [
    "中点を low + (high - low) / 2 で求める（桁落ちを避ける形）",
    "中点が low 以上 high 未満に入らない時（オーバーフロー等）は low を閾値にする"
  ],
  "引数": {
    "low": "小さい方の特徴値（high より小さいこと）",
    "high": "大きい方の特徴値"
  },
  "戻り値": { "threshold": "閾値。x <= threshold が low 側、high 側を分ける" },
  "補足": ["low と high が等しい時は候補にならないため、呼び出し側で除外する（#476）"]
}
*/
[[nodiscard]] double candidate_threshold(double low, double high);

/*
{
  "責務": { "missing_goes_left": "欠損（NaN）を左へ送るかを既知の件数から決める" },
  "処理": ["既知の左件数が既知の右件数以上なら左へ送る（件数の多い側。同数は左）"],
  "引数": {
    "left_known": "既知の値で左へ送る件数",
    "right_known": "既知の値で右へ送る件数"
  },
  "戻り値": { "missing_left": "欠損を左へ送るなら true" }
}
*/
[[nodiscard]] bool missing_goes_left(std::size_t left_known, std::size_t right_known);

/*
{
  "責務": { "must_stop": "ノードを分岐させず葉にするかを深さと件数から決める" },
  "処理": [
    "深さが max_depth 以上なら葉にする",
    "件数が 2 * min_samples_leaf 未満なら、両側に最小件数を満たせないので葉にする"
  ],
  "引数": {
    "depth": "ノードの深さ（根は 0）",
    "count": "ノードに属する行の件数",
    "max_depth": "木の深さの上限（既定 8。#476）",
    "min_samples_leaf": "葉の最小件数（既定 32。#476）"
  },
  "戻り値": { "stop": "葉にするなら true" }
}
*/
[[nodiscard]] bool must_stop(int depth, std::size_t count, int max_depth, int min_samples_leaf);

/*
{
  "責務": { "leaf_mean": "葉の予測値として、ノードの目標値の平均を返す" },
  "処理": ["合計を件数で割る。件数 0 は呼び出し側で防ぐ前提とする"],
  "引数": {
    "sum": "葉に属する目標値の合計",
    "count": "葉に属する行の件数（1 以上）"
  },
  "戻り値": { "mean": "平均値（[-1, 1] の範囲に入る）" }
}
*/
[[nodiscard]] double leaf_mean(double sum, std::size_t count);

/*
{
  "責務": { "enumerate_candidates": "1 つの特徴について、葉の最小件数を満たす分岐候補を閾値の昇順に列挙する" },
  "処理": [
    "隣り合う既知の値が異なる位置ごとに閾値を作る（同じ値の間は候補にしない）",
    "欠損を件数の多い側へ送り、左右の件数が葉の最小件数に届かない候補は捨てる",
    "残った候補の平方和の減少量（利得）を求める"
  ],
  "引数": {
    "known": "欠損でない行を (value, row) の昇順に並べたもの",
    "missing_sum": "欠損の行の目標値の合計",
    "missing_count": "欠損の行の件数",
    "total_sum": "親ノードの目標値の合計（欠損を含む）",
    "total_count": "親ノードの行の件数（欠損を含む）",
    "min_samples_leaf": "葉の最小件数（1 以上）"
  },
  "戻り値": { "candidates": "閾値の昇順に並んだ候補。候補が無ければ空" },
  "補足": ["定数特徴（既知の値が 1 種類）は候補が 0 件になる（#476）"]
}
*/
[[nodiscard]] std::vector<Candidate> enumerate_candidates(std::span<const KnownRow> known, double missing_sum,
                                                          std::size_t missing_count, double total_sum,
                                                          std::size_t total_count, int min_samples_leaf);

} // namespace kadoka::shogi::decision_tree::split_rules
