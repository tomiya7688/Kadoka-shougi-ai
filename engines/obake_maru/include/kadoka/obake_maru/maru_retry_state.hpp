#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruRetryState": "同じ局面で Core に拒否された候補を記録し、再試行で同じ候補を繰り返さないようにする" },
  "フィールド": {
    "rejected_": "局面の SFEN から、拒否された指し手の列への対応",
    "learned_nifu_files_": "局面の SFEN から、拒否で二歩と分かった筋への対応",
    "learned_blockers_": "局面の SFEN から、拒否で敵駒と分かった止まりマス（file*10+rank）への対応"
  },
  "補足": [
    "局面が変わると別の鍵になるので、着手が通った後は古い記録が参照されない",
    "拒否の原因が二歩・敵駒で止まる見落としと分かれば、同じ局面の残りの候補から同じ原因の候補を除く（同一手番内の学習。#203）",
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
      "責務": { "is_excluded_by_learning": "同じ局面で、拒否から分かった原因（二歩・敵駒で止まる見落とし）に当たる指し手かを判定する" },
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
    [[nodiscard]] bool is_excluded_by_learning(const Position& position, const Move& move) const;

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
    std::map<std::string, std::set<int>> learned_nifu_files_{};
    std::map<std::string, std::set<int>> learned_blockers_{};
};

} // namespace kadoka::shogi::obake_maru
