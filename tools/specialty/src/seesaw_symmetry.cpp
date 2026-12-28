#include "kadoka/specialty/seesaw_symmetry.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::specialty::seesaw {
namespace {

// 盤の筋の数（1..9）
constexpr int kFiles = 9;
// 盤の段の数（1..9）
constexpr int kRanks = 9;
// 利きマップの要素数（81マス × 2色）
constexpr int kControlEntries = kFiles * kRanks * 2;

/*
{
  "責務": {
    "split_tokens": "SFEN の文字列を空白区切りのトークン列に分ける"
  },
  "処理": [
    "1: 空白で区切って各トークンを取り出す"
  ],
  "引数": {
    "text": "分ける文字列"
  },
  "戻り値": [
    "トークン列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<std::string> split_tokens(const std::string& text) {
    std::vector<std::string> tokens;
    std::istringstream stream(text);
    std::string token;
    while (stream >> token)
        tokens.push_back(token);
    return tokens;
}

/*
{
  "責務": {
    "parse_rank_cells": "SFEN の1段を9マスの駒文字列へ展開する（空マスは空文字列）"
  },
  "処理": [
    "1: 数字は空マスとして展開する",
    "2: 成り記号 + は後続の1文字と合わせて1マスにする",
    "3: その他の文字は1マス1文字とする"
  ],
  "引数": {
    "rank": "SFEN の1段（例: \"lnsgkgsnl\"）"
  },
  "戻り値": [
    "9要素の駒文字列の列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "9マスにならない段は invalid_argument"
  ]
}
*/
std::vector<std::string> parse_rank_cells(const std::string& rank) {
    std::vector<std::string> cells;
    for (std::size_t i = 0; i < rank.size(); ++i) {
        const char ch = rank[i];
        if (ch >= '1' && ch <= '9') {
            for (int k = 0; k < ch - '0'; ++k)
                cells.emplace_back();
        } else if (ch == '+') {
            if (i + 1 >= rank.size())
                throw std::invalid_argument("seesaw: promotion marker without piece in SFEN rank");
            cells.push_back(std::string{'+', rank[i + 1]});
            ++i;
        } else {
            cells.push_back(std::string(1, ch));
        }
    }
    if (cells.size() != static_cast<std::size_t>(kFiles))
        throw std::invalid_argument("seesaw: SFEN rank must have 9 squares");
    return cells;
}

/*
{
  "責務": {
    "format_rank_cells": "9マスの駒文字列を SFEN の1段へ畳む（parse_rank_cells の逆）"
  },
  "処理": [
    "1: 空マスの連続を数字にまとめる",
    "2: 駒文字列をそのまま連結する"
  ],
  "引数": {
    "cells": "9要素の駒文字列の列（空は空文字列）"
  },
  "戻り値": [
    "SFEN の1段"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string format_rank_cells(const std::vector<std::string>& cells) {
    std::string out;
    int empty = 0;
    for (const std::string& cell : cells) {
        if (cell.empty()) {
            ++empty;
            continue;
        }
        if (empty > 0) {
            out.push_back(static_cast<char>('0' + empty));
            empty = 0;
        }
        out += cell;
    }
    if (empty > 0)
        out.push_back(static_cast<char>('0' + empty));
    return out;
}

/*
{
  "責務": {
    "with_side_to_move": "手番だけを指定の色にした局面を返す（可動手の色別計算に使う）"
  },
  "処理": [
    "1: 手番が既に一致すれば複製する",
    "2: 異なれば SFEN の手番トークンを置き換えて組み直す"
  ],
  "引数": {
    "position": "元の局面",
    "color": "手番にする色"
  },
  "戻り値": [
    "手番を color にした局面"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "SFEN の再解析に失敗すると std::invalid_argument"
  ]
}
*/
shogi::Position with_side_to_move(const shogi::Position& position, shogi::Color color) {
    if (position.side_to_move() == color)
        return position;
    std::vector<std::string> tokens = split_tokens(position.to_sfen());
    if (tokens.size() < 2)
        throw std::invalid_argument("seesaw: malformed SFEN");
    tokens[1] = color == shogi::Color::Black ? "b" : "w";
    std::string sfen;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i > 0)
            sfen.push_back(' ');
        sfen += tokens[i];
    }
    return shogi::Position::from_sfen(sfen);
}

