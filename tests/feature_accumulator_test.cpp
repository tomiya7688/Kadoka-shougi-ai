#include "kadoka/alpha_beta/feature_accumulator.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::alpha_beta;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[make_weights: 決まった擬似乱数で重みを作る（テスト専用。学習済みの重みではない）]",
  "引数": "[hidden: 隠れ層の幅] [seed: 乱数の種]",
  "戻り値": "[weights: 作った重み]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::shared_ptr<const FeatureWeights> make_weights(std::size_t hidden, std::uint32_t seed) {
    std::uint32_t state = seed;
    auto next = [&state]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<std::int32_t>(state >> 8) % 2001 - 1000;
    };
    std::vector<std::int16_t> transform(kFeatureCount * hidden);
    for (auto& w : transform)
        w = static_cast<std::int16_t>(next());
    std::vector<std::int16_t> transform_bias(hidden);
    for (auto& b : transform_bias)
        b = static_cast<std::int16_t>(next());
    std::vector<std::int32_t> output(2 * hidden);
    for (auto& w : output)
        w = next() * 40;
    return std::make_shared<const FeatureWeights>(hidden, std::move(transform), std::move(transform_bias),
                                                  std::move(output), 123);
}

/* {
  "責務": "[expect_throws: 処理が invalid_argument か out_of_range を投げることを確かめる]",
  "引数": "[fn: 試す処理]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[投げなければ runtime_error]"
} */
template <typename Fn> void expect_rejected(Fn fn, const std::string& what) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error("expected rejection: " + what);
}

