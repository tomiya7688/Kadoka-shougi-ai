#include "kadoka/alpha_beta/feature_accumulator.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::alpha_beta;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Piece;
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
  "責務": "[sfen_from_rows: 9段×9列の駒の記号（空は .、成駒は +X、大文字は先手）から SFEN を作る]",
  "処理": "[1: 行ごとに空白で区切ったマスを読む] [2: 空のマスを数字にまとめて盤面を組む] [3: 手番・持ち駒・手数（1）を付ける]",
  "引数": "[rows: 1段目から9段目までの行（各行は9マスを空白で区切る）] [side: 手番（b か w）] [hands: 持ち駒（SFEN の形式。持ち駒なしは -）]",
  "戻り値": "[sfen: 完全な SFEN]",
  "副作用": "[なし]",
  "エラー": "[段の数やマスの数が違う場合は invalid_argument]"
} */
std::string sfen_from_rows(const std::vector<std::string>& rows, const std::string& side, const std::string& hands) {
    if (rows.size() != 9)
        throw std::invalid_argument("rows must have nine ranks");
    std::string board;
    for (std::size_t r = 0; r < 9; ++r) {
        if (r > 0)
            board += '/';
        std::istringstream cells(rows[r]);
        std::string cell;
        int empty = 0;
        int count = 0;
        while (cells >> cell) {
            ++count;
            if (cell == ".") {
                ++empty;
                continue;
            }
            if (empty > 0) {
                board += std::to_string(empty);
                empty = 0;
            }
            board += cell;
        }
        if (empty > 0)
            board += std::to_string(empty);
        if (count != 9)
            throw std::invalid_argument("each rank must have nine cells");
    }
    return board + " " + side + " " + hands + " 1";
}

/* {
  "責務": "[MoveCoverage: 差分の試験で通った駒種・持ち駒の組み合わせを数える]",
  "フィールド": "[moved: 動かした駒種ごとの回数] [captured: 取られた駒種ごとの回数] [dropped: 打った駒種ごとの回数] [promoted: 成った駒種（成る前）ごとの回数] [max_hand: 先手（添字 0）と後手（添字 1）の基本駒ごとの持ち駒の最大枚数]",
  "補足": "[添字は PieceType の値（1〜14）。持ち駒の添字は基本駒（1〜7）]"
} */
struct MoveCoverage {
    std::array<int, 15> moved{};
    std::array<int, 15> captured{};
    std::array<int, 15> dropped{};
    std::array<int, 15> promoted{};
    std::array<std::array<int, 15>, 2> max_hand{};
};

/* {
  "責務": "[Lcg: 決まった擬似乱数で合法手を選ぶ（テスト専用）]",
  "フィールド": "[state: 乱数の状態]",
  "補足": "[同じ種で同じ手順になる]"
} */
struct Lcg {
    std::uint32_t state;

    /* {
  "責務": "[next: 次の擬似乱数を返す]",
  "引数": "[なし]",
  "戻り値": "[value: 0 以上 2^24 未満の値]",
  "副作用": "[state が進む]",
  "エラー": "[なし]"
} */
    std::uint32_t next() {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    }
};

/* {
  "責務": "[apply_move_delta: 着手の差分を両視点のアキュムレータに当てる]",
  "処理": "[1: 視点ごとに増減する特徴を着手前の局面から求める] [2: 減る特徴を引き、増える特徴を足す]",
  "引数": "[before: 着手前の局面（変更しない）] [move: 合法手] [black: 黒視点のアキュムレータ] [white: 白視点のアキュムレータ]",
  "戻り値": "[]",
  "副作用": "[black と white を書き換える]",
  "エラー": "[collect_move_delta の拒否する手なら invalid_argument]"
} */
void apply_move_delta(const Position& before, const Move& move, Accumulator& black, Accumulator& white) {
    std::vector<std::size_t> added;
    std::vector<std::size_t> removed;
    for (const Color perspective : {Color::Black, Color::White}) {
        collect_move_delta(before, move, perspective, added, removed);
        Accumulator& acc = perspective == Color::Black ? black : white;
        for (const std::size_t f : removed)
            acc.remove(f);
        for (const std::size_t f : added)
            acc.add(f);
    }
}

