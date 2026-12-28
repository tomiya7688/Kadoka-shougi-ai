#include "kadoka/position.hpp"

#include <cctype>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace kadoka::shogi {
namespace {

char sfen_piece_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return 'P';
    case PieceType::Lance: return 'L';
    case PieceType::Knight: return 'N';
    case PieceType::Silver: return 'S';
    case PieceType::Gold: return 'G';
    case PieceType::Bishop: return 'B';
    case PieceType::Rook: return 'R';
    case PieceType::King: return 'K';
    case PieceType::ProPawn: return 'P';
    case PieceType::ProLance: return 'L';
    case PieceType::ProKnight: return 'N';
    case PieceType::ProSilver: return 'S';
    case PieceType::Horse: return 'B';
    case PieceType::Dragon: return 'R';
    case PieceType::None: break;
    }
    throw std::logic_error("piece has no SFEN letter");
}

PieceType piece_type_from_letter(char letter) {
    switch (static_cast<char>(std::toupper(static_cast<unsigned char>(letter)))) {
    case 'P': return PieceType::Pawn;
    case 'L': return PieceType::Lance;
    case 'N': return PieceType::Knight;
    case 'S': return PieceType::Silver;
    case 'G': return PieceType::Gold;
    case 'B': return PieceType::Bishop;
    case 'R': return PieceType::Rook;
    case 'K': return PieceType::King;
    default: throw std::invalid_argument("invalid SFEN piece letter");
    }
}

bool is_promoted(PieceType type) {
    switch (type) {
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
    case PieceType::Horse:
    case PieceType::Dragon:
        return true;
    default:
        return false;
    }
}

PieceType promote_type(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return PieceType::ProPawn;
    case PieceType::Lance: return PieceType::ProLance;
    case PieceType::Knight: return PieceType::ProKnight;
    case PieceType::Silver: return PieceType::ProSilver;
    case PieceType::Bishop: return PieceType::Horse;
    case PieceType::Rook: return PieceType::Dragon;
    default: throw std::invalid_argument("piece cannot be promoted");
    }
}

PieceType unpromote_type(PieceType type) {
    switch (type) {
    case PieceType::ProPawn: return PieceType::Pawn;
    case PieceType::ProLance: return PieceType::Lance;
    case PieceType::ProKnight: return PieceType::Knight;
    case PieceType::ProSilver: return PieceType::Silver;
    case PieceType::Horse: return PieceType::Bishop;
    case PieceType::Dragon: return PieceType::Rook;
    default: return type;
    }
}

std::size_t hand_index(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return 0;
    case PieceType::Lance: return 1;
    case PieceType::Knight: return 2;
    case PieceType::Silver: return 3;
    case PieceType::Gold: return 4;
    case PieceType::Bishop: return 5;
    case PieceType::Rook: return 6;
    default: throw std::invalid_argument("piece type cannot be in hand");
    }
}

// Zobrist 方式の乱数表を作るための固定の種（同じbuildで同じ鍵になるように固定する）。
constexpr std::uint64_t kZobristSeed = 0x4B41444F4B41ULL;

// {
//   責務: [splitmix64: 整数を撹拌して64ビットの擬似乱数にする（定数式で使える）],
//   処理: [1: 入力に黄金比の定数を足す] [2: 2回の乗算と右シフトの混合で撹拌する] [3: 結果を返す],
//   引数: [x: 撹拌する整数],
//   戻り値: [value: 撹拌後の64ビット整数],
//   副作用: [なし],
//   エラー: [なし]
// }
constexpr std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// 盤の駒の鍵の数: 81マス × 色2 × 駒種15（0は空）。
constexpr std::size_t kZobristPieceKeys = 81U * 2U * 15U;
// 持ち駒の鍵の数: 色2 × 持ち駒にできる駒種7 × 枚数256（uint8 の全範囲）。
constexpr std::size_t kZobristHandKeys = 2U * 7U * 256U;

