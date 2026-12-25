#include "kadoka/random_forest/random_forest.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::random_forest {

namespace {

/*
{
  "責務": { "SplitMix64": "seed から決まる 64 bit 乱数列を作る。処理系の分布関数に依存しない" },
  "処理": ["SplitMix64 の定数で状態を進め、混合して返す"],
  "フィールド": { "state_": "内部状態" },
  "補足": [
    "std::uniform_int_distribution などを使わないため、同じ seed なら全環境で同じ列になる",
    "剰余による添字の偏りは木の本数と特徴数の範囲では無視できる"
  ]
}
*/
class SplitMix64 {
  public:
    /*
    {
      "責務": { "SplitMix64": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "状態": "内部状態を seed にする" }
    }
    */
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": { "next": "次の 64 bit の乱数を返す" },
      "処理": ["黄金比の定数を足してから、2 段の乗算と xor で混合する"],
      "戻り値": { "value": "一様に近い 64 bit 整数" },
      "副作用": { "状態": "内部状態を 1 つ進める" }
    }
    */
    [[nodiscard]] std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /*
    {
      "責務": { "next_index": "[0, count) の添字を返す" },
      "引数": { "count": "添字の個数。0 は呼び出し側の不正" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "状態": "内部状態を 1 つ進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        return static_cast<std::size_t>(next() % count);
    }

  private:
    std::uint64_t state_;
};

/*
{
  "責務": { "is_finite_all": "値の並びがすべて有限かを判定する" },
  "引数": { "values": "判定する値の並び" },
  "戻り値": { "ok": "すべて有限なら true" },
  "副作用": { "状態": "なし" }
}
*/
bool is_finite_all(const std::vector<double>& values) {
    return std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); });
}

/*
{
  "責務": { "mean_of": "指定行の目的値の平均を求める" },
  "処理": ["目的値を足し、件数で割る"],
  "引数": {
    "targets": "目的値の並び",
    "rows": "平均を取る行の添字（空でないこと）"
  },
  "戻り値": { "mean": "平均値" },
  "副作用": { "状態": "なし" }
}
*/
double mean_of(const std::vector<double>& targets, const std::vector<std::size_t>& rows) {
    double sum = 0.0;
    for (std::size_t row : rows) {
        sum += targets[row];
    }
    return sum / static_cast<double>(rows.size());
}

/*
{
  "責務": { "TreeBuilder": "1本の木を、対局単位の標本から再帰的に作る" },
  "処理": [
    "ノードごとに、特徴の部分集合から分散減少が最大の分割を探す",
    "分割できなければ、平均値の葉にする"
  ],
  "フィールド": {
    "data_": "学習データ",
    "params_": "学習の設定",
    "rng_": "この木の乱数列",
    "nodes_": "森全体のノード配列（この木の部分を末尾に追加する）"
  },
  "補足": [
    "子は親より後に追加されるため、子の添字は親より大きい",
    "分割の閾値は隣り合う値の中点で、中点が右の値に一致する時は左の値を使う"
  ]
}
*/
class TreeBuilder {
  public:
    /*
    {
      "責務": { "TreeBuilder": "学習データ・設定・乱数列・出力先を受けて木の作成を準備する" },
      "引数": {
        "data": "学習データ",
        "params": "学習の設定",
        "rng": "この木の乱数列",
        "nodes": "森全体のノード配列"
      },
      "副作用": { "状態": "参照を保持する" }
    }
    */
    TreeBuilder(const TrainingSet& data, const RandomForestParams& params, SplitMix64& rng,
                std::vector<TreeNode>& nodes)
        : data_(data), params_(params), rng_(rng), nodes_(nodes) {}

    /*
    {
      "責務": { "build": "指定の標本から部分木を作り、その根の添字を返す" },
      "処理": [
        "根の場所を先に確保する",
        "深さ・件数の上限に達した時、または分割で利得が出ない時は葉にする",
        "分割する時は左右の子を再帰で作り、根を分割ノードとして書き直す"
      ],
      "引数": {
        "rows": "この部分木の標本（対局単位の bootstrap で重複を含む）",
        "depth": "根の深さ"
      },
      "戻り値": { "index": "部分木の根の添字" },
      "副作用": { "状態": "nodes_ に新しいノードを追加する。乱数列を進める" }
    }
    */
    [[nodiscard]] std::uint32_t build(const std::vector<std::size_t>& rows, std::size_t depth) {
        const auto index = static_cast<std::uint32_t>(nodes_.size());
        nodes_.push_back(TreeNode{});
        const double mean = mean_of(data_.targets, rows);
        nodes_[index].value = mean;
        if (depth >= params_.max_depth || rows.size() < params_.min_samples_split) {
            return index;
        }
        const std::optional<Split> split = find_best_split(rows);
        if (!split) {
            return index;
        }
        std::vector<std::size_t> left_rows;
        std::vector<std::size_t> right_rows;
        for (std::size_t row : rows) {
            if (value_at(row, split->feature) <= split->threshold) {
                left_rows.push_back(row);
            } else {
                right_rows.push_back(row);
            }
        }
        const std::uint32_t left = build(left_rows, depth + 1);
        const std::uint32_t right = build(right_rows, depth + 1);
        TreeNode& node = nodes_[index];
        node.is_leaf = false;
        node.feature = static_cast<std::uint32_t>(split->feature);
        node.threshold = split->threshold;
        node.left = left;
        node.right = right;
        return index;
    }

