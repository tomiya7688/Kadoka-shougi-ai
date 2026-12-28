#include "kadoka/mei/core_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::mei {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/*
{
  "責務": { "CorridorNode": "侵入路の幅優先探索で、駒が到達した1マスとその時点の局面を表す" },
  "フィールド": {
    "square": "到達したマス",
    "position": "その駒がそこへ至った後の局面（手番は駒の側）"
  }
}
*/
struct CorridorNode {
    Square square{};
    Position position{};
};

/*
{
  "責務": { "CorridorReach": "侵入路の探索で到達した1マスの性質を表す" },
  "フィールド": {
    "square": "到達したマス",
    "forced": "そこへの手が成りしか無い（強制成り）かどうか"
  }
}
*/
struct CorridorReach {
    Square square{};
    bool forced = false;
};

/*
{
  "責務": {
    "key_of": "マスを比較用の整数キー（筋×10+段）にする"
  },
  "引数": {
    "square": "変換するマス"
  },
  "戻り値": [
    "キー"
  ],
  "処理": [
    "1: 筋と段を10進の2桁にまとめる"
  ]
}
*/
int key_of(Square square) {
    return static_cast<int>(square.file) * 10 + static_cast<int>(square.rank);
}

/*
{
  "責務": {
    "square_of": "比較用のキーからマスを復元する"
  },
  "引数": {
    "key": "key_of が返した値"
  },
  "戻り値": [
    "復元したマス"
  ],
  "処理": [
    "1: 十の位を筋、一の位を段として取り出す"
  ]
}
*/
Square square_of(int key) {
    return Square{static_cast<std::uint8_t>(key / 10), static_cast<std::uint8_t>(key % 10)};
}

/*
{
  "責務": {
    "in_enemy_zone": "段が、手番側から見て敵陣（成れる段）かを判定する"
  },
  "引数": {
    "mover": "手番側の色",
    "rank": "判定する段（1〜9）"
  },
  "戻り値": [
    "敵陣ならtrue"
  ],
  "処理": [
    "1: 先手は1〜3段、後手は7〜9段を敵陣とする"
  ]
}
*/
bool in_enemy_zone(Color mover, int rank) {
    return mover == Color::Black ? rank <= 3 : rank >= 7;
}

/*
{
  "責務": {
    "is_adjacent": "2つのマスが玉の周囲（縦横斜めの1マス）にあるかを判定する"
  },
  "引数": {
    "a": "1つ目のマス",
    "b": "2つ目のマス"
  },
  "戻り値": [
    "隣接していればtrue"
  ],
  "処理": [
    "1: 筋と段の差が両方とも1以下かを見る"
  ]
}
*/
bool is_adjacent(Square a, Square b) {
    return std::abs(static_cast<int>(a.file) - static_cast<int>(b.file)) <= 1 &&
           std::abs(static_cast<int>(a.rank) - static_cast<int>(b.rank)) <= 1;
}

/*
{
  "責務": {
    "promoted_kind_of": "駒の種類から、成った時の成駒の種類を返す"
  },
  "引数": {
    "type": "駒の種類"
  },
  "戻り値": [
    "成駒の種類。成れない駒は empty"
  ],
  "処理": [
    "1: 歩・香・桂・銀・角・飛の成駒を対応付ける"
  ]
}
*/
std::optional<PromotedKind> promoted_kind_of(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return PromotedKind::Tokin;
    case PieceType::Lance:
        return PromotedKind::PromotedLance;
    case PieceType::Knight:
        return PromotedKind::PromotedKnight;
    case PieceType::Silver:
        return PromotedKind::PromotedSilver;
    case PieceType::Bishop:
        return PromotedKind::Horse;
    case PieceType::Rook:
        return PromotedKind::Dragon;
    default:
        return std::nullopt;
    }
}

/*
{
  "責務": {
    "with_side_to_move": "同じ盤面で手番だけを指定の色にした局面を作る"
  },
  "引数": {
    "position": "元の局面",
    "color": "新しい手番の色"
  },
  "戻り値": [
    "手番を変えた局面"
  ],
  "処理": [
    "1: SFEN の手番の文字を書き換える",
    "2: 書き換えた SFEN から局面を作る"
  ],
  "エラー": [
    "SFEN が不正なら Core の例外をそのまま送出"
  ]
}
*/
Position with_side_to_move(const Position& position, Color color) {
    std::string sfen = position.to_sfen();
    // SFEN は「盤面 手番 持ち駒 手数」の形式で、手番は最初の空白の次の1文字
    const auto space = sfen.find(' ');
    sfen[space + 1] = color == Color::Black ? 'b' : 'w';
    return Position::from_sfen(sfen);
}

/*
{
  "責務": {
    "destinations_from": "指定した駒の盤上の移動先を、重複なしのキー集合で返す"
  },
  "引数": {
    "position": "手番側が指す局面",
    "from": "移動元のマス"
  },
  "戻り値": [
    "移動先のキー集合（擬似合法手から）"
  ],
  "処理": [
    "1: 擬似合法手から移動元が一致する盤上の手を集める"
  ]
}
*/
std::set<int> destinations_from(const Position& position, Square from) {
    std::set<int> out;
    for (const Move& move : shogi::generate_pseudo_legal_moves(position)) {
        if (move.is_drop() || !(*move.from == from)) {
            continue;
        }
        out.insert(key_of(move.to));
    }
    return out;
}