/* {
  "責務": "[check_incremental_move: 1手の差分更新の結果が、着手後の局面の全再計算と一致することを確かめる]",
  "処理": "[1: 着手の差分を両視点の写しに当てる] [2: 着手後の局面を全再計算する] [3: 両視点の値と評価値の一致を確かめる] [4: 集計に駒種と持ち駒を数える]",
  "引数": "[weights: 重み] [pos: 着手前の局面] [move: 合法手] [black: 黒視点の着手前のアキュムレータ] [white: 白視点の着手前のアキュムレータ] [cov: 集計の置き場]",
  "戻り値": "[]",
  "副作用": "[cov を書き換える]",
  "エラー": "[不一致なら runtime_error]"
} */
void check_incremental_move(const std::shared_ptr<const FeatureWeights>& weights, const Position& pos, const Move& move,
                            const Accumulator& black, const Accumulator& white, MoveCoverage& cov) {
    const std::string where = pos.to_sfen();
    const Position after = pos.after_move(move);

    Accumulator inc_black = black;
    Accumulator inc_white = white;
    apply_move_delta(pos, move, inc_black, inc_white);

    std::vector<std::size_t> active;
    Accumulator fresh_black(weights);
    collect_active_features(after, Color::Black, active);
    fresh_black.refresh(active);
    Accumulator fresh_white(weights);
    collect_active_features(after, Color::White, active);
    fresh_white.refresh(active);
    require(inc_black.values() == fresh_black.values(), "black accumulator diverged from refresh at " + where);
    require(inc_white.values() == fresh_white.values(), "white accumulator diverged from refresh at " + where);

    const bool black_to_move = after.side_to_move() == Color::Black;
    const Accumulator& stm = black_to_move ? inc_black : inc_white;
    const Accumulator& opp = black_to_move ? inc_white : inc_black;
    const LearnedFeatureEvaluator evaluator(weights);
    require(score_from_accumulators(*weights, stm, opp) == evaluator.evaluate(after),
            "incremental score differs from full evaluation at " + where);

    if (move.is_drop()) {
        ++cov.dropped[static_cast<std::size_t>(move.drop_piece)];
    } else {
        const Piece& moving = pos.at(*move.from);
        ++cov.moved[static_cast<std::size_t>(moving.type)];
        if (move.promote)
            ++cov.promoted[static_cast<std::size_t>(moving.type)];
    }
    const Piece& target = pos.at(move.to);
    if (!target.empty())
        ++cov.captured[static_cast<std::size_t>(target.type)];
    /* 両者の持ち駒の枚数を、着手前の局面で数える（先手は添字 0、後手は添字 1）。 */
    for (const Color owner : {Color::Black, Color::White}) {
        const std::size_t side = owner == Color::Black ? 0 : 1;
        for (const PieceType type : {PieceType::Pawn, PieceType::Lance, PieceType::Knight, PieceType::Silver,
                                     PieceType::Gold, PieceType::Bishop, PieceType::Rook}) {
            const auto t = static_cast<std::size_t>(type);
            const int count = pos.hand_count(owner, type);
            cov.max_hand[side][t] = std::max(cov.max_hand[side][t], count);
        }
    }
}

/* {
  "責務": "[play_and_check_every_move: 局面から対局を進め、各局面の全ての合法手について差分更新と全再計算の一致を確かめる]",
  "処理": "[1: 局面の両視点のアキュムレータを全再計算で作る] [2: 全ての合法手を差分更新と比べる] [3: 擬似乱数で選んだ手で進め、差分で次のアキュムレータを作る]",
  "引数": "[weights: 重み] [start: 開始局面の SFEN] [seed: 擬似乱数の種] [plies: 進める手数の上限] [cov: 集計の置き場]",
  "戻り値": "[]",
  "副作用": "[cov を書き換える]",
  "エラー": "[不一致なら runtime_error。SFEN が不正なら invalid_argument]"
} */
void play_and_check_every_move(const std::shared_ptr<const FeatureWeights>& weights, const std::string& start,
                               std::uint32_t seed, int plies, MoveCoverage& cov) {
    Position pos = Position::from_sfen(start);
    std::vector<std::size_t> active;
    Accumulator black(weights);
    collect_active_features(pos, Color::Black, active);
    black.refresh(active);
    Accumulator white(weights);
    collect_active_features(pos, Color::White, active);
    white.refresh(active);

    Lcg rng{seed};
    for (int ply = 0; ply < plies; ++ply) {
        const auto moves = kadoka::shogi::generate_legal_moves(pos);
        if (moves.empty())
            break;
        for (const Move& move : moves)
            check_incremental_move(weights, pos, move, black, white, cov);

        /* 1/4 の手で取る手を優先し、取られる駒（成駒を含む）の組み合わせを増やす。 */
        std::size_t pick = rng.next() % moves.size();
        if (rng.next() % 4 == 0) {
            std::vector<std::size_t> captures;
            for (std::size_t i = 0; i < moves.size(); ++i) {
                if (!pos.at(moves[i].to).empty())
                    captures.push_back(i);
            }
            if (!captures.empty())
                pick = captures[rng.next() % captures.size()];
        }
        const Move move = moves[pick];
        apply_move_delta(pos, move, black, white);
        pos = pos.after_move(move);
    }
}

