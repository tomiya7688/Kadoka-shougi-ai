#include "kadoka/decision_tree/decision_tree.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::decision_tree {

namespace {

// 保存形式の名前（#476 の v1）
constexpr const char* kFormatName = "decision_tree v1";

// 分岐の利得がこの値以下なら分岐しない（浮動小数点の誤差で分岐しないため）
constexpr double kMinGain = 1e-12;

// 木の深さの上限（配列の大きさが爆発しないための安全上限）
constexpr int kMaxDepthLimit = 30;

/*
{
  "責務": { "validate_dataset": "学習・検証データの件数・特徴の幅・目標値を検証する" },
  "処理": [
    "features・targets・groups の件数が一致するかを調べる",
    "全行の特徴数が同じか、特徴が無限大を含まないかを調べる",
    "目標値が有限で [-1, 1] に入るかを調べる"
  ],
  "引数": { "data": "検証するデータ" },
  "戻り値": { "なし": "不正なら例外を送出する" },
  "エラー": { "std::invalid_argument": "件数・幅・値が不正" }
}
*/
void validate_dataset(const Dataset& data) {
    if (data.features.size() != data.targets.size() || data.groups.size() != data.targets.size()) {
        throw std::invalid_argument("decision tree dataset sizes differ");
    }
    if (data.features.empty()) {
        return;
    }
    const std::size_t width = data.features.front().size();
    for (std::size_t row = 0; row < data.features.size(); ++row) {
        if (data.features[row].size() != width) {
            throw std::invalid_argument("decision tree feature width differs between rows");
        }
        for (double value : data.features[row]) {
            if (std::isinf(value)) {
                throw std::invalid_argument("decision tree feature must not be infinite");
            }
        }
        const double target = data.targets[row];
        if (!std::isfinite(target) || target < -1.0 || target > 1.0) {
            throw std::invalid_argument("decision tree target must be finite and within [-1, 1]");
        }
    }
}

/*
{
  "責務": { "Split": "1 つの分岐候補の結果を保持する" },
  "フィールド": {
    "found": "候補が見つかったか",
    "feature": "分岐に使う特徴の index",
    "threshold": "閾値。x <= 閾値 を左へ送る",
    "missing_left": "欠損を左へ送るか",
    "gain": "平方和の減少量"
  }
}
*/
struct Split {
    bool found{false};
    int feature{-1};
    double threshold{0.0};
    bool missing_left{false};
    double gain{0.0};
};

/*
{
  "責務": { "is_valid_child_index": "子の index が親より後ろで範囲内かを調べる" },
  "引数": { "child": "子の index（-1 は葉）", "parent": "親の index", "count": "ノード数" },
  "戻り値": { "valid": "範囲内なら true" }
}
*/
bool is_valid_child_index(int child, std::size_t parent, std::size_t count) {
    return child > static_cast<int>(parent) && static_cast<std::size_t>(child) < count;
}

} // namespace

/*
{
  "責務": { "fit": "行の部分集合から CART 回帰木を学習する" },
  "処理": [
    "データと引数を検証し、行の index を複製して木を作る",
    "根のノードから build で再帰的に分岐を作る"
  ],
  "引数": { "data": "学習データ", "rows": "学習に使う行", "params": "木の上限" },
  "戻り値": { "tree": "学習済みの木" },
  "副作用": { "なし": "data と rows は変更しない" },
  "エラー": { "std::invalid_argument": "行が空・範囲外・重複、データ不正、または params が不正" }
}
*/
DecisionTree DecisionTree::fit(const Dataset& data, std::span<const std::size_t> rows, const TreeParams& params) {
    validate_dataset(data);
    if (params.max_depth < 0 || params.max_depth > kMaxDepthLimit) {
        throw std::invalid_argument("decision tree max_depth is out of range");
    }
    if (params.min_samples_leaf < 1) {
        throw std::invalid_argument("decision tree min_samples_leaf must be at least 1");
    }
    if (rows.empty()) {
        throw std::invalid_argument("decision tree needs at least one training row");
    }
    std::vector<bool> used(data.targets.size(), false);
    for (std::size_t row : rows) {
        if (row >= data.targets.size() || used[row]) {
            throw std::invalid_argument("decision tree row index is out of range or duplicated");
        }
        used[row] = true;
    }

    DecisionTree tree;
    tree.feature_count_ = data.features.front().size();
    std::vector<std::size_t> work(rows.begin(), rows.end());
    tree.build(data, work, 0, params);
    return tree;
}