/*
{
  "責務": {
    "difference_count": "集合 a にあって b に無い要素数を数える"
  },
  "引数": {
    "a": "数える集合",
    "b": "除く集合"
  },
  "戻り値": [
    "要素数"
  ]
}
*/
std::size_t difference_count(const std::set<int>& a, const std::set<int>& b) {
    std::size_t count = 0;
    for (int key : a) {
        if (!b.contains(key)) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": {
    "king_square": "指定した色の玉のマスを探す"
  },
  "引数": {
    "position": "局面",
    "color": "玉の色"
  },
  "戻り値": [
    "玉のマス。無ければ empty"
  ]
}
*/
std::optional<Square> king_square(const Position& position, Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color) {
                return square;
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "count_near_king": "集合のうち玉の周囲にあるマスの数を数える"
  },
  "引数": {
    "keys": "マスのキー集合",
    "king": "玉のマス（無ければ0）"
  },
  "戻り値": [
    "数"
  ]
}
*/
int count_near_king(const std::set<int>& keys, const std::optional<Square>& king) {
    if (!king) {
        return 0;
    }
    int count = 0;
    for (int key : keys) {
        if (is_adjacent(square_of(key), *king)) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": { "with_cell": "指定したマスの内容を SFEN の駒表記で置き換えた局面を作る" },
  "処理": ["1: 対象の段を9マスへ展開する", "2: マスを置き換えて SFEN を読み直す"],
  "引数": { "position": "元の局面", "square": "置き換えるマス", "cell": "駒の表記（空文字は空き）" },
  "戻り値": { "position": "置き換えた局面" }
}
*/
Position with_cell(const Position& position, Square square, const std::string& cell_text) {
    const std::string sfen = position.to_sfen();
    const auto space = sfen.find(' ');
    const std::string rest = sfen.substr(space);
    std::vector<std::string> rows;
    std::string current;
    for (char ch : sfen.substr(0, space)) {
        if (ch == '/') {
            rows.push_back(current);
            current.clear();
        } else {
            current += ch;
        }
    }
    rows.push_back(current);

    // 1行を9マスへ展開する。成駒は "+" を含む2文字で1マスとする。先頭が9筋
    std::vector<std::string> cells;
    const std::string& row = rows.at(square.rank - 1);
    for (std::size_t i = 0; i < row.size();) {
        const char ch = row[i];
        if (ch >= '1' && ch <= '9') {
            for (int k = 0; k < ch - '0'; ++k) {
                cells.emplace_back();
            }
            ++i;
        } else if (ch == '+' && i + 1 < row.size()) {
            cells.push_back(std::string{ch, row[i + 1]});
            i += 2;
        } else {
            cells.emplace_back(1, ch);
            ++i;
        }
    }
    cells.at(9 - square.file) = cell_text;

    // 空きを数字にして詰め直す
    std::string packed;
    int empty = 0;
    for (const std::string& cell : cells) {
        if (cell.empty()) {
            ++empty;
            continue;
        }
        if (empty > 0) {
            packed += std::to_string(empty);
            empty = 0;
        }
        packed += cell;
    }
    if (empty > 0) {
        packed += std::to_string(empty);
    }
    rows.at(square.rank - 1) = packed;

    std::string board;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        if (index > 0) {
            board += '/';
        }
        board += rows[index];
    }
    return Position::from_sfen(board + rest);
}

/*
{
  "責務": { "without_piece": "指定したマスの駒を除いた局面を作る" },
  "処理": ["1: with_cell で空きにする"],
  "引数": { "position": "元の局面", "square": "駒を除くマス" },
  "戻り値": { "position": "駒を除いた局面" }
}
*/
Position without_piece(const Position& position, Square square) {
    return with_cell(position, square, "");
}

/*
{
  "責務": {
    "attacked_by": "マスが指定した色の利きに入っているかを判定する"
  },
  "引数": {
    "position": "局面",
    "square": "判定するマス",
    "by": "利きを持つ色"
  },
  "戻り値": [
    "利きがあればtrue"
  ]
}
*/
bool attacked_by(const Position& position, Square square, Color by) {
    return shogi::is_square_attacked(position, square, by);
}