/* {
  "責務": "[test_every_legal_move_matches_refresh: 駒種と持ち駒の組み合わせを広げ、全ての合法手で差分更新と全再計算の一致を確かめる]",
  "処理": "[1: 全駒種を盤に置く局面と、持ち駒を多く持つ局面（持ち駒17枚の局面を含む）を作る] [2: 各局面から擬似乱数で対局を進め、全ての合法手で一致を確かめる] [3: 駒種・持ち駒の通過数を確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致または通過数の不足なら runtime_error]"
} */
void test_every_legal_move_matches_refresh() {
    const auto weights = make_weights(8, 4321u);
    const std::vector<std::string> all_types = {
        "+l . n . k . . . +r", ". +p . . . . . +s .", "p . g . +b . s . p",  ". . . . . . . . .",   ". . . . P . . . .",
        ". . . . . . . . .",   ". . . . . . . . P",   ". +S G . B . +N . .", "+L . . . K . . . +R",
    };
    const std::vector<std::string> kings_only = {
        ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .",
        ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .", "k . . . . . . . .",
    };
    const std::vector<std::string> pawn_heavy = {
        "k . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . . .",
        ". . . . . . . . .", ". . . . . . . . .", ". . . . . . . p .", ". . . . K . . . .",
    };
    const std::vector<std::string> starts = {
        sfen_from_rows(all_types, "b", "2PLNSG2BR2plnsgbr"),
        sfen_from_rows(all_types, "w", "5P3L3N3S3G3B3R4p2l2n2s2g2b2r"),
        sfen_from_rows(pawn_heavy, "b", "17P"),
        sfen_from_rows(kings_only, "w", "3P3L3N3S3G2B2R"),
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
    };
    MoveCoverage cov{};
    std::uint32_t seed = 1u;
    for (const std::string& start : starts) {
        for (int game = 0; game < 2; ++game) {
            play_and_check_every_move(weights, start, seed++, 160, cov);
        }
    }

    /* 駒種の通過: 全14種を動かし、取られ、基本駒は打ち、成る。 */
    for (std::size_t t = 1; t <= 14; ++t) {
        require(cov.moved[t] > 0, "piece type " + std::to_string(t) + " never moved");
        if (t != static_cast<std::size_t>(PieceType::King))
            require(cov.captured[t] > 0, "piece type " + std::to_string(t) + " never captured");
    }
    for (std::size_t t = 1; t <= 7; ++t) {
        require(cov.dropped[t] > 0, "hand piece " + std::to_string(t) + " never dropped");
    }
    for (const std::size_t t : {1, 2, 3, 4, 6, 7}) {
        require(cov.promoted[t] > 0, "piece type " + std::to_string(t) + " never promoted");
    }
    /* 持ち駒の組み合わせ: 両者の全基本駒で2枚以上を通り、持ち駒の歩は 18 枚の段階まで通る。 */
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t t = 1; t <= 7; ++t) {
            require(cov.max_hand[side][t] >= 2, "hand combination with two pieces was not reached");
        }
    }
    require(cov.max_hand[0][static_cast<std::size_t>(PieceType::Pawn)] >= 17,
            "the pawn hand count near the feature limit was not reached");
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
        test_every_legal_move_matches_refresh();
        test_remove_out_of_range();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "feature_accumulator_test failed: %s\n", error.what());
        return 1;
    }
    std::puts("feature_accumulator_test: all checks passed");
    return 0;
}
