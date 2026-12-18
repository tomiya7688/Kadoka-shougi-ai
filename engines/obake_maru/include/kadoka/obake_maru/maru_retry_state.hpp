#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruRetryState": "同じ局面で Core に拒否された候補を記録し、再試行で同じ候補を繰り返さないようにする" },
  "フィールド": { "rejected_": "局面の SFEN から、拒否された指し手の列への対応" },
  "補足": [
    "局面が変わると別の鍵になるので、着手が通った後は古い記録が参照されない",
    "無限反復を防ぐ上限は MaruConfig::max_attempts_per_turn で決める"
  ]
}
*/
class MaruRetryState {
  public:
    /*
    {
      "責務": { "record_rejection": "局面で拒否された指し手を 1 件記録する" },
      "処理": ["局面の SFEN を鍵にする", "拒否された指し手を末尾へ追加する"],
      "引数": {
        "position": "拒否された時の局面",
        "move": "拒否された指し手"
      },
      "副作用": { "rejected_": "1 件増える" }
    }
    */
    void record_rejection(const Position& position, const Move& move);

    /*
    {
      "責務": { "is_rejected": "同じ局面で、この指し手が既に拒否されたかを判定する" },
      "処理": ["局面の鍵で記録を探す", "盤面・持ち駒・手番と指し手の全項目が一致するかを比べる"],
      "引数": {
        "position": "判定する局面",
        "move": "判定する指し手"
      },
      "戻り値": { "rejected": "拒否済みなら真" }
    }
    */
    [[nodiscard]] bool is_rejected(const Position& position, const Move& move) const;

    /*
    {
      "責務": { "rejection_count": "同じ局面で拒否された回数を返す" },
      "引数": { "position": "数える局面" },
      "戻り値": { "count": "拒否された件数。再試行回数として seed に使う" }
    }
    */
    [[nodiscard]] std::size_t rejection_count(const Position& position) const;

    /*
    {
      "責務": { "clear": "全ての拒否記録を消す" },
      "副作用": { "rejected_": "空になる" }
    }
    */
    void clear();

  private:
    std::map<std::string, std::vector<Move>> rejected_{};
};

} // namespace kadoka::shogi::obake_maru
