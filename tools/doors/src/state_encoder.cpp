#include "kadoka/doors/state_encoder.hpp"

#include "kadoka/movegen.hpp"

#include <stdexcept>

namespace kadoka::doors {
namespace {

// 盤上の移動の行動数: 移動元81 × 移動先81 × 成りの有無2
constexpr std::size_t kBoardMoveActionCount = 81 * 81 * 2;

// 持駒にできる駒種の数（歩・香・桂・銀・金・角・飛）
constexpr std::size_t kHandPieceCount = 7;

/* {
  "責務": [
    "マス（筋1〜9・段1〜9）を0〜80の盤インデックスへ変換する"
  ],
  "処理": [
    "(筋-1)*9 + (段-1) を返す"
  ],
  "引数": [
    "square: 変換するマス"
  ],
  "戻り値": [
    "0〜80の盤インデックス"
  ],
  "副作用": [
    "なし"
  ]
} */
std::size_t square_index(shogi::Square square) {
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

/* {
  "責務": [
    "持駒にできる駒種を、持駒の並び（0〜6）へ変換する"
  ],
  "処理": [
    "歩・香・桂・銀・金・角・飛の順に0〜6を返す"
  ],
  "引数": [
    "type: 駒種"
  ],
  "戻り値": [
    "0〜6の持駒番号。持駒にできない駒種は -1"
  ],
  "副作用": [
    "なし"
  ]
} */
int hand_slot(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 0;
    case shogi::PieceType::Lance:
        return 1;
    case shogi::PieceType::Knight:
        return 2;
    case shogi::PieceType::Silver:
        return 3;
    case shogi::PieceType::Gold:
        return 4;
    case shogi::PieceType::Bishop:
        return 5;
    case shogi::PieceType::Rook:
        return 6;
    default:
        return -1;
    }
}

} // namespace

/* {
  "責務": [
    "局面を Doors の低水準トークンへ変換し、意味付きの評価を加えない"
  ],
  "処理": [
    "盤の81マスを順に読み、駒種と色をトークン化する",
    "持駒を色と駒種の順に並べる",
    "手番を0か1で記録する"
  ],
  "引数": [
    "position: 変換する局面（読み取りのみ）"
  ],
  "戻り値": [
    "盤・持駒・手番の固定長トークン"
  ],
  "副作用": [
    "なし"
  ]
} */
DoorsStateTokens encode_state(const shogi::Position& position) {
    DoorsStateTokens tokens{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece& piece = position.at(shogi::Square{file, rank});
            std::uint8_t token = 0;
            if (!piece.empty()) {
                // 先手は駒種そのもの（1〜14）、後手は14を足す（15〜28）
                token = static_cast<std::uint8_t>(static_cast<std::uint8_t>(piece.type) +
                                                  (piece.color == shogi::Color::White ? 14 : 0));
            }
            tokens.board[square_index(shogi::Square{file, rank})] = token;
        }
    }

    const shogi::PieceType hand_types[kHandPieceCount] = {
        shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
        shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook};
    for (std::size_t slot = 0; slot < kHandPieceCount; ++slot) {
        tokens.hand[slot] = position.hand_count(shogi::Color::Black, hand_types[slot]);
        tokens.hand[kHandPieceCount + slot] = position.hand_count(shogi::Color::White, hand_types[slot]);
    }

    tokens.side_to_move = position.side_to_move() == shogi::Color::White ? 1 : 0;
    return tokens;
}

/* {
  "責務": [
    "合法手1つを行動空間の番号へ変換する"
  ],
  "処理": [
    "盤上の手は、移動元・移動先・成りの有無から番号を作る",
    "駒打ちは、移動先と持駒の駒種から番号を作る"
  ],
  "引数": [
    "move: 変換する手（合法手であること）"
  ],
  "戻り値": [
    "0以上 kPolicyActionCount 未満の行動番号"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "駒打ちで持駒にできない駒種（王・成り駒など）を渡すと std::invalid_argument"
  ]
} */
std::size_t move_to_action_index(const shogi::Move& move) {
    if (!move.is_drop()) {
        const std::size_t from = square_index(*move.from);
        const std::size_t to = square_index(move.to);
        return (from * 81 + to) * 2 + (move.promote ? 1 : 0);
    }

    const int slot = hand_slot(move.drop_piece);
    if (slot < 0) {
        throw std::invalid_argument("駒打ちに持駒にできない駒種が指定されました");
    }
    return kBoardMoveActionCount + square_index(move.to) * kHandPieceCount + static_cast<std::size_t>(slot);
}

/* {
  "責務": [
    "局面の合法手を、行動空間上の合法マスクとして返す（ゲームの正しさの基盤。評価知識ではない）"
  ],
  "処理": [
    "generate_legal_moves で合法手を得る",
    "各手を行動番号へ変換し、該当番号に1を立てる"
  ],
  "引数": [
    "position: 対象局面（読み取りのみ）"
  ],
  "戻り値": [
    "kPolicyActionCount 要素の配列。合法手の番号が1、それ以外は0。合法手が無い局面は全て0"
  ],
  "副作用": [
    "なし"
  ]
} */
std::vector<std::uint8_t> legal_action_mask(const shogi::Position& position) {
    std::vector<std::uint8_t> mask(kPolicyActionCount, 0);
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        mask[move_to_action_index(move)] = 1;
    }
    return mask;
}

} // namespace kadoka::doors