/*
{
  "責務": {
    "enemy_zone_squares_attacked_by": "手番側の利きが入る敵陣のマス数を数える"
  },
  "引数": {
    "position": "局面",
    "mover": "手番側の色"
  },
  "戻り値": [
    "敵陣で利きが入るマスの数"
  ]
}
*/
int enemy_zone_squares_attacked_by(const Position& position, Color mover) {
    int count = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            if (in_enemy_zone(mover, rank) && attacked_by(position, Square{file, rank}, mover)) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": {
    "corridor_reach": "指定した駒だけが動く手順を手数 horizon まで幅優先で広げ、到達したマスと強制成りの性質を返す"
  },
  "処理": [
    "1: 起点を訪問済みにし、手番側の駒の擬似合法手を世代ごとに広げる",
    "2: 同じ移動先では成らない手を優先し、成りしか無い移動先を強制成りとする",
    "3: 玉の捕獲は探索から外し、新しく届いたマスを到達順に記録する"
  ],
  "引数": {
    "position": "局面（起点の駒の手番側が指す）",
    "from": "起点のマス（手番側の駒があること。呼び出し側で確かめる）",
    "horizon": "手数の上限（1以上。呼び出し側で確かめる）"
  },
  "戻り値": [
    "到達したマスの一覧（起点を除く。到達順）"
  ],
  "補足": [
    "同じマスには最初に届いた経路だけを使う"
  ]
}
*/
std::vector<CorridorReach> corridor_reach(const Position& position, Square from, int horizon) {
    const Color mover = position.side_to_move();

    /* 幅優先探索。同じマスには最初に届いた経路だけを使う */
    std::set<int> visited{key_of(from)};
    std::vector<CorridorReach> reached;
    std::vector<CorridorNode> frontier{CorridorNode{from, position}};
    for (int depth = 0; depth < horizon && !frontier.empty(); ++depth) {
        std::vector<CorridorNode> next_frontier;
        for (const CorridorNode& node : frontier) {
            /* 同じ移動先で成らない手を優先し、成りしか無い移動先を強制成りとする */
            std::map<int, Move> plain;
            std::map<int, Move> promoted;
            for (const Move& move : shogi::generate_pseudo_legal_moves(node.position)) {
                if (move.is_drop() || !(*move.from == node.square)) {
                    continue;
                }
                (move.promote ? promoted : plain).emplace(key_of(move.to), move);
            }
            std::map<int, Move> chosen = promoted;
            for (const auto& [key, move] : plain) {
                chosen[key] = move;
            }
            for (const auto& [key, move] : chosen) {
                if (visited.contains(key)) {
                    continue;
                }
                /* 玉は取れない手として探索から外す（擬似合法手は玉の捕獲を含むため） */
                if (node.position.at(square_of(key)).type == PieceType::King) {
                    continue;
                }
                visited.insert(key);
                const Square target = square_of(key);
                reached.push_back(CorridorReach{target, !plain.contains(key)});
                next_frontier.push_back(CorridorNode{target, with_side_to_move(node.position.after_move(move), mover)});
            }
        }
        frontier = std::move(next_frontier);
    }
    return reached;
}

/*
{
  "責務": { "flipped_cell": "指定したマスの成駒を、相手の色にした SFEN の駒表記を作る" },
  "処理": ["1: 局面の SFEN の文字を、大文字と小文字で反転する"],
  "引数": { "piece": "成駒" },
  "戻り値": { "text": "\"+\" と反転した色の駒文字" },
  "エラー": { "invalid_argument": "成駒でない場合" }
}
*/
std::string flipped_cell(const Piece& piece) {
    char letter = 0;
    switch (piece.type) {
    case PieceType::ProPawn:
        letter = 'P';
        break;
    case PieceType::ProLance:
        letter = 'L';
        break;
    case PieceType::ProKnight:
        letter = 'N';
        break;
    case PieceType::ProSilver:
        letter = 'S';
        break;
    case PieceType::Horse:
        letter = 'B';
        break;
    case PieceType::Dragon:
        letter = 'R';
        break;
    default:
        throw std::invalid_argument("piece is not promoted");
    }
    if (piece.color == Color::Black) {
        letter = static_cast<char>(letter - 'A' + 'a');
    }
    return std::string{'+', letter};
}

/*
{
  "責務": { "is_promoted_type": "駒種が成駒かを判定する" },
  "処理": ["1: 成駒の6種と比べる"],
  "引数": { "type": "駒種" },
  "戻り値": { "promoted": "成駒なら true" }
}
*/
bool is_promoted_type(PieceType type) {
    return type == PieceType::ProPawn || type == PieceType::ProLance || type == PieceType::ProKnight ||
           type == PieceType::ProSilver || type == PieceType::Horse || type == PieceType::Dragon;
}

/*
{
  "責務": { "safe_entries": "指定した移動元の駒の安全な侵入点の合計を数える" },
  "処理": ["1: 移動元ごとに、手番側の駒が残っていれば侵入路を測って足す"],
  "引数": { "position": "成る側を手番にした局面", "origins": "移動元のキー", "horizon": "地平線" },
  "戻り値": { "total": "安全な侵入点の合計" }
}
*/
int safe_entries(const Position& position, const std::set<int>& origins, int horizon) {
    int total = 0;
    for (int key : origins) {
        const Square square = square_of(key);
        const Piece& piece = position.at(square);
        if (!piece.empty() && piece.color == position.side_to_move()) {
            total += promotion_corridor_features(position, square, horizon).safe_entry_points;
        }
    }
    return total;
}

/*
{
  "責務": { "is_trapped": "成駒がどこへ動いても利きを受けるかを判定する" },
  "処理": ["1: 玉を取る手を除く移動先ごとに、移動後に利きを受けないかを確かめる"],
  "引数": { "position": "成駒の側を手番にした局面", "square": "成駒のマス" },
  "戻り値": { "trapped": "安全な逃げ先が無ければ true" }
}
*/
bool is_trapped(const Position& position, Square square) {
    const Color owner = position.side_to_move();
    for (const Move& move : shogi::generate_pseudo_legal_moves(position)) {
        if (move.is_drop() || !(*move.from == square) || position.at(move.to).type == PieceType::King) {
            continue;
        }
        if (!shogi::is_square_attacked(position.after_move(move), move.to, shogi::opposite(owner))) {
            return false;
        }
    }
    return true;
}

} // namespace

