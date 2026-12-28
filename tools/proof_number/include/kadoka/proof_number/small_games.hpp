#pragma once

/* {"責務": "探索と検証器を照合する小規模ゲームと、探索に依存しない全探索解を提供する（Issue #436）", "依存": ["certificate.hpp"]} */

#include "kadoka/proof_number/certificate.hpp"

#include <algorithm>
#include <map>

namespace kadoka::proof_number {

/* {"責務": "TicTacToe: 三目並べ。状態は着手列（0から8のマス番号の列）", "補足": ["引分を含む完全解ゲーム"]} */
class TicTacToe final : public ProofGame {
  public:
    /* {"責務": "rule_version: 版を返す", "引数": {}, "戻り値": {"version": "版"}} */
    [[nodiscard]] std::string rule_version() const override {
        return "tictactoe.v1";
    }
    /* {"責務": "side_to_move: 手番を返す", "引数": {"state": "着手列"}, "戻り値": {"side": "手番"}} */
    [[nodiscard]] Side side_to_move(const std::string& state) const override {
        return state.size() % 2 == 0 ? Side::First : Side::Second;
    }
    /* {"責務": "legal_moves: 空きマスを返す", "引数": {"state": "着手列"}, "戻り値": {"moves": "合法手"}} */
    [[nodiscard]] std::vector<std::string> legal_moves(const std::string& state) const override {
        std::vector<std::string> moves;
        if (terminal(state))
            return moves;
        for (char cell = '0'; cell <= '8'; ++cell) {
            if (state.find(cell) == std::string::npos)
                moves.emplace_back(1, cell);
        }
        return moves;
    }
    /* {"責務": "apply: 着手を追加する", "引数": {"state": "着手列", "move": "マス"}, "戻り値": {"next": "次の状態"}} */
    [[nodiscard]] std::string apply(const std::string& state, const std::string& move) const override {
        return state + move;
    }
    /* {"責務": "terminal: 3つ並びか満杯を判定する", "引数": {"state": "着手列"}, "戻り値": {"outcome": "結果または対局中"}} */
    [[nodiscard]] std::optional<Outcome> terminal(const std::string& state) const override {
        static constexpr int kLines[8][3] = {{0, 1, 2}, {3, 4, 5}, {6, 7, 8}, {0, 3, 6},
                                             {1, 4, 7}, {2, 5, 8}, {0, 4, 8}, {2, 4, 6}};
        int board[9] = {};
        for (std::size_t i = 0; i < state.size(); ++i)
            board[state[i] - '0'] = i % 2 == 0 ? 1 : 2;
        for (const auto& line : kLines) {
            const int owner = board[line[0]];
            if (owner != 0 && owner == board[line[1]] && owner == board[line[2]])
                return owner == 1 ? Outcome::FirstWins : Outcome::SecondWins;
        }
        if (state.size() >= 9)
            return Outcome::Draw;
        return std::nullopt;
    }
};

/* {"責務": "CycleGame: 0から4の環を1か2進む履歴依存ゲーム。状態は訪れた数字の列。0を通過して越えた側が負け、同じ数字への3回目の到達は引分", "補足": ["盤面（現在の数字）が同じでも履歴で結果が変わる", "開始の数字も到達として数える"]} */
class CycleGame final : public ProofGame {
  public:
    /* {"責務": "rule_version: 版を返す", "引数": {}, "戻り値": {"version": "版"}} */
    [[nodiscard]] std::string rule_version() const override {
        return "cycle.v1";
    }
    /* {"責務": "side_to_move: 手番を返す", "引数": {"state": "履歴"}, "戻り値": {"side": "手番"}} */
    [[nodiscard]] Side side_to_move(const std::string& state) const override {
        return state.size() % 2 == 1 ? Side::First : Side::Second;
    }
    /* {"責務": "legal_moves: 進む数を返す", "引数": {"state": "履歴"}, "戻り値": {"moves": "合法手"}} */
    [[nodiscard]] std::vector<std::string> legal_moves(const std::string& state) const override {
        if (terminal(state))
            return {};
        return {"1", "2"};
    }
    /* {"責務": "apply: 次の数字を追加する", "引数": {"state": "履歴", "move": "進む数"}, "戻り値": {"next": "次の状態"}} */
    [[nodiscard]] std::string apply(const std::string& state, const std::string& move) const override {
        return state + static_cast<char>('0' + (state.back() - '0' + (move[0] - '0')) % 5);
    }
    /* {"責務": "terminal: 3回目の到達と0の飛び越しを裁定する", "引数": {"state": "履歴"}, "戻り値": {"outcome": "結果または対局中"}} */
    [[nodiscard]] std::optional<Outcome> terminal(const std::string& state) const override {
        if (state.size() >= 2 && state[state.size() - 2] == '4' && state.back() == '1') {
            // 直前に指した側が0を飛び越したので負け
            return side_to_move(state) == Side::First ? Outcome::FirstWins : Outcome::SecondWins;
        }
        if (std::count(state.begin(), state.end(), state.back()) >= 3)
            return Outcome::Draw;
        return std::nullopt;
    }
};

/* {"責務": "solve_exactly: 全探索で命題の真偽を求める。証明数も探索器も使わない照合用の正解", "処理": ["1: 末端なら真偽を返す", "2: ORは1子、ANDは全子が真なら真とする"], "引数": {"game": "ゲーム", "spec": "命題", "state": "状態", "depth": "根からの手数", "memo": "状態ごとの結果。同じ命題と期限なしでだけ再利用する"}, "戻り値": {"truth": "命題の真偽"}, "副作用": "memoを更新する"} */
inline bool solve_exactly(const ProofGame& game, const PropositionSpec& spec, const std::string& state,
                          const std::uint32_t depth, std::map<std::string, bool>& memo) {
    if (const auto leaf = leaf_truth(game, spec, state, depth))
        return *leaf;
    if (!spec.horizon) {
        if (const auto found = memo.find(state); found != memo.end())
            return found->second;
    }
    const bool is_or = node_type_of(game, spec, state) == NodeType::Or;
    bool truth = !is_or;
    for (const std::string& move : game.legal_moves(state)) {
        if (solve_exactly(game, spec, game.apply(state, move), depth + 1, memo) == is_or) {
            truth = is_or;
            break;
        }
    }
    if (!spec.horizon)
        memo.emplace(state, truth);
    return truth;
}

} // namespace kadoka::proof_number
