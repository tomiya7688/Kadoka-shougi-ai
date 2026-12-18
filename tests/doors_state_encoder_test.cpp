#undef NDEBUG
#include "kadoka/doors/state_encoder.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <vector>

using kadoka::doors::encode_state;
using kadoka::doors::kPolicyActionCount;
using kadoka::doors::legal_action_mask;
using kadoka::doors::move_to_action_index;
using kadoka::shogi::Color;
using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

namespace {

// 平手の初形（先手番）。合法手は30手
constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

// 先手の歩2枚と、後手の金1枚を持駒にした局面（持駒の符号化を見る）
constexpr const char* kHandSfen = "4k4/9/9/9/9/9/9/9/4K4 b 2Pg 1";

void test_startpos_tokens() {
    const auto tokens = encode_state(Position::startpos());
    // 先手玉は5九（盤インデックス 4*9+8 = 44）、先手玉の駒種は King=8
    assert(tokens.board[4 * 9 + 8] == 8);
    // 後手玉は5一（盤インデックス 4*9+0 = 36）、後手の King=8+14=22
    assert(tokens.board[4 * 9 + 0] == 22);
    // 初形の駒は40枚、空マスは41
    std::size_t occupied = 0;
    for (const std::uint8_t token : tokens.board) {
        if (token != 0) {
            ++occupied;
        }
        assert(token < 29);
    }
    assert(occupied == 40);
    // 持駒は無く、手番は先手（0）
    for (const std::uint8_t count : tokens.hand) {
        assert(count == 0);
    }
    assert(tokens.side_to_move == 0);
}

void test_hand_and_side_tokens() {
    const Position position = Position::from_sfen(kHandSfen);
    const auto tokens = encode_state(position);
    // 先手の歩（持駒の0番）と後手の金（後手側の4番＝7+4）の枚数が、局面の持駒数と一致する
    assert(tokens.hand[0] == position.hand_count(Color::Black, PieceType::Pawn));
    assert(tokens.hand[0] == 2);
    assert(tokens.hand[7 + 4] == position.hand_count(Color::White, PieceType::Gold));
    assert(tokens.hand[7 + 4] == 1);
    assert(tokens.side_to_move == 0);
}

void test_side_flips_after_move() {
    const Position start = Position::startpos();
    const Move first = generate_legal_moves(start).front();
    const auto tokens = encode_state(start.after_move(first));
    assert(tokens.side_to_move == 1);
}

void test_legal_mask_matches_legal_moves() {
    for (const char* sfen : {kStartSfen, kHandSfen}) {
        const Position position = Position::from_sfen(sfen);
        const auto legal = generate_legal_moves(position);
        const auto mask = legal_action_mask(position);
        assert(mask.size() == kPolicyActionCount);

        // 合法手の行動番号は互いに異なり、マスクの1の数は合法手の数と一致する
        std::set<std::size_t> indices;
        for (const Move& move : legal) {
            const std::size_t index = move_to_action_index(move);
            assert(index < kPolicyActionCount);
            indices.insert(index);
        }
        assert(indices.size() == legal.size());

        std::size_t ones = 0;
        for (const std::uint8_t bit : mask) {
            ones += bit;
        }
        assert(ones == legal.size());
    }
    // 平手の初形は合法手30手
    assert(generate_legal_moves(Position::startpos()).size() == 30);
}

void test_promotion_and_drop_indices() {
    // 盤上の移動は、成りの有無で別の番号になる
    Move plain{};
    plain.from = Square{2, 7};
    plain.to = Square{2, 6};
    plain.promote = false;
    Move promoted = plain;
    promoted.promote = true;
    assert(move_to_action_index(plain) != move_to_action_index(promoted));
    assert(move_to_action_index(promoted) < 13122);

    // 駒打ちは盤上の移動の番号（13122未満）より後ろに並ぶ
    Move drop{};
    drop.to = Square{9, 9};
    drop.drop_piece = PieceType::Rook;
    const std::size_t drop_index = move_to_action_index(drop);
    assert(drop_index >= 13122);
    assert(drop_index < kPolicyActionCount);
    assert(drop_index == kPolicyActionCount - 1);

    // 持駒にできない駒種の駒打ちは例外になる
    Move king_drop{};
    king_drop.to = Square{5, 5};
    king_drop.drop_piece = PieceType::King;
    bool thrown = false;
    try {
        (void)move_to_action_index(king_drop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

int main() {
    test_startpos_tokens();
    test_hand_and_side_tokens();
    test_side_flips_after_move();
    test_legal_mask_matches_legal_moves();
    test_promotion_and_drop_indices();
    return 0;
}
