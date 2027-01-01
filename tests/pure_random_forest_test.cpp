#undef NDEBUG
#include "kadoka/random_forest/random_forest.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::random_forest;

namespace {

constexpr std::size_t kFeatureCount = 4;
constexpr std::size_t kTrainGames = 20;
constexpr std::size_t kTestGames = 10;
constexpr std::size_t kRowsPerGame = 12;

/*
{
  "責務": { "Lcg": "テスト用の決定的な一様乱数を作る" },
  "処理": ["線形合同法で状態を進め、上位ビットを [0,1) の実数にする"],
  "フィールド": { "state": "内部状態" }
}
*/
struct Lcg {
    std::uint64_t state{12345};

    /*
    {
      "責務": { "unit": "[0,1) の一様な実数を返す" },
      "戻り値": { "value": "0 以上 1 未満の実数" },
      "副作用": { "状態": "内部状態を進める" }
    }
    */
    double unit() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11) / 9007199254740992.0;
    }
};

/*
{
  "責務": { "make_dataset": "対局単位の合成データを作る。目的値は特徴の非線形な関数に小さな雑音を加えたもの" },
  "処理": [
    "各対局に行を一定数作り、特徴を一様乱数で決める",
    "目的値は 2*x0 + 段差 - x2 に雑音を加える"
  ],
  "引数": {
    "games": "対局数",
    "first_group": "対局識別子の開始値",
    "rng": "乱数列"
  },
  "戻り値": { "data": "合成データ" },
  "副作用": { "状態": "乱数列を進める" }
}
*/
TrainingSet make_dataset(std::size_t games, std::uint64_t first_group, Lcg& rng) {
    TrainingSet data;
    data.feature_count = kFeatureCount;
    for (std::size_t g = 0; g < games; ++g) {
        for (std::size_t r = 0; r < kRowsPerGame; ++r) {
            double x[kFeatureCount];
            for (double& value : x) {
                value = rng.unit();
            }
            const double step = x[1] > 0.5 ? 1.0 : 0.0;
            const double noise = (rng.unit() - 0.5) * 0.1;
            data.features.insert(data.features.end(), x, x + kFeatureCount);
            data.targets.push_back(2.0 * x[0] + step - x[2] + noise);
            data.group_ids.push_back(first_group + g);
        }
    }
    return data;
}

/*
{
  "責務": { "mean_squared_error": "森の平均予測と目的値の平均二乗誤差を求める" },
  "引数": {
    "forest": "評価する森",
    "data": "評価データ"
  },
  "戻り値": { "mse": "平均二乗誤差" },
  "副作用": { "状態": "なし" }
}
*/
double mean_squared_error(const RandomForest& forest, const TrainingSet& data) {
    double sum = 0.0;
    for (std::size_t row = 0; row < data.row_count(); ++row) {
        const std::span<const double> features(data.features.data() + row * data.feature_count, data.feature_count);
        const double diff = forest.predict(features).mean - data.targets[row];
        sum += diff * diff;
    }
    return sum / static_cast<double>(data.row_count());
}

/*
{
  "責務": { "expect_throw": "関数が std::invalid_argument を送出することを確かめる" },
  "引数": {
    "name": "検査名",
    "action": "実行する処理"
  },
  "副作用": { "状態": "失敗時は assert で止める" }
}
*/
void expect_throw(const char* name, const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    if (!thrown) {
        std::fprintf(stderr, "期待した例外が出ませんでした: %s\n", name);
    }
    assert(thrown);
}

/*
{
  "責務": { "test_determinism": "同じ種・同じデータなら、学習結果と予測が完全に一致することを確かめる" },
  "処理": [
    "同じ設定で2回学習し、保存形式と予測を比べる",
    "種を変えると森が変わることを確かめる"
  ],
  "引数": { "train": "学習データ" },
  "副作用": { "状態": "なし" }
}
*/
void test_determinism(const TrainingSet& train) {
    RandomForestParams params;
    const std::string first = serialize_random_forest(RandomForest::train(train, params));
    const std::string second = serialize_random_forest(RandomForest::train(train, params));
    assert(first == second);
    params.seed = 2;
    const std::string other = serialize_random_forest(RandomForest::train(train, params));
    assert(other != first);
}

