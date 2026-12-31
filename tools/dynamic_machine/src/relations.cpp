#include "kadoka/dynamic_machine/relations.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

namespace kadoka::dynamic_machine {
namespace {

using shogi::Piece;
using shogi::PieceType;

/*
{
  "責務": { "Direction": "駒の利きの方向を表す" },
  "フィールド": { "df": "筋の増分", "dr": "段の増分（前が正）", "slide": "走り駒なら true" }
}
*/
struct Direction {
    int df;
    int dr;
    bool slide;
};

/*
{
  "責務": { "directions": "駒種の利きの方向を返す" },
  "引数": { "type": "駒種" },
  "戻り値": { "list": "方向の列（前は dr が正）" }
}
*/
std::vector<Direction> directions(PieceType type) {
    const std::vector<Direction> gold{{-1, 1, false}, {0, 1, false}, {1, 1, false},
                                      {-1, 0, false}, {1, 0, false}, {0, -1, false}};
    switch (type) {
    case PieceType::Pawn:
        return {{0, 1, false}};
    case PieceType::Lance:
        return {{0, 1, true}};
    case PieceType::Knight:
        return {{-1, 2, false}, {1, 2, false}};
    case PieceType::Silver:
        return {{-1, 1, false}, {0, 1, false}, {1, 1, false}, {-1, -1, false}, {1, -1, false}};
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return gold;
    case PieceType::Bishop:
        return {{-1, -1, true}, {-1, 1, true}, {1, -1, true}, {1, 1, true}};
    case PieceType::Rook:
        return {{0, -1, true}, {0, 1, true}, {-1, 0, true}, {1, 0, true}};
    case PieceType::King:
        return {{-1, -1, false}, {-1, 0, false}, {-1, 1, false}, {0, -1, false},
                {0, 1, false},   {1, -1, false}, {1, 0, false},  {1, 1, false}};
    case PieceType::Horse:
        return {{-1, -1, true}, {-1, 1, true}, {1, -1, true},  {1, 1, true},
                {0, -1, false}, {0, 1, false}, {-1, 0, false}, {1, 0, false}};
    case PieceType::Dragon:
        return {{0, -1, true},   {0, 1, true},   {-1, 0, true},  {1, 0, true},
                {-1, -1, false}, {-1, 1, false}, {1, -1, false}, {1, 1, false}};
    case PieceType::None:
        return {};
    }
    return {};
}

/*
{
  "責務": { "make_square": "筋と段が盤内かを確かめて升を作る" },
  "引数": { "file": "筋", "rank": "段", "square": "結果の書き込み先" },
  "戻り値": { "inside": "盤内なら true" }
}
*/
bool make_square(int file, int rank, shogi::Square& square) noexcept {
    if (file < 1 || file > 9 || rank < 1 || rank > 9)
        return false;
    square = {static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
    return true;
}

/*
{
  "責務": { "element": "種類・色・3値を1つの要素に詰める（値は0..127と0..255の範囲）" },
  "引数": { "kind": "種類", "color": "色", "a": "1つ目の値", "b": "2つ目の値", "c": "3つ目の値" },
  "戻り値": { "element": "要素" }
}
*/
RelationElement element(RelationKind kind, shogi::Color color, std::size_t a, std::size_t b = 0,
                        std::size_t c = 0) noexcept {
    return (static_cast<RelationElement>(kind) << 24U) | (static_cast<RelationElement>(color) << 22U) |
           (static_cast<RelationElement>(a) << 14U) | (static_cast<RelationElement>(b) << 7U) |
           static_cast<RelationElement>(c);
}

/*
{
  "責務": { "rank_value": "pin と skewer の比較に使う価値を返す（玉は最大）" },
  "引数": { "type": "駒種" },
  "戻り値": { "value": "価値" }
}
*/
int rank_value(PieceType type) noexcept {
    return type == PieceType::King ? 100 : piece_value(type);
}

/*
{
  "責務": { "add_line_relations": "走り駒の先の2駒を調べ、pin・skewer・開きの辺を足す" },
  "処理": ["走りの方向ごとに最初の2駒を探す", "2枚目が敵駒のときに1枚目の色と価値で分類する"],
  "引数": {
    "position": "局面",
    "from": "走り駒の升",
    "contact": "追加先"
  },
  "戻り値": []
}
*/
void add_line_relations(const shogi::Position& position, shogi::Square from, std::vector<RelationElement>& contact) {
    const Piece piece = position.at(from);
    const int forward = piece.color == shogi::Color::Black ? -1 : 1;
    for (const auto& direction : directions(piece.type)) {
        if (!direction.slide)
            continue;
        std::vector<shogi::Square> hits;
        int file = from.file;
        int rank = from.rank;
        shogi::Square square;
        while (hits.size() < 2) {
            file += direction.df;
            rank += direction.dr * forward;
            if (!make_square(file, rank, square))
                break;
            if (!position.at(square).empty())
                hits.push_back(square);
        }
        if (hits.size() < 2)
            continue;
        const Piece first = position.at(hits[0]);
        const Piece second = position.at(hits[1]);
        if (second.color == piece.color)
            continue;
        if (first.color == piece.color)
            contact.push_back(element(RelationKind::Discovered, piece.color, square_index(from), square_index(hits[0]),
                                      square_index(hits[1])));
        else if (rank_value(second.type) != rank_value(first.type))
            contact.push_back(
                element(rank_value(second.type) > rank_value(first.type) ? RelationKind::Pin : RelationKind::Skewer,
                        piece.color, square_index(from), square_index(hits[0]), square_index(hits[1])));
    }
}

/*
{
  "責務": { "add_structure": "1色の歩形・囲い・前方の歩・開いた筋と斜め・ブロックを足す" },
  "処理": ["盤上の歩と玉の周囲を走査する", "9筋と長い斜めの筋で自分の歩の有無を調べる"],
  "引数": {
    "position": "局面",
    "color": "対象の色",
    "structure": "追加先"
  },
  "戻り値": []
}
*/
void add_structure(const shogi::Position& position, shogi::Color color, std::vector<RelationElement>& structure) {
    const int forward = color == shogi::Color::Black ? -1 : 1;
    std::array<bool, 10> file_has_pawn{};
    std::array<bool, 17> rising_has_pawn{};
    std::array<bool, 17> falling_has_pawn{};
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            shogi::Square square;
            make_square(file, rank, square);
            const Piece piece = position.at(square);
            if (piece.empty() || piece.color != color)
                continue;
            if (piece.type == PieceType::Pawn) {
                file_has_pawn[static_cast<std::size_t>(file)] = true;
                rising_has_pawn[static_cast<std::size_t>(file + rank - 2)] = true;
                falling_has_pawn[static_cast<std::size_t>(file - rank + 8)] = true;
                structure.push_back(element(RelationKind::Pawn, color, square_index(square)));
                shogi::Square front;
                if (make_square(file, rank + forward, front) && !position.at(front).empty() &&
                    position.at(front).color != color)
                    structure.push_back(element(RelationKind::Blockade, color, square_index(square)));
            }
            if (piece.type != PieceType::King)
                continue;
            for (int df = -1; df <= 1; ++df) {
                for (int step = -1; step <= 3; ++step) {
                    shogi::Square near;
                    if (!make_square(file + df, rank + step * forward, near))
                        continue;
                    const Piece other = position.at(near);
                    if (other.empty() || other.color != color || other.type == PieceType::King)
                        continue;
                    // 玉からの相対位置で持ち、玉の移動も囲いの変化にする。
                    if (step <= 1)
                        structure.push_back(element(RelationKind::Castle, color, static_cast<std::size_t>(df + 1),
                                                    static_cast<std::size_t>(step + 1),
                                                    static_cast<std::size_t>(other.type)));
                    if (step >= 1 && other.type == PieceType::Pawn)
                        structure.push_back(element(RelationKind::Shelter, color, square_index(near)));
                }
            }
        }
    }
    for (std::size_t file = 1; file <= 9; ++file) {
        if (!file_has_pawn[file])
            structure.push_back(element(RelationKind::OpenFile, color, file));
    }
    // 斜めの筋の番号 0..16 のうち、長さ5以上は 4..12。
    for (std::size_t line = 4; line <= 12; ++line) {
        if (!rising_has_pawn[line])
            structure.push_back(element(RelationKind::OpenDiagonal, color, line, 0));
        if (!falling_has_pawn[line])
            structure.push_back(element(RelationKind::OpenDiagonal, color, line, 1));
    }
}

/*
{
  "責務": { "move_code": "指し手を脅威の要素に使う2つの値にする" },
  "引数": { "move": "指し手" },
  "戻り値": { "code": "移動元（打つ手は 81+駒種）と、行先と成り" }
}
*/
std::pair<std::size_t, std::size_t> move_code(const shogi::Move& move) noexcept {
    const std::size_t from = move.from ? square_index(*move.from) : 81 + static_cast<std::size_t>(move.drop_piece);
    return {from, square_index(move.to)};
}

} // namespace

