#include "kadoka/exp3/exp3_rollout.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <optional>
#include <vector>

namespace kadoka::shogi::exp3 {

namespace {

// 引分の報酬。根の手番から見ても相手から見ても 0.5
constexpr double kNeutralMean = 0.5;

/*
{
  "責務": { "repetition_reward": "千日手の判定結果を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "連続王手の千日手は、反則側が根の手番なら 0、相手なら 1",
    "通常の千日手は 0.5"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。千日手でなければ空" }
}
*/
std::optional<double> repetition_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return kNeutralMean;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? 0.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? 0.0 : 1.0;
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "root_reward": "終端の判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら 1、そうでなければ 0",
    "敗者があれば、敗者が根の手番なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : 0.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? 0.0 : 1.0;
    }
    return kNeutralMean;
}

/*
{
  "責務": { "run_uniform_rollout": "根の手を指した後の局面から、seed 付きの一様な応手で終局まで進め、根視点の報酬を返す" },
  "引数": {
    "history": "根の手を指した直後までの局面履歴。末尾が現在の局面",
    "root": "根局面の手番",
    "rng": "応手の選択に使う乱数列",
    "max_plies": "打ち切りまでの最大手数",
    "stop": "各手の前に呼ばれる打ち切り判定"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[0,1]。打ち切られたら空" }
}
*/
std::optional<double> run_uniform_rollout(std::vector<Position>& history, Color root, Exp3Rng& rng,
                                          std::uint32_t max_plies, const RolloutStop& stop) {
    for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
        // 各手の前に打ち切り判定を行い、時間や中断の要求を即座に反映する
        if (stop && stop()) {
            return std::nullopt;
        }
        const Position& current = history.back();
        // 終局は Core の判定を優先する
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return root_reward(terminal, root);
        }
        // 千日手は Core の判定を使う。4 回出現には少なくとも 13 局面が要る
        if (history.size() >= 13) {
            const std::optional<double> repeated = repetition_reward(adjudicate_repetition(history).status, root);
            if (repeated) {
                return repeated;
            }
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return kNeutralMean;
        }
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(std::move(next));
    }
    // 打ち切りは引分として扱う
    return kNeutralMean;
}

} // namespace kadoka::shogi::exp3