/*
{
  "責務": { "test_forest_vs_single_tree": "同じデータで単木と森を比べ、森の汎化誤差が単木を超えないことを確かめる" },
  "処理": [
    "単木は trees=1 とし、同じ深さ・同じ標本の作り方を使う",
    "保存していない heldout 対局で平均二乗誤差を比べる"
  ],
  "引数": {
    "train": "学習データ",
    "heldout": "評価データ"
  },
  "副作用": { "状態": "なし" }
}
*/
void test_forest_vs_single_tree(const TrainingSet& train, const TrainingSet& heldout) {
    RandomForestParams single;
    single.trees = 1;
    RandomForestParams forest;
    const double tree_mse = mean_squared_error(RandomForest::train(train, single), heldout);
    const double forest_mse = mean_squared_error(RandomForest::train(train, forest), heldout);
    std::printf("heldout mse: single_tree=%.6f forest64=%.6f\n", tree_mse, forest_mse);
    assert(forest_mse <= tree_mse);
}

/*
{
  "責務": { "test_serialization": "保存と復元で構造と予測が完全に戻ることを確かめる" },
  "処理": [
    "森を保存し、復元して再び保存すると同じ文字列になることを確かめる",
    "復元した森の予測と分散が元と一致することを確かめる"
  ],
  "引数": {
    "forest": "保存する森",
    "data": "予測を比べる局面"
  },
  "副作用": { "状態": "なし" }
}
*/
void test_serialization(const RandomForest& forest, const TrainingSet& data) {
    const std::string text = serialize_random_forest(forest);
    const RandomForest restored = deserialize_random_forest(text);
    assert(serialize_random_forest(restored) == text);
    for (std::size_t row = 0; row < data.row_count(); ++row) {
        const std::span<const double> features(data.features.data() + row * data.feature_count, data.feature_count);
        const Prediction a = forest.predict(features);
        const Prediction b = restored.predict(features);
        assert(a.mean == b.mean);
        assert(a.variance == b.variance);
        assert(a.variance >= 0.0);
    }
}

/*
{
  "責務": { "test_structure_rules": "木の本数・深さ・予測の分散の規則を確かめる" },
  "処理": [
    "深さ0の森は、木ごとに根1つの葉だけになる",
    "木が1本なら分散は0になる",
    "子の添字は親より大きく、木の本数は根の数と一致する"
  ],
  "引数": { "train": "学習データ" },
  "副作用": { "状態": "なし" }
}
*/
void test_structure_rules(const TrainingSet& train) {
    RandomForestParams shallow;
    shallow.trees = 5;
    shallow.max_depth = 0;
    const RandomForest depth0 = RandomForest::train(train, shallow);
    assert(depth0.tree_count() == 5);
    assert(depth0.nodes().size() == 5);
    for (const TreeNode& node : depth0.nodes()) {
        assert(node.is_leaf);
    }

    RandomForestParams single;
    single.trees = 1;
    const RandomForest one = RandomForest::train(train, single);
    const std::vector<double> sample(kFeatureCount, 0.5);
    assert(one.predict(sample).variance == 0.0);

    const RandomForest forest = RandomForest::train(train, RandomForestParams{});
    assert(forest.tree_count() == forest.roots().size());
    for (std::size_t i = 0; i < forest.nodes().size(); ++i) {
        const TreeNode& node = forest.nodes()[i];
        if (!node.is_leaf) {
            assert(node.left > i && node.right > i);
            assert(node.left < forest.nodes().size() && node.right < forest.nodes().size());
            assert(node.feature < kFeatureCount);
        }
    }
    assert(forest.predict(sample).variance >= 0.0);
}

