#pragma once

#include <cstdint>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruRandom": "seed から決まる決定論的な乱数列を作る（splitmix64）" },
  "フィールド": { "state_": "内部状態。同じ seed なら同じ乱数列を返す" },
  "補足": [
    "標準ライブラリの分布は実装依存なので使わず、ビット演算だけで値を作る",
    "乱数を引く回数と順序が再現性の本体なので、呼び出し順を変えない"
  ]
}
*/
class MaruRandom {
  public:
    explicit MaruRandom(std::uint64_t seed) noexcept : state_(seed) {}

    /*
    {
      "責務": { "next": "次の 64bit 乱数を返し、内部状態を 1 つ進める" },
      "処理": ["状態に黄金比定数を加える", "ビット混合で撹拌する"],
      "戻り値": { "value": "64bit の乱数" },
      "副作用": { "state_": "1 回進む" }
    }
    */
    [[nodiscard]] std::uint64_t next() noexcept {
        // splitmix64 の加算と混合
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /*
    {
      "責務": { "next_below": "0 以上 bound 未満の一様に近い整数を返す" },
      "処理": ["次の乱数を bound で割った余りを返す"],
      "引数": { "bound": "上限（含まない）。0 のときは 0 を返す" },
      "戻り値": { "value": "0 以上 bound 未満の整数" },
      "副作用": { "state_": "1 回進む" }
    }
    */
    [[nodiscard]] std::uint32_t next_below(std::uint32_t bound) noexcept {
        if (bound == 0) {
            return 0;
        }
        return static_cast<std::uint32_t>(next() % bound);
    }

    /*
    {
      "責務": { "next_unit": "0 以上 1 未満の実数を返す" },
      "処理": ["上位 53bit を倍精度の有効桁として使い、2^53 で割る"],
      "戻り値": { "value": "0 以上 1 未満の実数" },
      "副作用": { "state_": "1 回進む" }
    }
    */
    [[nodiscard]] double next_unit() noexcept {
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }

  private:
    std::uint64_t state_;
};

} // namespace kadoka::shogi::obake_maru
