#pragma once

#include "kadoka/memo/memo_notebook.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace kadoka::memo::detail {

/*
{
  "責務": { "start_position": "開始局面を作る" },
  "引数": { "sfen": "空は平手" },
  "戻り値": { "position": "開始局面" }
}
*/
inline shogi::Position start_position(const std::string& sfen) {
    return sfen.empty() ? shogi::Position::startpos() : shogi::Position::from_sfen(sfen);
}

/*
{
  "責務": { "piece_value": "取り・成りの優先に使う駒の大まかな価値" },
  "引数": { "type": "駒の種類" },
  "戻り値": { "value": "歩を1とした値" }
}
*/
inline int piece_value(shogi::PieceType type) {
    // None, 歩, 香, 桂, 銀, 金, 角, 飛, 玉, と, 成香, 成桂, 成銀, 馬, 龍
    constexpr int values[] = {0, 1, 3, 4, 5, 6, 8, 10, 0, 6, 6, 6, 6, 10, 12};
    return values[static_cast<std::size_t>(type)];
}

/*
{
  "責務": { "move_gain": "手の目先の得（取る駒と成り）" },
  "引数": { "position": "着手前の局面", "move": "合法手" },
  "戻り値": { "gain": "0以上" }
}
*/
inline int move_gain(const shogi::Position& position, const shogi::Move& move) {
    return piece_value(position.at(move.to).type) * 2 + (move.promote ? 2 : 0);
}

/*
{
  "責務": { "uniform_index": "処理系に依存しない添字の乱数" },
  "引数": { "rng": "乱数", "size": "1以上の要素数" },
  "戻り値": { "index": "size 未満" }
}
*/
inline std::size_t uniform_index(std::mt19937_64& rng, std::size_t size) {
    return static_cast<std::size_t>(rng() % size);
}

/*
{
  "責務": { "uniform_unit": "処理系に依存しない0以上1未満の乱数" },
  "引数": { "rng": "乱数" },
  "戻り値": { "value": "0以上1未満" }
}
*/
inline double uniform_unit(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * 0x1.0p-53;
}

/*
{
  "責務": { "greedy_index": "目先の得が最大の手を選ぶ。同点は乱数" },
  "引数": { "position": "局面", "legal": "空でない合法手", "rng": "乱数" },
  "戻り値": { "index": "legal の添字" }
}
*/
inline std::size_t greedy_index(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                std::mt19937_64& rng) {
    std::vector<std::size_t> best;
    int best_gain = -1;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const int gain = move_gain(position, legal[i]);
        if (gain > best_gain) {
            best_gain = gain;
            best.clear();
        }
        if (gain == best_gain) {
            best.push_back(i);
        }
    }
    return best[uniform_index(rng, best.size())];
}

/*
{
  "責務": { "game_end": "詰み・手なし・千日手で対局が終わったかを判定する" },
  "引数": { "history": "開始局面から現在までの局面" },
  "戻り値": { "winner": "継続中は nullopt。引き分けは中身が nullopt" }
}
*/
inline std::optional<std::optional<shogi::Color>> game_end(const std::vector<shogi::Position>& history) {
    const auto terminal = shogi::adjudicate_terminal_position(history.back());
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        return std::optional<shogi::Color>{terminal.winner};
    }
    switch (shogi::adjudicate_repetition(history).status) {
    case shogi::RepetitionStatus::None:
        return std::nullopt;
    case shogi::RepetitionStatus::Draw:
        return std::optional<shogi::Color>{};
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return std::optional<shogi::Color>{shogi::Color::White};
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return std::optional<shogi::Color>{shogi::Color::Black};
    }
    return std::nullopt;
}

/*
{
  "責務": { "put": "長さつきの項目をバイト列へ足す" },
  "引数": { "out": "出力", "value": "値" }
}
*/
inline void put(std::string& out, std::string_view value) {
    out += std::to_string(value.size());
    out += ':';
    out += value;
}

/*
{
  "責務": { "Reader": "put で書いた項目を順に読む" },
  "エラー": { "std::invalid_argument": "壊れた入力" }
}
*/
struct Reader {
    std::string_view rest;

    std::string text() {
        const auto colon = rest.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon > 12) {
            throw std::invalid_argument("memo: broken field");
        }
        std::size_t size = 0;
        for (char c : rest.substr(0, colon)) {
            if (c < '0' || c > '9') {
                throw std::invalid_argument("memo: broken field length");
            }
            size = size * 10 + static_cast<std::size_t>(c - '0');
        }
        rest.remove_prefix(colon + 1);
        if (size > rest.size()) {
            throw std::invalid_argument("memo: truncated field");
        }
        std::string value{rest.substr(0, size)};
        rest.remove_prefix(size);
        return value;
    }
    std::uint64_t number() {
        return std::stoull(text());
    }
    double real() {
        return std::stod(text());
    }
};

/*
{
  "責務": { "real_text": "実数を往復できる文字列にする" },
  "引数": { "value": "実数" },
  "戻り値": { "text": "17桁" }
}
*/
std::string real_text(double value);

} // namespace kadoka::memo::detail
