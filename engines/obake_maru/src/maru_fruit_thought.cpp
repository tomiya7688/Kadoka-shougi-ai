#include "kadoka/obake_maru/maru_fruit_thought.hpp"

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "run_fruit_episode": "Fruit Thought を 1 回分進め、消費予算と記録を返す" },
  "処理": [
    "乱数でりんごかなしかを選び、その消費を払う",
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
  }
}
*/
std::vector<MaruFruitEvent> run_fruit_episode(const MaruConfig& config, MaruRandom& rng, MaruBudget& budget,
                                              bool& interrupted) {
    std::vector<MaruFruitEvent> events;
    interrupted = false;

    // りんごかなしかを選ぶ（乱数は 1 回）
    const MaruFruitKind kind = rng.next_below(2) == 0 ? MaruFruitKind::Apple : MaruFruitKind::Pear;
    const std::uint32_t cost = kind == MaruFruitKind::Apple ? config.apple_cost : config.pear_cost;
    const std::uint32_t paid = budget.pay(cost);
    events.push_back(MaruFruitEvent{kind, cost, paid});
    if (paid < cost) {
        interrupted = true;
        return events;
    }

    // 比較を続けるかを決める（乱数は 1 回）
    if (rng.next_below(1000) < config.compare_permille) {
        const std::uint32_t compare_paid = budget.pay(config.compare_cost);
        events.push_back(MaruFruitEvent{MaruFruitKind::Compare, config.compare_cost, compare_paid});
        if (compare_paid < config.compare_cost) {
            interrupted = true;
        }
    }
    return events;
}

/*
{
  "責務": { "fruit_thought_name": "Fruit Thought の思考名（Thought Trace の thought 欄）を返す" },
  "引数": { "kind": "思考の種類" },
  "戻り値": { "name": "fruit.apple、fruit.pear、fruit.compare のいずれか" }
}
*/
std::string fruit_thought_name(MaruFruitKind kind) {
    switch (kind) {
    case MaruFruitKind::Apple:
        return "fruit.apple";
    case MaruFruitKind::Pear:
        return "fruit.pear";
    case MaruFruitKind::Compare:
        return "fruit.compare";
    }
    return "fruit.unknown";
}

/*
{
  "責務": { "fruit_reason_name": "Fruit Thought の理由コード（text_reason）を返す" },
  "引数": { "kind": "思考の種類" },
  "戻り値": { "reason": "apple、pear、compare のいずれか。発話文ではない" }
}
*/
std::string fruit_reason_name(MaruFruitKind kind) {
    switch (kind) {
    case MaruFruitKind::Apple:
        return "apple";
    case MaruFruitKind::Pear:
        return "pear";
    case MaruFruitKind::Compare:
        return "compare";
    }
    return "unknown";
}

} // namespace kadoka::shogi::obake_maru