// {
//   責務: [ZobristTable: 局面の鍵を作る乱数表（盤の駒・持ち駒・手番）を保持する],
//   フィールド: [piece: 盤の添字・色・駒種ごとの鍵] [hand: 色・持ち駒の種類・枚数ごとの鍵] [side_to_move_white: 手番が後手のときに掛ける鍵]
// }
struct ZobristTable {
    std::array<std::uint64_t, kZobristPieceKeys> piece{};
    std::array<std::uint64_t, kZobristHandKeys> hand{};
    std::uint64_t side_to_move_white = 0;
};

// {
//   責務: [make_zobrist_table: 固定の種から乱数表を作る（定数式として評価される）],
//   処理: [1: 盤の鍵を順に作る] [2: 持ち駒の鍵を順に作る] [3: 手番の鍵を作る],
//   引数: [なし],
//   戻り値: [table: 作った乱数表],
//   副作用: [なし],
//   エラー: [なし]
// }
constexpr ZobristTable make_zobrist_table() {
    ZobristTable table{};
    std::uint64_t counter = kZobristSeed;
    for (auto& key : table.piece)
        key = splitmix64(counter++);
    for (auto& key : table.hand)
        key = splitmix64(counter++);
    table.side_to_move_white = splitmix64(counter++);
    return table;
}

constexpr ZobristTable kZobrist = make_zobrist_table();

void place(Board& board, std::uint8_t file, std::uint8_t rank, PieceType type, Color color) {
    board[(static_cast<std::size_t>(rank) - 1U) * 9U + (static_cast<std::size_t>(file) - 1U)] = Piece{type, color};
}

void append_hand(std::string& out, const std::array<std::uint8_t, 7>& hand, bool lowercase) {
    constexpr PieceType order[] = {
        PieceType::Rook, PieceType::Bishop, PieceType::Gold, PieceType::Silver,
        PieceType::Knight, PieceType::Lance, PieceType::Pawn,
    };
    for (PieceType type : order) {
        const auto count = hand[hand_index(type)];
        if (count == 0) continue;
        if (count > 1) out += std::to_string(count);
        char letter = sfen_piece_letter(type);
        if (lowercase) letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        out += letter;
    }
}

} // namespace

Position::Position() = default;

Position Position::startpos() {
    Position position;
    const PieceType back_rank[] = {
        PieceType::Lance, PieceType::Knight, PieceType::Silver,
        PieceType::Gold, PieceType::King, PieceType::Gold,
        PieceType::Silver, PieceType::Knight, PieceType::Lance,
    };
    for (std::uint8_t file = 1; file <= 9; ++file) {
        place(position.board_, file, 1, back_rank[file - 1], Color::White);
        place(position.board_, file, 3, PieceType::Pawn, Color::White);
        place(position.board_, file, 7, PieceType::Pawn, Color::Black);
        place(position.board_, file, 9, back_rank[file - 1], Color::Black);
    }
    place(position.board_, 8, 2, PieceType::Rook, Color::White);
    place(position.board_, 2, 2, PieceType::Bishop, Color::White);
    place(position.board_, 8, 8, PieceType::Bishop, Color::Black);
    place(position.board_, 2, 8, PieceType::Rook, Color::Black);
    position.side_to_move_ = Color::Black;
    position.ply_ = 1;
    return position;
}

