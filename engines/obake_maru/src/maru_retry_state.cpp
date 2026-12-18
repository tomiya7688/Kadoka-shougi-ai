#include "kadoka/obake_maru/maru_retry_state.hpp"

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

} // namespace

/*
{
  "責務": { "MaruRetryState::record_rejection": "局面で拒否された指し手を 1 件記録する" },
  "処理": ["局面の SFEN を鍵にする", "拒否された指し手を末尾へ追加する"],
  "引数": {
    "position": "拒否された時の局面",
    "move": "拒否された指し手"
  },
  "副作用": { "rejected_": "1 件増える" }
}
*/
void MaruRetryState::record_rejection(const Position& position, const Move& move) {
    rejected_[position.to_sfen()].push_back(move);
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
}

} // namespace kadoka::shogi::obake_maru