/*
{
  "責務": { "build": "行の部分集合から再帰的にノードを作り、そのノード index を返す" },
  "処理": [
    "ノードを葉として作り、行の目標値の平均を入れる",
    "深さが上限に達するか件数が足りなければ葉のまま返す",
    "各特徴の隣接中点を閾値候補にし、欠損は件数の多い側へ送って利得を調べる",
    "最大利得の分岐で行を左右に分け、子を再帰的に作って内部ノードにする"
  ],
  "引数": {
    "data": "学習データ",
    "rows": "このノードに属する行（分割時に作り直す）",
    "depth": "このノードの深さ",
    "params": "木の上限"
  },
  "戻り値": { "index": "作ったノードの index" },
  "補足": ["定数特徴は隣接する値が無いため候補にならない。同点は特徴番号と閾値の小さい方を選ぶ"]
}
*/
std::size_t DecisionTree::build(const Dataset& data, std::vector<std::size_t>& rows, int depth,
                                const TreeParams& params) {
    const std::size_t index = feature_.size();
    double total_sum = 0.0;
    for (std::size_t row : rows) {
        total_sum += data.targets[row];
    }
    const std::size_t count = rows.size();
    feature_.push_back(-1);
    threshold_.push_back(0.0);
    left_.push_back(-1);
    right_.push_back(-1);
    value_.push_back(total_sum / static_cast<double>(count));
    missing_left_.push_back(0);

    const auto min_leaf = static_cast<std::size_t>(params.min_samples_leaf);
    if (depth >= params.max_depth || count < 2 * min_leaf) {
        return index;
    }

    Split best;
    const double total_square = total_sum * total_sum / static_cast<double>(count);
    std::vector<std::pair<double, std::size_t>> known; // (特徴値, 行) の有限値の並び
    for (std::size_t feature = 0; feature < feature_count_; ++feature) {
        known.clear();
        double missing_sum = 0.0;
        std::size_t missing_count = 0;
        for (std::size_t row : rows) {
            const double value = data.features[row][feature];
            if (std::isnan(value)) {
                missing_sum += data.targets[row];
                ++missing_count;
            } else {
                known.emplace_back(value, row);
            }
        }
        std::sort(known.begin(), known.end());
        double known_sum = 0.0;
        for (const auto& entry : known) {
            known_sum += data.targets[entry.second];
        }

        double left_sum = 0.0;
        std::size_t left_known = 0;
        for (std::size_t i = 0; i + 1 < known.size(); ++i) {
            left_sum += data.targets[known[i].second];
            ++left_known;
            const double low = known[i].first;
            const double high = known[i + 1].first;
            if (!(low < high)) {
                continue;
            }
            const std::size_t right_known = known.size() - left_known;
            const double right_known_sum = known_sum - left_sum;
            // 欠損は既知の件数が多い側へ送る（同数なら左）
            const bool missing_left = left_known >= right_known;
            const std::size_t left_count = left_known + (missing_left ? missing_count : 0);
            const std::size_t right_count = right_known + (missing_left ? 0 : missing_count);
            if (left_count < min_leaf || right_count < min_leaf) {
                continue;
            }
            const double left_total = left_sum + (missing_left ? missing_sum : 0.0);
            const double right_total = right_known_sum + (missing_left ? 0.0 : missing_sum);
            const double gain = left_total * left_total / static_cast<double>(left_count) +
                                right_total * right_total / static_cast<double>(right_count) - total_square;
            if (gain > best.gain && gain > kMinGain) {
                double threshold = low + (high - low) / 2.0;
                if (!(threshold >= low && threshold < high)) {
                    threshold = low;
                }
                best.found = true;
                best.feature = static_cast<int>(feature);
                best.threshold = threshold;
                best.missing_left = missing_left;
                best.gain = gain;
            }
        }
    }
    if (!best.found) {
        return index;
    }

    std::vector<std::size_t> left_rows;
    std::vector<std::size_t> right_rows;
    for (std::size_t row : rows) {
        const double value = data.features[row][static_cast<std::size_t>(best.feature)];
        const bool go_left = std::isnan(value) ? best.missing_left : value <= best.threshold;
        (go_left ? left_rows : right_rows).push_back(row);
    }
    rows.clear();
    rows.shrink_to_fit();

    const std::size_t left = build(data, left_rows, depth + 1, params);
    const std::size_t right = build(data, right_rows, depth + 1, params);
    feature_[index] = best.feature;
    threshold_[index] = best.threshold;
    left_[index] = static_cast<int>(left);
    right_[index] = static_cast<int>(right);
    missing_left_[index] = best.missing_left ? 1 : 0;
    return index;
}