  private:
    /*
    {
      "責務": { "Split": "分割の特徴・閾値を保持する" },
      "フィールド": {
        "feature": "分割に使う特徴の添字",
        "threshold": "分割の閾値"
      }
    }
    */
    struct Split {
        std::size_t feature{0};
        double threshold{0.0};
    };

    /*
    {
      "責務": { "value_at": "指定行・特徴の値を返す" },
      "引数": {
        "row": "行の添字",
        "feature": "特徴の添字"
      },
      "戻り値": { "value": "特徴の値" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double value_at(std::size_t row, std::size_t feature) const {
        return data_.features[row * data_.feature_count + feature];
    }

    /*
    {
      "責務": { "find_best_split": "特徴の部分集合から、平方和の減少（分散減少）が最大の分割を探す" },
      "処理": [
        "特徴の添字を部分 Fisher-Yates で floor(sqrt(特徴数)) 個（1 以上）選ぶ",
        "選んだ特徴ごとに値と目的値の組を並べ、値の境界で左右の平方和を比べる",
        "同じ利得なら先に見つけた分割を残す"
      ],
      "引数": { "rows": "ノードの標本" },
      "戻り値": { "split": "利得が正の分割。なければ空" },
      "副作用": { "状態": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::optional<Split> find_best_split(const std::vector<std::size_t>& rows) {
        const std::size_t feature_count = data_.feature_count;
        const auto root_count = static_cast<std::size_t>(std::floor(std::sqrt(static_cast<double>(feature_count))));
        const std::size_t candidate_count = std::max<std::size_t>(1, root_count);

        std::vector<std::size_t> features(feature_count);
        std::iota(features.begin(), features.end(), std::size_t{0});
        for (std::size_t i = 0; i < candidate_count; ++i) {
            const std::size_t j = i + rng_.next_index(feature_count - i);
            std::swap(features[i], features[j]);
        }

        double total = 0.0;
        for (std::size_t row : rows) {
            total += data_.targets[row];
        }
        const auto count = static_cast<double>(rows.size());
        const double base = total * total / count;
        constexpr double kMinGain = 1e-12;
        double best_gain = kMinGain;
        std::optional<Split> best;

        std::vector<std::pair<double, double>> pairs;
        pairs.reserve(rows.size());
        for (std::size_t c = 0; c < candidate_count; ++c) {
            const std::size_t feature = features[c];
            pairs.clear();
            for (std::size_t row : rows) {
                pairs.emplace_back(value_at(row, feature), data_.targets[row]);
            }
            std::sort(pairs.begin(), pairs.end());

            double left_sum = 0.0;
            for (std::size_t i = 0; i + 1 < pairs.size(); ++i) {
                left_sum += pairs[i].second;
                if (pairs[i].first == pairs[i + 1].first) {
                    continue;
                }
                const auto left_count = static_cast<double>(i + 1);
                const auto right_count = count - left_count;
                const double right_sum = total - left_sum;
                const double gain = left_sum * left_sum / left_count + right_sum * right_sum / right_count - base;
                if (gain > best_gain) {
                    best_gain = gain;
                    double threshold = pairs[i].first / 2.0 + pairs[i + 1].first / 2.0;
                    if (threshold >= pairs[i + 1].first || threshold < pairs[i].first) {
                        threshold = pairs[i].first;
                    }
                    best = Split{feature, threshold};
                }
            }
        }
        return best;
    }

    const TrainingSet& data_;
    const RandomForestParams& params_;
    SplitMix64& rng_;
    std::vector<TreeNode>& nodes_;
};

/*
{
  "責務": { "group_rows": "学習データを対局単位に分け、対局識別子の昇順の行一覧を作る" },
  "処理": ["対局識別子ごとに行の添字を集め、識別子の昇順に並べる"],
  "引数": { "data": "学習データ" },
  "戻り値": { "groups": "対局ごとの行の添字の一覧" },
  "副作用": { "状態": "なし" }
}
*/
std::vector<std::vector<std::size_t>> group_rows(const TrainingSet& data) {
    std::map<std::uint64_t, std::vector<std::size_t>> by_group;
    for (std::size_t row = 0; row < data.row_count(); ++row) {
        by_group[data.group_ids[row]].push_back(row);
    }
    std::vector<std::vector<std::size_t>> groups;
    groups.reserve(by_group.size());
    for (auto& entry : by_group) {
        groups.push_back(std::move(entry.second));
    }
    return groups;
}

/*
{
  "責務": { "draw_bootstrap": "対局単位の bootstrap 標本を作る" },
  "処理": [
    "対局の件数と同じ回数、対局を一様に復元抽出する",
    "抽出した対局の全行を標本に追加する"
  ],
  "引数": {
    "groups": "対局ごとの行の添字の一覧",
    "rng": "この木の乱数列"
  },
  "戻り値": { "rows": "標本の行の添字（重複を含む）" },
  "副作用": { "状態": "乱数列を進める" }
}
*/
std::vector<std::size_t> draw_bootstrap(const std::vector<std::vector<std::size_t>>& groups, SplitMix64& rng) {
    std::vector<std::size_t> rows;
    for (std::size_t draw = 0; draw < groups.size(); ++draw) {
        const auto& chosen = groups[rng.next_index(groups.size())];
        rows.insert(rows.end(), chosen.begin(), chosen.end());
    }
    return rows;
}

/*
{
  "責務": { "validate_training_set": "学習データと設定の形と値を検証する" },
  "処理": [
    "特徴数・行数・木の本数・分割の下限を確かめる",
    "特徴・目的値の有限性と、配列の長さを確かめる"
  ],
  "引数": {
    "data": "学習データ",
    "params": "学習の設定"
  },
  "戻り値": { "ok": "検証に通れば何も返さない" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "不正な入力のとき" }
}
*/
void validate_training_set(const TrainingSet& data, const RandomForestParams& params) {
    if (data.feature_count == 0) {
        throw std::invalid_argument("random_forest: 特徴数は 1 以上が必要です");
    }
    if (data.row_count() == 0) {
        throw std::invalid_argument("random_forest: 学習データが空です");
    }
    if (data.features.size() != data.row_count() * data.feature_count) {
        throw std::invalid_argument("random_forest: 特徴の個数が 行数 × 特徴数 と一致しません");
    }
    if (data.group_ids.size() != data.row_count()) {
        throw std::invalid_argument("random_forest: 対局識別子の個数が行数と一致しません");
    }
    if (!is_finite_all(data.features) || !is_finite_all(data.targets)) {
        throw std::invalid_argument("random_forest: 特徴または目的値に有限でない値があります");
    }
    if (params.trees == 0) {
        throw std::invalid_argument("random_forest: 木の本数は 1 以上が必要です");
    }
    if (params.min_samples_split < 2) {
        throw std::invalid_argument("random_forest: min_samples_split は 2 以上が必要です");
    }
}

/*
{
  "責務": { "require_format": "読み込んだトークンが期待した見出しか確かめる" },
  "引数": {
    "in": "読み込み元",
    "expected": "期待する見出し"
  },
  "戻り値": { "ok": "一致すれば何も返さない" },
  "副作用": { "状態": "入力を1トークン進める" },
  "エラー": { "std::invalid_argument": "読めない、または一致しないとき" }
}
*/
void require_format(std::istringstream& in, const std::string& expected) {
    std::string token;
    if (!(in >> token) || token != expected) {
        throw std::invalid_argument("random_forest: 形式が不正です（期待: " + expected + "）");
    }
}

} // namespace

