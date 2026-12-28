#pragma once

#include "kadoka/game_ai/game_ai_contract.hpp"
#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "ShogiAction: kadoka::shogi::Move を、== で比較できる共通契約の手にする",
  "フィールド": ["move: 将棋の指し手"]
}
*/
struct ShogiAction {
    shogi::Move move{};

    /* {
      "責務": "operator==: 移動元、移動先、打つ駒、成りがすべて同じかを返す",
      "処理": ["1: 4項目を比べる"],
      "引数": ["lhs: 一方の手", "rhs: もう一方の手"],
      "戻り値": "同じ手なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    friend bool operator==(const ShogiAction& lhs, const ShogiAction& rhs) {
        return lhs.move.from == rhs.move.from && lhs.move.to == rhs.move.to &&
               lhs.move.drop_piece == rhs.move.drop_piece && lhs.move.promote == rhs.move.promote;
    }
};

/* {
  "責務": "ShogiAdapter: 将棋 Core の局面と裁定を GameAdapter にする",
  "フィールド": [
    "State: 初期局面から現在局面までの履歴（千日手と 500 手の判定に使う）",
    "Action: ShogiAction",
    "Observation: 完全情報のため State をそのまま使う"
  ],
  "補足": "PlayerId は 0 が先手、1 が後手。入玉宣言と合意による持将棋は指し手ではないため合法手に含めない（Runtime の責務）"
}
*/
struct ShogiAdapter {
    struct State {
        std::vector<shogi::Position> history{shogi::Position::startpos()};
    };
    using Action = ShogiAction;
    using Observation = State;

    /* {
      "責務": "current: 履歴の末尾の局面を返す",
      "処理": ["1: 履歴が空なら例外", "2: 末尾を返す"],
      "引数": ["state: 状態"],
      "戻り値": "現在局面",
      "副作用": "なし",
      "エラー": "履歴が空なら std::invalid_argument"
    }
    */
    [[nodiscard]] static const shogi::Position& current(const State& state) {
        if (state.history.empty())
            throw std::invalid_argument("将棋の履歴が空です");
        return state.history.back();
    }

    /* {
      "責務": "legal_actions: 現在局面の合法手を返す",
      "処理": ["1: 千日手か 500 手持将棋なら空を返す", "2: Core の合法手を ShogiAction にする"],
      "引数": ["state: 状態"],
      "戻り値": "合法手。終局なら空",
      "副作用": "なし",
      "エラー": "履歴が空なら std::invalid_argument"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        const shogi::Position& position = current(state);
        std::vector<Action> actions;
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty() || drawn_or_perpetual(state))
            return actions;
        for (const shogi::Move& move : moves)
            actions.push_back(Action{move});
        return actions;
    }

    /* {
      "責務": "apply: 合法手を適用し、履歴を伸ばした状態を返す",
      "処理": ["1: 合法手かを確かめる", "2: 適用後の局面を履歴の末尾に足す"],
      "引数": ["state: 状態", "action: 合法手"],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "合法手でなければ std::invalid_argument"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        const std::vector<Action> actions = legal_actions(state);
        if (std::find(actions.begin(), actions.end(), action) == actions.end())
            throw std::invalid_argument("将棋の合法手ではありません");
        State next = state;
        next.history.push_back(current(state).after_move(action.move));
        return next;
    }

    /* {
      "責務": "is_terminal: 終局かを返す",
      "処理": ["1: 合法手が空なら終局"],
      "引数": ["state: 状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "履歴が空なら std::invalid_argument"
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
      "処理": [
        "1: 終局でなければ例外",
        "2: 詰みか合法手なしは手番側の負け",
        "3: 連続王手の千日手は王手した側の負け",
        "4: それ以外（千日手、500 手）は 0.5"
      ],
      "引数": ["state: 終局状態", "viewer: 0 は先手、1 は後手"],
      "戻り値": "勝ち 1、負け 0、引き分け 0.5",
      "副作用": "なし",
      "エラー": "終局でない時や viewer が範囲外の時は std::logic_error"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (viewer > 1 || !is_terminal(state))
            throw std::logic_error("将棋の outcome は終局状態の 0 か 1 の視点だけで呼べます");
        const shogi::Color color = viewer == 0 ? shogi::Color::Black : shogi::Color::White;
        const auto terminal = shogi::adjudicate_terminal_position(current(state));
        if (terminal.loser)
            return *terminal.loser == color ? 0.0 : 1.0;
        const auto status = shogi::adjudicate_repetition(state.history).status;
        if (status == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
            return color == shogi::Color::Black ? 0.0 : 1.0;
        if (status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
            return color == shogi::Color::White ? 0.0 : 1.0;
        return 0.5;
    }

  private:
    /* {
      "責務": "drawn_or_perpetual: 履歴による終局（千日手、500 手持将棋）かを返す",
      "処理": ["1: 千日手の裁定を調べる", "2: 500 手の裁定を調べる"],
      "引数": ["state: 状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] static bool drawn_or_perpetual(const State& state) {
        return shogi::adjudicate_repetition(state.history).status != shogi::RepetitionStatus::None ||
               shogi::adjudicate_500_move_impasse(state.history) != shogi::Move500ImpasseStatus::None;
    }
};

} /* namespace kadoka::game_ai */