/* {
  "責務": "[test_index_ranges: 特徴の添字が範囲内で、味方と相手・盤と持ち駒が重ならないことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_index_ranges() {
    require(kFeatureCount == kBoardFeatureCount + kHandFeatureCount, "feature count must add up");
    const std::size_t first = board_feature_index(Color::Black, Color::Black, PieceType::Pawn, Square{1, 1});
    const std::size_t last = board_feature_index(Color::Black, Color::White, PieceType::Dragon, Square{9, 9});
    require(first == 0, "first board feature must be 0");
    require(last == kBoardFeatureCount - 1, "last board feature must be the last board index");
    const std::size_t hand_first = hand_feature_index(Color::Black, Color::Black, PieceType::Pawn, 1);
    const std::size_t hand_last = hand_feature_index(Color::Black, Color::White, PieceType::Rook, 18);
    require(hand_first == kBoardFeatureCount, "first hand feature must follow the board features");
    require(hand_last == kFeatureCount - 1, "last hand feature must be the last index");
    require(board_feature_index(Color::White, Color::Black, PieceType::King, Square{5, 1}) !=
                board_feature_index(Color::White, Color::White, PieceType::King, Square{5, 1}),
            "owner must change the feature from the perspective");
    expect_rejected([] { (void)hand_feature_index(Color::Black, Color::Black, PieceType::King, 1); }, "king in hand");
    expect_rejected([] { (void)hand_feature_index(Color::Black, Color::Black, PieceType::Pawn, 19); }, "hand 19");
    expect_rejected([] { (void)board_feature_index(Color::Black, Color::Black, PieceType::None, Square{1, 1}); },
                    "empty piece type");
}

/* {
  "責務": "[test_invalid_construction: 重みの大きさの誤りと null の評価関数を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_invalid_construction() {
    expect_rejected([] { (void)FeatureWeights(0, {}, {}, {}, 0); }, "zero hidden width");
    expect_rejected([] { (void)FeatureWeights(2, {1, 2}, {0, 0}, {1, 1, 1, 1}, 0); }, "transform size");
    expect_rejected([] { (void)LearnedFeatureEvaluator(nullptr); }, "null weights");
    expect_rejected([] { (void)Accumulator(nullptr); }, "null accumulator weights");
}

/* {
  "責務": "[test_game_incremental_matches_refresh: 実際の対局で、差分更新の結果が全再計算と一致することを確かめる]",
  "処理": "[1: 初期局面と持ち駒つき局面から対局を進める] [2: 両視点のアキュムレータを差分で更新する] [3: 全再計算と値を比べる] [4: 評価値の一致と、取る・打つ・成る手の登場を数える]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致または登場の不足なら runtime_error]"
} */
void test_game_incremental_matches_refresh() {
    const auto weights = make_weights(8, 20260101u);
    const LearnedFeatureEvaluator evaluator(weights);
    const std::vector<std::string> starts = {
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1",
    };
    int captures = 0;
    int drops = 0;
    int promotions = 0;
    for (const std::string& sfen : starts) {
        Position pos = Position::from_sfen(sfen);
        Accumulator black_acc(weights);
        Accumulator white_acc(weights);
        std::vector<std::size_t> active;
        collect_active_features(pos, Color::Black, active);
        black_acc.refresh(active);
        collect_active_features(pos, Color::White, active);
        white_acc.refresh(active);

        std::vector<std::size_t> added;
        std::vector<std::size_t> removed;
        for (int ply = 0; ply < 120; ++ply) {
            const auto moves = kadoka::shogi::generate_legal_moves(pos);
            if (moves.empty())
                break;
            /* 取る・打つ・成る手を偶数手目に優先して選び、対局の種類をそろえる。奇数手目は順番に選ぶ。 */
            std::size_t pick = static_cast<std::size_t>(ply * 7) % moves.size();
            if (ply % 2 == 0) {
                for (std::size_t i = 0; i < moves.size(); ++i) {
                    const Move& m = moves[i];
                    const bool special = m.is_drop() || m.promote || !pos.at(m.to).empty();
                    if (special) {
                        pick = i;
                        break;
                    }
                }
            }
            const Move move = moves[pick];
            if (move.is_drop())
                ++drops;
            if (move.promote)
                ++promotions;
            if (!pos.at(move.to).empty())
                ++captures;

            const Position before = pos;
            pos = pos.after_move(move);

            /* 両視点を差分で更新し、全再計算と値が一致することを確かめる。 */
            collect_move_delta(before, move, Color::Black, added, removed);
            for (const std::size_t f : removed)
                black_acc.remove(f);
            for (const std::size_t f : added)
                black_acc.add(f);
            collect_move_delta(before, move, Color::White, added, removed);
            for (const std::size_t f : removed)
                white_acc.remove(f);
            for (const std::size_t f : added)
                white_acc.add(f);

            Accumulator fresh_black(weights);
            collect_active_features(pos, Color::Black, active);
            fresh_black.refresh(active);
            Accumulator fresh_white(weights);
            collect_active_features(pos, Color::White, active);
            fresh_white.refresh(active);
            require(black_acc.values() == fresh_black.values(),
                    "black accumulator diverged at ply " + std::to_string(ply));
            require(white_acc.values() == fresh_white.values(),
                    "white accumulator diverged at ply " + std::to_string(ply));

            const Accumulator& stm = pos.side_to_move() == Color::Black ? black_acc : white_acc;
            const Accumulator& opp = pos.side_to_move() == Color::Black ? white_acc : black_acc;
            require(score_from_accumulators(*weights, stm, opp) == evaluator.evaluate(pos),
                    "incremental score differs from full evaluation at ply " + std::to_string(ply));
        }
    }
    require(captures > 0, "the games must contain captures");
    require(drops > 0, "the games must contain drops");
    require(promotions > 0, "the games must contain promotions");
}

/* {
  "責務": "[test_remove_out_of_range: 範囲外の特徴の追加と削除を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_remove_out_of_range() {
    Accumulator acc(make_weights(4, 7u));
    expect_rejected([&acc] { acc.add(kFeatureCount); }, "add out of range");
    expect_rejected([&acc] { acc.remove(kFeatureCount); }, "remove out of range");
}

} /* namespace */

int main() {
    try {
        test_index_ranges();
        test_invalid_construction();
        test_game_incremental_matches_refresh();
        test_remove_out_of_range();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "feature_accumulator_test failed: %s\n", error.what());
        return 1;
    }
    std::puts("feature_accumulator_test: all checks passed");
    return 0;
}
