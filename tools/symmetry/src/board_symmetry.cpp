#include "kadoka/symmetry/board_symmetry.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::symmetry {
namespace {

using shogi::Color;
using shogi::Hands;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/* 盤の筋・段の数（1..9） */
constexpr int kBoardSize = 9;
/* 駒種の数（Pawn..Dragon の 14 種） */
constexpr int kPieceTypeCount = 14;
/* 盤の升数 */
constexpr std::size_t kSquareCount = 81;
/* 符号の数（転置・筋反転・段反転・入替えの 2^4） */
constexpr int kSymmetryCodeCount = 16;
/* 盤配列（段優先・9x9 の 81 升）。添字は grid_index で求める */
using Grid = std::array<Piece, kSquareCount>;

/*
{
  "責務": {
    "make_square": "筋と段から升を作る"
  },
  "処理": [
    "1: 筋と段を std::uint8_t へ変換して升を作る"
  ],
  "引数": {
    "file": "筋（1..9）",
    "rank": "段（1..9）"
  },
  "戻り値": [
    "升"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Square make_square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

/*
{
  "責務": {
    "grid_index": "升を盤配列（段優先・9x9）の添字へ変換する"
  },
  "処理": [
    "1: (段-1)*9+(筋-1) を返す"
  ],
  "引数": {
    "square": "升（1..9）"
  },
  "戻り値": [
    "0..80 の添字"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::size_t grid_index(Square square) {
    return static_cast<std::size_t>((square.rank - 1) * kBoardSize + (square.file - 1));
}

/*
{
  "責務": {
    "symmetry_code": "変換を 0..15 の符号へ変換する（転置が最上位、入替えが最下位）"
  },
  "処理": [
    "1: 各 bool を 1 ビットとして並べる"
  ],
  "引数": {
    "symmetry": "符号にする変換"
  },
  "戻り値": [
    "0..15 の符号"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
int symmetry_code(BoardSymmetry symmetry) {
    return (symmetry.transpose ? 8 : 0) | (symmetry.mirror_files ? 4 : 0) | (symmetry.flip_ranks ? 2 : 0) |
           (symmetry.swap_sides ? 1 : 0);
}

/*
{
  "責務": {
    "symmetry_from_code": "0..15 の符号を変換へ戻す（symmetry_code の逆）"
  },
  "処理": [
    "1: 各ビットを bool へ戻す"
  ],
  "引数": {
    "code": "0..15 の符号"
  },
  "戻り値": [
    "変換"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
BoardSymmetry symmetry_from_code(int code) {
    BoardSymmetry symmetry;
    symmetry.transpose = (code & 8) != 0;
    symmetry.mirror_files = (code & 4) != 0;
    symmetry.flip_ranks = (code & 2) != 0;
    symmetry.swap_sides = (code & 1) != 0;
    return symmetry;
}

/*
{
  "責務": {
    "transform_move_raw": "指し手を検査なしで変換する（内部用）"
  },
  "処理": [
    "1: 出発升があれば写す",
    "2: 到達升を写す",
    "3: 駒種と成りは保つ"
  ],
  "引数": {
    "move": "変換する指し手",
    "symmetry": "変換"
  },
  "戻り値": [
    "変換後の指し手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Move transform_move_raw(const Move& move, BoardSymmetry symmetry) {
    Move result = move;
    if (move.from.has_value())
        result.from = transform_square(*move.from, symmetry);
    result.to = transform_square(move.to, symmetry);
    return result;
}

/*
{
  "責務": {
    "base_letter": "駒種の SFEN 文字（成りを外した基本駒）を返す"
  },
  "処理": [
    "1: 成駒は元の駒へ戻す",
    "2: 基本駒の文字を返す"
  ],
  "引数": {
    "type": "駒種（None 以外）"
  },
  "戻り値": [
    "大文字の SFEN 文字"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "None は std::invalid_argument"
  ]
}
*/
char base_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return 'P';
    case PieceType::Lance:
    case PieceType::ProLance:
        return 'L';
    case PieceType::Knight:
    case PieceType::ProKnight:
        return 'N';
    case PieceType::Silver:
    case PieceType::ProSilver:
        return 'S';
    case PieceType::Gold:
        return 'G';
    case PieceType::Bishop:
    case PieceType::Horse:
        return 'B';
    case PieceType::Rook:
    case PieceType::Dragon:
        return 'R';
    case PieceType::King:
        return 'K';
    case PieceType::None:
        break;
    }
    throw std::invalid_argument("symmetry: piece type has no SFEN letter");
}

