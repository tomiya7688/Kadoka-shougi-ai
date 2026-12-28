#pragma once

#include <atomic>
#include <memory>
#include <utility>

namespace kadoka::shogi {

namespace detail {

/*
{
  "責務": { "CancelState": "取消要求の旗と、親の旗への参照を持つ共有状態" },
  "フィールド": {
    "requested": "この状態へ取消要求があったか。一度 true になったら戻さない",
    "parent": "親の状態。根なら空。子より長く生きるように共有所有する"
  }
}
*/
struct CancelState {
    std::atomic<bool> requested{false};
    std::shared_ptr<const CancelState> parent{};
};

} // namespace detail

/*
{
  "責務": { "CancelToken": "取消要求を読み取るだけの値。探索側へ渡して確認に使う" },
  "フィールド": { "state_": "発行元と共有する状態。空なら決して取り消されない" },
  "補足": [
    "コピーしてよい。コピーは同じ状態を見る",
    "発行元の CancelSource が破棄されても、安全に読める",
    "契約の正本は doc/specifications/CANCEL_CONTRACT_V1.md（#498）"
  ]
}
*/
class CancelToken {
  public:
    /*
    {
      "責務": { "CancelToken": "決して取り消されない token を作る" }
    }
    */
    CancelToken() = default;

    /*
    {
      "責務": { "cancel_requested": "自分または先祖の発行元へ取消要求があったかを返す" },
      "処理": ["自分の状態から親へ順にたどり、旗が立っていれば true を返す"],
      "戻り値": { "requested": "取消要求があれば true" },
      "補足": ["別スレッドから呼んでよい。例外を投げず、待たない"]
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept {
        for (const detail::CancelState* state = state_.get(); state != nullptr; state = state->parent.get()) {
            if (state->requested.load(std::memory_order_acquire)) {
                return true;
            }
        }
        return false;
    }

  private:
    friend class CancelSource;

    /*
    {
      "責務": { "CancelToken": "発行元の状態を読む token を作る" },
      "引数": { "state": "発行元と共有する状態" }
    }
    */
    explicit CancelToken(std::shared_ptr<const detail::CancelState> state) noexcept : state_(std::move(state)) {}

    std::shared_ptr<const detail::CancelState> state_{};
};

/*
{
  "責務": { "CancelSource": "取消要求を出す側。探索1回（または1手番）ごとに新しく作る" },
  "フィールド": { "state_": "token と共有する状態。ムーブ元だけ空になる" },
  "補足": [
    "取消は一方向で、解除の操作は持たない。次の探索には新しい CancelSource を使う",
    "コピーは同じ状態を共有する"
  ]
}
*/
class CancelSource {
  public:
    /*
    {
      "責務": { "CancelSource": "親を持たない発行元を作る" }
    }
    */
    CancelSource() : state_(std::make_shared<detail::CancelState>()) {}

    /*
    {
      "責務": { "CancelSource": "親の token に連動する子の発行元を作る" },
      "処理": [
        "親が取り消されると子の token も取り消し扱いになる",
        "子の取消は親へ伝わらない"
      ],
      "引数": { "parent": "連動させる親の token。空の token なら親なしと同じ" }
    }
    */
    explicit CancelSource(const CancelToken& parent) : CancelSource() {
        state_->parent = parent.state_;
    }

    /*
    {
      "責務": { "request_cancel": "この発行元の token と子の token へ取消を要求する" },
      "副作用": { "state_": "旗が立ち、戻らない。何度呼んでもよい" },
      "補足": ["別スレッドから呼んでよい"]
    }
    */
    void request_cancel() noexcept {
        if (state_) {
            state_->requested.store(true, std::memory_order_release);
        }
    }

    /*
    {
      "責務": { "token": "この発行元を読む token を返す" },
      "戻り値": { "token": "状態を共有する token" }
    }
    */
    [[nodiscard]] CancelToken token() const noexcept {
        return CancelToken(state_);
    }

  private:
    std::shared_ptr<detail::CancelState> state_;
};

} // namespace kadoka::shogi