Position Position::from_sfen(std::string_view sfen) {
    std::istringstream input{std::string(sfen)};
    std::string board_field, side_field, hands_field, trailing;
    std::uint32_t ply = 0;
    if (!(input >> board_field >> side_field >> hands_field >> ply) || (input >> trailing)) {
        throw std::invalid_argument("SFEN must contain board, side, hands, and ply");
    }
    if (ply == 0) throw std::invalid_argument("SFEN ply must be at least 1");

    Position position;
    std::uint8_t rank = 1;
    int file = 9;
    bool promoted = false;
    for (char ch : board_field) {
        if (ch == '/') {
            if (file != 0 || promoted || rank >= 9) throw std::invalid_argument("invalid SFEN board rank");
            ++rank; file = 9; continue;
        }
        if (ch >= '1' && ch <= '9') {
            if (promoted) throw std::invalid_argument("promotion marker before empty squares");
            file -= ch - '0';
            if (file < 0) throw std::invalid_argument("too many files in SFEN rank");
            continue;
        }
        if (ch == '+') {
            if (promoted) throw std::invalid_argument("duplicate SFEN promotion marker");
            promoted = true; continue;
        }
        if (file < 1 || rank > 9) throw std::invalid_argument("too many pieces in SFEN board");
        PieceType type = piece_type_from_letter(ch);
        if (promoted) { type = promote_type(type); promoted = false; }
        const Color color = std::isupper(static_cast<unsigned char>(ch)) ? Color::Black : Color::White;
        place(position.board_, static_cast<std::uint8_t>(file), rank, type, color);
        --file;
    }
    if (rank != 9 || file != 0 || promoted) throw std::invalid_argument("SFEN board must contain exactly 9 ranks of 9 files");

    if (side_field == "b") position.side_to_move_ = Color::Black;
    else if (side_field == "w") position.side_to_move_ = Color::White;
    else throw std::invalid_argument("SFEN side must be b or w");

    if (hands_field != "-") {
        unsigned count = 0;
        for (char ch : hands_field) {
            if (std::isdigit(static_cast<unsigned char>(ch))) {
                count = count * 10U + static_cast<unsigned>(ch - '0');
                if (count > std::numeric_limits<std::uint8_t>::max()) throw std::invalid_argument("SFEN hand count is too large");
                continue;
            }
            const PieceType type = piece_type_from_letter(ch);
            if (type == PieceType::King) throw std::invalid_argument("king cannot be in hand");
            const unsigned actual_count = count == 0 ? 1U : count;
            auto& hand = std::isupper(static_cast<unsigned char>(ch)) ? position.hands_.black : position.hands_.white;
            auto& slot = hand[hand_index(type)];
            if (static_cast<unsigned>(slot) + actual_count > std::numeric_limits<std::uint8_t>::max()) throw std::invalid_argument("SFEN hand count is too large");
            slot = static_cast<std::uint8_t>(static_cast<unsigned>(slot) + actual_count);
            count = 0;
        }
        if (count != 0) throw std::invalid_argument("SFEN hand count must precede a piece");
    }
    position.ply_ = ply;
    return position;
}

