#include "kadoka/prince_check_avoidance/check_routes.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cstdlib>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace kadoka::prince_check {

/* { "責務": { "square_index": "マスを 0 から 80 の index へ変換する" }, "処理": [ "index = (段-1)*9 + (筋-1) を返す" ], "引数": { "square": "変換するマス（有効な座標であること）" }, "戻り値": { "index": "0 から 80 の添字" }, "副作用": {}, "エラー": { "invalid_argument": "マスが盤外の場合" } } */
std::size_t square_index(const shogi::Square square) {
    if (!square.valid())
        throw std::invalid_argument("prince_check: square is outside the board");
    return static_cast<std::size_t>(square.rank - 1) * 9 + static_cast<std::size_t>(square.file - 1);
}

/* { "責務": { "square_to_usi": "マスを USI の表記（例 5i）へ変換する" }, "処理": [ "筋は数字、段は a から i の文字にする" ], "引数": { "square": "変換するマス" }, "戻り値": { "text": "USI の表記" }, "副作用": {}, "エラー": { "invalid_argument": "マスが盤外の場合" } } */
std::string square_to_usi(const shogi::Square square) {
    if (!square.valid())
        throw std::invalid_argument("prince_check: square is outside the board");
    std::string text;
    text += static_cast<char>('0' + square.file);
    text += static_cast<char>('a' + square.rank - 1);
    return text;
}

/* { "責務": { "with_side_to_move": "局面の盤面と持駒を変えずに手番だけを指定の色にした局面を作る（ヌルムーブの近似に使う）" }, "処理": [ "SFEN を空白で4欄に分ける", "手番の欄（2番目）を指定の色へ差し替える", "再構成した SFEN から局面を作る" ], "引数": { "position": "元の局面", "color": "新しい手番の色" }, "戻り値": { "position": "手番を変えた局面" }, "副作用": {}, "エラー": { "invalid_argument": "SFEN の再構成に失敗した場合" } } */
shogi::Position with_side_to_move(const shogi::Position& position, const shogi::Color color) {
    std::istringstream input(position.to_sfen());
    std::string board;
    std::string side;
    std::string hands;
    std::string ply;
    if (!(input >> board >> side >> hands >> ply))
        throw std::invalid_argument("prince_check: SFEN must have four fields");
    const std::string side_text = color == shogi::Color::Black ? "b" : "w";
    return shogi::Position::from_sfen(board + " " + side_text + " " + hands + " " + ply);
}

namespace {

/* { "責務": { "classify_kind": "王手の手の形から王手イベントの分類を決める" }, "処理": [ "打ちなら Drop", "成りなら Promotion", "それ以外は Direct" ], "引数": { "move": "王手になった合法手" }, "戻り値": { "kind": "王手イベントの分類" }, "副作用": {}, "エラー": {} } */
CheckKind classify_kind(const shogi::Move& move) {
    if (move.is_drop())
        return CheckKind::Drop;
    if (move.promote)
        return CheckKind::Promotion;
    return CheckKind::Direct;
}

} // namespace

namespace {

/* { "責務": { "find_king_square": "指定の色の玉の位置を盤面から探す" }, "処理": [ "9筋・9段を走査し、その色の玉の位置を返す" ], "引数": { "position": "探す局面", "color": "玉の色" }, "戻り値": { "square": "玉の位置（玉が無い場合は空）" }, "副作用": {}, "エラー": {} } */
std::optional<shogi::Square> find_king_square(const shogi::Position& position, const shogi::Color color) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            if (piece.type == shogi::PieceType::King && piece.color == color)
                return square;
        }
    }
    return std::nullopt;
}

