#include "kadoka/katai/katai_game.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::katai {

namespace {

// {
//   責務: [next_random: 状態を進めて決定的な 64bit の疑似乱数を返す（splitmix64）],
//   処理: [1: 状態に定数を足す] [2: ビット混合で値を作る],
//   引数: [state: 乱数の状態（進む）],
//   戻り値: [value: 疑似乱数],
//   副作用: [state を更新する],
//   エラー: [なし]
// }
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t value = state;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// {
//   責務: [shuffle_moves: 合法手の列を seed の状態で決定的に並べ替える（Fisher-Yates）],
//   処理: [1: 末尾から順に、先頭側の要素とランダムに入れ替える],
//   引数: [moves: 並べ替える合法手の列（変わる）] [state: 乱数の状態（進む）],
//   戻り値: [],
//   副作用: [moves と state を更新する],
//   エラー: [なし]
// }
void shuffle_moves(std::vector<shogi::Move>& moves, std::uint64_t& state) {
    for (std::size_t remaining = moves.size(); remaining > 1; --remaining) {
        const std::size_t pick = static_cast<std::size_t>(next_random(state) % remaining);
        std::swap(moves[remaining - 1], moves[pick]);
    }
}

// {
//   責務: [result_from_terminal: 終局判定の結果を対局の勝敗に変える],
//   処理: [1: 勝者があればその色の勝ちにする] [2: 敗者だけがあれば相手の勝ちにする] [3: どちらも無ければ引き分けにする],
//   引数: [terminal: 終局判定の結果],
//   戻り値: [result: 対局の勝敗],
//   副作用: [なし],
//   エラー: [なし]
// }
KataiGameResult result_from_terminal(const shogi::TerminalPositionResult& terminal) {
    if (terminal.winner.has_value())
        return *terminal.winner == shogi::Color::Black ? KataiGameResult::BlackWin : KataiGameResult::WhiteWin;
    if (terminal.loser.has_value())
        return *terminal.loser == shogi::Color::Black ? KataiGameResult::WhiteWin : KataiGameResult::BlackWin;
    return KataiGameResult::Draw;
}

// {
//   責務: [result_from_repetition: 千日手の判定を対局の勝敗に変える],
//   処理: [1: 反則側（連続王手）の負けにする] [2: 普通の千日手は引き分けにする],
//   引数: [status: 千日手の判定（None 以外）],
//   戻り値: [result: 対局の勝敗],
//   副作用: [なし],
//   エラー: [なし]
// }
KataiGameResult result_from_repetition(shogi::RepetitionStatus status) {
    switch (status) {
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return KataiGameResult::WhiteWin;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return KataiGameResult::BlackWin;
    case shogi::RepetitionStatus::None:
    case shogi::RepetitionStatus::Draw:
        break;
    }
    return KataiGameResult::Draw;
}

} // namespace

// {
//   責務: [play_katai_game: 開始局面から、かたいやつの手を1手ずつ指して終局まで進め、記録を返す],
//   処理: [1: 最大手数が正であることを確かめる] [2: 終局判定で終わっていなければ合法手を生成する]
//         [3: seed があれば合法手の列順を決定的にシャッフルする]
//         [4: choose_katai_move で手を選ぶ。候補が尽きたら信頼度の下限を 0 にして選び直し、回数を数える]
//         [5: 手を適用して千日手を判定する] [6: 終局か最大手数まで繰り返す],
//   引数: [start: 開始局面（変更しない）] [evaluator: 悪手評価器] [options: 対局の進め方],
//   戻り値: [record: 対局の記録],
//   副作用: [なし。評価器を呼ぶ],
//   エラー: [max_plies が 0 なら std::invalid_argument。評価の契約違反や設定の不正は choose_katai_move から伝播する]
// }
KataiGameRecord play_katai_game(const shogi::Position& start, const bad_move::BadMoveEvaluator& evaluator,
                                const KataiGameOptions& options) {
    if (options.max_plies == 0)
        throw std::invalid_argument("max_plies は1以上である必要があります");

    KataiGameRecord record{};
    record.start_sfen = start.to_sfen();
    record.tie_break_seed = options.tie_break_seed;

    std::uint64_t random_state = options.tie_break_seed.value_or(0);
    const bool shuffle_ties = options.tie_break_seed.has_value();

    shogi::Position position = start;
    std::vector<shogi::Position> history{start};

    while (true) {
        // 詰みや合法手無しは、手を指す前に終局とする。
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            record.end_reason = KataiGameEndReason::Terminal;
            record.result = result_from_terminal(terminal);
            break;
        }
        if (record.moves.size() >= options.max_plies) {
            record.end_reason = KataiGameEndReason::MaxPlies;
            record.result = KataiGameResult::Draw;
            break;
        }

        std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
        if (shuffle_ties)
            shuffle_moves(legal, random_state);

        std::optional<KataiChoice> choice = choose_katai_move(position, legal, evaluator, options.selection);
        if (!choice.has_value()) {
            // 信頼度の下限で候補が尽きた場合は、投了せず下限を外して選び直す。
            bad_move::SafetySelectionConfig relaxed = options.selection;
            relaxed.min_confidence = 0.0;
            choice = choose_katai_move(position, legal, evaluator, relaxed);
            ++record.low_confidence_fallbacks;
        }
        if (!choice.has_value())
            throw std::runtime_error("合法手があるのに手を選べませんでした");

        ++record.decisions;
        if (choice->least_bad)
            ++record.least_bad_decisions;
        record.moves.push_back(choice->move);

        position = position.after_move(choice->move);
        history.push_back(position);

        const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(history);
        if (repetition.status != shogi::RepetitionStatus::None) {
            record.end_reason = KataiGameEndReason::Repetition;
            record.result = result_from_repetition(repetition.status);
            break;
        }
    }

    record.final_sfen = position.to_sfen();
    return record;
}

} // namespace kadoka::katai
