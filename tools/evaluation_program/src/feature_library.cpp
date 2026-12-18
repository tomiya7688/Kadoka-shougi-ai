#include "kadoka/evaluation_program/feature_library.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

// #319 仮の値: 終盤とみなす非玉の駒数（盤上と持ち駒の合計）の上限。対局の実測で決めた値を設計書に記録する。
constexpr std::int64_t kEndgamePieceThreshold =
    16; // #319 仮の値: 終盤の判定に使う盤上の玉以外の駒数の上限（初期局面は両者合わせて38。テストで確認）

// 手番側・相手側それぞれの項目数（names_ の順序と compute の順序を一致させる）
constexpr std::size_t kPerSideCount = 15;

// 手番側・相手側の項目名の接尾辞（この順で並ぶ）
const std::array<std::string, kPerSideCount> kSideSuffixes = {
    "pawn",         "lance",          "knight",  "silver",  "gold",       "bishop",      "rook",    "promoted",
    "board_pieces", "king_neighbors", "control", "hanging", "hand_total", "legal_moves", "in_check"};

/*
{
  "責務": {"SideCounts": "局面の1つの側の観測量をまとめる"},
  "フィールド": {"base": "歩・香・桂・銀・金・角・飛の盤上の枚数（この順）", "promoted": "成駒の盤上の枚数", "board_pieces": "玉を除く盤上の枚数", "king_neighbors": "玉の隣接8マスにある玉以外の味方の駒数", "control": "この側の利きがあるマスの数", "hanging": "取られても取り返せない玉以外の駒の数", "hand_total": "持ち駒の総数", "legal_moves": "この側の合法手数", "in_check": "この側の玉が王手されていれば1"}
}
*/
struct SideCounts {
    std::array<std::int64_t, 7> base{};
    std::int64_t promoted = 0;
    std::int64_t board_pieces = 0;
    std::int64_t king_neighbors = 0;
    std::int64_t control = 0;
    std::int64_t hanging = 0;
    std::int64_t hand_total = 0;
    std::int64_t legal_moves = 0;
    std::int64_t in_check = 0;
};

/*
{
  "責務": {"opposite_side_position": "手番だけを反対にした局面を作る（相手側の合法手数を数えるため）"},
  "処理": ["SFEN の手番の欄（2番目）を反転する", "反転した SFEN から局面を作る"],
  "引数": {"position": "元の局面（変更しない）"},
  "戻り値": {"swapped": "手番が反対の局面"},
  "副作用": {},
  "エラー": {},
  "補足": ["SFEN の形式が想定外なら std::runtime_error"]
}
*/
shogi::Position opposite_side_position(const shogi::Position& position) {
    std::string sfen = position.to_sfen();
    const std::size_t first = sfen.find(' ');
    if (first == std::string::npos)
        throw std::runtime_error("SFEN の手番の欄を見つけられません");
    const std::size_t second = sfen.find(' ', first + 1);
    const std::size_t side_pos = first + 1;
    const std::size_t side_end = second == std::string::npos ? sfen.size() : second;
    if (side_end - side_pos != 1)
        throw std::runtime_error("SFEN の手番の欄が1文字ではありません");
    char& side = sfen[side_pos];
    if (side == 'b')
        side = 'w';
    else if (side == 'w')
        side = 'b';
    else
        throw std::runtime_error("SFEN の手番が b / w ではありません");
    return shogi::Position::from_sfen(sfen);
}

