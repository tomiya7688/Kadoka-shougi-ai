#include "kadoka/repetition.hpp"

#include "kadoka/attack.hpp"

#include <vector>

namespace kadoka::shogi {
namespace {

bool same_repetition_state(const Position& lhs, const Position& rhs) {
    if (lhs.side_to_move() != rhs.side_to_move()) {
        return false;
    }
    if (lhs.hands().black != rhs.hands().black || lhs.hands().white != rhs.hands().white) {
        return false;
    }

    const Board& lhs_board = lhs.board();
    const Board& rhs_board = rhs.board();
    for (std::size_t index = 0; index < lhs_board.size(); ++index) {
        const Piece& lhs_piece = lhs_board[index];
        const Piece& rhs_piece = rhs_board[index];
        if (lhs_piece.type != rhs_piece.type) {
            return false;
        }
        if (!lhs_piece.empty() && lhs_piece.color != rhs_piece.color) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "checked_on_every_move": "一連の手の全ての手を checking_side が王手したかを判定する" },
  "処理": ["first の次から fourth までの、checking_side が指した手の後の局面を調べる", "どれか一つでも王手でなければ false"],
  "引数": {
    "at": "添字から局面を返す関数。履歴の表し方に依存しない",
    "first": "四回目の出現の最初の添字",
    "fourth": "四回目の出現の添字",
    "checking_side": "連続王手をかけたとみなす側"
  },
  "戻り値": { "continuous": "一手以上あり、すべてが王手なら true" }
}
*/
template <class At>
bool checked_on_every_move(const At& at, std::size_t first, std::size_t fourth, Color checking_side) {
    bool saw_move = false;
    for (std::size_t index = first + 1; index <= fourth; ++index) {
        const Position& after_move = at(index);
        const Color mover = opposite(after_move.side_to_move());
        if (mover != checking_side) {
            continue;
        }

        saw_move = true;
        if (!is_in_check(after_move, after_move.side_to_move())) {
            return false;
        }
    }
    return saw_move;
}

/*
{
  "責務": { "adjudicate_latest": "最新の局面 at(size - 1) が四回目の出現かを裁定する共通処理" },
  "処理": [
    "同一状態の添字を集め、四回目なら連続王手の有無で結果を決める",
    "連続王手が一方だけなら、その側が負けになる"
  ],
  "引数": {
    "size": "論理的な履歴の長さ",
    "at": "添字から局面を返す関数。連結した履歴を作らずに参照する"
  },
  "戻り値": { "result": "裁定結果。添字は論理的な位置" },
  "補足": ["size が 0 なら None を返す"]
}
*/
template <class At> RepetitionResult adjudicate_latest(std::size_t size, const At& at) {
    if (size == 0) {
        return {};
    }

    std::vector<std::size_t> occurrences;
    occurrences.reserve(4);
    const Position& latest = at(size - 1);
    for (std::size_t index = 0; index < size; ++index) {
        if (same_repetition_state(at(index), latest)) {
            occurrences.push_back(index);
        }
    }

    if (occurrences.size() < 4) {
        return {};
    }

    const std::size_t first = occurrences[occurrences.size() - 4];
    const std::size_t fourth = occurrences.back();
    const bool black_continuous = checked_on_every_move(at, first, fourth, Color::Black);
    const bool white_continuous = checked_on_every_move(at, first, fourth, Color::White);

    RepetitionResult result;
    result.first_occurrence = first;
    result.fourth_occurrence = fourth;

    if (black_continuous && !white_continuous) {
        result.status = RepetitionStatus::BlackLosesPerpetualCheck;
    } else if (white_continuous && !black_continuous) {
        result.status = RepetitionStatus::WhiteLosesPerpetualCheck;
    } else {
        // A legal game normally cannot make both players the unique continuous
        // checker. Treat any such malformed/ambiguous history as ordinary
        // repetition rather than assigning an arbitrary loser.
        result.status = RepetitionStatus::Draw;
    }
    return result;
}

} // namespace

/*
{
  "責務": { "adjudicate_repetition": "受理された局面列の最新の局面が四回目の出現かを裁定する" },
  "処理": [
    "同一性は盤面・両者の持ち駒・手番で判定し、手数は無視する",
    "四回目の出現なら、連続王手の有無で負けの側を決める"
  ],
  "引数": { "history": "初期局面から受理された各局面までの時系列の列。末尾を裁定する" },
  "戻り値": { "result": "裁定の状態と四回の出現の添字" },
  "補足": ["履歴が空なら None を返す"]
}
*/
RepetitionResult adjudicate_repetition(std::span<const Position> history) {
    return adjudicate_latest(history.size(),
                             [&history](std::size_t index) -> const Position& { return history[index]; });
}

/*
{
  "責務": { "adjudicate_repetition_prefix_path": "prefix と local_path を連結した仮想の履歴を、コピーせずに裁定する（#217）" },
  "処理": [
    "論理的な履歴は prefix の後に local_path が続く列とみなす",
    "判定の規則は adjudicate_repetition と同じ"
  ],
  "引数": {
    "prefix": "探索開始前の履歴（Runtime の正本の一部）。借用で読むだけ",
    "local_path": "探索中に子局面を辿って作った局面列。末尾を裁定する"
  },
  "戻り値": { "result": "裁定結果。添字は連結後の論理的な位置（prefix の大きさを足した値）" },
  "副作用": { "履歴": "prefix と local_path は変更しない" },
  "補足": [
    "両方が空なら None を返す",
    "探索木のノードごとに履歴全体をコピーしないための参照実装（#217）"
  ]
}
*/
RepetitionResult adjudicate_repetition_prefix_path(std::span<const Position> prefix,
                                                   std::span<const Position> local_path) {
    const std::size_t prefix_size = prefix.size();
    return adjudicate_latest(prefix_size + local_path.size(), [&](std::size_t index) -> const Position& {
        return index < prefix_size ? prefix[index] : local_path[index - prefix_size];
    });
}

} // namespace kadoka::shogi