/*
{
  "責務": { "row_count": "学習データの行数を返す" },
  "処理": ["目的値の個数を行数とする"],
  "戻り値": { "count": "行数" }
}
*/
std::size_t TrainingSet::row_count() const noexcept {
    return targets.size();
}

/*
{
  "責務": { "RandomForest": "検証済みの部品から森を作る" },
  "引数": {
    "feature_count": "特徴数",
    "nodes": "全木のノード配列",
    "roots": "各木の根の添字"
  }
}
*/
RandomForest::RandomForest(std::size_t feature_count, std::vector<TreeNode> nodes, std::vector<std::uint32_t> roots)
    : feature_count_(feature_count), nodes_(std::move(nodes)), roots_(std::move(roots)) {}

/*
{
  "責務": { "train": "学習データから森を作る" },
  "処理": [
    "入力と設定を検証する",
    "seed から木ごとの乱数の種を順に作る",
    "各木は対局単位の bootstrap 標本で学習し、根の添字を記録する"
  ],
  "引数": {
    "data": "学習データ",
    "params": "学習の設定"
  },
  "戻り値": { "forest": "学習した森" },
  "エラー": { "std::invalid_argument": "不正な入力のとき" }
}
*/
RandomForest RandomForest::train(const TrainingSet& data, const RandomForestParams& params) {
    validate_training_set(data, params);
    const auto groups = group_rows(data);
    SplitMix64 seeder(params.seed);
    std::vector<TreeNode> nodes;
    std::vector<std::uint32_t> roots;
    roots.reserve(params.trees);
    for (std::size_t t = 0; t < params.trees; ++t) {
        SplitMix64 rng(seeder.next());
        const std::vector<std::size_t> bag = draw_bootstrap(groups, rng);
        TreeBuilder builder(data, params, rng, nodes);
        roots.push_back(builder.build(bag, 0));
    }
    return RandomForest(data.feature_count, std::move(nodes), std::move(roots));
}