/*
{
  "責務": {"count_side": "局面の1つの側の観測量を数える"},
  "処理": ["盤上の駒を走査して種類別・成駒・玉を除く枚数を数える", "玉の隣接の味方と利きと浮き駒を数える", "持ち駒と合法手と王手を数える"],
  "引数": {"position": "観測する局面（変更しない）", "side": "数える側"},
  "戻り値": {"counts": "数えた観測量"},
  "副作用": {},
  "エラー": {},
  "補足": ["SFEN の変換に失敗すると std::runtime_error"]
}
*/
SideCounts count_side(const shogi::Position& position, shogi::Color side) {
    SideCounts counts;
    const shogi::Color other = shogi::opposite(side);
    std::optional<shogi::Square> own_king;

    // 盤上の駒の枚数と玉の位置
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            if (piece.empty() || piece.color != side)
                continue;
            if (piece.type == shogi::PieceType::King) {
                own_king = square;
                continue;
            }
            ++counts.board_pieces;
            const auto type_number = static_cast<int>(piece.type);
            if (type_number >= static_cast<int>(shogi::PieceType::ProPawn))
                ++counts.promoted;
            else
                ++counts.base[static_cast<std::size_t>(type_number - 1)];
        }
    }

    // 玉の隣接8マスの味方の駒
    if (own_king.has_value()) {
        for (int df = -1; df <= 1; ++df) {
            for (int dr = -1; dr <= 1; ++dr) {
                if (df == 0 && dr == 0)
                    continue;
                const int file = static_cast<int>(own_king->file) + df;
                const int rank = static_cast<int>(own_king->rank) + dr;
                if (file < 1 || file > 9 || rank < 1 || rank > 9)
                    continue;
                const shogi::Piece& piece =
                    position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
                if (!piece.empty() && piece.color == side && piece.type != shogi::PieceType::King)
                    ++counts.king_neighbors;
            }
        }
    }

    // 利きのあるマスの数と、相手の利きを受けて自分の利きが無い駒の数
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            if (shogi::is_square_attacked(position, square, side))
                ++counts.control;
            const shogi::Piece& piece = position.at(square);
            if (piece.empty() || piece.color != side || piece.type == shogi::PieceType::King)
                continue;
            if (shogi::is_square_attacked(position, square, other) &&
                !shogi::is_square_attacked(position, square, side))
                ++counts.hanging;
        }
    }

    // 持ち駒（歩から飛まで）の総数
    for (int type_number = static_cast<int>(shogi::PieceType::Pawn);
         type_number <= static_cast<int>(shogi::PieceType::Rook); ++type_number) {
        counts.hand_total += position.hand_count(side, static_cast<shogi::PieceType>(type_number));
    }

    // 合法手の数と王手。相手側は手番を反転した局面で数える。
    counts.in_check = shogi::is_in_check(position, side) ? 1 : 0;
    if (side == position.side_to_move()) {
        counts.legal_moves = static_cast<std::int64_t>(shogi::generate_legal_moves(position).size());
    } else if (shogi::is_in_check(position, position.side_to_move())) {
        // 手番側が王手されている時、反転した局面では相手が玉を取れてしまい、合法手の生成が玉を取る手を適用して失敗する。
        // その場合は玉を取る手を除いた疑似合法手の数で近似する（alpha_beta の MobilityTerm と同じ近似）。
        std::int64_t pseudo = 0;
        const shogi::Position swapped = opposite_side_position(position);
        for (const auto& move : shogi::generate_pseudo_legal_moves(swapped)) {
            if (position.at(move.to).type != shogi::PieceType::King)
                ++pseudo;
        }
        counts.legal_moves = pseudo;
    } else {
        const shogi::Position swapped = opposite_side_position(position);
        counts.legal_moves = static_cast<std::int64_t>(shogi::generate_legal_moves(swapped).size());
    }
    return counts;
}

/*
{
  "責務": {"side_values": "観測量を kSideSuffixes と同じ順の値の列にする"},
  "引数": {"counts": "1つの側の観測量"},
  "戻り値": {"values": "15個の値"},
  "副作用": {},
  "エラー": {}
}
*/
std::array<std::int64_t, kPerSideCount> side_values(const SideCounts& counts) {
    return {counts.base[0], counts.base[1], counts.base[2],    counts.base[3],      counts.base[4],
            counts.base[5], counts.base[6], counts.promoted,   counts.board_pieces, counts.king_neighbors,
            counts.control, counts.hanging, counts.hand_total, counts.legal_moves,  counts.in_check};
}

} // namespace

const FeatureLibrary& FeatureLibrary::v1() {
    static const FeatureLibrary library;
    return library;
}

FeatureLibrary::FeatureLibrary() {
    for (const char* prefix : {"own_", "opp_"}) {
        for (const auto& suffix : kSideSuffixes)
            names_.push_back(std::string(prefix) + suffix);
    }
    names_.push_back("ply");
    names_.push_back("non_king_pieces");
    names_.push_back("phase_endgame");
}

std::size_t FeatureLibrary::size() const noexcept {
    return names_.size();
}

std::string_view FeatureLibrary::name(std::size_t index) const {
    if (index >= names_.size())
        throw std::out_of_range("特徴量の番号が範囲外です");
    return names_[index];
}

std::optional<std::size_t> FeatureLibrary::index_of(std::string_view name) const {
    for (std::size_t i = 0; i < names_.size(); ++i) {
        if (names_[i] == name)
            return i;
    }
    return std::nullopt;
}

std::vector<std::int64_t> FeatureLibrary::compute(const shogi::Position& position) const {
    const shogi::Color own = position.side_to_move();
    const shogi::Color opp = shogi::opposite(own);
    const SideCounts own_counts = count_side(position, own);
    const SideCounts opp_counts = count_side(position, opp);

    std::vector<std::int64_t> values;
    values.reserve(names_.size());
    for (const auto value : side_values(own_counts))
        values.push_back(value);
    for (const auto value : side_values(opp_counts))
        values.push_back(value);

    std::int64_t non_king = 0;
    for (const auto& counts : {own_counts, opp_counts}) {
        non_king += counts.board_pieces + counts.hand_total;
    }
    values.push_back(static_cast<std::int64_t>(position.ply()));
    values.push_back(non_king);
    // 終盤は非玉の駒数が閾値以下の局面（閾値は設計書の仮の値。#319）
    values.push_back(non_king <= kEndgamePieceThreshold ? 1 : 0);
    return values;
}

} // namespace kadoka::evaluation_program
