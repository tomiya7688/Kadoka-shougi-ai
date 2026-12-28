#pragma once

#include "kadoka/engine.hpp"

#include <chrono>
#include <cstdint>
#include <stdexcept>

namespace kadoka::test_time {

// { "責務": "配分量の単位を表す", "フィールド": { "nodes": "node数", "milliseconds": "時間" } }
enum class BudgetUnit { nodes, milliseconds };

/*
{
  "責務": "配分量を探索器の SearchLimits へ変換する",
  "処理": ["単位に応じて node_limit か time_limit の一方を設定する"],
  "引数": { "units": "正の配分量", "unit": "単位" },
  "戻り値": "SearchLimits",
  "エラー": "0 や時間の表現範囲を超える量は std::invalid_argument"
}
*/
[[nodiscard]] inline shogi::SearchLimits to_search_limits(const std::uint64_t units, const BudgetUnit unit) {
    if (units == 0 || units > static_cast<std::uint64_t>(std::chrono::milliseconds::max().count()))
        throw std::invalid_argument("units must be positive and representable");
    shogi::SearchLimits limits;
    if (unit == BudgetUnit::nodes)
        limits.node_limit = units;
    else
        limits.time_limit = std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(units));
    return limits;
}

} // namespace kadoka::test_time
