#include "kadoka/alpha_beta/evaluation_terms.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>

namespace kadoka::alpha_beta {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 重みの絶対値の上限（評価値の桁あふれを防ぐ）。
constexpr int kMaxWeightMagnitude = 100000;

// 歩が1段進むごとのボーナス。
constexpr int kPawnAdvanceUnit = 5;

// 位置点の表。[段-1][筋-1] の順で先手視点。
using SquareTable = std::array<std::array<int, 9>, 9>;

// {
//   責務: [make_center_table: 中央ほど高い位置点の表を作る],
//   処理: [1: 盤の中心（5筋5段）からの最大距離 d（0〜4）を求める] [2: (9 - 2d) * scale を入れる],
//   引数: [scale: 倍率（0以外。負なら中央を嫌う）],
//   戻り値: [table: 全マスが0以外の9x9の表],
//   副作用: [なし],
//   エラー: [なし]
// }
constexpr SquareTable make_center_table(const int scale) {
    SquareTable table{};
    for (int rank = 0; rank < 9; ++rank) {
        for (int file = 0; file < 9; ++file) {
            const int dr = rank > 4 ? rank - 4 : 4 - rank;
            const int df = file > 4 ? file - 4 : 4 - file;
            const int d = dr > df ? dr : df;
            table[static_cast<std::size_t>(rank)][static_cast<std::size_t>(file)] = (9 - 2 * d) * scale;
        }
    }
    return table;
}

// 駒種ごとの表。添字は PieceType の値（None=0 は使わない）。倍率は設計書の根拠を参照。
constexpr std::array<SquareTable, 15> kPieceSquareTables{
    make_center_table(1),  // None（未使用）
    make_center_table(1),  // 歩
    make_center_table(1),  // 香
    make_center_table(2),  // 桂
    make_center_table(2),  // 銀
    make_center_table(2),  // 金
    make_center_table(2),  // 角
    make_center_table(1),  // 飛
    make_center_table(-1), // 玉（中央を嫌う）
    make_center_table(2),  // と
    make_center_table(2),  // 成香
    make_center_table(2),  // 成桂
    make_center_table(2),  // 成銀
    make_center_table(2),  // 馬
    make_center_table(2),  // 龍
};

// {
//   責務: [piece_square_value: 駒の表の値を返す（後手は盤を180度反転して引く）],
//   引数: [type: 駒種] [color: 駒の色] [square: 位置],
//   戻り値: [value: 表の値],
//   副作用: [なし],
//   エラー: [なし]
// }
int piece_square_value(const PieceType type, const Color color, const Square square) {
    const int file = color == Color::Black ? square.file : 10 - square.file;
    const int rank = color == Color::Black ? square.rank : 10 - square.rank;
    return kPieceSquareTables[static_cast<std::size_t>(type)][static_cast<std::size_t>(rank - 1)]
                             [static_cast<std::size_t>(file - 1)];
}

// {
//   責務: [piece_worth: 浮き駒の判定に使う駒の価値を返す（MaterialEvaluator と同じ表）],
//   引数: [type: 駒種],
//   戻り値: [value: 駒の価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int piece_worth(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 100;
    case PieceType::Lance:
        return 300;
    case PieceType::Knight:
        return 400;
    case PieceType::Silver:
        return 500;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 600;
    case PieceType::Bishop:
        return 800;
    case PieceType::Rook:
    case PieceType::Horse:
        return 1000;
    case PieceType::Dragon:
        return 1200;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

// {
//   責務: [side_sum: 盤上の駒ごとの値を、手番側は足し相手側は引いて合計する],
//   引数: [position: 局面] [fn: 駒種・色・位置から値を返す関数],
//   戻り値: [score: 手番側の視点の合計],
//   副作用: [なし],
//   エラー: [なし]
// }
template <typename Fn> int side_sum(const Position& position, Fn fn) {
    const Color side = position.side_to_move();
    int score = 0;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            if (piece.empty())
                continue;
            const int value = fn(piece.type, piece.color, square);
            score += piece.color == side ? value : -value;
        }
    }
    return score;
}

// {
//   責務: [flip_side_to_move: 盤と持ち駒はそのままで手番だけを入れ替えた局面を作る],
//   処理: [1: SFEN の手番の語（b/w）を入れ替える] [2: SFEN から局面を作り直す],
//   引数: [position: 元の局面],
//   戻り値: [flipped: 手番を入れ替えた局面],
//   副作用: [なし],
//   エラー: [SFEN の形が想定外なら logic_error]
// }
Position flip_side_to_move(const Position& position) {
    std::string sfen = position.to_sfen();
    const std::size_t first_space = sfen.find(' ');
    if (first_space == std::string::npos || first_space + 1 >= sfen.size())
        throw std::logic_error("unexpected sfen format");
    char& turn = sfen[first_space + 1];
    turn = turn == 'b' ? 'w' : 'b';
    return Position::from_sfen(sfen);
}

// {
//   責務: [hanging_value: 指定した色の浮き駒の価値の合計を返す],
//   処理: [1: 玉以外の盤上の駒を走査する] [2: 相手に攻撃され、味方の利きが無い駒の価値を足す],
//   引数: [position: 局面] [color: 数える側の色],
//   戻り値: [value: 浮き駒の価値の合計],
//   副作用: [なし],
//   エラー: [なし]
// }
int hanging_value(const Position& position, const Color color) {
    int total = 0;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            if (piece.empty() || piece.color != color || piece.type == PieceType::King)
                continue;
            if (shogi::is_square_attacked(position, square, shogi::opposite(color)) &&
                !shogi::is_square_attacked(position, square, color)) {
                total += piece_worth(piece.type);
            }
        }
    }
    return total;
}