/*
{
  "責務": {
    "promotion_candidates": "手番側の合法な成り候補を、移動元と移動先の組ごとに作る"
  },
  "処理": [
    "1: 合法手のうち成る手を順に見る",
    "2: 同じ移動元・移動先の成らない合法手の有無で Optional か Mandatory を決める",
    "3: 成れない駒の手は除く"
  ],
  "戻り値": [
    "成り候補の一覧（合法手の生成順）"
  ],
  "補足": [
    "強制成りは Core の成り規則で成らない手が生成されないことで決まる。合法性は generate_legal_moves で確かめる"
  ]
}
*/
std::vector<PromotionCandidate> promotion_candidates(const Position& position) {
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    std::vector<PromotionCandidate> out;
    for (const Move& move : legal) {
        if (!move.promote || move.is_drop()) {
            continue;
        }
        const auto kind = promoted_kind_of(position.at(*move.from).type);
        if (!kind) {
            continue;
        }
        PromotionCandidate candidate;
        candidate.from = *move.from;
        candidate.to = move.to;
        candidate.kind = *kind;
        candidate.promote_move = move;
        // 同じ移動元と移動先で、成らない合法手があるかを確かめる
        for (const Move& other : legal) {
            if (!other.promote && !other.is_drop() && *other.from == candidate.from && other.to == candidate.to) {
                candidate.nonpromote_move = other;
                break;
            }
        }
        candidate.rule = candidate.nonpromote_move ? PromotionRule::Optional : PromotionRule::Mandatory;
        out.push_back(candidate);
    }
    return out;
}

/*
{
  "責務": {
    "promotion_delta_features": "成る前後の機能差（PromotionDelta）の入力を Core の盤面から作る"
  },
  "処理": [
    "1: 成る前の移動先を集める",
    "2: 成る手を適用し、成駒の移動先を手番側の視点で集める",
    "3: 増減から mobility・lost・control を作る",
    "4: 新たに取れる敵駒と玉への増分を数える",
    "5: 成駒の移動先の利きから survival を決める"
  ],
  "引数": {
    "position": "成る前の局面",
    "candidate": "成り候補"
  },
  "戻り値": [
    "PromotionDelta の入力"
  ],
  "エラー": [
    "移動元が手番側の駒でない場合は invalid_argument"
  ],
  "補足": [
    "tactical_gain は新規に取れる敵駒数の近似。survival_gain は 1・0・-1 の決定的な指標"
  ]
}
*/
PromotionDeltaFeatures promotion_delta_features(const Position& position, const PromotionCandidate& candidate) {
    const Color mover = position.side_to_move();
    const Piece& piece = position.at(candidate.from);
    if (piece.empty() || piece.color != mover) {
        throw std::invalid_argument("promotion candidate origin is not a mover piece");
    }
    const Color enemy = shogi::opposite(mover);
    // 成る前の移動先から、成る手の移動先（to）を除く。成った後は to に駒が居るため比べない
    std::set<int> before = destinations_from(position, candidate.from);
    before.erase(key_of(candidate.to));
    const Position next = position.after_move(candidate.promote_move);
    const std::set<int> after = destinations_from(with_side_to_move(next, mover), candidate.to);

    PromotionDeltaFeatures features;
    features.mobility_gain = static_cast<double>(difference_count(after, before));
    features.lost_native_movement = static_cast<double>(difference_count(before, after));
    features.control_gain = static_cast<double>(after.size()) - static_cast<double>(before.size());

    // 成った後に新しく取れる敵駒の数
    int new_captures = 0;
    for (int key : after) {
        const Piece& target = position.at(square_of(key));
        if (!before.contains(key) && !target.empty() && target.color == enemy) {
            ++new_captures;
        }
    }
    features.tactical_gain = new_captures;

    // 玉の周囲に入るマスの増分
    const auto enemy_king = king_square(position, enemy);
    features.king_pressure_gain =
        static_cast<double>(count_near_king(after, enemy_king) - count_near_king(before, enemy_king));

    // 成駒の移動先が敵の利きに入るかで生存を決める
    const bool attacked = attacked_by(next, candidate.to, enemy);
    const bool defended = attacked_by(next, candidate.to, mover);
    if (!attacked) {
        features.survival_gain = 1.0;
    } else {
        features.survival_gain = defended ? 0.0 : -1.0;
    }
    return features;
}

/*
{
  "責務": {
    "promotion_corridor_features": "指定した駒が手数 horizon 以内に敵陣へ至る侵入路の集計を、Core の合法な手順から作る"
  },
  "処理": [
    "1: 移動元の駒だけが動く手順を幅優先で horizon 手まで広げる",
    "2: 到達したマスごとに支え・守り・塞ぎ・強制成りを数える",
    "3: 敵陣のうち敵の利きに入らないマスを安全な侵入点として数える"
  ],
  "引数": {
    "position": "局面（手番側が指す）",
    "from": "起点のマス",
    "horizon": "手数の上限（1以上）"
  },
  "戻り値": [
    "CorridorFeatures の値"
  ],
  "エラー": [
    "horizon が1未満、起点が盤外、または起点が手番側の駒でない場合は invalid_argument"
  ],
  "補足": [
    "他の駒の遮りは blocked_squares（敵陣にある自駒の数）で表す",
    "強制成りは、そこへの手が成りしか無い場合"
  ]
}
*/
CorridorFeatures promotion_corridor_features(const Position& position, Square from, int horizon) {
    if (horizon < 1) {
        throw std::invalid_argument("corridor horizon must be at least 1");
    }
    if (!from.valid()) {
        throw std::invalid_argument("corridor origin is outside the board");
    }
    const Color mover = position.side_to_move();
    const Piece& piece = position.at(from);
    if (piece.empty() || piece.color != mover) {
        throw std::invalid_argument("corridor origin is not a mover piece");
    }
    const Color enemy = shogi::opposite(mover);

    const std::vector<CorridorReach> reached = corridor_reach(position, from, horizon);

    // 支えは、動く駒自身の利きを除いた局面で数える
    const Position supporters = without_piece(position, from);
    CorridorFeatures features;
    features.reachable_squares = static_cast<int>(reached.size());
    for (const CorridorReach& reach : reached) {
        const Square square = reach.square;
        if (attacked_by(supporters, square, mover)) {
            ++features.defended_squares;
        }
        const Piece& target = position.at(square);
        if (!target.empty() && target.color == enemy && attacked_by(position, square, enemy)) {
            ++features.sacrifice_required_squares;
        }
        if (in_enemy_zone(mover, square.rank)) {
            ++features.zone_squares;
            if (!attacked_by(position, square, enemy)) {
                ++features.safe_entry_points;
            }
            if (reach.forced) {
                ++features.forced_promotion_squares;
            }
        }
    }
    // 敵陣にある自駒は、侵入路を塞ぐ
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& occupant = position.at(Square{file, rank});
            if (in_enemy_zone(mover, rank) && !occupant.empty() && occupant.color == mover) {
                ++features.blocked_squares;
            }
        }
    }
    return features;
}

