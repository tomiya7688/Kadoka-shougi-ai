#include "kadoka/obake_maru/maru_retry_state.hpp"

#include <cstdlib>

namespace kadoka::shogi::obake_maru {
namespace {

/*
{
  "責務": { "same_move": "2 つの指し手が全項目で一致するかを判定する" },
  "引数": {
    "lhs": "比較する一方の指し手",
    "rhs": "比較するもう一方の指し手"
  },
  "戻り値": { "same": "移動元・移動先・打つ駒・成りが全て一致すれば真" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "path_blocker": "移動元から移動先までの途中で、最初に駒があるマスを返す" },
  "処理": ["移動元から移動先へ 1 マスずつ進み、駒のあるマスを最初に見つける"],
  "引数": {
    "position": "観測した局面",
    "from": "移動元（盤上の移動）",
    "to": "移動先"
  },
  "戻り値": { "blocker": "途中の最初の駒のマス。無ければ空", "found": "途中に駒があれば真" }
}
*/
bool path_blocker(const Position& position, Square from, Square to, Square& blocker) {
    // 直線（縦・横・斜め）でない移動（桂馬の跳びなど）には途中が無い
    const int ex = std::abs(static_cast<int>(to.file) - static_cast<int>(from.file));
    const int ey = std::abs(static_cast<int>(to.rank) - static_cast<int>(from.rank));
    if (ex != 0 && ey != 0 && ex != ey) {
        return false;
    }
    const int df = (to.file > from.file) - (to.file < from.file);
    const int dr = (to.rank > from.rank) - (to.rank < from.rank);
    int f = from.file + df;
    int r = from.rank + dr;
    while (f != to.file || r != to.rank) {
        const Square square{static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)};
        if (!position.at(square).empty()) {
            blocker = square;
            return true;
        }
        f += df;
        r += dr;
    }
    return false;
}

/*
{
  "責務": { "square_key": "マスを学習の記録に使う整数へ変換する" },
  "引数": { "square": "変換するマス" },
  "戻り値": { "key": "file*10+rank" }
}
*/
int square_key(Square square) {
    return square.file * 10 + square.rank;
}

} // namespace

/*
{
  "責務": { "MaruRetryState::record_rejection": "局面で拒否された指し手を 1 件記録し、拒否の原因を同じ局面の学習として覚える" },
  "処理": [
    "局面の SFEN を鍵にする",
    "拒否された指し手を末尾へ追加する",
    "打ちの歩で自分の歩がある筋なら、その筋を二歩と覚える",
    "盤上の移動で途中に駒があれば、その止まりマスを敵駒と覚える"
  ],
  "引数": {
    "position": "拒否された時の局面",
    "move": "拒否された指し手"
  },
  "副作用": { "rejected_": "1 件増える" }
}
*/
void MaruRetryState::record_rejection(const Position& position, const Move& move) {
    const std::string key = position.to_sfen();
    rejected_[key].push_back(move);
    const Color side = position.side_to_move();
    if (!move.from.has_value()) {
        if (move.drop_piece == PieceType::Pawn) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Piece piece = position.at(Square{move.to.file, rank});
                if (piece.type == PieceType::Pawn && piece.color == side) {
                    learned_nifu_files_[key].insert(move.to.file);
                    break;
                }
            }
        }
        return;
    }
    Square blocker{};
    if (path_blocker(position, *move.from, move.to, blocker)) {
        learned_blockers_[key].insert(square_key(blocker));
    }
}

/*
{
  "責務": { "MaruRetryState::is_excluded_by_learning": "同じ局面で、拒否から分かった原因に当たる指し手かを判定する" },
  "処理": [
    "打ちの歩なら、学習済みの筋かを見る",
    "盤上の移動なら、途中に学習済みの止まりマスがあるかを見る"
  ],
  "引数": {
    "position": "判定する局面",
    "move": "判定する指し手"
  },
  "戻り値": { "excluded": "原因に当たるなら真" }
}
*/
bool MaruRetryState::is_excluded_by_learning(const Position& position, const Move& move) const {
    const std::string key = position.to_sfen();
    if (!move.from.has_value()) {
        if (move.drop_piece != PieceType::Pawn) {
            return false;
        }
        const auto found = learned_nifu_files_.find(key);
        return found != learned_nifu_files_.end() && found->second.count(move.to.file) > 0;
    }
    const auto found = learned_blockers_.find(key);
    if (found == learned_blockers_.end()) {
        return false;
    }
    // 途中のマスを順に見て、学習済みの止まりマスを越える候補は除く（直線でない移動には途中が無い）
    const int ex = std::abs(static_cast<int>(move.to.file) - static_cast<int>(move.from->file));
    const int ey = std::abs(static_cast<int>(move.to.rank) - static_cast<int>(move.from->rank));
    if (ex != 0 && ey != 0 && ex != ey) {
        return false;
    }
    const int df = (move.to.file > move.from->file) - (move.to.file < move.from->file);
    const int dr = (move.to.rank > move.from->rank) - (move.to.rank < move.from->rank);
    int f = move.from->file + df;
    int r = move.from->rank + dr;
    while (f != move.to.file || r != move.to.rank) {
        if (found->second.count(f * 10 + r) > 0) {
            return true;
        }
        f += df;
        r += dr;
    }
    return false;
}

/*
{
  "責務": { "MaruRetryState::is_rejected": "同じ局面で、この指し手が既に拒否されたかを判定する" },
  "処理": ["局面の鍵で記録を探す", "記録の指し手と全項目を比べる"],
  "引数": {
    "position": "判定する局面",
    "move": "判定する指し手"
  },
  "戻り値": { "rejected": "拒否済みなら真" }
}
*/
bool MaruRetryState::is_rejected(const Position& position, const Move& move) const {
    const auto found = rejected_.find(position.to_sfen());
    if (found == rejected_.end()) {
        return false;
    }
    for (const Move& rejected : found->second) {
        if (same_move(rejected, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "MaruRetryState::rejection_count": "同じ局面で拒否された回数を返す" },
  "引数": { "position": "数える局面" },
  "戻り値": { "count": "拒否された件数" }
}
*/
std::size_t MaruRetryState::rejection_count(const Position& position) const {
    const auto found = rejected_.find(position.to_sfen());
    return found == rejected_.end() ? 0 : found->second.size();
}

/*
{
  "責務": { "MaruRetryState::clear": "全ての拒否記録を消す" },
  "副作用": { "rejected_": "空になる" }
}
*/
void MaruRetryState::clear() {
    rejected_.clear();
    learned_nifu_files_.clear();
    learned_blockers_.clear();
}

} // namespace kadoka::shogi::obake_maru
