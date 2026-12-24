#include "kadoka/fumkorogashi/state_labels.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using kadoka::fumkorogashi::DatasetBucket;
using kadoka::fumkorogashi::DungBeetleState;

/* {
  "責務": "条件が偽なら失敗理由を載せて例外を送出する（Release でも評価する）",
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "NDEBUG の影響を受けないよう assert を使わない"
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "棒玉の状態の固定名が全値で空でなく、重複せず、既知の名前と一致することを確かめる",
  "処理": [
    "全 11 値の名前を集め、空でないことを確かめる",
    "名前の数が重複を除いても 11 であることを確かめる",
    "代表的な値の名前を照合する"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "列挙の個数の定数 kDungBeetleStateCount と合わせて検査する"
} */
void test_dung_beetle_state_names() {
    using kadoka::fumkorogashi::dung_beetle_state_name;
    using kadoka::fumkorogashi::kDungBeetleStateCount;

    const DungBeetleState all[] = {
        DungBeetleState::Nest,       DungBeetleState::Rolling,    DungBeetleState::EscortedRoll,
        DungBeetleState::FrontKing,  DungBeetleState::Contact,    DungBeetleState::CheckStorm,
        DungBeetleState::Trapped,    DungBeetleState::Retreating, DungBeetleState::SecondAdvance,
        DungBeetleState::Descendant, DungBeetleState::Outside,
    };
    require(std::size(all) == kDungBeetleStateCount, "棒玉の状態の個数が定数と一致しません");

    std::set<std::string_view> names;
    for (const DungBeetleState state : all) {
        const std::string_view name = dung_beetle_state_name(state);
        require(!name.empty(), "棒玉の状態の名前が空です");
        names.insert(name);
    }
    require(names.size() == kDungBeetleStateCount, "棒玉の状態の名前が重複しています");

    require(dung_beetle_state_name(DungBeetleState::Nest) == "NEST", "NEST の名前が一致しません");
    require(dung_beetle_state_name(DungBeetleState::EscortedRoll) == "ESCORTED_ROLL",
            "ESCORTED_ROLL の名前が一致しません");
    require(dung_beetle_state_name(DungBeetleState::Outside) == "OUTSIDE", "OUTSIDE の名前が一致しません");
}

/* {
  "責務": "学習データの区分の固定名が全値で空でなく、重複せず、既知の名前と一致することを確かめる",
  "処理": [
    "全 12 値の名前を集め、空でないことを確かめる",
    "名前の数が重複を除いても 12 であることを確かめる",
    "代表的な値の名前を照合する"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "列挙の個数の定数 kDatasetBucketCount と合わせて検査する"
} */
void test_dataset_bucket_names() {
    using kadoka::fumkorogashi::dataset_bucket_name;
    using kadoka::fumkorogashi::kDatasetBucketCount;

    const DatasetBucket all[] = {
        DatasetBucket::Entry,      DatasetBucket::Rolling,    DatasetBucket::Escorted,
        DatasetBucket::FrontKing,  DatasetBucket::Contact,    DatasetBucket::CheckStorm,
        DatasetBucket::Trapped,    DatasetBucket::Retreat,    DatasetBucket::SecondAdvance,
        DatasetBucket::MateEscape, DatasetBucket::Descendant, DatasetBucket::OutsideControl,
    };
    require(std::size(all) == kDatasetBucketCount, "データ区分の個数が定数と一致しません");

    std::set<std::string_view> names;
    for (const DatasetBucket bucket : all) {
        const std::string_view name = dataset_bucket_name(bucket);
        require(!name.empty(), "データ区分の名前が空です");
        names.insert(name);
    }
    require(names.size() == kDatasetBucketCount, "データ区分の名前が重複しています");

    require(dataset_bucket_name(DatasetBucket::Entry) == "ENTRY", "ENTRY の名前が一致しません");
    require(dataset_bucket_name(DatasetBucket::MateEscape) == "MATE_ESCAPE", "MATE_ESCAPE の名前が一致しません");
    require(dataset_bucket_name(DatasetBucket::OutsideControl) == "OUTSIDE_CONTROL",
            "OUTSIDE_CONTROL の名前が一致しません");
}

/* {
  "責務": "列挙の範囲外の値を名前の関数へ渡したとき、例外で拒否することを確かめる",
  "処理": [
    "範囲外の棒玉の状態で名前を求め、std::invalid_argument が送出されることを確かめる",
    "範囲外のデータ区分で名前を求め、std::invalid_argument が送出されることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "例外が送出されなければ std::runtime_error",
  "補足": "不正な値を既定の名前で黙って通さない"
} */
void test_out_of_range_is_rejected() {
    using kadoka::fumkorogashi::dataset_bucket_name;
    using kadoka::fumkorogashi::dung_beetle_state_name;

    bool state_rejected = false;
    try {
        (void)dung_beetle_state_name(static_cast<DungBeetleState>(200));
    } catch (const std::invalid_argument&) {
        state_rejected = true;
    }
    require(state_rejected, "範囲外の棒玉の状態が拒否されていません");

    bool bucket_rejected = false;
    try {
        (void)dataset_bucket_name(static_cast<DatasetBucket>(200));
    } catch (const std::invalid_argument&) {
        bucket_rejected = true;
    }
    require(bucket_rejected, "範囲外のデータ区分が拒否されていません");
}

} // namespace

int main() {
    try {
        test_dung_beetle_state_names();
        test_dataset_bucket_names();
        test_out_of_range_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "fumkorogashi_labels_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fumkorogashi_labels_test passed\n";
    return 0;
}
