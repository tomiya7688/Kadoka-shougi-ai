#include "kadoka/decision_tree/split_rules.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::decision_tree::split_rules {

/*
{
  "責務": { "node_sum_of_squares": "ノードの目標値の平方和の基準（sum^2 / count）を返す" },
  "処理": ["合計の 2 乗を件数で割る。件数 0 は基準 0 とする"],
  "引数": {
    "sum": "ノードに属する目標値の合計",
    "count": "ノードに属する行の件数"
  },
  "戻り値": { "base": "平方和の基準値" },
  "補足": ["分岐の利得は、子の基準の和から親の基準を引いた値になる（#476）"]
}
*/
double node_sum_of_squares(double sum, std::size_t count) {
    if (count == 0) {
        return 0.0;
    }
    return sum * sum / static_cast<double>(count);
}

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
  "戻り値": { "gain": "平方和の減少量。浮動小数点の誤差を含む" },
  "エラー": { "std::invalid_argument": "件数が 0 の時" }
}
*/
double split_gain(double left_sum, std::size_t left_count, double right_sum, std::size_t right_count, double total_sum,
                  std::size_t total_count) {
    if (left_count == 0 || right_count == 0 || total_count == 0) {
        throw std::invalid_argument("decision tree split gain needs non-empty sides");
    }
    const double left_base = node_sum_of_squares(left_sum, left_count);
    const double right_base = node_sum_of_squares(right_sum, right_count);
    return left_base + right_base - node_sum_of_squares(total_sum, total_count);
}

/*
{
  "責務": { "candidate_threshold": "隣り合う 2 つの異なる特徴値の中点を閾値にする" },
  "処理": [
    "中点を low + (high - low) / 2 で求める（オーバーフローを避ける形）",
    "中点が low 以上 high 未満に入らない時は low を閾値にする"
  ],
  "引数": {
    "low": "小さい方の特徴値（high より小さいこと）",
    "high": "大きい方の特徴値"
  },
  "戻り値": { "threshold": "閾値。x <= threshold が low 側、high 側を分ける" },
  "補足": ["low と high が等しい時の候補は呼び出し側で除外する（#476）"]
}
*/
double candidate_threshold(double low, double high) {
    double threshold = low + (high - low) / 2.0;
    if (!(threshold >= low && threshold < high)) {
        threshold = low;
    }
    return threshold;
}

/*
{
  "責務": { "missing_goes_left": "欠損（NaN）を左へ送るかを既知の件数から決める" },
  "処理": ["既知の左件数が既知の右件数以上なら左へ送る（同数は左）"],
  "引数": {
    "left_known": "既知の値で左へ送る件数",
    "right_known": "既知の値で右へ送る件数"
  },
  "戻り値": { "missing_left": "欠損を左へ送るなら true" }
}
*/
bool missing_goes_left(std::size_t left_known, std::size_t right_known) {
    return left_known >= right_known;
}

/*
{
  "責務": { "must_stop": "ノードを分岐させず葉にするかを深さと件数から決める" },
  "処理": [
    "深さが max_depth 以上なら葉にする",
    "件数が 2 * min_samples_leaf 未満なら葉にする"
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
bool must_stop(int depth, std::size_t count, int max_depth, int min_samples_leaf) {
    const auto min_leaf = static_cast<std::size_t>(min_samples_leaf);
    return depth >= max_depth || count < 2 * min_leaf;
}

/*
{
  "責務": { "leaf_mean": "葉の予測値として、ノードの目標値の平均を返す" },
  "処理": ["合計を件数で割る。件数 0 は 0 を返す（呼び出し側で防ぐ前提）"],
  "引数": {
    "sum": "葉に属する目標値の合計",
    "count": "葉に属する行の件数"
  },
  "戻り値": { "mean": "平均値（[-1, 1] の範囲に入る）" }
}
*/
double leaf_mean(double sum, std::size_t count) {
    if (count == 0) {
        return 0.0;
    }
    return sum / static_cast<double>(count);
}

/*
{
  "責務": { "enumerate_candidates": "1 つの特徴について、葉の最小件数を満たす分岐候補を閾値の昇順に列挙する" },
  "処理": [
    "既知の値の全体の目標値の合計を求め、左から順に累積する",
    "隣り合う既知の値が等しい位置は候補にしない",
    "欠損を件数の多い側へ送り、左右の件数が葉の最小件数に届かない候補は捨てる",
    "残った候補の利得を split_gain で求めて列挙する"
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
  "エラー": { "std::invalid_argument": "min_samples_leaf が 1 未満の時" },
  "補足": ["定数特徴（既知の値が 1 種類）は候補が 0 件になる（#476）"]
}
*/
std::vector<Candidate> enumerate_candidates(std::span<const KnownRow> known, double missing_sum,
                                            std::size_t missing_count, double total_sum, std::size_t total_count,
                                            int min_samples_leaf) {
    if (min_samples_leaf < 1) {
        throw std::invalid_argument("decision tree min_samples_leaf must be at least 1");
    }
    const auto min_leaf = static_cast<std::size_t>(min_samples_leaf);
    std::vector<Candidate> candidates;
    if (known.size() < 2) {
        return candidates;
    }

    double known_sum = 0.0;
    for (const KnownRow& entry : known) {
        known_sum += entry.target;
    }

    double left_sum = 0.0;
    std::size_t left_known = 0;
    for (std::size_t i = 0; i + 1 < known.size(); ++i) {
        left_sum += known[i].target;
        ++left_known;
        const double low = known[i].value;
        const double high = known[i + 1].value;
        if (!(low < high)) {
            continue;
        }
        const std::size_t right_known = known.size() - left_known;
        const double right_known_sum = known_sum - left_sum;
        const bool missing_left = missing_goes_left(left_known, right_known);
        const std::size_t left_count = left_known + (missing_left ? missing_count : 0);
        const std::size_t right_count = right_known + (missing_left ? 0 : missing_count);
        if (left_count < min_leaf || right_count < min_leaf) {
            continue;
        }
        const double left_total = left_sum + (missing_left ? missing_sum : 0.0);
        const double right_total = right_known_sum + (missing_left ? 0.0 : missing_sum);
        Candidate candidate;
        candidate.threshold = candidate_threshold(low, high);
        candidate.missing_left = missing_left;
        candidate.gain = split_gain(left_total, left_count, right_total, right_count, total_sum, total_count);
        candidate.left_count = left_count;
        candidate.right_count = right_count;
        candidates.push_back(candidate);
    }
    return candidates;
}

} // namespace kadoka::shogi::decision_tree::split_rules
