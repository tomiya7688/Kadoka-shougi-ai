#include "kadoka/move_ordering/move_ordering.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::move_ordering::order_by_score;
using kadoka::move_ordering::OrderingSample;
using kadoka::move_ordering::top_k_hit;
using kadoka::move_ordering::top_k_hit_rate;
using kadoka::move_selector::ScoredMove;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件 message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽ならruntime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_move: 行先のマスだけで区別できる指し手を作る",
  "処理": "1: 始点を固定し、行先の筋と段を設定する",
  "引数": "file: 行先の筋 rank: 行先の段",
  "戻り値": "作った指し手",
  "副作用": "なし",
  "エラー": "なし"
} */
Move make_move(const std::uint8_t file, const std::uint8_t rank) {
    Move move{};
    move.from = Square{7, 7};
    move.to = Square{file, rank};
    return move;
}

/* {
  "責務": "make_scored: 指し手と点数の組を作る",
  "処理": "1: 行先の筋と段から指し手を作り、点数と組にする",
  "引数": "file: 行先の筋 rank: 行先の段 score: 点数",
  "戻り値": "スコア付きの候補手",
  "副作用": "なし",
  "エラー": "なし"
} */
ScoredMove make_scored(const std::uint8_t file, const std::uint8_t rank, const double score) {
    return ScoredMove{make_move(file, rank), score};
}

/* {
  "責務": "same_move: テスト用に行先で指し手の一致を確かめる",
  "処理": "1: 始点の有無と行先の筋と段を比べる",
  "引数": "lhs: 比べる指し手 rhs: 比べる指し手",
  "戻り値": "一致すればtrue",
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to;
}

/* {
  "責務": "test_order_descending: スコア降順に並ぶことを確かめる",
  "処理": "1: 点数の順がバラバラな候補を並べ替える 2: 先頭から点数が下がることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "並びが期待と違う場合 runtime_error"
} */
void test_order_descending() {
    const std::vector<ScoredMove> candidates{
        make_scored(1, 1, 0.2),
        make_scored(2, 2, 0.9),
        make_scored(3, 3, -1.0),
        make_scored(4, 4, 0.5),
    };
    const auto ordered = order_by_score(candidates);
    require(ordered.size() == 4, "order_by_score は有限の候補をすべて残すべきです");
    require(same_move(ordered[0].move, make_move(2, 2)), "最高点が先頭に来るべきです");
    require(same_move(ordered[1].move, make_move(4, 4)), "2番目は0.5の手であるべきです");
    require(same_move(ordered[2].move, make_move(1, 1)), "3番目は0.2の手であるべきです");
    require(same_move(ordered[3].move, make_move(3, 3)), "最低点が末尾に来るべきです");
}

/* {
  "責務": "test_ties_keep_input_order: 同点の候補が元の順を保つことを確かめる",
  "処理": "1: 同じ点数の候補を並べ替える 2: 生成された順のままであることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "同点の順が変わった場合 runtime_error"
} */
void test_ties_keep_input_order() {
    const std::vector<ScoredMove> candidates{
        make_scored(1, 1, 0.5),
        make_scored(2, 2, 0.5),
        make_scored(3, 3, 0.7),
        make_scored(4, 4, 0.5),
    };
    const auto ordered = order_by_score(candidates);
    require(same_move(ordered[0].move, make_move(3, 3)), "高得点の手が先頭であるべきです");
    require(same_move(ordered[1].move, make_move(1, 1)), "同点は元の順（1筋）を保つべきです");
    require(same_move(ordered[2].move, make_move(2, 2)), "同点は元の順（2筋）を保つべきです");
    require(same_move(ordered[3].move, make_move(4, 4)), "同点は元の順（4筋）を保つべきです");
}

/* {
  "責務": "test_non_finite_dropped: 非有限のスコアを並べ替えの対象から外すことを確かめる",
  "処理": "1: NaNと無限大を含む候補を並べ替える 2: 有限の候補だけが残ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限の候補が残る場合 runtime_error"
} */
void test_non_finite_dropped() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<ScoredMove> candidates{
        make_scored(1, 1, nan),
        make_scored(2, 2, inf),
        make_scored(3, 3, 0.1),
        make_scored(4, 4, -inf),
    };
    const auto ordered = order_by_score(candidates);
    require(ordered.size() == 1, "非有限のスコアは除外されるべきです");
    require(same_move(ordered[0].move, make_move(3, 3)), "残るのは有限の候補だけであるべきです");
    require(order_by_score(std::span<const ScoredMove>{}).empty(), "候補が無ければ空の列を返すべきです");
}