/*
{
  "責務": { "from_parts": "保存された配列から森を復元し、構造を検証する" },
  "処理": [
    "根と子の添字が範囲内で、子が親より大きいことを確かめる",
    "分割の特徴添字と値の有限性を確かめる"
  ],
  "引数": {
    "feature_count": "特徴数",
    "nodes": "全木のノード配列",
    "roots": "各木の根の添字"
  },
  "戻り値": { "forest": "復元した森" },
  "エラー": { "std::invalid_argument": "構造が不正なとき" }
}
*/
RandomForest RandomForest::from_parts(std::size_t feature_count, std::vector<TreeNode> nodes,
                                      std::vector<std::uint32_t> roots) {
    if (feature_count == 0 || roots.empty() || nodes.empty()) {
        throw std::invalid_argument("random_forest: 特徴数・木・ノードは空にできません");
    }
    for (std::uint32_t root : roots) {
        if (root >= nodes.size()) {
            throw std::invalid_argument("random_forest: 根の添字が範囲外です");
        }
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const TreeNode& node = nodes[i];
        if (!std::isfinite(node.value)) {
            throw std::invalid_argument("random_forest: ノードの値が有限ではありません");
        }
        if (node.is_leaf) {
            continue;
        }
        if (node.feature >= feature_count || !std::isfinite(node.threshold)) {
            throw std::invalid_argument("random_forest: 分割の特徴または閾値が不正です");
        }
        if (node.left <= i || node.right <= i || node.left >= nodes.size() || node.right >= nodes.size()) {
            throw std::invalid_argument("random_forest: 子の添字が不正です");
        }
    }
    return RandomForest(feature_count, std::move(nodes), std::move(roots));
}

/*
{
  "責務": { "predict": "1つの局面の特徴から、森の平均予測と母分散を返す" },
  "処理": [
    "特徴数と有限性を確かめる",
    "各木の根から葉まで閾値で進み、葉の値を集める",
    "平均と母分散を求める"
  ],
  "引数": { "features": "特徴の値" },
  "戻り値": { "prediction": "平均と母分散" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "特徴数が違う、または値が有限でないとき" }
}
*/
Prediction RandomForest::predict(std::span<const double> features) const {
    if (features.size() != feature_count_) {
        throw std::invalid_argument("random_forest: 特徴数が学習時と一致しません");
    }
    for (double value : features) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("random_forest: 特徴の値が有限ではありません");
        }
    }
    std::vector<double> leaf_values;
    leaf_values.reserve(roots_.size());
    for (std::uint32_t root : roots_) {
        std::uint32_t index = root;
        while (!nodes_[index].is_leaf) {
            const TreeNode& node = nodes_[index];
            index = features[node.feature] <= node.threshold ? node.left : node.right;
        }
        leaf_values.push_back(nodes_[index].value);
    }
    const auto count = static_cast<double>(leaf_values.size());
    double sum = 0.0;
    for (double value : leaf_values) {
        sum += value;
    }
    const double mean = sum / count;
    double squared = 0.0;
    for (double value : leaf_values) {
        squared += (value - mean) * (value - mean);
    }
    return Prediction{mean, squared / count};
}

