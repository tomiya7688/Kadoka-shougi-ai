#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/obake_kadoka/kadoka_move_util.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaRetryState": "同一手番の中で拒否された候補を覚え、同じ候補を繰り返し提出しないようにする（短期状態）" },
  "フィールド": {
    "position": "拒否を集めている局面。局面が変わると空にする",
    "rejected": "この局面で Core に拒否された指し手の列",
    "retry_index": "この局面で拒否された回数（再試行の番号）"
  },
  "処理": [
    "局面が変わったら拒否の記録を捨てる",
    "拒否された指し手を記録する",
    "候補が記録済みかを問い合わせる"
  ],
  "副作用": { "rejected": "拒否の記録を追加・初期化する" },
  "補足": [
    "対局をまたぐ記憶は持たない（対局間の持越し禁止）",
    "KadokaEpisodeMemory とは責務を分ける（こちらは同一手番の短期状態）"
  ]
} */
class KadokaRetryState {
  public:
    /* {
      "責務": { "begin_position": "局面を登録し、別局面なら拒否の記録を捨てる" },
      "処理": ["登録済みの局面と同じなら何もしない", "違えば記録を初期化して局面を保存する"],
      "引数": { "position": "これから提案を作る局面" },
      "戻り値": { "changed": "局面が変わって記録を捨てたなら true" },
      "副作用": { "rejected": "局面が変わった時は空にする" }
    } */
    bool begin_position(const Position& position) {
        if (position_.has_value() && detail::same_position(*position_, position)) {
            return false;
        }
        position_ = position;
        rejected_.clear();
        retry_index_ = 0U;
        return true;
    }

    /* {
      "責務": { "reject": "現局面で Core に拒否された指し手を記録する" },
      "処理": ["同じ手が既に記録されていなければ追加する", "再試行の番号を1増やす"],
      "引数": { "move": "拒否された指し手" },
      "副作用": { "rejected": "指し手を追加する", "retry_index": "1増やす" }
    } */
    void reject(const Move& move) {
        if (!is_rejected(move)) {
            rejected_.push_back(move);
        }
        ++retry_index_;
    }

    /* {
      "責務": { "is_rejected": "指し手が現局面で既に拒否されているかを返す" },
      "引数": { "move": "問い合わせる指し手" },
      "戻り値": { "rejected": "記録済みなら true" }
    } */
    [[nodiscard]] bool is_rejected(const Move& move) const {
        for (const Move& value : rejected_) {
            if (same_move(value, move)) {
                return true;
            }
        }
        return false;
    }

    /* {
      "責務": { "rejected_moves": "現局面で拒否された指し手の列を返す（trace 用）" },
      "戻り値": { "moves": "拒否された順の指し手" }
    } */
    [[nodiscard]] const std::vector<Move>& rejected_moves() const noexcept {
        return rejected_;
    }

    /* {
      "責務": { "retry_index": "現局面で拒否された回数を返す" },
      "戻り値": { "index": "拒否回数（最初の提案は0）" }
    } */
    [[nodiscard]] std::uint32_t retry_index() const noexcept {
        return retry_index_;
    }

  private:
    std::optional<Position> position_{};
    std::vector<Move> rejected_{};
    std::uint32_t retry_index_{0};
};

} // namespace kadoka::shogi::obake_kadoka