/*
{
  "責務": {
    "piece_sfen": "駒を SFEN の1マス分の文字列へ変換する（先手は大文字、後手は小文字、成りは + を付ける）"
  },
  "処理": [
    "1: 成駒なら + を付ける",
    "2: 所有者に応じて基本文字の大文字・小文字を選ぶ"
  ],
  "引数": {
    "piece": "変換する駒（空でないこと）"
  },
  "戻り値": [
    "SFEN の1マス分の文字列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "空の駒は std::invalid_argument"
  ]
}
*/
std::string piece_sfen(const Piece& piece) {
    if (piece.empty())
        throw std::invalid_argument("symmetry: empty piece has no SFEN text");
    const bool promoted = piece.type >= PieceType::ProPawn;
    char letter = base_letter(piece.type);
    if (piece.color == Color::White)
        letter = static_cast<char>(letter - 'A' + 'a');
    return (promoted ? "+" : "") + std::string(1, letter);
}

/*
{
  "責務": {
    "hands_sfen": "持駒を SFEN の持駒部へ変換する（先手が先、大文字。持駒が無ければ -）"
  },
  "処理": [
    "1: 飛・角・金・銀・桂・香・歩の順に、先手・後手の順で枚数つきの文字を並べる"
  ],
  "引数": {
    "hands": "持駒"
  },
  "戻り値": [
    "SFEN の持駒部"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string hands_sfen(const Hands& hands) {
    /* SFEN の持駒順（飛・角・金・銀・桂・香・歩）と Hands の添字（歩0..飛6）の対応 */
    constexpr std::array<std::pair<char, std::size_t>, 7> kOrder{{
        {'R', 6},
        {'B', 5},
        {'G', 4},
        {'S', 3},
        {'N', 2},
        {'L', 1},
        {'P', 0},
    }};
    std::string text;
    for (const Color color : {Color::Black, Color::White}) {
        const auto& counts = color == Color::Black ? hands.black : hands.white;
        for (const auto& [letter, index] : kOrder) {
            const int count = counts[index];
            if (count == 0)
                continue;
            if (count > 1)
                text += std::to_string(count);
            const char shown = color == Color::Black ? letter : static_cast<char>(letter - 'A' + 'a');
            text.push_back(shown);
        }
    }
    return text.empty() ? "-" : text;
}

/*
{
  "責務": {
    "grid_sfen": "盤配列・手番・持駒・手数から SFEN を組み立てる"
  },
  "処理": [
    "1: 段1から段9へ、筋9から筋1へ駒を並べ、空升は数字にまとめる",
    "2: 手番・持駒・手数を続ける"
  ],
  "引数": {
    "grid": "盤配列（段優先・9x9）",
    "side": "手番",
    "hands": "持駒",
    "ply": "手数"
  },
  "戻り値": [
    "SFEN 文字列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "空の駒を含む盤の文字化は piece_sfen が std::invalid_argument（空升は除く）"
  ]
}
*/
std::string grid_sfen(const Grid& grid, Color side, const Hands& hands, std::uint32_t ply) {
    std::string board;
    for (int rank = 1; rank <= kBoardSize; ++rank) {
        if (rank > 1)
            board.push_back('/');
        int empty_run = 0;
        for (int file = kBoardSize; file >= 1; --file) {
            const Piece& piece = grid[grid_index(make_square(file, rank))];
            if (piece.empty()) {
                ++empty_run;
                continue;
            }
            if (empty_run > 0)
                board += std::to_string(empty_run);
            empty_run = 0;
            board += piece_sfen(piece);
        }
        if (empty_run > 0)
            board += std::to_string(empty_run);
    }
    return board + (side == Color::Black ? " b " : " w ") + hands_sfen(hands) + " " + std::to_string(ply);
}

