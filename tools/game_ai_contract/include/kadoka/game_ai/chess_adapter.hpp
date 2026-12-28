#pragma once

#include "kadoka/game_ai/game_ai_contract.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "ChessAction: チェスの指し手を表す",
  "フィールド": [
    "from: 移動元の升（行 * 8 + 列。a1 が 0）",
    "to: 移動先の升",
    "promotion: 昇格先の小文字（q r b n）。昇格しなければ 0"
  ],
  "補足": "キャスリングはキングの 2 升の移動、アンパッサンは通常の斜め移動で表す"
}
*/
struct ChessAction {
    int from = 0;
    int to = 0;
    char promotion = 0;
    friend bool operator==(const ChessAction&, const ChessAction&) = default;
};

/* {
  "責務": "ChessAdapter: チェスの盤面と規則を GameAdapter にする",
  "フィールド": [
    "State: 盤面（FEN の駒文字、空は '.'）、手番（0 は白、先手）、キャスリング権、アンパッサン升、50 手の数え、過去の局面の key",
    "Action: ChessAction",
    "Observation: 完全情報のため State をそのまま使う"
  ],
  "補足": "50 手（100 半手）と同一局面 3 回は、申告を待たず引き分けにする（#208）"
}
*/
struct ChessAdapter {
    struct State {
        std::array<char, 64> board{};
        PlayerId to_move = 0;
        std::string castling;
        int en_passant = -1;
        int halfmove_clock = 0;
        std::vector<std::string> past_keys;
    };
    using Action = ChessAction;
    using Observation = State;

    /* {
      "責務": "from_fen: FEN の先頭 5 項目から状態を作る",
      "処理": ["1: 盤面を読む", "2: 手番、キャスリング権、アンパッサン升、半手数を読む", "3: 両キングが 1 つずつあるか確かめる"],
      "引数": ["fen: FEN 文字列"],
      "戻り値": "状態",
      "副作用": "なし",
      "エラー": "形式が不正なら std::invalid_argument"
    }
    */
    [[nodiscard]] static State from_fen(const std::string& fen) {
        std::istringstream in(fen);
        std::string placement, side, castling, ep;
        if (!(in >> placement >> side >> castling >> ep) || (side != "w" && side != "b"))
            throw std::invalid_argument("FEN の形式が不正です");
        State state;
        state.board.fill('.');
        int row = 7;
        int column = 0;
        for (const char c : placement) {
            if (c == '/') {
                --row;
                column = 0;
            } else if (c >= '1' && c <= '8') {
                column += c - '0';
            } else if (std::string("pnbrqkPNBRQK").find(c) != std::string::npos && row >= 0 && column < 8) {
                state.board[static_cast<std::size_t>(row * 8 + column++)] = c;
            } else {
                throw std::invalid_argument("FEN の盤面が不正です");
            }
        }
        if (std::count(state.board.begin(), state.board.end(), 'K') != 1 ||
            std::count(state.board.begin(), state.board.end(), 'k') != 1)
            throw std::invalid_argument("FEN のキングの数が不正です");
        state.to_move = side == "w" ? 0 : 1;
        state.castling = castling == "-" ? "" : castling;
        if (ep != "-") {
            if (ep.size() != 2 || ep[0] < 'a' || ep[0] > 'h' || (ep[1] != '3' && ep[1] != '6'))
                throw std::invalid_argument("FEN のアンパッサン升が不正です");
            state.en_passant = (ep[1] - '1') * 8 + (ep[0] - 'a');
        }
        if (!(in >> state.halfmove_clock))
            state.halfmove_clock = 0;
        return state;
    }

