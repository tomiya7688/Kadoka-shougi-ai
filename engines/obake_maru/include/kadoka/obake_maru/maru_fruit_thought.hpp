#pragma once

#include "kadoka/obake_maru/maru_config.hpp"
#include "kadoka/obake_maru/maru_random.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruFruitKind": "Fruit Thought（将棋と無関係な思考）の種類を表す" },
  "補足": [
    "りんご・なしは v1 の代表実装",
    "種類は理由コードとして安定させ、発話文の変更で消費予算を変えない"
  ]
}
*/
enum class MaruFruitKind : std::uint8_t {
    Apple,
    Pear,
    Compare,
};

/*
{
  "責務": { "MaruBudget": "1 手の思考予算（step 数）を管理する" },
  "フィールド": {
    "total_": "予算の総量",
    "remaining_": "残りの step 数"
  },
  "補足": ["予算は step 単位。時間ではないので、同じ入力なら同じ量を消費する"]
}
*/
class MaruBudget {
  public:
    /*
    {
      "責務": { "MaruBudget": "総量を指定して残り予算を満たす" },
      "引数": { "total": "予算の総量（step）" }
    }
    */
    explicit MaruBudget(std::uint32_t total) noexcept : total_(total), remaining_(total) {}

    /*
    {
      "責務": { "try_consume": "残りが足りるときだけ cost を消費する" },
      "処理": ["残りが cost 以上なら引いて真を返す", "足りなければ何も消費せず偽を返す"],
      "引数": { "cost": "消費する step 数" },
      "戻り値": { "consumed": "消費できれば真" },
      "副作用": { "remaining_": "消費できたときだけ減る" }
    }
    */
    [[nodiscard]] bool try_consume(std::uint32_t cost) noexcept {
        if (remaining_ < cost) {
            return false;
        }
        remaining_ -= cost;
        return true;
    }

    /*
    {
      "責務": { "pay": "残りの範囲で cost を払い、実際に払った量を返す" },
      "処理": ["払える量（cost と残りの小さい方）を求める", "残りから引く"],
      "引数": { "cost": "払いたい step 数" },
      "戻り値": { "paid": "実際に払った step 数。cost より少なければ予算切れで途中終了になる" },
      "副作用": { "remaining_": "払った分だけ減る" }
    }
    */
    [[nodiscard]] std::uint32_t pay(std::uint32_t cost) noexcept {
        const std::uint32_t paid = cost < remaining_ ? cost : remaining_;
        remaining_ -= paid;
        return paid;
    }

    [[nodiscard]] std::uint32_t total() const noexcept {
        return total_;
    }
    [[nodiscard]] std::uint32_t remaining() const noexcept {
        return remaining_;
    }

  private:
    std::uint32_t total_;
    std::uint32_t remaining_;
};

/*
{
  "責務": { "MaruFruitEvent": "Fruit Thought 1 回分の記録（種類・予定の消費量・実際に払った量）を表す" },
  "フィールド": {
    "kind": "考えた果物または比較",
    "cost": "予定の消費 step",
    "paid": "実際に払った step。cost より少なければ予算切れで途中終了"
  }
}
*/
struct MaruFruitEvent {
    MaruFruitKind kind{MaruFruitKind::Apple};
    std::uint32_t cost{0};
    std::uint32_t paid{0};
};

/*
{
  "責務": { "run_fruit_episode": "Fruit Thought を 1 回分進め、消費予算と記録を返す" },
  "処理": [
    "りんごかなしかを乱数で選び、その消費を払う",
    "予算が足りなければ途中終了として返す",
    "乱数で比較を続けるかを決め、続けるなら比較の消費を払う"
  ],
  "引数": {
    "config": "消費量と比較の千分率を含む設定",
    "rng": "選択に使う乱数",
    "budget": "消費する予算",
    "interrupted": "予算切れで途中終了したかを返す出力"
  },
  "戻り値": { "events": "行った Fruit Thought の記録列" },
  "副作用": {
    "rng": "選択のために乱数を引く",
    "budget": "払った分だけ減る",
    "interrupted": "途中終了なら真を入れる"
  },
  "補足": ["将棋上の有益な特徴を返さない。局面理解は変わらない"]
}
*/
std::vector<MaruFruitEvent> run_fruit_episode(const MaruConfig& config, MaruRandom& rng, MaruBudget& budget,
                                              bool& interrupted);

/*
{
  "責務": { "fruit_thought_name": "Fruit Thought の思考名（Thought Trace の thought 欄）を返す" },
  "引数": { "kind": "思考の種類" },
  "戻り値": { "name": "fruit.apple、fruit.pear、fruit.compare のいずれか" }
}
*/
[[nodiscard]] std::string fruit_thought_name(MaruFruitKind kind);

/*
{
  "責務": { "fruit_reason_name": "Fruit Thought の理由コード（text_reason）を返す" },
  "引数": { "kind": "思考の種類" },
  "戻り値": { "reason": "apple、pear、compare のいずれか。発話文ではない" }
}
*/
[[nodiscard]] std::string fruit_reason_name(MaruFruitKind kind);

} // namespace kadoka::shogi::obake_maru