/*
{
  "責務": {
    "promotion_wave_features": "複数の成り候補駒が敵陣へ同時に進む波（PromotionWave）の入力を、Core の盤面から作る"
  },
  "処理": [
    "1: 移動元の重複を除き、侵入路に安全な侵入点がある駒を候補駒として数える",
    "2: 候補駒ごとに、horizon 手以内に届く敵陣のマスを数える",
    "3: 2駒以上が届く敵陣のマスの数を corridor_overlap にする",
    "4: そのうち敵の利きがあるマスの数を defender_overload にする",
    "5: 重なり数を候補駒数で割った値を chain_synergy にする（候補駒が無ければ 0）"
  ],
  "引数": {
    "position": "成る前の局面（候補の手番側が指す）",
    "candidates": "成り候補の一覧（promotion_candidates の戻り値）",
    "preference": "地平線（potential_horizon）を含む PromotionPreference"
  },
  "戻り値": [
    "PromotionWave の入力（viable_candidates・corridor_overlap・defender_overload・chain_synergy）"
  ],
  "エラー": [
    "候補の移動元が手番側の駒でない場合、または horizon が1未満の場合は invalid_argument（侵入路の検査をそのまま送出）"
  ],
  "補足": [
    "候補駒は移動元で数えるため、同じ駒の成り先が複数あっても1駒と数える",
    "成りの区分（任意・強制）は問わない。成りの波は局面の機会を見るため、identity metrics の母数には使わない",
    "chain_synergy は重なり数を候補駒数で割った比とする。PromotionWave の仕様は #357 で定め、学習による置き換えは後続単位（#357）"
  ]
}
*/
WaveFeatures promotion_wave_features(const Position& position, std::span<const PromotionCandidate> candidates,
                                     const PromotionPreference& preference) {
    const Color mover = position.side_to_move();
    const Color enemy = shogi::opposite(mover);
    const int horizon = preference.potential_horizon;

    /* 候補駒の移動元の集合と、敵陣のマスごとに届く候補駒の数 */
    std::set<int> pieces;
    std::map<int, int> zone_counts;
    WaveFeatures wave;
    for (const PromotionCandidate& candidate : candidates) {
        if (!pieces.insert(key_of(candidate.from)).second) {
            continue;
        }
        const CorridorFeatures corridor = promotion_corridor_features(position, candidate.from, horizon);
        if (corridor.safe_entry_points == 0) {
            continue;
        }
        ++wave.viable_candidates;
        for (const CorridorReach& reach : corridor_reach(position, candidate.from, horizon)) {
            if (in_enemy_zone(mover, reach.square.rank)) {
                ++zone_counts[key_of(reach.square)];
            }
        }
    }

    /* 2駒以上が届く敵陣のマスは重なり、そのうち敵の利きがあるものは守備駒の過負荷とする */
    for (const auto& [key, count] : zone_counts) {
        if (count < 2) {
            continue;
        }
        ++wave.corridor_overlap;
        if (attacked_by(position, square_of(key), enemy)) {
            ++wave.defender_overload;
        }
    }
    wave.chain_synergy =
        wave.viable_candidates > 0 ? static_cast<double>(wave.corridor_overlap) / wave.viable_candidates : 0.0;
    return wave;
}

/*
{
  "責務": {
    "promotion_potential_probability": "侵入路の中に安全な侵入点があるかを 0 か 1 の指標で返す"
  },
  "引数": {
    "corridor": "侵入路の集計（horizon で作ったもの）"
  },
  "戻り値": [
    "安全な侵入点が1つでもあれば1、無ければ0"
  ],
  "処理": [
    "1: safe_entry_points が正かを見る"
  ]
}
*/
double promotion_potential_probability(const CorridorFeatures& corridor) {
    return corridor.safe_entry_points > 0 ? 1.0 : 0.0;
}