/*
{
  "責務": {
    "abstract_type": "成り駒を元の駒種へ戻し、形（shape）の比較用の駒種にする"
  },
  "引数": {
    "type": "駒種"
  },
  "戻り値": [
    "成りを外した駒種（と金・成香などは元の駒種、馬は角、龍は飛とみなす）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
shogi::PieceType abstract_type(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::ProPawn:
        return shogi::PieceType::Pawn;
    case shogi::PieceType::ProLance:
        return shogi::PieceType::Lance;
    case shogi::PieceType::ProKnight:
        return shogi::PieceType::Knight;
    case shogi::PieceType::ProSilver:
        return shogi::PieceType::Silver;
    case shogi::PieceType::Horse:
        return shogi::PieceType::Bishop;
    case shogi::PieceType::Dragon:
        return shogi::PieceType::Rook;
    default:
        return type;
    }
}

/*
{
  "責務": {
    "control_index": "筋・段・色から利きマップの添字を求める"
  },
  "引数": {
    "file": "筋（1..9）",
    "rank": "段（1..9）",
    "color": "色"
  },
  "戻り値": [
    "0 以上 kControlEntries 未満の添字"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
int control_index(int file, int rank, shogi::Color color) {
    return ((rank - 1) * kFiles + (file - 1)) * 2 + (color == shogi::Color::Black ? 0 : 1);
}

/*
{
  "責務": {
    "control_map": "局面の全マス・両色の利きの有無を並べる"
  },
  "処理": [
    "1: 81マス×2色について is_square_attacked を呼ぶ"
  ],
  "引数": {
    "position": "利きを調べる局面"
  },
  "戻り値": [
    "利きの有無（control_index で引く）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<bool> control_map(const shogi::Position& position) {
    std::vector<bool> map(kControlEntries, false);
    for (int rank = 1; rank <= kRanks; ++rank) {
        for (int file = 1; file <= kFiles; ++file) {
            const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
                map[control_index(file, rank, color)] = shogi::is_square_attacked(position, square, color);
            }
        }
    }
    return map;
}

/*
{
  "責務": {
    "control_agreement": "利きマップの左右対応マスが一致する割合を求める"
  },
  "処理": [
    "1: 各マス・各色について筋 f と 10-f の利きの有無を比べる",
    "2: 一致数を全要素数で割る"
  ],
  "引数": {
    "map": "control_map の結果"
  },
  "戻り値": [
    "一致率（[0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double control_agreement(const std::vector<bool>& map) {
    int matched = 0;
    for (int rank = 1; rank <= kRanks; ++rank) {
        for (int file = 1; file <= kFiles; ++file) {
            const int mirror_file = kFiles + 1 - file;
            for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
                if (map[control_index(file, rank, color)] == map[control_index(mirror_file, rank, color)])
                    ++matched;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(kControlEntries);
}

/*
{
  "責務": {
    "mobility_balance": "1色の筋別可動手数が左右の筋（f と 10-f）で釣り合う割合を求める"
  },
  "処理": [
    "1: 手番を色にした局面の疑似合法手を数え、移動元（打ちは移動先）の筋ごとに集計する",
    "2: 筋の対（1-9・2-8・3-7・4-6）ごとに 1 - |a-b|/(a+b) を求める（両方0なら1）",
    "3: 4対の平均を返す"
  ],
  "引数": {
    "position": "局面",
    "color": "可動手を数える色"
  },
  "戻り値": [
    "釣り合い度（[0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "SFEN の再解析に失敗すると std::invalid_argument"
  ]
}
*/
double mobility_balance(const shogi::Position& position, shogi::Color color) {
    const shogi::Position side = with_side_to_move(position, color);
    std::array<int, kFiles + 1> counts{};
    for (const shogi::Move& move : shogi::generate_pseudo_legal_moves(side)) {
        const int file = move.is_drop() ? move.to.file : move.from->file;
        ++counts[file];
    }
    double total = 0.0;
    for (int file = 1; file <= 4; ++file) {
        const int a = counts[file];
        const int b = counts[kFiles + 1 - file];
        total += (a + b == 0) ? 1.0 : 1.0 - static_cast<double>(std::abs(a - b)) / static_cast<double>(a + b);
    }
    return total / 4.0;
}

} // namespace

/*
{
  "責務": {
    "validate_symmetry_weights": "重みが負・NaN・Infでなく、合計が正であるかを検査する"
  },
  "処理": [
    "1: 各重みが有限かつ0以上か確かめる",
    "2: 合計が正か確かめる"
  ],
  "引数": {
    "weights": "検査する重み"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外なら invalid_argument"
  ]
}
*/
void validate_symmetry_weights(const SymmetryWeights& weights) {
    const std::array<double, 5> values{weights.piece, weights.ownership, weights.shape, weights.control,
                                       weights.mobility};
    double sum = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("seesaw: symmetry weight must be finite and non-negative");
        sum += value;
    }
    if (!(sum > 0.0))
        throw std::invalid_argument("seesaw: at least one symmetry weight must be positive");
}

/*
{
  "責務": {
    "mirror_square": "マスを左右（筋 f を 10-f）へ写す。段は変えない"
  },
  "引数": {
    "square": "写す升（1..9）"
  },
  "戻り値": [
    "写した先の升"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外の升は invalid_argument"
  ]
}
*/
shogi::Square mirror_square(shogi::Square square) {
    if (!square.valid())
        throw std::invalid_argument("seesaw: square out of range");
    return shogi::Square{static_cast<std::uint8_t>(kFiles + 1 - square.file), square.rank};
}