/* {
  "責務": "test_input_not_modified: 並べ替えが入力を書き換えないことを確かめる",
  "処理": "1: 並べ替え前後で入力の先頭の手を比べる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "入力が変わった場合 runtime_error"
} */
void test_input_not_modified() {
    const std::vector<ScoredMove> candidates{make_scored(1, 1, 0.1), make_scored(2, 2, 0.9)};
    static_cast<void>(order_by_score(candidates));
    require(same_move(candidates[0].move, make_move(1, 1)), "入力の順序は変わってはいけません");
    require(candidates[1].score == 0.9, "入力の点数は変わってはいけません");
}

/* {
  "責務": "test_top_k_hit: 最善手が上位k件に入るかを確かめる",
  "処理": "1: 最善手が2番目の局面でkを変えて判定する 2: 候補がk件未満の場合も判定する 3: 最善手が無い場合は外れとする",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "判定が期待と違う場合 runtime_error"
} */
void test_top_k_hit() {
    const OrderingSample sample{
        {make_scored(1, 1, 0.1), make_scored(2, 2, 0.9), make_scored(3, 3, 0.5)},
        make_move(3, 3),
    };
    require(!top_k_hit(sample, 1), "k=1では2番目の最善手は入らないべきです");
    require(top_k_hit(sample, 2), "k=2では2番目の最善手が入るべきです");
    require(top_k_hit(sample, 10), "kが候補数より大きければ全件が上位になるべきです");

    const OrderingSample absent{{make_scored(1, 1, 0.1)}, make_move(5, 5)};
    require(!top_k_hit(absent, 3), "最善手が候補に無ければ外れとして数えるべきです");
}

/* {
  "責務": "test_tie_breaks_against_best: 同点の最善手が後ろに並ぶと上位k件から外れることを確かめる",
  "処理": "1: 最善手を同点の2番目に置く 2: k=1では外れ、k=2では入ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "同点の扱いが元の順と違う場合 runtime_error"
} */
void test_tie_breaks_against_best() {
    const OrderingSample sample{
        {make_scored(1, 1, 0.5), make_scored(2, 2, 0.5)},
        make_move(2, 2),
    };
    require(!top_k_hit(sample, 1), "同点は元の順なので、後ろの最善手はk=1で外れるべきです");
    require(top_k_hit(sample, 2), "同点の後ろの最善手はk=2で入るべきです");
}

/* {
  "責務": "test_top_k_hit_rate: 局面全体の上位k件の的中割合を確かめる",
  "処理": "1: 4局面のうち2局面が1位、3局面が2位以内になる入力を作る 2: k=1と2の割合を比べる 3: 空の入力と0の指定を確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "割合が期待と違う場合 runtime_error"
} */
void test_top_k_hit_rate() {
    const std::vector<OrderingSample> samples{
        {{make_scored(1, 1, 0.9), make_scored(2, 2, 0.1)}, make_move(1, 1)},
        {{make_scored(1, 1, 0.2), make_scored(2, 2, 0.8)}, make_move(2, 2)},
        {{make_scored(1, 1, 0.3), make_scored(2, 2, 0.7)}, make_move(1, 1)},
        {{make_scored(1, 1, 0.6), make_scored(2, 2, 0.4)}, make_move(2, 2)},
    };
    const auto rate1 = top_k_hit_rate(samples, 1);
    require(rate1.has_value() && std::abs(*rate1 - 0.5) < 1e-12, "k=1の的中割合は0.5であるべきです");
    const auto rate2 = top_k_hit_rate(samples, 2);
    require(rate2.has_value() && std::abs(*rate2 - 1.0) < 1e-12, "k=2の的中割合は1.0であるべきです");

    require(!top_k_hit_rate(std::span<const OrderingSample>{}, 1).has_value(), "局面が無ければnulloptであるべきです");

    bool threw = false;
    try {
        static_cast<void>(top_k_hit_rate(samples, 0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "k=0は invalid_argument であるべきです");
}

} // namespace

int main() {
    try {
        test_order_descending();
        test_ties_keep_input_order();
        test_non_finite_dropped();
        test_input_not_modified();
        test_top_k_hit();
        test_tie_breaks_against_best();
        test_top_k_hit_rate();
    } catch (const std::exception& error) {
        std::cerr << "move_ordering_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "move_ordering_test passed\n";
    return 0;
}