/*
{
  "責務": {
    "promotion_pressure_features": "成り候補がもたらす圧力（PromotionPressure）の入力を Core の盤面から作る"
  },
  "処理": [
    "1: 安全な侵入点の割合を信憑性にする",
    "2: 成った後に利きが入る敵陣のマス数を守備コストにする",
    "3: 成った前後の差を領土の増分にする",
    "4: 他の候補数を代替の脅しにする"
  ],
  "引数": {
    "position": "成る前の局面",
    "candidate": "成り候補",
    "corridor": "同じ候補の侵入路",
    "candidate_count": "局面にある成り候補の総数"
  },
  "戻り値": [
    "PressureFeatures の入力"
  ],
  "補足": [
    "敵陣は手番側から見た成れる段とする"
  ]
}
*/
PressureFeatures promotion_pressure_features(const Position& position, const PromotionCandidate& candidate,
                                             const CorridorFeatures& corridor, std::size_t candidate_count) {
    const Color mover = position.side_to_move();
    const Position next = position.after_move(candidate.promote_move);

    PressureFeatures features;
    if (corridor.zone_squares > 0) {
        features.threat_credibility =
            static_cast<double>(corridor.safe_entry_points) / static_cast<double>(corridor.zone_squares);
    }
    const int zone_after = enemy_zone_squares_attacked_by(next, mover);
    const int zone_before = enemy_zone_squares_attacked_by(position, mover);
    features.opponent_defense_cost = static_cast<double>(zone_after);
    features.territory_gain = static_cast<double>(zone_after > zone_before ? zone_after - zone_before : 0);
    features.alternative_threats = candidate_count > 0 ? static_cast<double>(candidate_count - 1) : 0.0;
    return features;
}

/*
{
  "責務": {
    "after_move_for_mover": "指し手を適用し、手番を指し手の側に戻した局面を返す"
  },
  "引数": {
    "position": "指し手の前の局面",
    "move": "適用する手"
  },
  "戻り値": [
    "手番が指し手の側の局面"
  ],
  "処理": [
    "1: Core で手を適用する",
    "2: SFEN の手番を指し手の側へ戻す"
  ],
  "エラー": [
    "Core が不正と判定した手は例外をそのまま送出"
  ]
}
*/
shogi::Position after_move_for_mover(const Position& position, const Move& move) {
    return with_side_to_move(position.after_move(move), position.side_to_move());
}

/*
{
  "責務": {
    "plain_move_utility_terms": "成らない手について、移動後の駒の成り機会（Potential）の項だけを作る"
  },
  "引数": {
    "position": "移動前の局面",
    "move": "成らない手",
    "preference": "重みと地平線"
  },
  "戻り値": [
    "成り機会の項だけを入れた PromotionUtility の各項"
  ],
  "処理": [
    "1: 打ち駒・成れない駒・成る手は項を作らない",
    "2: 移動後の局面で移動先の侵入路を測る",
    "3: 安全な侵入点の指標から Potential を作る"
  ],
  "エラー": [
    "移動元が手番側の駒でない場合は invalid_argument"
  ],
  "補足": [
    "起点は侵入路の到達数に含めない"
  ]
}
*/
PromotionUtilityTerms plain_move_utility_terms(const Position& position, const Move& move,
                                               const PromotionPreference& preference) {
    PromotionUtilityTerms terms;
    if (move.is_drop() || move.promote) {
        return terms;
    }
    const Piece& piece = position.at(*move.from);
    if (piece.empty() || piece.color != position.side_to_move()) {
        throw std::invalid_argument("plain move origin is not a mover piece");
    }
    // 成れない駒（すでに成っている駒を含む）は成り機会を持たない
    if (!promoted_kind_of(piece.type)) {
        return terms;
    }
    const Position after = after_move_for_mover(position, move);
    const CorridorFeatures corridor = promotion_corridor_features(after, move.to, preference.potential_horizon);
    terms.potential = promotion_potential(promotion_potential_probability(corridor), preference);
    return terms;
}

/*
{
  "責務": {
    "promotion_utility_terms": "成り候補の成る手または成らない手について、PromotionUtility の各項を Core の盤面から作る"
  },
  "処理": [
    "1: 成る手なら実現価値・活動・生存・連鎖・過伸び・罠を作る",
    "2: 成らない手なら成り機会の項だけを作る",
    "3: 他の項は0のままにする"
  ],
  "引数": {
    "position": "成る前の局面",
    "candidate": "成り候補",
    "all_candidates": "局面の全成り候補",
    "preference": "重みと地平線",
    "promote": "成る手なら true"
  },
  "戻り値": [
    "PromotionUtility の各項"
  ],
  "エラー": [
    "Core の例外（不正な局面や手）をそのまま送出"
  ],
  "補足": [
    "生存は敵の利きに入らない場合を1、罠は敵の利きに入り味方の利きが無い場合を1とする",
    "連鎖は成駒の移動先に他の候補の移動先が入る数で近似する"
  ]
}
*/
PromotionUtilityTerms promotion_utility_terms(const Position& position, const PromotionCandidate& candidate,
                                              std::span<const PromotionCandidate> all_candidates,
                                              const PromotionPreference& preference, bool promote) {
    const Color mover = position.side_to_move();
    const Color enemy = shogi::opposite(mover);
    PromotionUtilityTerms terms;

    if (!promote) {
        // 強制成りの候補には成らない手が無いので、項は 0 のままにする
        if (!candidate.nonpromote_move) {
            return terms;
        }
        return plain_move_utility_terms(position, *candidate.nonpromote_move, preference);
    }

    const Position next = position.after_move(candidate.promote_move);
    const std::set<int> after = destinations_from(with_side_to_move(next, mover), candidate.to);

    // 成駒の活動は、移動先の機動力・敵陣の利き・玉への圧力・捕獲・味方との連結から作る
    ActivityFeatures activity;
    activity.mobility = static_cast<double>(after.size());
    int zone = 0;
    int enemy_pieces = 0;
    int own_pieces = 0;
    for (int key : after) {
        const Square square = square_of(key);
        if (in_enemy_zone(mover, square.rank)) {
            ++zone;
        }
        const Piece& target = next.at(square);
        if (!target.empty() && target.color == enemy) {
            ++enemy_pieces;
        } else if (!target.empty() && target.color == mover) {
            ++own_pieces;
        }
    }
    activity.enemy_camp_control = static_cast<double>(zone);
    activity.king_pressure = static_cast<double>(count_near_king(after, king_square(position, enemy)));
    activity.capture_potential = static_cast<double>(enemy_pieces);
    activity.support_connectivity = static_cast<double>(own_pieces);

    terms.realized = realized_promotion_value(candidate.kind, preference);
    terms.activity = promoted_activity(activity, preference);

    const bool attacked = attacked_by(next, candidate.to, enemy);
    const bool defended = attacked_by(next, candidate.to, mover);
    terms.survival_probability = attacked ? 0.0 : 1.0;
    terms.trap_risk = (attacked && !defended) ? 1.0 : 0.0;

    // 成駒が次に別の成りを支えた数（他の候補の移動先が成駒の移動先に入る数）
    int chain_count = 0;
    for (const PromotionCandidate& other : all_candidates) {
        const bool same = other.from == candidate.from && other.to == candidate.to;
        if (!same && after.contains(key_of(other.to))) {
            ++chain_count;
        }
    }
    terms.chain = promotion_chain(static_cast<double>(chain_count), preference);
    terms.overextension = promotion_overextension(after.empty() ? 1 : 0, preference);
    return terms;
}