/*
{
  "責務": {
    "mirror_lr": "局面を左右反転したもの（LR MirrorTransform）を返す。駒の所有者・成り・持駒・手番は保持する"
  },
  "処理": [
    "1: SFEN の盤面部を段ごとに取り出す",
    "2: 各段の9マスの並びを反転する",
    "3: 反転した盤面部で局面を組み直す"
  ],
  "引数": {
    "position": "反転する局面"
  },
  "戻り値": [
    "左右反転した局面（mirror_lr(mirror_lr(p)) == p）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "SFEN の再解析に失敗すると std::invalid_argument"
  ]
}
*/
shogi::Position mirror_lr(const shogi::Position& position) {
    std::vector<std::string> tokens = split_tokens(position.to_sfen());
    if (tokens.empty())
        throw std::invalid_argument("seesaw: malformed SFEN");

    std::string board;
    std::size_t start = 0;
    while (true) {
        const std::size_t slash = tokens[0].find('/', start);
        const std::string rank =
            tokens[0].substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        std::vector<std::string> cells = parse_rank_cells(rank);
        std::vector<std::string> reversed(cells.rbegin(), cells.rend());
        if (!board.empty())
            board.push_back('/');
        board += format_rank_cells(reversed);
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    tokens[0] = board;

    std::string sfen;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i > 0)
            sfen.push_back(' ');
        sfen += tokens[i];
    }
    return shogi::Position::from_sfen(sfen);
}

/*
{
  "責務": {
    "measure_symmetry": "局面の左右対称度を成分ごとに測り、重み付き平均で合成する"
  },
  "処理": [
    "1: 全81マスの駒を左右の対応マスと比べ piece・ownership・shape を求める",
    "2: weights.control が正なら利きマップの一致率を求める（重み0なら1.0）",
    "3: weights.mobility が正なら両色の筋別可動手数の釣り合いを求める（重み0なら1.0）",
    "4: 重みで正規化した平均を total とする"
  ],
  "引数": {
    "position": "測る局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "各成分と合成値（すべて [0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
SymmetryComponents measure_symmetry(const shogi::Position& position, const SymmetryWeights& weights) {
    validate_symmetry_weights(weights);

    int piece_matched = 0;
    int owner_matched = 0;
    int shape_matched = 0;
    for (int rank = 1; rank <= kRanks; ++rank) {
        for (int file = 1; file <= kFiles; ++file) {
            const shogi::Piece& left =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            const shogi::Piece& right = position.at(
                mirror_square(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)}));
            // 両方空のマスは3つの比較すべてで一致とみなす（参照実装と同じ扱い）
            if (left.type == right.type && left.color == right.color)
                ++piece_matched;
            if (left.empty() && right.empty()) {
                ++owner_matched;
                ++shape_matched;
            } else if (!left.empty() && !right.empty()) {
                // 片方だけ空のマスは所有者・形の両方で不一致とする
                if (left.color == right.color)
                    ++owner_matched;
                if (abstract_type(left.type) == abstract_type(right.type) && left.color == right.color)
                    ++shape_matched;
            }
        }
    }
    const double squares = static_cast<double>(kFiles * kRanks);

    SymmetryComponents out;
    out.piece = piece_matched / squares;
    out.ownership = owner_matched / squares;
    out.shape = shape_matched / squares;
    out.control = weights.control > 0.0 ? control_agreement(control_map(position)) : 1.0;
    out.mobility =
        weights.mobility > 0.0
            ? 0.5 * (mobility_balance(position, shogi::Color::Black) + mobility_balance(position, shogi::Color::White))
            : 1.0;

    const double sum = weights.piece + weights.ownership + weights.shape + weights.control + weights.mobility;
    out.total = (weights.piece * out.piece + weights.ownership * out.ownership + weights.shape * out.shape +
                 weights.control * out.control + weights.mobility * out.mobility) /
                sum;
    return out;
}

/*
{
  "責務": {
    "repair_gain": "1手で左右対称度がどれだけ回復（増加）したかを返す（RepairGain）"
  },
  "処理": [
    "1: 手後の合成値から手前の合成値を引く"
  ],
  "引数": {
    "before": "指す前の局面",
    "after": "指した後の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "after.total - before.total（負なら悪化）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
double repair_gain(const shogi::Position& before, const shogi::Position& after, const SymmetryWeights& weights) {
    return measure_symmetry(after, weights).total - measure_symmetry(before, weights).total;
}

/*
{
  "責務": {
    "residual_asymmetry": "残存する非対称度（1 - 合成値）を返す"
  },
  "引数": {
    "components": "測定済みの成分"
  },
  "戻り値": [
    "1 - total（[0,1]）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double residual_asymmetry(const SymmetryComponents& components) {
    return 1.0 - components.total;
}

} // namespace kadoka::specialty::seesaw