/* { "責務": { "is_adjacent_to_king": "マスが玉の周囲8マスの中かどうかを判定する（ContactCheck の判定）" }, "処理": [ "筋と段の差がともに1以下で、かつ同じマスでないかを調べる" ], "引数": { "square": "判定するマス", "king": "玉の位置" }, "戻り値": { "adjacent": "周囲8マスの中なら true" }, "副作用": {}, "エラー": {} } */
bool is_adjacent_to_king(const shogi::Square square, const shogi::Square king) {
    const int file_gap = std::abs(static_cast<int>(square.file) - static_cast<int>(king.file));
    const int rank_gap = std::abs(static_cast<int>(square.rank) - static_cast<int>(king.rank));
    return file_gap <= 1 && rank_gap <= 1 && !(file_gap == 0 && rank_gap == 0);
}

} // namespace

/* { "責務": { "scan_checks": "手番側の合法手を走査し、相手（非手番側）に王手を掛ける手を列挙する（canonical な王手判定のみを使う）" }, "処理": [ "手番側の合法手を generate_legal_moves で得る", "各手を after_move で進め、is_in_check で非手番側への王手かを判定する", "王手の手を CheckRoute にし、分類と USI を付ける", "王手の後に相手の合法手が無ければ mate を、着地点が相手玉の周囲8マスなら contact を立てる" ], "引数": { "position": "手番側が指す局面" }, "戻り値": { "scan": "王手経路と合法手数" }, "副作用": {}, "エラー": { "invalid_argument": "合法手の適用に失敗した場合（通常は起きない）" } } */
CheckScan scan_checks(const shogi::Position& position) {
    CheckScan scan;
    const shogi::Color defender = shogi::opposite(position.side_to_move());
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    const std::optional<shogi::Square> king = find_king_square(position, defender);
    scan.legal_count = moves.size();
    for (const shogi::Move& move : moves) {
        const shogi::Position next = position.after_move(move);
        if (!shogi::is_in_check(next, defender))
            continue;
        CheckRoute route;
        route.move = move;
        route.usi = shogi::move_to_usi(move);
        route.kind = classify_kind(move);
        route.to = move.to;
        // 詰み判定は王手の手だけで行う（王手の数は少なく、合法手の列挙は1回で済む）
        route.mate = shogi::generate_legal_moves(next).empty();
        route.contact = king.has_value() && is_adjacent_to_king(move.to, *king);
        scan.routes.push_back(route);
    }
    return scan;
}

/* { "責務": { "build_checkability_map": "王手経路の着地点ごとの数を CheckabilityMap にまとめる" }, "処理": [ "各経路の着地点の index の数を1増やす" ], "引数": { "routes": "王手経路の一覧" }, "戻り値": { "map": "着地点ごとの王手手の数" }, "副作用": {}, "エラー": {} } */
CheckabilityMap build_checkability_map(const std::span<const CheckRoute> routes) {
    CheckabilityMap map;
    for (const CheckRoute& route : routes) {
        std::uint16_t& count = map.counts[square_index(route.to)];
        if (count < std::numeric_limits<std::uint16_t>::max())
            ++count;
    }
    return map;
}

/* { "責務": { "list_evasions": "手番側が王手されているとき、王手を解消する合法手を列挙する（王手されていなければ空）" }, "処理": [ "is_in_check で手番側が王手されているかを判定し、されていなければ空を返す", "generate_legal_moves の合法手（自玉を王手に晒さない手）をすべて解消手とする", "移動元が玉の位置と一致するかで king_move を決める" ], "引数": { "position": "手番側が王手されているかもしれない局面" }, "戻り値": { "evasions": "王手を解消する合法手の一覧" }, "副作用": {}, "エラー": {} } */
std::vector<EvasionMove> list_evasions(const shogi::Position& position) {
    std::vector<EvasionMove> evasions;
    const shogi::Color side = position.side_to_move();
    // 手番側が王手されていなければ、解消すべき王手がないので空を返す
    if (!shogi::is_in_check(position, side))
        return evasions;
    const std::optional<shogi::Square> king = find_king_square(position, side);
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        EvasionMove evasion;
        evasion.move = move;
        evasion.usi = shogi::move_to_usi(move);
        evasion.king_move = king.has_value() && move.from.has_value() && *move.from == *king;
        evasions.push_back(evasion);
    }
    return evasions;
}

} // namespace kadoka::prince_check