/*
{
  "責務": { "promotion_census": "指定した側の成駒・敵陣侵入・成駒連鎖の数を数える" },
  "処理": [
    "1: 盤面を走査して成駒と敵陣の駒を数える",
    "2: 成駒を相手の色にした局面の擬似合法手から、支える成駒を調べる",
    "3: 支えの向きを無視して塊を広げ、最大の大きさを求める"
  ],
  "引数": { "position": "局面", "color": "数える側" },
  "戻り値": { "census": "PromotionCensus" }
}
*/
PromotionCensus promotion_census(const Position& position, Color color) {
    PromotionCensus census;
    std::set<int> promoted;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.empty() || piece.color != color) {
                continue;
            }
            const bool in_zone = in_enemy_zone(color, rank);
            census.zone_pieces += in_zone ? 1 : 0;
            if (is_promoted_type(piece.type)) {
                promoted.insert(key_of(square));
                census.promoted_zone_pieces += in_zone ? 1 : 0;
            }
        }
    }
    census.promoted_pieces = static_cast<int>(promoted.size());

    /* 支えの組を集める。塊を求めるため、隣接は両方向に持つ */
    std::map<int, std::set<int>> linked;
    for (int key : promoted) {
        const Square target = square_of(key);
        const Position flipped =
            with_side_to_move(with_cell(position, target, flipped_cell(position.at(target))), color);
        std::set<int> supporters;
        for (const Move& move : shogi::generate_pseudo_legal_moves(flipped)) {
            if (!move.is_drop() && move.to == target && promoted.contains(key_of(*move.from))) {
                supporters.insert(key_of(*move.from));
            }
        }
        census.support_links += static_cast<int>(supporters.size());
        for (int supporter : supporters) {
            linked[key].insert(supporter);
            linked[supporter].insert(key);
        }
    }

    std::set<int> seen;
    for (int start : promoted) {
        if (!seen.insert(start).second) {
            continue;
        }
        std::vector<int> stack{start};
        int size = 0;
        while (!stack.empty()) {
            const int key = stack.back();
            stack.pop_back();
            ++size;
            for (int next : linked[key]) {
                if (seen.insert(next).second) {
                    stack.push_back(next);
                }
            }
        }
        census.longest_chain = std::max(census.longest_chain, size);
    }
    return census;
}

/*
{
  "責務": { "promotable_pieces": "次の1手で成れる駒を擬似合法手から作る" },
  "処理": ["1: 打ち駒と玉の捕獲を除く成る手を候補にする"],
  "引数": { "position": "局面" },
  "戻り値": { "candidates": "成れる手ごとの候補" }
}
*/
std::vector<PromotionCandidate> promotable_pieces(const Position& position) {
    std::vector<PromotionCandidate> out;
    for (const Move& move : shogi::generate_pseudo_legal_moves(position)) {
        if (!move.promote || move.is_drop() || position.at(move.to).type == PieceType::King) {
            continue;
        }
        const auto kind = promoted_kind_of(position.at(*move.from).type);
        if (!kind) {
            continue;
        }
        PromotionCandidate candidate;
        candidate.from = *move.from;
        candidate.to = move.to;
        candidate.kind = *kind;
        candidate.promote_move = move;
        out.push_back(candidate);
    }
    return out;
}

/*
{
  "責務": { "wave_of": "手番側の成りの波の入力を作る" },
  "処理": ["1: 成れる駒から promotion_wave_features を作る"],
  "引数": { "position": "局面", "preference": "地平線を含む重み" },
  "戻り値": { "wave": "WaveFeatures" }
}
*/
WaveFeatures wave_of(const Position& position, const PromotionPreference& preference) {
    return promotion_wave_features(position, promotable_pieces(position), preference);
}