/*
{
  "責務": {
    "single_piece_grid": "1駒だけを置いた盤配列を作る（検査用）"
  },
  "処理": [
    "1: 空の盤を作る",
    "2: 指定の升へ駒を置く"
  ],
  "引数": {
    "square": "駒を置く升",
    "piece": "置く駒"
  },
  "戻り値": [
    "盤配列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Grid single_piece_grid(Square square, const Piece& piece) {
    Grid grid{};
    grid[grid_index(square)] = piece;
    return grid;
}

/*
{
  "責務": {
    "swapped_hands": "先手と後手の持駒を入れ替える"
  },
  "処理": [
    "1: black と white を入れ替えた持駒を返す"
  ],
  "引数": {
    "hands": "持駒"
  },
  "戻り値": [
    "入れ替えた持駒"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Hands swapped_hands(const Hands& hands) {
    Hands result;
    result.black = hands.white;
    result.white = hands.black;
    return result;
}

/*
{
  "責務": {
    "sorted_usi": "指し手列を USI 文字列の昇順に並べた列にする（集合比較用）"
  },
  "処理": [
    "1: 各指し手を move_to_usi で文字列にする",
    "2: 昇順に並べる"
  ],
  "引数": {
    "moves": "指し手列"
  },
  "戻り値": [
    "昇順の USI 文字列列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<std::string> sorted_usi(const std::vector<Move>& moves) {
    std::vector<std::string> texts;
    texts.reserve(moves.size());
    for (const Move& move : moves)
        texts.push_back(shogi::move_to_usi(move));
    std::sort(texts.begin(), texts.end());
    return texts;
}

/*
{
  "責務": {
    "is_valid_uncached": "変換が駒の進行方向を保つかを、検査表を使わずに1組ずつ確かめる"
  },
  "処理": [
    "1: 全駒種・両色・81升について、1駒だけの局面を作る",
    "2: 元の局面の擬似合法手を変換し、変換後の局面の擬似合法手と USI 集合で比べる",
    "3: 1つでも違えば false を返す"
  ],
  "引数": {
    "symmetry": "検査する変換"
  },
  "戻り値": [
    "全ての駒で一致すれば true"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool is_valid_uncached(BoardSymmetry symmetry) {
    for (int type_index = 1; type_index <= kPieceTypeCount; ++type_index) {
        const auto type = static_cast<PieceType>(type_index);
        for (const Color color : {Color::Black, Color::White}) {
            for (int rank = 1; rank <= kBoardSize; ++rank) {
                for (int file = 1; file <= kBoardSize; ++file) {
                    const Square square = make_square(file, rank);
                    const Piece piece{type, color};
                    const Position origin =
                        Position::from_sfen(grid_sfen(single_piece_grid(square, piece), color, Hands{}, 1));

                    const Square target_square = transform_square(square, symmetry);
                    const Color target_color = symmetry.swap_sides ? shogi::opposite(color) : color;
                    const Piece target_piece{type, target_color};
                    const Position target = Position::from_sfen(
                        grid_sfen(single_piece_grid(target_square, target_piece), target_color, Hands{}, 1));

                    std::vector<Move> expected;
                    for (const Move& move : shogi::generate_pseudo_legal_moves(origin))
                        expected.push_back(transform_move_raw(move, symmetry));
                    const std::vector<Move> actual = shogi::generate_pseudo_legal_moves(target);

                    if (sorted_usi(expected) != sorted_usi(actual))
                        return false;
                }
            }
        }
    }
    return true;
}

/*
{
  "責務": {
    "validity_table": "16個の符号それぞれについて is_valid_uncached の結果を1回だけ作る"
  },
  "処理": [
    "1: 符号 0..15 ごとに変換を作り検査する"
  ],
  "戻り値": [
    "符号順の成立表"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::array<bool, kSymmetryCodeCount> build_validity_table() {
    std::array<bool, kSymmetryCodeCount> table{};
    for (int code = 0; code < kSymmetryCodeCount; ++code)
        table[static_cast<std::size_t>(code)] = is_valid_uncached(symmetry_from_code(code));
    return table;
}

/*
{
  "責務": {
    "require_valid": "変換が成立しなければ例外を送出する（変換関数の入口）"
  },
  "処理": [
    "1: is_valid_symmetry で検査し、不成立なら invalid_argument を送出する"
  ],
  "引数": {
    "symmetry": "検査する変換"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument"
  ]
}
*/
void require_valid(BoardSymmetry symmetry) {
    if (!is_valid_symmetry(symmetry))
        throw std::invalid_argument("symmetry: transformation breaks shogi piece movement");
}

} /* namespace */

