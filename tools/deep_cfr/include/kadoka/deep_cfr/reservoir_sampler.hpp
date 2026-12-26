#pragma once

#include <cstddef>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::deep_cfr {

/*
{
  "責務": { "ReservoirSampler": "順に届く要素の列から、容量を上限にして一様な無作為標本を保持する（Algorithm R の reservoir サンプリング）" },
  "フィールド": {
    "capacity_": "保持できる要素数の上限。1以上",
    "seen_": "これまでに届いた要素数",
    "items_": "現在保持している標本。容量未満の間は届いた順に並ぶ"
  },
  "補足": [
    "学習データの replay バッファ本体（NN 学習ループとの接続）は未実装（依存: #66）",
    "本クラスは乱数源を引数で受け取るため、同じシードで再現できる"
  ]
}
*/
template <typename T> class ReservoirSampler {
  public:
    /*
    {
      "責務": { "ReservoirSampler": "保持容量を指定して、空の標本を作る" },
      "引数": { "capacity": "保持できる要素数の上限。1以上でなければならない" },
      "エラー": { "std::invalid_argument": "capacity が 0 の場合" }
    }
    */
    explicit ReservoirSampler(std::size_t capacity) : capacity_(capacity) {
        if (capacity_ == 0) {
            throw std::invalid_argument("ReservoirSampler: capacity は 1 以上である必要があります");
        }
        items_.reserve(capacity_);
    }

    /*
    {
      "責務": { "offer": "新しい要素を1つ届け、容量を超える場合は一様な確率で既存の要素と置き換えるか捨てる" },
      "引数": {
        "item": "届けられる要素",
        "rng": "乱数源。同じシードなら同じ標本になる"
      },
      "戻り値": { "offer": "なし" },
      "副作用": { "状態": "届いた要素数を1増やし、標本を更新する" }
    }
    */
    template <typename Rng> void offer(T item, Rng& rng) {
        ++seen_;
        if (items_.size() < capacity_) {
            items_.push_back(std::move(item));
            return;
        }
        // 1 以上 seen_ 以下の一様乱数 j を引き、j が容量未満なら該当位置を置き換える。
        std::uniform_int_distribution<std::size_t> distribution(0, seen_ - 1);
        const std::size_t position = distribution(rng);
        if (position < capacity_) {
            items_[position] = std::move(item);
        }
    }

    /*
    {
      "責務": { "items": "現在保持している標本を参照で返す" },
      "戻り値": { "items": "保持している要素の列。容量以下の長さ" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] const std::vector<T>& items() const {
        return items_;
    }

    /*
    {
      "責務": { "seen_count": "これまでに届いた要素数を返す" },
      "戻り値": { "seen_count": "届いた要素の総数" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::size_t seen_count() const {
        return seen_;
    }

    /*
    {
      "責務": { "capacity": "保持容量の上限を返す" },
      "戻り値": { "capacity": "保持できる要素数の上限" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::size_t capacity() const {
        return capacity_;
    }

  private:
    std::size_t capacity_;
    std::size_t seen_ = 0;
    std::vector<T> items_;
};

} // namespace kadoka::deep_cfr
