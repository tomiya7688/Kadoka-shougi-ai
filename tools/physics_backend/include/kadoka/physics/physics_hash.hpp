#pragma once

// {
//   責務: [FNV-1a 64 bit の決定論的ハッシュ器を提供する。整数と実数を環境に依らない表現で取り込む],
//   依存: [標準ライブラリのみ]
// }

#include <bit>
#include <cstdint>

namespace kadoka::physics {

// FNV-1a 64 bit の初期値と素数（標準的な定数）
constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

/* { "責務": "ハッシュへ入れる値を、環境に依らない順序と表現で積み上げる", "フィールド": { "state_": "現在の FNV-1a の状態" }, "処理": ["整数は little-endian の8バイトとして取り込む", "実数は bit 表現で取り込み、-0.0 は 0.0 に揃える"], "補足": ["FNV-1a 64 bit の標準的な規則に従う"] } */
class Fnv1a64 {
  public:
    /* { "責務": "64 bit 整数を取り込む", "処理": ["下位バイトから順に8バイトを取り込む"], "引数": { "value": "取り込む整数" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["メモリ上の並びに依存させないため、バイト単位で明示的に分解する"] } */
    void add_u64(std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            add_byte(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFU));
        }
    }

    /* { "責務": "実数を取り込む", "処理": ["0 と比較して -0.0 を 0.0 に揃える", "bit 表現を整数として add_u64 へ渡す"], "引数": { "value": "取り込む実数" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["NaN は呼び出し前に validate 系関数で拒否する前提"] } */
    void add_double(double value) {
        // -0.0 == 0.0 なので、比較で 0 に揃えてから bit 表現を取る
        if (value == 0.0) {
            value = 0.0;
        }
        add_u64(std::bit_cast<std::uint64_t>(value));
    }

    /* { "責務": "ベクトルを取り込む", "処理": ["x・y・z の順に add_double へ渡す"], "引数": { "v": "取り込むベクトル" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": [] } */
    void add_vec3(const Vec3& v) {
        add_double(v.x);
        add_double(v.y);
        add_double(v.z);
    }

    /* { "責務": "現在のハッシュ値を返す", "処理": ["state_ をそのまま返す"], "引数": {}, "戻り値": { "value": "現在のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::uint64_t value() const {
        return state_;
    }

  private:
    /* { "責務": "1バイトを FNV-1a の規則で取り込む", "処理": ["XOR してから素数を掛ける"], "引数": { "byte": "取り込む1バイト" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": [] } */
    void add_byte(std::uint8_t byte) {
        state_ ^= static_cast<std::uint64_t>(byte);
        state_ *= kFnvPrime;
    }

    std::uint64_t state_ = kFnvOffsetBasis;
};

} // namespace kadoka::physics