std::vector<shogi::Square> reachable_squares(const shogi::Position& position, shogi::Square from) {
    std::vector<shogi::Square> squares;
    const Piece piece = position.at(from);
    if (piece.empty())
        return squares;
    const int forward = piece.color == shogi::Color::Black ? -1 : 1;
    for (const auto& direction : directions(piece.type)) {
        int file = from.file;
        int rank = from.rank;
        shogi::Square square;
        do {
            file += direction.df;
            rank += direction.dr * forward;
            if (!make_square(file, rank, square))
                break;
            squares.push_back(square);
        } while (direction.slide && position.at(square).empty());
    }
    return squares;
}

void add_relations(const shogi::Position& side_position, shogi::Color color, BoardRelations& relations) {
    const shogi::Color enemy = shogi::opposite(color);
    const std::size_t owner = static_cast<std::size_t>(color);

    // 升ごとの、color の利きの数と、利かせる駒の最小の価値。enemy 側は受けの判定に使う。
    std::array<int, 81> attackers{};
    std::array<int, 81> defenders{};
    std::array<int, 81> cheapest{};
    cheapest.fill(1000);
    shogi::Square enemy_king{};
    shogi::Square own_king{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square from{file, rank};
            const Piece piece = side_position.at(from);
            if (piece.empty())
                continue;
            if (piece.type == PieceType::King)
                (piece.color == color ? own_king : enemy_king) = from;
            for (const auto& to : reachable_squares(side_position, from)) {
                const std::size_t index = square_index(to);
                if (piece.color == color) {
                    attackers[index] += 1;
                    cheapest[index] = std::min(cheapest[index], rank_value(piece.type));
                } else {
                    defenders[index] += 1;
                }
            }
        }
    }

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square from{file, rank};
            const Piece piece = side_position.at(from);
            if (piece.empty())
                continue;
            const std::size_t index = square_index(from);
            if (piece.color == enemy) {
                // color から狙える敵駒の関係（交換・駒取りの脅威・戦術目標）。
                if (attackers[index] == 0)
                    continue;
                if (defenders[index] > 0)
                    relations.contact.push_back(element(RelationKind::Exchange, color, index));
                if (piece.type == PieceType::King)
                    continue;
                relations.threat.push_back(element(RelationKind::CaptureThreat, color, index));
                if (defenders[index] == 0 || cheapest[index] < rank_value(piece.type))
                    relations.threat.push_back(element(RelationKind::Target, color, index));
                continue;
            }
            for (const auto& to : reachable_squares(side_position, from)) {
                const Piece target = side_position.at(to);
                if (!target.empty())
                    relations.contact.push_back(
                        element(target.color == color ? RelationKind::Defend : RelationKind::Attack, color, index,
                                square_index(to)));
                if (enemy_king.valid() && std::abs(static_cast<int>(to.file) - enemy_king.file) <= 1 &&
                    std::abs(static_cast<int>(to.rank) - enemy_king.rank) <= 1)
                    relations.contact.push_back(element(RelationKind::KingContact, color, index, square_index(to)));
            }
            add_line_relations(side_position, from, relations.contact);
        }
    }

    add_structure(side_position, color, relations.structure);

    // 玉の守り駒数と逃げ場の数。
    if (own_king.valid()) {
        for (const auto& near : reachable_squares(side_position, own_king)) {
            const Piece piece = side_position.at(near);
            if (!piece.empty() && piece.color == color)
                relations.king_defenders[owner] += 1;
            else if (!shogi::is_square_attacked(side_position, near, enemy))
                relations.king_escapes[owner] += 1;
        }
    }

    // 成れる手は擬似合法手から拾う。
    const auto pseudo = shogi::generate_pseudo_legal_moves(side_position);
    for (const auto& move : pseudo) {
        if (!move.promote)
            continue;
        const auto [from, to] = move_code(move);
        relations.threat.push_back(element(RelationKind::PromotionThreat, color, from, to));
    }

    // 王手と詰みは合法手で数える。相手玉が既に王手の局面は、手番として成立しないため数えない。
    if (shogi::is_in_check(side_position, enemy))
        return;
    for (const auto& move : shogi::generate_legal_moves(side_position)) {
        const shogi::Position next = side_position.after_move(move);
        if (!shogi::is_in_check(next, enemy))
            continue;
        const auto [from, to] = move_code(move);
        const std::size_t promoted = move.promote ? 1 : 0;
        relations.threat.push_back(element(RelationKind::Check, color, from, to, promoted));
        if (shogi::generate_legal_moves(next).empty())
            relations.threat.push_back(element(RelationKind::Mate, color, from, to, promoted));
    }
}

void normalize_relations(BoardRelations& relations) {
    for (auto* list : {&relations.contact, &relations.structure, &relations.threat}) {
        std::sort(list->begin(), list->end());
        list->erase(std::unique(list->begin(), list->end()), list->end());
    }
}

double relation_distance(const std::vector<RelationElement>& before, const std::vector<RelationElement>& after) {
    std::vector<RelationElement> difference;
    std::set_symmetric_difference(before.begin(), before.end(), after.begin(), after.end(),
                                  std::back_inserter(difference));
    return static_cast<double>(difference.size());
}

} // namespace kadoka::dynamic_machine