/*
{
  "責務": {
    "all_board_symmetries": "D4 の8要素と手番入れ替えの有無を合わせた16個の候補変換を返す（検査の母集団）"
  },
  "処理": [
    "1: 符号 0..15 の順に変換を作る"
  ],
  "戻り値": [
    "符号順の16個の BoardSymmetry"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<BoardSymmetry> all_board_symmetries() {
    std::vector<BoardSymmetry> result;
    result.reserve(kSymmetryCodeCount);
    for (int code = 0; code < kSymmetryCodeCount; ++code)
        result.push_back(symmetry_from_code(code));
    return result;
}

/*
{
  "責務": {
    "transform_square": "マスへ幾何変換（転置・筋反転・段反転）を適用する。手番入替えは升を変えない"
  },
  "処理": [
    "1: transpose なら (筋, 段) を入れ替える",
    "2: mirror_files なら筋を 10-筋 にする",
    "3: flip_ranks なら段を 10-段 にする"
  ],
  "引数": {
    "square": "写す升（筋・段は 1..9）",
    "symmetry": "適用する変換"
  },
  "戻り値": [
    "写した先の升"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "升が盤外なら std::out_of_range"
  ]
}
*/
Square transform_square(Square square, BoardSymmetry symmetry) {
    if (!square.valid())
        throw std::out_of_range("symmetry: square must be inside the 9x9 board");
    int file = square.file;
    int rank = square.rank;
    if (symmetry.transpose)
        std::swap(file, rank);
    if (symmetry.mirror_files)
        file = kBoardSize + 1 - file;
    if (symmetry.flip_ranks)
        rank = kBoardSize + 1 - rank;
    return make_square(file, rank);
}

/*
{
  "責務": {
    "is_valid_symmetry": "変換が将棋の駒の進行方向を保つか（ルール上正当か）を判定する。結果は初回計算後に表で再利用する"
  },
  "処理": [
    "1: 初回だけ全符号の成立表を作る",
    "2: 符号で表を引く"
  ],
  "引数": {
    "symmetry": "検査する変換"
  },
  "戻り値": [
    "駒の動きを保つなら true"
  ],
  "副作用": [
    "初回に検査表を作る（以後は読むだけ）"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool is_valid_symmetry(BoardSymmetry symmetry) {
    static const std::array<bool, kSymmetryCodeCount> table = build_validity_table();
    return table[static_cast<std::size_t>(symmetry_code(symmetry))];
}

/*
{
  "責務": {
    "valid_shogi_symmetries": "将棋で成立する変換だけを、符号順で返す（恒等・左右反転・上下反転+入替え・180度回転+入替え の4個になる）"
  },
  "処理": [
    "1: all_board_symmetries の各要素を is_valid_symmetry で選ぶ"
  ],
  "戻り値": [
    "成立する変換の列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<BoardSymmetry> valid_shogi_symmetries() {
    std::vector<BoardSymmetry> result;
    for (const BoardSymmetry& symmetry : all_board_symmetries()) {
        if (is_valid_symmetry(symmetry))
            result.push_back(symmetry);
    }
    return result;
}

/*
{
  "責務": {
    "validate_shogi_declaration": "将棋の Game Adapter が宣言する対称変換の列を検査する（成立しない変換・重複・恒等の欠落を拒否する）"
  },
  "処理": [
    "1: 空の宣言を拒否する",
    "2: 各変換が is_valid_symmetry なら通す。成立しなければ拒否する",
    "3: 同じ変換の重複を拒否する",
    "4: 恒等変換が含まれなければ拒否する"
  ],
  "引数": {
    "symmetries": "宣言された変換の列"
  },
  "戻り値": [
    "なし（不正なら例外）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "不正な宣言は std::invalid_argument"
  ]
}
*/
void validate_shogi_declaration(const std::vector<BoardSymmetry>& symmetries) {
    if (symmetries.empty())
        throw std::invalid_argument("symmetry: declaration must not be empty");
    bool has_identity = false;
    for (std::size_t i = 0; i < symmetries.size(); ++i) {
        require_valid(symmetries[i]);
        for (std::size_t j = 0; j < i; ++j) {
            if (symmetries[j] == symmetries[i])
                throw std::invalid_argument("symmetry: declaration contains a duplicate");
        }
        has_identity = has_identity || symmetries[i] == kIdentitySymmetry;
    }
    if (!has_identity)
        throw std::invalid_argument("symmetry: declaration must contain the identity");
}

