#pragma once

#include "kadoka/game_ai/game_ai_contract.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "OthelloAdapter: 8x8 のオセロを GameAdapter にする",
  "フィールド": [
    "State: 盤面（0 は空、1 は黒、2 は白）と手番（0 は黒、先手）",
    "Action: 0 から 63 の升（行 * 8 + 列）。64 はパス",
    "Observation: 完全情報のため State をそのまま使う"
  ]
}
*/
struct OthelloAdapter {
    static constexpr int pass = 64;
    struct State {
        std::array<std::uint8_t, 64> board{};
        PlayerId to_move = 0;
    };
    using Action = int;
    using Observation = State;

    /* {
      "責務": "initial_state: 中央に 4 石を置いた開始状態を返す",
      "処理": ["1: d4 と e5 に白、e4 と d5 に黒を置く"],
      "引数": [],
      "戻り値": "開始状態（黒番）",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static State initial_state() {
        State state;
        state.board[27] = state.board[36] = 2;
        state.board[28] = state.board[35] = 1;
        return state;
    }

    /* {
      "責務": "legal_actions: 石を返せる升を返す。自分に無く相手にあればパスを返す",
      "処理": ["1: 手番の升を集める", "2: 空で相手に升があればパスを返す"],
      "引数": ["state: 状態"],
      "戻り値": "合法手。終局なら空",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        std::vector<Action> actions = placements(state, state.to_move);
        if (actions.empty() && !placements(state, 1 - state.to_move).empty())
            actions.push_back(pass);
        return actions;
    }

    /* {
      "責務": "apply: 石を置いて返すか、パスして手番を移す",
      "処理": ["1: 合法手かを確かめる", "2: パス以外は石を置き、挟んだ石を返す", "3: 手番を移す"],
      "引数": ["state: 状態", "action: 合法手"],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "合法手でなければ std::invalid_argument"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        const std::vector<Action> actions = legal_actions(state);
        if (std::find(actions.begin(), actions.end(), action) == actions.end())
            throw std::invalid_argument("オセロの合法手ではありません");
        State next = state;
        next.to_move = 1 - state.to_move;
        if (action == pass)
            return next;
        const auto own = static_cast<std::uint8_t>(state.to_move + 1);
        for (const int square : flips(state, action, state.to_move))
            next.board[static_cast<std::size_t>(square)] = own;
        next.board[static_cast<std::size_t>(action)] = own;
        return next;
    }

    /* {
      "責務": "is_terminal: 両者とも置けないかを返す",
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
      "責務": "outcome: 石数で勝敗を返す",
      "処理": ["1: 終局でなければ例外", "2: 両者の石数を比べる"],
      "引数": ["state: 終局状態", "viewer: 0 は黒、1 は白"],
      "戻り値": "勝ち 1、負け 0、引き分け 0.5",
      "副作用": "なし",
      "エラー": "終局でない時や viewer が範囲外の時は std::logic_error"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (viewer > 1 || !is_terminal(state))
            throw std::logic_error("オセロの outcome は終局状態の 0 か 1 の視点だけで呼べます");
        const auto own = std::count(state.board.begin(), state.board.end(), viewer + 1);
        const auto other = std::count(state.board.begin(), state.board.end(), 2 - viewer);
        return own > other ? 1.0 : (own < other ? 0.0 : 0.5);
    }

  private:
    /* {
      "責務": "flips: 升に置いた時に返る石の升を返す",
      "処理": ["1: 空升でなければ空", "2: 8 方向の相手石の列が自石で閉じる分を集める"],
      "引数": ["state: 状態", "square: 置く升", "player: 置く側"],
      "戻り値": "返る升の一覧",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static std::vector<int> flips(const State& state, int square, PlayerId player) {
        std::vector<int> result;
        if (state.board[static_cast<std::size_t>(square)] != 0)
            return result;
        const auto own = static_cast<std::uint8_t>(player + 1);
        for (int dr = -1; dr <= 1; ++dr) {
            for (int dc = -1; dc <= 1; ++dc) {
                if (dr == 0 && dc == 0)
                    continue;
                std::vector<int> line;
                int row = square / 8 + dr;
                int column = square % 8 + dc;
                while (row >= 0 && row < 8 && column >= 0 && column < 8) {
                    const std::uint8_t stone = state.board[static_cast<std::size_t>(row * 8 + column)];
                    if (stone == own)
                        result.insert(result.end(), line.begin(), line.end());
                    if (stone == own || stone == 0)
                        break;
                    line.push_back(row * 8 + column);
                    row += dr;
                    column += dc;
                }
            }
        }
        return result;
    }

    /* {
      "責務": "placements: 指定した側が置ける升を返す",
      "処理": ["1: 64 升のうち返る石がある升を集める"],
      "引数": ["state: 状態", "player: 置く側"],
      "戻り値": "升の一覧（昇順）",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static std::vector<int> placements(const State& state, PlayerId player) {
        std::vector<int> result;
        for (int square = 0; square < 64; ++square) {
            if (!flips(state, square, player).empty())
                result.push_back(square);
        }
        return result;
    }
};

} /* namespace kadoka::game_ai */