    /* {
      "責務": "initial_state: 開始局面を返す",
      "処理": ["1: 開始局面の FEN を読む"],
      "引数": [],
      "戻り値": "開始状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static State initial_state() {
        return from_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    }

    /* {
      "責務": "legal_actions: 合法手を返す。引き分け成立後は空",
      "処理": ["1: 50 手、戦力不足、3 回同形なら空", "2: それ以外は王手を残さない手を返す"],
      "引数": ["state: 状態"],
      "戻り値": "合法手。終局なら空",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        if (state.halfmove_clock >= 100 || insufficient_material(state) ||
            std::count(state.past_keys.begin(), state.past_keys.end(), key(state)) >= 2)
            return {};
        return moves(state);
    }

    /* {
      "責務": "apply: 合法手を適用した状態を返す",
      "処理": [
        "1: 合法手かを確かめる",
        "2: 現在の key を履歴に足し、盤面を更新する",
        "3: 合法なアンパッサンが無ければアンパッサン升を消す"
      ],
      "引数": ["state: 状態", "action: 合法手"],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "合法手でなければ std::invalid_argument"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        const std::vector<Action> actions = legal_actions(state);
        if (std::find(actions.begin(), actions.end(), action) == actions.end())
            throw std::invalid_argument("チェスの合法手ではありません");
        State next = advance(state, action);
        next.past_keys.push_back(key(state));
        if (next.en_passant >= 0) {
            const std::vector<Action> replies = moves(next);
            const bool capturable = std::any_of(replies.begin(), replies.end(), [&](const Action& reply) {
                return reply.to == next.en_passant && kind(next.board[static_cast<std::size_t>(reply.from)]) == 'p';
            });
            if (!capturable)
                next.en_passant = -1;
        }
        return next;
    }

    /* {
      "責務": "is_terminal: 詰み、手詰まり、引き分けかを返す",
      "処理": ["1: 合法手が空なら終局"],
      "引数": ["state: 状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool is_terminal(const State& state) const {
        return legal_actions(state).empty();
    }

    /* {
      "責務": "observe: 完全情報のため状態をそのまま返す",
      "処理": ["1: 状態を複写する"],
      "引数": ["state: 状態", "viewer: 視点（未使用）"],
      "戻り値": "状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Observation observe(const State& state, PlayerId /* viewer */) const {
        return state;
    }

    /* {
      "責務": "outcome: 終局の viewer 視点の値を返す",
      "処理": ["1: 終局でなければ例外", "2: 王手されて合法手が無ければ手番側の負け", "3: それ以外は引き分け"],
      "引数": ["state: 終局状態", "viewer: 0 は白、1 は黒"],
      "戻り値": "勝ち 1、負け 0、引き分け 0.5",
      "副作用": "なし",
      "エラー": "終局でない時や viewer が範囲外の時は std::logic_error"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (viewer > 1 || !is_terminal(state))
            throw std::logic_error("チェスの outcome は終局状態の 0 か 1 の視点だけで呼べます");
        if (moves(state).empty() && in_check(state, state.to_move))
            return viewer == state.to_move ? 0.0 : 1.0;
        return 0.5;
    }

  private:
    /* {
      "責務": "owner: 駒文字の持ち主を返す",
      "処理": ["1: 空は -1、大文字は 0、小文字は 1"],
      "引数": ["piece: 駒文字"],
      "戻り値": "持ち主",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static int owner(char piece) {
        if (piece == '.')
            return -1;
        return std::isupper(static_cast<unsigned char>(piece)) ? 0 : 1;
    }

    /* {
      "責務": "kind: 駒の種類を小文字で返す",
      "処理": ["1: 小文字にする"],
      "引数": ["piece: 駒文字"],
      "戻り値": "種類",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static char kind(char piece) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(piece)));
    }

    /* {
      "責務": "offset: 升から列と行をずらした升を返す",
      "処理": ["1: 盤外なら -1"],
      "引数": ["square: 元の升", "dc: 列の差", "dr: 行の差"],
      "戻り値": "升、または -1",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static int offset(int square, int dc, int dr) {
        const int column = square % 8 + dc;
        const int row = square / 8 + dr;
        return column < 0 || column > 7 || row < 0 || row > 7 ? -1 : row * 8 + column;
    }

    /* {
      "責務": "targets: 駒の利きの升を返す（ポーンは斜め前だけ）",
      "処理": ["1: 跳び駒は固定の差、走り駒は駒に当たるまで進める"],
      "引数": ["board: 盤面", "square: 駒のある升"],
      "戻り値": "利きの升（味方の駒の升も含む）",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static std::vector<int> targets(const std::array<char, 64>& board, int square) {
        const char piece = board[static_cast<std::size_t>(square)];
        const char type = kind(piece);
        std::vector<int> result;
        const auto add = [&](int dc, int dr, bool slide) {
            for (int to = offset(square, dc, dr); to >= 0; to = offset(to, dc, dr)) {
                result.push_back(to);
                if (!slide || board[static_cast<std::size_t>(to)] != '.')
                    break;
            }
        };
        if (type == 'p') {
            const int forward = owner(piece) == 0 ? 1 : -1;
            add(-1, forward, false);
            add(1, forward, false);
            return result;
        }
        for (int dc = -2; dc <= 2; ++dc) {
            for (int dr = -2; dr <= 2; ++dr) {
                const int length = std::abs(dc) + std::abs(dr);
                const bool unit = std::abs(dc) <= 1 && std::abs(dr) <= 1 && length > 0;
                if (type == 'n' && length == 3)
                    add(dc, dr, false);
                else if (unit && type == 'k')
                    add(dc, dr, false);
                else if (unit && (type == 'q' || (type == 'r' && length == 1) || (type == 'b' && length == 2)))
                    add(dc, dr, true);
            }
        }
        return result;
    }

    /* {
      "責務": "attacked: 升が指定した側に利かれているかを返す",
      "処理": ["1: その側の全駒の利きを調べる"],
      "引数": ["board: 盤面", "square: 升", "by: 攻める側"],
      "戻り値": "利きがあれば true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static bool attacked(const std::array<char, 64>& board, int square, PlayerId by) {
        for (int from = 0; from < 64; ++from) {
            if (owner(board[static_cast<std::size_t>(from)]) != static_cast<int>(by))
                continue;
            const std::vector<int> reach = targets(board, from);
            if (std::find(reach.begin(), reach.end(), square) != reach.end())
                return true;
        }
        return false;
    }

    /* {
      "責務": "in_check: 指定した側のキングが王手されているかを返す",
      "処理": ["1: キングの升への相手の利きを調べる"],
      "引数": ["state: 状態", "player: 調べる側"],
      "戻り値": "王手なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static bool in_check(const State& state, PlayerId player) {
        const char king = player == 0 ? 'K' : 'k';
        const auto found = std::find(state.board.begin(), state.board.end(), king);
        return attacked(state.board, static_cast<int>(found - state.board.begin()), 1 - player);
    }

    /* {
      "責務": "advance: 合法性を確かめずに手を適用する",
      "処理": [
        "1: アンパッサンの取り、昇格、キャスリングのルック移動を反映する",
        "2: キャスリング権、アンパッサン升、50 手の数え、手番を更新する"
      ],
      "引数": ["state: 状態", "action: 手"],
      "戻り値": "次の状態（past_keys は元のまま）",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static State advance(const State& state, const Action& action) {
        State next = state;
        auto& board = next.board;
        const char piece = board[static_cast<std::size_t>(action.from)];
        const bool capture = board[static_cast<std::size_t>(action.to)] != '.';
        const bool pawn = kind(piece) == 'p';
        if (pawn && action.to == state.en_passant)
            board[static_cast<std::size_t>(action.to + (state.to_move == 0 ? -8 : 8))] = '.';
        board[static_cast<std::size_t>(action.from)] = '.';
        char placed = piece;
        if (action.promotion != 0)
            placed = state.to_move == 0 ? static_cast<char>(std::toupper(action.promotion)) : action.promotion;
        board[static_cast<std::size_t>(action.to)] = placed;
        if (kind(piece) == 'k' && std::abs(action.to - action.from) == 2) {
            const bool king_side = action.to > action.from;
            const int rook_from = king_side ? action.from + 3 : action.from - 4;
            const int rook_to = (action.from + action.to) / 2;
            board[static_cast<std::size_t>(rook_to)] = board[static_cast<std::size_t>(rook_from)];
            board[static_cast<std::size_t>(rook_from)] = '.';
        }
        const auto revoke = [&](int square) {
            const char* lost = square == 4    ? "KQ"
                               : square == 60 ? "kq"
                               : square == 0  ? "Q"
                               : square == 7  ? "K"
                               : square == 56 ? "q"
                               : square == 63 ? "k"
                                              : "";
            for (const char* right = lost; *right != '\0'; ++right)
                std::erase(next.castling, *right);
        };
        revoke(action.from);
        revoke(action.to);
        next.en_passant = pawn && std::abs(action.to - action.from) == 16 ? (action.from + action.to) / 2 : -1;
        next.halfmove_clock = pawn || capture ? 0 : state.halfmove_clock + 1;
        next.to_move = 1 - state.to_move;
        return next;
    }

    /* {
      "責務": "moves: 引き分けの規則を除いた合法手を返す",
      "処理": [
        "1: ポーンの前進と取り、他の駒の利き、キャスリングを候補にする",
        "2: 適用後に自分のキングが王手される手を除く"
      ],
      "引数": ["state: 状態"],
      "戻り値": "合法手",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static std::vector<Action> moves(const State& state) {
        std::vector<Action> candidates;
        const auto& board = state.board;
        const int player = static_cast<int>(state.to_move);
        const auto empty = [&](int square) { return board[static_cast<std::size_t>(square)] == '.'; };
        for (int from = 0; from < 64; ++from) {
            const char piece = board[static_cast<std::size_t>(from)];
            if (owner(piece) != player)
                continue;
            if (kind(piece) != 'p') {
                for (const int to : targets(board, from)) {
                    if (owner(board[static_cast<std::size_t>(to)]) != player)
                        candidates.push_back({from, to, 0});
                }
                continue;
            }
            const auto add_pawn = [&](int to) {
                if (to / 8 == 0 || to / 8 == 7) {
                    for (const char promotion : {'q', 'r', 'b', 'n'})
                        candidates.push_back({from, to, promotion});
                } else {
                    candidates.push_back({from, to, 0});
                }
            };
            const int forward = player == 0 ? 8 : -8;
            const int one = from + forward;
            if (one >= 0 && one < 64 && empty(one)) {
                add_pawn(one);
                if (from / 8 == (player == 0 ? 1 : 6) && empty(one + forward))
                    add_pawn(one + forward);
            }
            for (const int to : targets(board, from)) {
                const int target = owner(board[static_cast<std::size_t>(to)]);
                if (target == 1 - player || to == state.en_passant)
                    add_pawn(to);
            }
        }
        const int home = player == 0 ? 4 : 60;
        const PlayerId enemy = 1 - state.to_move;
        for (const bool king_side : {true, false}) {
            const char right = player == 0 ? (king_side ? 'K' : 'Q') : (king_side ? 'k' : 'q');
            const int step = king_side ? 1 : -1;
            const int rook = king_side ? home + 3 : home - 4;
            if (state.castling.find(right) == std::string::npos ||
                board[static_cast<std::size_t>(home)] != (player == 0 ? 'K' : 'k') ||
                board[static_cast<std::size_t>(rook)] != (player == 0 ? 'R' : 'r'))
                continue;
            if (!empty(home + step) || !empty(home + 2 * step) || (!king_side && !empty(home - 3)))
                continue;
            if (attacked(board, home, enemy) || attacked(board, home + step, enemy))
                continue;
            candidates.push_back({home, home + 2 * step, 0});
        }
        std::erase_if(candidates,
                      [&](const Action& action) { return in_check(advance(state, action), state.to_move); });
        return candidates;
    }

    /* {
      "責務": "key: 同一局面の判定に使う文字列を作る",
      "処理": ["1: 盤面、手番、キャスリング権、アンパッサン升をつなぐ"],
      "引数": ["state: 状態"],
      "戻り値": "key",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static std::string key(const State& state) {
        std::string result(state.board.begin(), state.board.end());
        result += std::to_string(state.to_move) + state.castling + ':' + std::to_string(state.en_passant);
        return result;
    }

    /* {
      "責務": "insufficient_material: どちらも詰ませられない駒だけかを返す",
      "処理": ["1: キング以外が無いか、ナイトかビショップ 1 枚、または同じ色の升のビショップだけなら true"],
      "引数": ["state: 状態"],
      "戻り値": "戦力不足なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static bool insufficient_material(const State& state) {
        int knights = 0;
        std::array<int, 2> bishops{};
        for (int square = 0; square < 64; ++square) {
            const char type = kind(state.board[static_cast<std::size_t>(square)]);
            if (type == 'n')
                ++knights;
            else if (type == 'b')
                ++bishops[static_cast<std::size_t>((square / 8 + square % 8) % 2)];
            else if (type != '.' && type != 'k')
                return false;
        }
        const int total = knights + bishops[0] + bishops[1];
        return total <= 1 || (knights == 0 && (bishops[0] == 0 || bishops[1] == 0));
    }
};

} /* namespace kadoka::game_ai */