/*
{
  "責務": {
    "transform_move":"指し手を変換する。出発升（打ちは無し）・到達升を写し、駒種と成りは保つ"
  },
  "引数": {
    "move": "変換する指し手",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の指し手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument"
  ]
}
*/
Move transform_move(const Move& move, BoardSymmetry symmetry) {
    require_valid(symmetry);
    return transform_move_raw(move, symmetry);
}

/*
{
  "責務": {
    "transform_position": "局面を変換する。駒の位置と所有者、持駒、手番を写す（入替え時のみ所有者・持駒・手番を反転）"
  },
  "処理": [
    "1: 変換を検査する",
    "2: 各駒を写し先の升へ置き、入替え時は所有者を反転する",
    "3: 入替え時は手番と持駒の色を反転する",
    "4: SFEN を組み直して読み込む"
  ],
  "引数": {
    "position": "変換する局面",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の局面"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument"
  ]
}
*/
Position transform_position(const Position& position, BoardSymmetry symmetry) {
    require_valid(symmetry);
    Grid grid{};
    for (int rank = 1; rank <= kBoardSize; ++rank) {
        for (int file = 1; file <= kBoardSize; ++file) {
            const Square square = make_square(file, rank);
            Piece piece = position.at(square);
            if (piece.empty())
                continue;
            if (symmetry.swap_sides)
                piece.color = shogi::opposite(piece.color);
            grid[grid_index(transform_square(square, symmetry))] = piece;
        }
    }
    const Color side = symmetry.swap_sides ? shogi::opposite(position.side_to_move()) : position.side_to_move();
    const Hands hands = symmetry.swap_sides ? swapped_hands(position.hands()) : position.hands();
    return Position::from_sfen(grid_sfen(grid, side, hands, position.ply()));
}

/*
{
  "責務": {
    "legal_move_permutation": "局面の合法手と変換後局面の合法手の対応（equivariant な出力の並べ替え）を返す"
  },
  "処理": [
    "1: 変換を検査し、変換後の局面と両方の合法手を生成する",
    "2: 変換後の合法手を USI 文字列で索引化する",
    "3: 元の各合法手を変換し、索引から変換後の位置を引く"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "元の合法手 i に対応する変換後の合法手の添字 perm[i]"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument、対応がとれなければ std::runtime_error"
  ]
}
*/
std::vector<std::size_t> legal_move_permutation(const Position& position, BoardSymmetry symmetry) {
    require_valid(symmetry);
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    const Position transformed = transform_position(position, symmetry);
    const std::vector<Move> target = shogi::generate_legal_moves(transformed);

    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t j = 0; j < target.size(); ++j)
        index[shogi::move_to_usi(target[j])] = j;

    std::vector<std::size_t> permutation;
    permutation.reserve(legal.size());
    for (const Move& move : legal) {
        const auto found = index.find(shogi::move_to_usi(transform_move_raw(move, symmetry)));
        if (found == index.end())
            throw std::runtime_error("symmetry: transformed legal move is missing in transformed position");
        permutation.push_back(found->second);
    }
    if (permutation.size() != target.size())
        throw std::runtime_error("symmetry: legal move counts differ after transformation");
    return permutation;
}

