#pragma once

/* {"責務": "Deep CFR の経験（advantage・方策の教師）を容量付きで保持する reservoir 型の replay バッファを提供する", "依存": ["標準ライブラリのみ"]} */

#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::deep_cfr {

/* {"責務": "ReservoirBuffer<T>: 上限容量を超えた経験を、全件が同じ確率で残るように入れ替えながら保持する", "フィールド": {"capacity_": "保持できる最大件数（1以上）", "seen_": "これまでに add された件数（残らなかったものも数える）", "items_": "保持している経験", "rng_": "置換位置と復元抽出に使う乱数生成器（seed で再現する）"}, "補足": ["Algorithm R（reservoir sampling）を使う。容量以下の間は全件を保持する", "同じ seed と同じ add 列なら保持内容は同じになる"]} */
template <typename T> class ReservoirBuffer {
  public:
    /* {"責務": "容量と乱数seedを設定して空のバッファを作る", "処理": ["容量が0なら例外を送出する", "乱数生成器を seed で初期化する"], "引数": {"capacity": "保持できる最大件数", "seed": "乱数seed"}, "戻り値": {"buffer": "空のバッファ"}, "エラー": {"invalid_argument": "capacity が0"}} */
    ReservoirBuffer(std::size_t capacity, std::uint64_t seed) : capacity_(capacity), rng_(seed) {
        if (capacity_ == 0)
            throw std::invalid_argument("ReservoirBuffer: capacity は1以上が必要です");
        items_.reserve(capacity_);
    }

    /* {"責務": "経験を1件追加し、容量を超える時は確率的に既存の1件と入れ替える", "処理": ["seen_ を1増やす", "容量未満なら末尾へ追加する", "容量以上なら [0, seen_) から一様に位置を選び、その位置が容量未満の時だけ置き換える"], "引数": {"item": "追加する経験"}, "戻り値": [], "副作用": {"items_": "保持内容が変わることがある", "seen_": "1増える"}} */
    void add(T item) {
        ++seen_;
        if (items_.size() < capacity_) {
            items_.push_back(std::move(item));
            return;
        }
        std::uniform_int_distribution<std::size_t> dist(0, seen_ - 1);
        const std::size_t position = dist(rng_);
        if (position < capacity_)
            items_[position] = std::move(item);
    }

    /* {"責務": "保持している経験から復元抽出で count 件を取り出す（minibatch 用）", "処理": ["count が0なら空を返す", "保持件数が0で count が1以上なら例外を送出する", "一様な位置を count 回選んで複製する"], "引数": {"count": "取り出す件数"}, "戻り値": {"batch": "取り出した経験"}, "エラー": {"logic_error": "保持件数が0なのに count が1以上"}} */
    std::vector<T> sample(std::size_t count) {
        std::vector<T> batch;
        if (count == 0)
            return batch;
        if (items_.empty())
            throw std::logic_error("ReservoirBuffer: 保持件数が0のため取り出せません");
        batch.reserve(count);
        std::uniform_int_distribution<std::size_t> dist(0, items_.size() - 1);
        for (std::size_t i = 0; i < count; ++i)
            batch.push_back(items_[dist(rng_)]);
        return batch;
    }

    /* {"責務": "保持している経験を読み取り専用で返す", "処理": ["内部の配列への参照を返す"], "引数": [], "戻り値": {"items": "保持している経験の配列"}} */
    const std::vector<T>& items() const {
        return items_;
    }

    /* {"責務": "保持している件数を返す", "処理": ["保持配列の長さを返す"], "引数": [], "戻り値": {"size": "保持件数（容量以下）"}} */
    std::size_t size() const {
        return items_.size();
    }

    /* {"責務": "これまでに追加された総件数を返す", "処理": ["seen_ を返す"], "引数": [], "戻り値": {"seen": "add された総件数"}} */
    std::size_t seen() const {
        return seen_;
    }

    /* {"責務": "保持できる最大件数を返す", "処理": ["capacity_ を返す"], "引数": [], "戻り値": {"capacity": "容量"}} */
    std::size_t capacity() const {
        return capacity_;
    }

  private:
    std::size_t capacity_;
    std::size_t seen_ = 0;
    std::vector<T> items_;
    std::mt19937_64 rng_;
};

}