/*
{
  "責務": { "test_invalid_inputs": "不正な学習データ・設定・予測入力・保存形式が拒否されることを確かめる" },
  "処理": ["代表的な不正入力を1つずつ与え、std::invalid_argument が出ることを確かめる"],
  "引数": { "train": "正しい学習データ" },
  "副作用": { "状態": "なし" }
}
*/
void test_invalid_inputs(const TrainingSet& train) {
    TrainingSet empty;
    empty.feature_count = kFeatureCount;
    expect_throw("空データ", [&] { static_cast<void>(RandomForest::train(empty, RandomForestParams{})); });

    TrainingSet no_feature = train;
    no_feature.feature_count = 0;
    expect_throw("特徴数0", [&] { static_cast<void>(RandomForest::train(no_feature, RandomForestParams{})); });

    TrainingSet short_features = train;
    short_features.features.pop_back();
    expect_throw("特徴の個数不一致",
                 [&] { static_cast<void>(RandomForest::train(short_features, RandomForestParams{})); });

    TrainingSet short_groups = train;
    short_groups.group_ids.pop_back();
    expect_throw("対局識別子の個数不一致",
                 [&] { static_cast<void>(RandomForest::train(short_groups, RandomForestParams{})); });

    TrainingSet nan_target = train;
    nan_target.targets[0] = std::numeric_limits<double>::quiet_NaN();
    expect_throw("目的値が有限でない",
                 [&] { static_cast<void>(RandomForest::train(nan_target, RandomForestParams{})); });

    RandomForestParams no_tree;
    no_tree.trees = 0;
    expect_throw("木の本数0", [&] { static_cast<void>(RandomForest::train(train, no_tree)); });

    RandomForestParams small_split;
    small_split.min_samples_split = 1;
    expect_throw("分割の下限が1", [&] { static_cast<void>(RandomForest::train(train, small_split)); });

    const RandomForest forest = RandomForest::train(train, RandomForestParams{});
    const std::vector<double> wrong_size(kFeatureCount + 1, 0.0);
    expect_throw("予測の特徴数不一致", [&] { static_cast<void>(forest.predict(wrong_size)); });
    const std::vector<double> nan_feature(kFeatureCount, std::numeric_limits<double>::quiet_NaN());
    expect_throw("予測の値が有限でない", [&] { static_cast<void>(forest.predict(nan_feature)); });

    const std::string text = serialize_random_forest(forest);
    std::string wrong_version = text;
    wrong_version.replace(wrong_version.find(" 1\n"), 3, " 2\n");
    expect_throw("保存形式のバージョン違い", [&] { static_cast<void>(deserialize_random_forest(wrong_version)); });
    expect_throw("途中で切れた保存形式",
                 [&] { static_cast<void>(deserialize_random_forest(text.substr(0, text.size() / 2))); });

    std::string bad_child = text;
    const std::size_t split_at = bad_child.find("split ");
    assert(split_at != std::string::npos);
    const std::size_t line_end = bad_child.find('\n', split_at);
    bad_child.replace(split_at, line_end - split_at, "split 0 0.5 0 1 0.0");
    expect_throw("子の添字が親以下", [&] { static_cast<void>(deserialize_random_forest(bad_child)); });
}

} // namespace

int main() {
    Lcg rng;
    const TrainingSet train = make_dataset(kTrainGames, 0, rng);
    const TrainingSet heldout = make_dataset(kTestGames, kTrainGames, rng);

    test_determinism(train);
    test_forest_vs_single_tree(train, heldout);
    test_serialization(RandomForest::train(train, RandomForestParams{}), heldout);
    test_structure_rules(train);
    test_invalid_inputs(train);
    std::printf("pure_random_forest_test: OK\n");
    return 0;
}