std::size_t Position::index_of(Square square) {
    if (!square.valid()) throw std::out_of_range("square must be inside the 9x9 board");
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

const Piece& Position::at(Square square) const { return board_.at(index_of(square)); }

std::uint8_t Position::hand_count(Color color, PieceType type) const {
    const auto& hand = color == Color::Black ? hands_.black : hands_.white;
    return hand.at(hand_index(type));
}

Position Position::after_move(const Move& move) const {
    if (!move.to.valid()) throw std::invalid_argument("move destination is outside board");
    Position next = *this;
    const Color mover = side_to_move_;
    Piece moving;

    if (move.is_drop()) {
        if (move.promote || move.drop_piece == PieceType::None || move.drop_piece == PieceType::King || is_promoted(move.drop_piece)) {
            throw std::invalid_argument("invalid drop move");
        }
        if (!next.at(move.to).empty()) throw std::invalid_argument("drop destination is occupied");
        auto& hand = mover == Color::Black ? next.hands_.black : next.hands_.white;
        auto& count = hand.at(hand_index(move.drop_piece));
        if (count == 0) throw std::invalid_argument("dropped piece is not in hand");
        --count;
        moving = Piece{move.drop_piece, mover};
    } else {
        if (!move.from->valid()) throw std::invalid_argument("move origin is outside board");
        moving = next.at(*move.from);
        if (moving.empty() || moving.color != mover) throw std::invalid_argument("move origin does not contain mover piece");
        const Piece captured = next.at(move.to);
        if (!captured.empty()) {
            if (captured.color == mover || captured.type == PieceType::King) throw std::invalid_argument("invalid capture");
            const PieceType hand_type = unpromote_type(captured.type);
            auto& hand = mover == Color::Black ? next.hands_.black : next.hands_.white;
            ++hand.at(hand_index(hand_type));
        }
        next.board_.at(index_of(*move.from)) = Piece{};
        if (move.promote) moving.type = promote_type(moving.type);
    }

    next.board_.at(index_of(move.to)) = moving;
    next.side_to_move_ = opposite(mover);
    ++next.ply_;
    return next;
}

// {
//   責務: [Position::color_flipped: 先後を入れ替えた局面を作る],
//   処理: [盤の添字 i を 80 - i へ移し駒の色を反転する] [持ち駒の黒白を入れ替える] [手番と手数を設定する],
//   戻り値: [反転した局面]
// }
Position Position::color_flipped() const {
    Position flipped;
    for (std::size_t index = 0; index < board_.size(); ++index) {
        Piece piece = board_[board_.size() - 1U - index];
        if (!piece.empty()) piece.color = opposite(piece.color);
        flipped.board_[index] = piece;
    }
    flipped.hands_.black = hands_.white;
    flipped.hands_.white = hands_.black;
    flipped.side_to_move_ = opposite(side_to_move_);
    flipped.ply_ = ply_;
    return flipped;
}

// {
//   責務: [Position::hash: 盤・双方の持駒・手番から局面の鍵を作る（Zobrist方式、手数は含まない）],
//   処理: [1: 空でない各マスの駒の鍵を排他的論理和で足す] [2: 枚数が1以上の持ち駒の鍵を足す] [3: 後手番なら手番の鍵を足す],
//   引数: [なし],
//   戻り値: [key: 局面の鍵],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [衝突は起こり得る。置換表などの性能用で、合法性や規則判定の正本ではない] [乱数表は固定の種で作るため同じbuildで同じ値]
// }
std::uint64_t Position::hash() const {
    std::uint64_t key = 0;
    for (std::size_t index = 0; index < board_.size(); ++index) {
        const Piece& piece = board_[index];
        if (piece.empty())
            continue;
        const std::size_t color = static_cast<std::size_t>(piece.color);
        const std::size_t type = static_cast<std::size_t>(piece.type);
        key ^= kZobrist.piece[(index * 2U + color) * 15U + type];
    }

    const std::array<const std::array<std::uint8_t, 7>*, 2> hands{&hands_.black, &hands_.white};
    for (std::size_t color = 0; color < hands.size(); ++color) {
        for (std::size_t type = 0; type < 7; ++type) {
            const std::size_t count = (*hands[color])[type];
            if (count > 0)
                key ^= kZobrist.hand[(color * 7U + type) * 256U + count];
        }
    }

    if (side_to_move_ == Color::White)
        key ^= kZobrist.side_to_move_white;
    return key;
}

std::string Position::to_sfen() const {
    std::string out;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        unsigned empty = 0;
        for (int file = 9; file >= 1; --file) {
            const Piece& piece = at(Square{static_cast<std::uint8_t>(file), rank});
            if (piece.empty()) { ++empty; continue; }
            if (empty != 0) { out += static_cast<char>('0' + empty); empty = 0; }
            if (is_promoted(piece.type)) out += '+';
            char letter = sfen_piece_letter(piece.type);
            if (piece.color == Color::White) letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
            out += letter;
        }
        if (empty != 0) out += static_cast<char>('0' + empty);
        if (rank != 9) out += '/';
    }
    out += side_to_move_ == Color::Black ? " b " : " w ";
    const std::size_t hand_start = out.size();
    append_hand(out, hands_.black, false);
    append_hand(out, hands_.white, true);
    if (out.size() == hand_start) out += '-';
    out += ' ';
    out += std::to_string(ply_);
    return out;
}

} // namespace kadoka::shogi