/*
{
  "責務": { "predict": "特徴ベクトルから葉の予測値を返す" },
  "処理": ["根から葉まで、閾値と欠損の向きに従って分岐をたどる"],
  "引数": { "features": "特徴ベクトル（学習時と同じ件数）" },
  "戻り値": { "value": "葉の予測値 [-1, 1]" },
  "エラー": { "std::logic_error": "木が空", "std::invalid_argument": "特徴の件数が一致しない" }
}
*/
double DecisionTree::predict(std::span<const double> features) const {
    if (feature_.empty()) {
        throw std::logic_error("decision tree is empty");
    }
    if (features.size() != feature_count_) {
        throw std::invalid_argument("decision tree feature count differs from training");
    }
    std::size_t node = 0;
    while (feature_[node] >= 0) {
        const double value = features[static_cast<std::size_t>(feature_[node])];
        const bool go_left = std::isnan(value) ? missing_left_[node] != 0 : value <= threshold_[node];
        node = static_cast<std::size_t>(go_left ? left_[node] : right_[node]);
    }
    return value_[node];
}

/*
{
  "責務": { "feature_count": "学習と予測で期待する特徴の件数を返す" },
  "戻り値": { "count": "特徴の件数。空の木は 0" }
}
*/
std::size_t DecisionTree::feature_count() const noexcept {
    return feature_count_;
}

/*
{
  "責務": { "node_count": "木のノード数（葉と内部ノードの合計）を返す" },
  "戻り値": { "count": "ノード数" }
}
*/
std::size_t DecisionTree::node_count() const noexcept {
    return feature_.size();
}

/*
{
  "責務": { "serialize": "木を配列形式のテキストにする（同じ木は同じテキストになる）" },
  "処理": [
    "形式名・特徴数・ノード数を 3 行に書く",
    "以降は 1 ノード 1 行で feature・threshold・left・right・missing_left・value を書く"
  ],
  "戻り値": { "text": "保存用のテキスト。数値は 17 桁で書く" }
}
*/
std::string DecisionTree::serialize() const {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << kFormatName << '\n' << feature_count_ << '\n' << feature_.size() << '\n';
    for (std::size_t i = 0; i < feature_.size(); ++i) {
        out << feature_[i] << ' ' << threshold_[i] << ' ' << left_[i] << ' ' << right_[i] << ' '
            << static_cast<int>(missing_left_[i]) << ' ' << value_[i] << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "parse": "serialize の出力から木を復元する" },
  "処理": [
    "形式名・件数を読み、件数が 0 なら不正とする",
    "各ノードの特徴・閾値・子の参照・欠損の向き・葉の値を検証する",
    "子の参照は親より後ろで、どのノードも親からちょうど 1 回だけ参照されることを確かめる"
  ],
  "引数": { "text": "serialize の出力" },
  "戻り値": { "tree": "復元した木" },
  "エラー": { "std::invalid_argument": "形式・件数・参照・値が不正" }
}
*/
DecisionTree DecisionTree::parse(const std::string& text) {
    std::istringstream in(text);
    std::string header;
    if (!std::getline(in, header) || header != kFormatName) {
        throw std::invalid_argument("decision tree format name is invalid");
    }
    std::size_t feature_count = 0;
    std::size_t node_count = 0;
    if (!(in >> feature_count >> node_count) || node_count == 0) {
        throw std::invalid_argument("decision tree header is invalid");
    }

    DecisionTree tree;
    tree.feature_count_ = feature_count;
    tree.feature_.reserve(node_count);
    for (std::size_t i = 0; i < node_count; ++i) {
        int feature = 0;
        double threshold = 0.0;
        int left = 0;
        int right = 0;
        int missing = 0;
        double value = 0.0;
        if (!(in >> feature >> threshold >> left >> right >> missing >> value)) {
            throw std::invalid_argument("decision tree node line is invalid");
        }
        if (!std::isfinite(value) || value < -1.0 || value > 1.0 || !std::isfinite(threshold)) {
            throw std::invalid_argument("decision tree node value is out of range");
        }
        if (missing != 0 && missing != 1) {
            throw std::invalid_argument("decision tree missing direction is invalid");
        }
        if (feature == -1) {
            if (left != -1 || right != -1) {
                throw std::invalid_argument("decision tree leaf must not have children");
            }
        } else {
            if (feature < 0 || static_cast<std::size_t>(feature) >= feature_count) {
                throw std::invalid_argument("decision tree feature index is out of range");
            }
            if (!is_valid_child_index(left, i, node_count) || !is_valid_child_index(right, i, node_count)) {
                throw std::invalid_argument("decision tree child index is invalid");
            }
        }
        tree.feature_.push_back(feature);
        tree.threshold_.push_back(feature == -1 ? 0.0 : threshold);
        tree.left_.push_back(left);
        tree.right_.push_back(right);
        tree.value_.push_back(value);
        tree.missing_left_.push_back(static_cast<std::uint8_t>(missing));
    }
    std::string rest;
    if (in >> rest) {
        throw std::invalid_argument("decision tree has trailing data");
    }

    // 各子はちょうど 1 つの親から参照され、根は参照されないこと
    std::vector<int> references(node_count, 0);
    for (std::size_t i = 0; i < node_count; ++i) {
        if (tree.feature_[i] >= 0) {
            ++references[static_cast<std::size_t>(tree.left_[i])];
            ++references[static_cast<std::size_t>(tree.right_[i])];
        }
    }
    if (references[0] != 0) {
        throw std::invalid_argument("decision tree root must not be a child");
    }
    for (std::size_t i = 1; i < node_count; ++i) {
        if (references[i] != 1) {
            throw std::invalid_argument("decision tree node must have exactly one parent");
        }
    }
    return tree;
}

