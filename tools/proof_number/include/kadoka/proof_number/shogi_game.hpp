#pragma once

/* {"責務": "Core の合法手と共通審判を、証明探索の Game 契約へ合わせる（Issue #436）。局面は履歴全体を持ち、履歴が違う局面の証明を再利用しない", "依存": ["kadoka/proof_number/proposition.hpp", "kadoka_shogi_core"], "補足": ["Engine・SearchRequest・ParticipantRegistry への接続は含まない（#217、#498）"]} */

#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/proof_number/proposition.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "ShogiMove: 証跡の照合に使う等値比較を持つ着手", "フィールド": {"value": "Core の着手"}} */
struct ShogiMove {
    kadoka::shogi::Move value;

    /* {"責務": "operator==: 移動元、移動先、打つ駒、成りが一致するか比べる", "処理": ["1: 全項目を比べる"], "引数": {"other": "比較先"}, "戻り値": {"equal": "一致なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool operator==(const ShogiMove& other) const {
        return value.from == other.value.from && value.to == other.value.to &&
               value.drop_piece == other.value.drop_piece && value.promote == other.value.promote;
    }
};

/* {"責務": "ShogiGame: 根側の色を固定した将棋の審判", "フィールド": {"root_color_": "証明を求める側"}} */
class ShogiGame {
  public:
    using State = std::vector<kadoka::shogi::Position>;
    using Move = ShogiMove;

    /* {"責務": "ShogiGame: 根側の色を固定する", "処理": ["1: 色を保持する"], "引数": {"root_color": "根側"}, "戻り値": {}, "副作用": "なし", "エラー": "なし"} */
    explicit ShogiGame(kadoka::shogi::Color root_color) : root_color_(root_color) {}

    /* {"責務": "legal_moves: Core の合法手（打ち歩詰め除外を含む）を返す", "処理": ["1: 最新局面の合法手を包む"], "引数": {"state": "履歴"}, "戻り値": {"moves": "合法手"}, "副作用": "なし", "エラー": "なし"} */
    std::vector<Move> legal_moves(const State& state) const {
        std::vector<Move> moves;
        for (const auto& move : kadoka::shogi::generate_legal_moves(state.back()))
            moves.push_back(Move{move});
        return moves;
    }

    /* {"責務": "apply: 着手後の局面を履歴へ加える", "処理": ["1: 履歴を複製して追加する"], "引数": {"state": "履歴", "move": "合法手"}, "戻り値": {"state": "新しい履歴"}, "副作用": "なし", "エラー": "Core の例外を伝える"} */
    State apply(const State& state, const Move& move) const {
        State next = state;
        next.push_back(state.back().after_move(move.value));
        return next;
    }

    /* {"責務": "root_to_move: 根側の手番かを返す", "処理": ["1: 手番の色を比べる"], "引数": {"state": "履歴"}, "戻り値": {"root": "根側なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool root_to_move(const State& state) const {
        return state.back().side_to_move() == root_color_;
    }

    /* {"責務": "terminal: 詰み、千日手と連続王手、入玉宣言、500手の順に共通審判で終局を判定する", "処理": ["1: 詰みは手番側の負け", "2: 千日手は引分、連続王手は王手側の負け", "3: 入玉宣言が成立する手番は勝ち", "4: 500手の持将棋は引分"], "引数": {"state": "初手からの履歴"}, "戻り値": {"outcome": "根側視点の終局。非終局なら空"}, "副作用": "なし", "エラー": {"std::domain_error": "王手でないのに合法手が無い局面（審判が勝者を定めないため証明に使わない）"}} */
    std::optional<Outcome> terminal(const State& state) const {
        using namespace kadoka::shogi;
        const Position& position = state.back();
        const auto facts = adjudicate_terminal_position(position);
        if (facts.status == TerminalPositionStatus::Checkmate)
            return won_by(*facts.winner);
        if (facts.status == TerminalPositionStatus::NoLegalMoves)
            throw std::domain_error("王手でないのに合法手が無い局面は証明できません");
        const auto repetition = adjudicate_repetition(state).status;
        if (repetition == RepetitionStatus::Draw)
            return Outcome::Draw;
        if (repetition == RepetitionStatus::BlackLosesPerpetualCheck)
            return won_by(Color::White);
        if (repetition == RepetitionStatus::WhiteLosesPerpetualCheck)
            return won_by(Color::Black);
        if (adjudicate_entering_king_declaration(position, position.side_to_move()).verdict ==
            EnteringKingDeclarationVerdict::Win)
            return won_by(position.side_to_move());
        if (adjudicate_500_move_impasse(state) == Move500ImpasseStatus::Replay)
            return Outcome::Draw;
        return std::nullopt;
    }

    /* {"責務": "key: 履歴を含む完全な局面キーを作る", "処理": ["1: 各局面の SFEN を順に連結する"], "引数": {"state": "履歴"}, "戻り値": {"key": "局面キー"}, "副作用": "なし", "エラー": "なし"} */
    std::string key(const State& state) const {
        std::string out;
        for (const auto& position : state) {
            out += position.to_sfen();
            out += ';';
        }
        return out;
    }

  private:
    /* {"責務": "won_by: 勝った色を根側視点の結果にする", "処理": ["1: 根側の色と比べる"], "引数": {"winner": "勝者"}, "戻り値": {"outcome": "結果"}, "副作用": "なし", "エラー": "なし"} */
    Outcome won_by(kadoka::shogi::Color winner) const {
        return winner == root_color_ ? Outcome::RootWin : Outcome::RootLoss;
    }

    kadoka::shogi::Color root_color_;
};

} // namespace kadoka::proof_number
