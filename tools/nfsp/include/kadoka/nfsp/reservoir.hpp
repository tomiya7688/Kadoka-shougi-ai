#pragma once

/* {
  "責務": "NFSP の補助記憶（reservoir）として、流れてくる要素を一様な確率で一定数だけ保持し、そこから重複なしに抽出する（Algorithm R）。#231",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::nfsp {

/* {
  "責務": {
    "ReservoirBuffer": "容量を上限に、これまで追加された全要素から一様に抽出した部分集合を保持する"
  },
  "処理": [
    "容量未満の間は全要素を保持する",
    "容量以上になると、i 件目を確率 capacity / i で保持し、既存の1件と置換する",
    "抽出は Fisher-Yates の部分シャッフルで重複なしに行う"
  ],
  "フィールド": {
    "capacity_": "保持する最大件数（1以上）",
    "seen_": "これまでに追加された件数",
    "rng_": "乱数生成器（種を指定すると再現できる）",
    "items_": "保持中の要素"
  },
  "副作用": "抽出のたびに乱数生成器の状態が進む",
  "エラー": [
    "容量が0の時は std::invalid_argument を送出する"
  ]
} */
template <typename T> class ReservoirBuffer {
  public:
    /* {
      "責務": {
        "ReservoirBuffer": "容量と乱数の種を指定して、空の補助記憶を作る"
      },
      "処理": [
        "容量が0なら例外を送出する",
        "乱数生成器を種で初期化する"
      ],
      "引数": {
        "capacity": "保持する最大件数（1以上）",
        "seed": "乱数の種"
      },
      "戻り値": [],
      "副作用": [],
      "エラー": [
        "capacity が0の時は std::invalid_argument"
      ]
    } */
    ReservoirBuffer(std::size_t capacity, std::uint64_t seed) : capacity_(capacity), rng_(seed) {
        if (capacity_ == 0)
            throw std::invalid_argument("reservoir capacity must be positive");
        items_.reserve(capacity_);
    }

    /* {
      "責務": {
        "add": "要素を1件追加し、一様抽出の不変条件を保つ"
      },
      "処理": [
        "追加件数を1増やす",
        "容量未満なら末尾に保持する",
        "容量以上なら確率 capacity / seen で既存の1件と置換する"
      ],
      "引数": {
        "item": "追加する要素"
      },
      "戻り値": [],
      "副作用": "保持中の要素と乱数生成器の状態が変わる",
      "エラー": []
    } */
    void add(T item) {
        ++seen_;
        if (items_.size() < capacity_) {
            items_.push_back(std::move(item));
            return;
        }
        std::uniform_int_distribution<std::uint64_t> dist(0, seen_ - 1);
        const std::uint64_t slot = dist(rng_);
        if (slot < capacity_)
            items_[static_cast<std::size_t>(slot)] = std::move(item);
    }

    /* {
      "責務": {
        "sample": "保持中の要素から重複なしに最大 n 件を一様に抽出し、コピーとして返す"
      },
      "処理": [
        "保持件数と n の小さい方を抽出件数にする",
        "インデックス列の先頭から部分シャッフルして抽出する"
      ],
      "引数": {
        "n": "抽出したい件数（保持件数を超えた分は切り捨てる）"
      },
      "戻り値": {
        "sample": "抽出した要素のコピー（抽出順）"
      },
      "副作用": "乱数生成器の状態が進む",
      "エラー": []
    } */
    std::vector<T> sample(std::size_t n) {
        std::vector<std::size_t> order(items_.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        const std::size_t take = std::min(n, items_.size());
        std::vector<T> result;
        result.reserve(take);
        for (std::size_t i = 0; i < take; ++i) {
            std::uniform_int_distribution<std::size_t> dist(i, order.size() - 1);
            std::swap(order[i], order[dist(rng_)]);
            result.push_back(items_[order[i]]);
        }
        return result;
    }

    /* {
      "責務": {
        "items": "保持中の要素を読み取り専用で返す"
      },
      "処理": [
        "内部の配列への参照を返す"
      ],
      "引数": [],
      "戻り値": {
        "items": "保持中の要素の配列"
      },
      "副作用": [],
      "エラー": []
    } */
    const std::vector<T>& items() const noexcept {
        return items_;
    }

    /* {
      "責務": {
        "size": "現在保持している件数を返す"
      },
      "処理": [
        "保持配列の長さを返す"
      ],
      "引数": [],
      "戻り値": {
        "size": "保持件数（容量以下）"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t size() const noexcept {
        return items_.size();
    }

    /* {
      "責務": {
        "seen_count": "これまでに追加された総件数を返す"
      },
      "処理": [
        "追加件数の内部値を返す"
      ],
      "引数": [],
      "戻り値": {
        "seen_count": "追加された総件数"
      },
      "副作用": [],
      "エラー": []
    } */
    std::uint64_t seen_count() const noexcept {
        return seen_;
    }

    /* {
      "責務": {
        "capacity": "保持できる最大件数を返す"
      },
      "処理": [
        "容量の内部値を返す"
      ],
      "引数": [],
      "戻り値": {
        "capacity": "容量"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t capacity() const noexcept {
        return capacity_;
    }

  private:
    std::size_t capacity_;
    std::uint64_t seen_ = 0;
    std::mt19937_64 rng_;
    std::vector<T> items_;
};

} /* namespace kadoka::nfsp */