/*
{
  "責務": { "mean_squared_error": "木の予測と目標値の平均二乗誤差を検証データで求める" },
  "処理": ["各行を予測し、目標値との差の二乗を合計して件数で割る"],
  "引数": { "tree": "評価する木", "data": "検証データ（1 行以上）" },
  "戻り値": { "mse": "平均二乗誤差" },
  "エラー": { "std::invalid_argument": "データが空、または件数が一致しない" }
}
*/
double mean_squared_error(const DecisionTree& tree, const Dataset& data) {
    validate_dataset(data);
    if (data.targets.empty()) {
        throw std::invalid_argument("validation dataset is empty");
    }
    double sum = 0.0;
    for (std::size_t row = 0; row < data.targets.size(); ++row) {
        const double diff = tree.predict(data.features[row]) - data.targets[row];
        sum += diff * diff;
    }
    return sum / static_cast<double>(data.targets.size());
}

/*
{
  "責務": { "fit_with_validation": "候補の深さ・葉の最小件数ごとに学習し、検証誤差が最小の木を選ぶ" },
  "処理": [
    "候補の並び順に全行で学習し、検証データの平均二乗誤差を求める",
    "誤差が最小の候補を選ぶ。同点は並びの先の候補を選ぶ"
  ],
  "引数": {
    "train": "学習データ（全行を使う）",
    "heldout": "検証データ（対局単位で train と分けたもの）",
    "grid": "候補の深さ・葉の最小件数の並び"
  },
  "戻り値": { "result": "選ばれた木・設定・検証誤差" },
  "エラー": { "std::invalid_argument": "grid が空、または学習・検証データが空か不正" }
}
*/
ValidationResult fit_with_validation(const Dataset& train, const Dataset& heldout, std::span<const TreeParams> grid) {
    if (grid.empty()) {
        throw std::invalid_argument("decision tree grid must not be empty");
    }
    if (heldout.targets.empty()) {
        throw std::invalid_argument("decision tree heldout dataset is empty");
    }
    std::vector<std::size_t> rows(train.targets.size());
    std::iota(rows.begin(), rows.end(), std::size_t{0});

    ValidationResult best;
    bool has_best = false;
    for (const TreeParams& params : grid) {
        DecisionTree tree = DecisionTree::fit(train, rows, params);
        const double mse = mean_squared_error(tree, heldout);
        if (!has_best || mse < best.heldout_mse) {
            best.tree = std::move(tree);
            best.params = params;
            best.heldout_mse = mse;
            has_best = true;
        }
    }
    return best;
}

} // namespace kadoka::shogi::decision_tree