// {
//   責務: [make_term: 項目IDから項目を作る],
//   引数: [name: 項目ID],
//   戻り値: [term: 作った項目（未知の名前なら nullptr）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::unique_ptr<Evaluator> make_term(const std::string_view name) {
    if (name == "material")
        return std::make_unique<MaterialTerm>();
    if (name == "king_safety")
        return std::make_unique<KingSafetyTerm>();
    if (name == "mobility")
        return std::make_unique<MobilityTerm>();
    if (name == "piece_square")
        return std::make_unique<PieceSquareTerm>();
    if (name == "pawn_advance")
        return std::make_unique<PawnAdvanceTerm>();
    if (name == "hanging_piece")
        return std::make_unique<HangingPieceTerm>();
    return nullptr;
}

} // namespace

int MaterialTerm::evaluate(const Position& position) const {
    return MaterialEvaluator{}.evaluate(position);
}

int KingSafetyTerm::evaluate(const Position& position) const {
    // KingSafetyEvaluator は「駒の価値＋玉安全点」なので、駒の価値を引いて玉安全点だけにする。
    return KingSafetyEvaluator{}.evaluate(position) - MaterialEvaluator{}.evaluate(position);
}

int MobilityTerm::evaluate(const Position& position) const {
    const Color side = position.side_to_move();
    const int own = static_cast<int>(shogi::generate_legal_moves(position).size());
    const Position flipped = flip_side_to_move(position);
    if (!shogi::is_in_check(position, side)) {
        return own - static_cast<int>(shogi::generate_legal_moves(flipped).size());
    }
    // 手番側が王手されている時、入れ替えた局面では相手が玉を取れてしまい、合法手の生成が使えない。
    // その場合は、玉を取る手を除いた疑似合法手（利きと配置だけを見る手）の数で近似する。
    int other = 0;
    for (const auto& move : shogi::generate_pseudo_legal_moves(flipped)) {
        const auto& target = position.at(move.to);
        if (target.type != PieceType::King)
            ++other;
    }
    return own - other;
}

int PieceSquareTerm::evaluate(const Position& position) const {
    return side_sum(position, [](const PieceType type, const Color color, const Square square) {
        return piece_square_value(type, color, square);
    });
}

int PawnAdvanceTerm::evaluate(const Position& position) const {
    return side_sum(position, [](const PieceType type, const Color color, const Square square) {
        if (type != PieceType::Pawn)
            return 0;
        // 先手は7段、後手は3段を初期位置として、進んだ段数を数える。
        int steps = color == Color::Black ? 7 - static_cast<int>(square.rank) : static_cast<int>(square.rank) - 3;
        if (steps < 0)
            steps = 0;
        return steps * kPawnAdvanceUnit;
    });
}

int HangingPieceTerm::evaluate(const Position& position) const {
    const Color side = position.side_to_move();
    return hanging_value(position, shogi::opposite(side)) - hanging_value(position, side);
}

void WeightedEvaluator::add(std::unique_ptr<Evaluator> term, const int weight) {
    if (!term)
        throw std::invalid_argument("term must not be null");
    terms_.emplace_back(std::move(term), weight);
}

int WeightedEvaluator::evaluate(const Position& position) const {
    int score = 0;
    for (const auto& [term, weight] : terms_) {
        if (weight != 0)
            score += weight * term->evaluate(position);
    }
    return score;
}

std::unique_ptr<WeightedEvaluator> make_evaluator_from_spec(const std::string_view spec) {
    if (spec.empty())
        throw std::invalid_argument("EvalTerms の spec が空です");

    auto evaluator = std::make_unique<WeightedEvaluator>();
    std::set<std::string> seen;
    std::size_t begin = 0;
    while (true) {
        const std::size_t comma = spec.find(',', begin);
        const std::string_view item = spec.substr(begin, comma == std::string_view::npos ? comma : comma - begin);
        const std::size_t equal = item.find('=');
        if (equal == std::string_view::npos)
            throw std::invalid_argument("名前=重み の形ではありません: " + std::string(item));

        const std::string_view name = item.substr(0, equal);
        const std::string_view weight_text = item.substr(equal + 1);
        auto term = make_term(name);
        if (!term)
            throw std::invalid_argument("未知の評価項目です: " + std::string(name));
        if (!seen.insert(std::string(name)).second)
            throw std::invalid_argument("評価項目が重複しています: " + std::string(name));

        int weight = 0;
        // from_chars は先頭の '+' を受け付けないので、符号は '-' だけ許す。全体が整数であることも確かめる。
        const char* const first = weight_text.data();
        const char* const last = first + weight_text.size();
        const auto [end, error] = std::from_chars(first, last, weight);
        if (weight_text.empty() || error != std::errc{} || end != last || weight > kMaxWeightMagnitude ||
            weight < -kMaxWeightMagnitude) {
            throw std::invalid_argument("重みが不正です（絶対値100000以下の整数）: " + std::string(item));
        }
        evaluator->add(std::move(term), weight);

        if (comma == std::string_view::npos)
            break;
        begin = comma + 1;
    }
    return evaluator;
}

} // namespace kadoka::alpha_beta