/*
{
  "責務": {
    "output_consistency_error": "合法手ごとの出力（確率や得点）が変換で整合するかを、平均絶対誤差で測る（symmetry consistency error）"
  },
  "処理": [
    "1: legal_move_permutation で対応を得る",
    "2: 元の出力 i と変換後の出力 perm[i] の差の絶対値を平均する"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること",
    "output": "元の局面の各合法手に対する出力",
    "transformed_output": "変換後の局面の各合法手に対する出力"
  },
  "戻り値": [
    "平均絶対誤差（0 なら完全に整合）。合法手が無ければ 0"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "出力の件数が合法手と違う・非有限値は std::invalid_argument。変換が成立しなければ例外を伝える"
  ]
}
*/
double output_consistency_error(const Position& position, BoardSymmetry symmetry, const std::vector<double>& output,
                                const std::vector<double>& transformed_output) {
    const std::vector<std::size_t> permutation = legal_move_permutation(position, symmetry);
    if (output.size() != permutation.size() || transformed_output.size() != permutation.size())
        throw std::invalid_argument("symmetry: output size must equal the legal move count");
    for (const double value : output) {
        if (!std::isfinite(value))
            throw std::invalid_argument("symmetry: output must be finite");
    }
    for (const double value : transformed_output) {
        if (!std::isfinite(value))
            throw std::invalid_argument("symmetry: transformed output must be finite");
    }
    if (permutation.empty())
        return 0.0;
    double total = 0.0;
    for (std::size_t i = 0; i < permutation.size(); ++i)
        total += std::fabs(output[i] - transformed_output[permutation[i]]);
    return total / static_cast<double>(permutation.size());
}

/*
{
  "責務": {
    "transform_output": "元の局面の合法手ごとの出力を、変換後の局面の合法手の順へ写す（equivariant な出力写しの本体）"
  },
  "処理": [
    "1: legal_move_permutation で対応 perm を得る",
    "2: 出力の件数と有限性を検査する",
    "3: 元の出力 output[i] を変換後の出力の perm[i] 番目へ置く"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること",
    "output": "元の局面の各合法手に対する出力（合法手の順）"
  },
  "戻り値": [
    "変換後の局面の合法手の順に並べ替えた出力。合法手が無ければ空"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "出力の件数が合法手と違う・非有限値は std::invalid_argument。変換が成立しなければ例外を伝える"
  ]
}
*/
std::vector<double> transform_output(const Position& position, BoardSymmetry symmetry,
                                     const std::vector<double>& output) {
    const std::vector<std::size_t> permutation = legal_move_permutation(position, symmetry);
    if (output.size() != permutation.size())
        throw std::invalid_argument("symmetry: output size must equal the legal move count");
    for (const double value : output) {
        if (!std::isfinite(value))
            throw std::invalid_argument("symmetry: output must be finite");
    }
    std::vector<double> transformed(permutation.size(), 0.0);
    for (std::size_t i = 0; i < permutation.size(); ++i)
        transformed[permutation[i]] = output[i];
    return transformed;
}

/*
{
  "責務": {
    "transform_sample": "局面と指し手の組を変換し、データ拡張（data augmentation）用の1件を作る"
  },
  "処理": [
    "1: 変換を検査する",
    "2: 元の指し手が元の局面の合法手であることを確かめる",
    "3: 局面と指し手を変換する"
  ],
  "引数": {
    "position": "元の局面",
    "move": "元の局面の合法手",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の局面と指し手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換・非合法手は std::invalid_argument"
  ]
}
*/
SymmetrySample transform_sample(const Position& position, const Move& move, BoardSymmetry symmetry) {
    require_valid(symmetry);
    const std::string text = shogi::move_to_usi(move);
    bool legal = false;
    for (const Move& candidate : shogi::generate_legal_moves(position)) {
        if (shogi::move_to_usi(candidate) == text) {
            legal = true;
            break;
        }
    }
    if (!legal)
        throw std::invalid_argument("symmetry: sample move is not legal in the position");
    return SymmetrySample{transform_position(position, symmetry), transform_move_raw(move, symmetry)};
}

/*
{
  "責務": {
    "augment_sample_set": "1つの局面と指し手の組から、将棋で成立する全変換による写しを作る（恒等を含む、データ拡張の集合）"
  },
  "処理": [
    "1: valid_shogi_symmetries の順に、各変換で transform_sample を呼ぶ",
    "2: 得られた写しを順に並べて返す"
  ],
  "引数": {
    "position": "元の局面",
    "move": "元の局面の合法手"
  },
  "戻り値": [
    "成立する変換の数だけの写し（符号順、先頭は恒等）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "非合法手は std::invalid_argument"
  ]
}
*/
std::vector<SymmetrySample> augment_sample_set(const Position& position, const Move& move) {
    std::vector<SymmetrySample> samples;
    for (const BoardSymmetry symmetry : valid_shogi_symmetries())
        samples.push_back(transform_sample(position, move, symmetry));
    return samples;
}

} /* namespace kadoka::symmetry */