/*
{
  "責務": { "feature_count": "予測に必要な特徴数を返す" },
  "戻り値": { "count": "特徴数" }
}
*/
std::size_t RandomForest::feature_count() const noexcept {
    return feature_count_;
}

/*
{
  "責務": { "tree_count": "森の木の本数を返す" },
  "戻り値": { "count": "木の本数" }
}
*/
std::size_t RandomForest::tree_count() const noexcept {
    return roots_.size();
}

/*
{
  "責務": { "nodes": "全木のノード配列を読み取り専用で返す" },
  "戻り値": { "nodes": "連結したノード配列" }
}
*/
const std::vector<TreeNode>& RandomForest::nodes() const noexcept {
    return nodes_;
}

/*
{
  "責務": { "roots": "各木の根の添字を読み取り専用で返す" },
  "戻り値": { "roots": "木ごとの根の添字" }
}
*/
const std::vector<std::uint32_t>& RandomForest::roots() const noexcept {
    return roots_;
}

/*
{
  "責務": { "serialize_random_forest": "森をバージョン付きテキストへ変換する" },
  "処理": [
    "バージョン・特徴数・根の一覧・ノード数を見出し付きで出力する",
    "各ノードを葉または分割の行として、実数は往復で同じ値に戻る桁数で書く"
  ],
  "引数": { "forest": "直列化する森" },
  "戻り値": { "text": "UTF-8 のテキスト" }
}
*/
std::string serialize_random_forest(const RandomForest& forest) {
    std::ostringstream out;
    out.precision(std::numeric_limits<double>::max_digits10);
    out << "kadoka_random_forest " << kRandomForestSchemaVersion << '\n';
    out << "feature_count " << forest.feature_count() << '\n';
    out << "roots " << forest.roots().size();
    for (std::uint32_t root : forest.roots()) {
        out << ' ' << root;
    }
    out << '\n';
    out << "nodes " << forest.nodes().size() << '\n';
    for (const TreeNode& node : forest.nodes()) {
        if (node.is_leaf) {
            out << "leaf " << node.value << '\n';
        } else {
            out << "split " << node.feature << ' ' << node.threshold << ' ' << node.left << ' ' << node.right << ' '
                << node.value << '\n';
        }
    }
    return out.str();
}

/*
{
  "責務": { "deserialize_random_forest": "バージョン付きテキストから森を復元する" },
  "処理": [
    "バージョンと各項目の見出しを確かめる",
    "ノードを読み、RandomForest::from_parts で構造を検証する"
  ],
  "引数": { "text": "serialize_random_forest の出力" },
  "戻り値": { "forest": "復元した森" },
  "エラー": { "std::invalid_argument": "バージョンの違い、形式の不正、構造の不正のとき" }
}
*/
RandomForest deserialize_random_forest(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::uint32_t version = 0;
    require_format(in, "kadoka_random_forest");
    if (!(in >> version) || version != kRandomForestSchemaVersion) {
        throw std::invalid_argument("random_forest: 保存形式のバージョンが対応していません");
    }
    std::size_t feature_count = 0;
    require_format(in, "feature_count");
    if (!(in >> feature_count)) {
        throw std::invalid_argument("random_forest: 特徴数を読めません");
    }
    std::size_t root_count = 0;
    require_format(in, "roots");
    if (!(in >> root_count)) {
        throw std::invalid_argument("random_forest: 木の本数を読めません");
    }
    std::vector<std::uint32_t> roots(root_count);
    for (auto& root : roots) {
        if (!(in >> root)) {
            throw std::invalid_argument("random_forest: 根の添字を読めません");
        }
    }
    std::size_t node_count = 0;
    require_format(in, "nodes");
    if (!(in >> node_count)) {
        throw std::invalid_argument("random_forest: ノード数を読めません");
    }
    std::vector<TreeNode> nodes(node_count);
    for (auto& node : nodes) {
        std::string kind;
        if (!(in >> kind)) {
            throw std::invalid_argument("random_forest: ノードを読めません");
        }
        if (kind == "leaf") {
            node.is_leaf = true;
            if (!(in >> node.value)) {
                throw std::invalid_argument("random_forest: 葉の値を読めません");
            }
        } else if (kind == "split") {
            node.is_leaf = false;
            if (!(in >> node.feature >> node.threshold >> node.left >> node.right >> node.value)) {
                throw std::invalid_argument("random_forest: 分割ノードを読めません");
            }
        } else {
            throw std::invalid_argument("random_forest: ノードの種類が不正です");
        }
    }
    return RandomForest::from_parts(feature_count, std::move(nodes), std::move(roots));
}

} // namespace kadoka::shogi::random_forest