/*
{
  "責務": { "anti_promotion_reply_features": "応手が成りを妨げるかを判定する" },
  "処理": [
    "1: 応手前の成れる駒の移動元と成り先を、成る側を手番にして調べる",
    "2: 応手の移動先と成り先・移動元を比べて、塞ぐ・捨てる・取るを判定する",
    "3: 残った成れる駒の安全な侵入点の減少、成駒の逃げ先、王手を判定する"
  ],
  "引数": { "position": "妨げる側の手番の局面", "reply": "妨げる側の手", "preference": "地平線" },
  "戻り値": { "features": "AntiPromotionReplyFeatures" }
}
*/
AntiPromotionReplyFeatures anti_promotion_reply_features(const Position& position, const Move& reply,
                                                         const PromotionPreference& preference) {
    const Color anti = position.side_to_move();
    const Color attacker = shogi::opposite(anti);
    const Position before = with_side_to_move(position, attacker);
    const Position after = with_side_to_move(position.after_move(reply), attacker);

    std::set<int> origins;
    std::set<int> entries;
    for (const PromotionCandidate& candidate : promotable_pieces(before)) {
        origins.insert(key_of(candidate.from));
        entries.insert(key_of(candidate.to));
    }

    AntiPromotionReplyFeatures features;
    features.exchange_before_promotion = origins.contains(key_of(reply.to));
    if (entries.contains(key_of(reply.to))) {
        // 成る側の利きがある成り先へ置く手は捨て駒の受け、利きが無ければ塞ぐ手とする
        const bool sacrificed = attacked_by(after, reply.to, attacker);
        features.interception = sacrificed;
        features.blockade = !sacrificed;
    }

    std::set<int> survivors = origins;
    survivors.erase(key_of(reply.to));
    const int horizon = preference.potential_horizon;
    features.closes_corridor = safe_entries(after, survivors, horizon) < safe_entries(before, survivors, horizon);

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = after.at(square);
            if (piece.empty() || piece.color != attacker || !is_promoted_type(piece.type)) {
                continue;
            }
            if (attacked_by(after, square, anti) && !attacked_by(before, square, anti) && is_trapped(after, square)) {
                features.traps_promoted_piece = true;
            }
        }
    }
    features.king_counterattack = shogi::is_in_check(after, attacker);
    return features;
}

/*
{
  "責務": { "choose_anti_promotion_move": "成りを最も妨げる合法手を選ぶ" },
  "処理": [
    "1: 合法手ごとに妨害の特徴を作る",
    "2: 最も点が高い手を返し、点が0なら返さない"
  ],
  "引数": { "position": "妨げる側の手番の局面", "preference": "地平線" },
  "戻り値": { "move": "妨害の手、または empty" }
}
*/
std::optional<Move> choose_anti_promotion_move(const Position& position, const PromotionPreference& preference) {
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    std::vector<AntiPromotionReplyFeatures> replies;
    replies.reserve(legal.size());
    for (const Move& move : legal) {
        replies.push_back(anti_promotion_reply_features(position, move, preference));
    }
    const auto best = select_anti_promotion_reply(replies);
    if (!best || anti_promotion_score(replies[*best]) <= 0.0) {
        return std::nullopt;
    }
    return legal[*best];
}

/*
{
  "責務": { "promotion_tag_facts": "局面と指した手からデータセットのタグの判定事実を作る" },
  "処理": [
    "1: 指す前の成り候補を調べる",
    "2: 敵陣への進入の成否と、成った直後の取り返しを調べる",
    "3: 着手後の波・連鎖・侵入路と、妨害の応手かを調べる"
  ],
  "引数": { "position": "指す前の局面", "move": "指した合法手", "preference": "地平線" },
  "戻り値": { "facts": "TagFacts" }
}
*/
TagFacts promotion_tag_facts(const Position& position, const Move& move, const PromotionPreference& preference) {
    const Color mover = position.side_to_move();
    const Color enemy = shogi::opposite(mover);
    const Position next = position.after_move(move);
    const Position own_view = with_side_to_move(next, mover);

    TagFacts facts;
    for (const PromotionCandidate& candidate : promotion_candidates(position)) {
        facts.opportunity = true;
        facts.promote_pair = facts.promote_pair || candidate.rule == PromotionRule::Optional;
    }
    facts.delta_present = move.promote;

    const bool attacked = attacked_by(next, move.to, enemy);
    const bool from_outside = move.is_drop() || !in_enemy_zone(mover, move.from->rank);
    if (from_outside && in_enemy_zone(mover, move.to.rank)) {
        facts.successful_entry = !attacked;
        facts.failed_entry = attacked && !attacked_by(next, move.to, mover);
    }
    if (move.promote) {
        bool recapturable = false;
        for (const Move& reply : shogi::generate_legal_moves(next)) {
            recapturable = recapturable || reply.to == move.to;
        }
        facts.immediate_recapture = recapturable;
        facts.surviving_promotion = !recapturable;
        facts.promotion_chain = promotion_census(next, mover).longest_chain >= 2;
    }
    if (next.at(move.to).type != PieceType::King && promoted_kind_of(next.at(move.to).type)) {
        facts.corridor_present =
            promotion_corridor_features(own_view, move.to, preference.potential_horizon).safe_entry_points > 0;
    }
    facts.promotion_wave = wave_of(own_view, preference).viable_candidates >= 2;

    const AntiPromotionReplyFeatures reply = anti_promotion_reply_features(position, move, preference);
    facts.anti_promotion_response = reply.blockade || reply.interception || reply.exchange_before_promotion ||
                                    reply.traps_promoted_piece || reply.closes_corridor;
    return facts;
}

} // namespace kadoka::mei
