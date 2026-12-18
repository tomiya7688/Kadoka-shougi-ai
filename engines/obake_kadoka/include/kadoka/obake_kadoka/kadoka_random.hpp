#pragma once

#include <cstdint>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaRandom": "seed から決まる決定的な乱数列を作る。処理系によらず同じ列を返す" },
  "フィールド": { "state": "splitmix64 の内部状態" },
  "処理": [
    "splitmix64 で64bit値を1つ進める",
    "範囲の抽選は剰余で行い、std::uniform_int_distribution を使わない（処理系差を避ける）"
  ],
  "副作用": { "state": "乱数を引くたびに内部状態が進む" },
  "補足": [ "一局の中で引いた順序だけで列が決まるため、同じ入力列なら同じ提案列になる" ]
} */
class KadokaRandom {
  public:
    explicit KadokaRandom(std::uint64_t seed) noexcept : state_(seed) {}

    /* {
      "責務": { "next_u64": "次の64bit乱数を返す" },
      "処理": ["splitmix64 の定数で状態を進め、混ぜて返す"],
      "戻り値": { "value": "64bitの乱数" },
      "副作用": { "state": "内部状態を1つ進める" }
    } */
    [[nodiscard]] std::uint64_t next_u64() noexcept {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }

    /* {
      "責務": { "below": "0以上 n 未満の一様な値を返す" },
      "処理": ["next_u64 を n で割った余りを返す", "n が0なら0を返す（呼び出し側で範囲を確認する前提）"],
      "引数": { "n": "上限（この値は含まない）" },
      "戻り値": { "value": "0以上 n 未満の値" },
      "副作用": { "state": "乱数を1つ消費する" }
    } */
    [[nodiscard]] std::uint32_t below(std::uint32_t n) noexcept {
        if (n == 0U) {
            return 0U;
        }
        return static_cast<std::uint32_t>(next_u64() % n);
    }

    /* {
      "責務": { "roll_per_10000": "1万分率の確率で成功するかを抽選する" },
      "処理": ["0以上10000未満の値を引き、per_10000 未満なら成功とする"],
      "引数": { "per_10000": "成功確率（1万分率）" },
      "戻り値": { "success": "成功なら true" },
      "副作用": { "state": "乱数を1つ消費する" }
    } */
    [[nodiscard]] bool roll_per_10000(std::uint32_t per_10000) noexcept {
        return below(10000U) < per_10000;
    }

  private:
    std::uint64_t state_;
};

} // namespace kadoka::shogi::obake_kadoka
