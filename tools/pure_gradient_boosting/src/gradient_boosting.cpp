#include "kadoka/gradient_boosting/gradient_boosting.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::gradient_boosting {
namespace {

/*
{
  "責務": { "kMinGain": "分岐の二乗誤差減少がこの値以下なら分岐しない（#478、絶対値の暫定閾値）" },
  "補足": ["Issue #478 の暫定 preset。単位は目標値の二乗"]
}
*/
constexpr double kMinGain = 1e-12;

/*
{
  "責務": { "kMinImprovement": "検証 MSE の改善とみなす最小の差（#478、絶対値の暫定閾値）" },
  "補足": ["Issue #478 の暫定 preset。微小な丸め誤差で改善と誤認しないため"]
}
*/
constexpr double kMinImprovement = 1e-12;

/*
{
  "責務": { "kMaxCount": "テキストから読む件数（特徴数・木数・節数）の上限。超える件数は拒否する（#559、暫定の上限）" },
  "補足": ["巨大な件数による過大な確保と例外の混在を防ぐ。Issue #559 の暫定 preset"]
}
*/
constexpr std::size_t kMaxCount = 1000000;

/*
{
  "責務": { "kFormatHeader": "serialize の先頭行。形式名と版を表す" }
}
*/
constexpr const char* kFormatHeader = "kadoka_gradient_boosting v1";

/*
{
  "責務": { "require_finite": "値が有限であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラー文に使う名前" },
  "エラー": { "std::invalid_argument": "値が NaN または無限大" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値であること");
    }
}

/*
{
  "責務": { "require_learning_rate": "shrinkage η が (0, 1] の有限値であることを確かめる" },
  "引数": { "learning_rate": "確かめる η" },
  "エラー": { "std::invalid_argument": "η が範囲外" }
}
*/
void require_learning_rate(double learning_rate) {
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0 || learning_rate > 1.0) {
        throw std::invalid_argument("learning_rate は (0, 1] の値であること");
    }
}

/*
{
  "責務": { "validate_tree": "木の節の添字と特徴番号が範囲内で、子が親より後ろにあることを確かめる" },
  "処理": ["子の添字が親より大きいことを求め、辿りが必ず終わるようにする"],
  "引数": { "tree": "確かめる木", "feature_count": "特徴の次元数" },
  "エラー": { "std::invalid_argument": "節が空、または添字・特徴番号が範囲外" }
}
*/
void validate_tree(const RegressionTree& tree, std::size_t feature_count) {
    if (tree.nodes.empty()) {
        throw std::invalid_argument("木の節が空である");
    }
    for (std::size_t index = 0; index < tree.nodes.size(); ++index) {
        const RegressionTree::Node& node = tree.nodes[index];
        if (node.leaf) {
            continue;
        }
        if (node.feature >= feature_count) {
            throw std::invalid_argument("木の特徴番号が次元以上である");
        }
        const std::size_t size = tree.nodes.size();
        if (node.left <= index || node.left >= size || node.right <= index || node.right >= size) {
            throw std::invalid_argument("木の子の添字が範囲外、または親より前を指している");
        }
    }
}

/*
{
  "責務": { "parse_double": "文字列を hexfloat を含む実数へ変換する" },
  "引数": { "token": "変換する文字列" },
  "戻り値": { "value": "変換した有限値" },
  "エラー": { "std::invalid_argument": "数として読めない、または有限でない" }
}
*/
double parse_double(const std::string& token) {
    char* end = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    if (token.empty() || end != token.c_str() + token.size() || !std::isfinite(value)) {
        throw std::invalid_argument("実数の形式が不正である: " + token);
    }
    return value;
}

/*
{
  "責務": { "parse_count": "文字列を非負の件数へ変換する" },
  "引数": { "token": "変換する文字列" },
  "戻り値": { "count": "変換した件数" },
  "エラー": { "std::invalid_argument": "数字だけでない、または kMaxCount を超える" }
}
*/
std::size_t parse_count(const std::string& token) {
    if (token.empty() || token.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("件数の形式が不正である: " + token);
    }
    /* 桁ごとに読み、上限を超えた時点で拒否する。途中の値は kMaxCount の 10 倍以下に収まる */
    std::size_t value = 0;
    for (char digit : token) {
        value = value * 10 + static_cast<std::size_t>(digit - '0');
        if (value > kMaxCount) {
            throw std::invalid_argument("件数が上限を超えている: " + token);
        }
    }
    return value;
}

/*
{
  "責務": { "hex_text": "実数を %a の文字列にし、ビット単位で戻せる形にする" },
  "引数": { "value": "書き出す実数" },
  "戻り値": { "text": "hexfloat の文字列" }
}
*/
std::string hex_text(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%a", value);
    return buffer;
}

/*
{
  "責務": { "split_tokens": "1 行を空白で区切ったトークンの列にする" },
  "引数": { "line": "区切る行" },
  "戻り値": { "tokens": "トークンの列" }
}
*/
std::vector<std::string> split_tokens(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream in(line);
    std::string token;
    while (in >> token) {
        tokens.push_back(token);
    }
    return tokens;
}

/*
{
  "責務": { "mean_squared_error": "予測と目標値の平均二乗誤差を求める" },
  "引数": { "predicted": "予測値", "target": "目標値（予測と同じ長さであること）" },
  "戻り値": { "mse": "平均二乗誤差" }
}
*/
double mean_squared_error(const std::vector<double>& predicted, const std::vector<double>& target) {
    double sum = 0.0;
    for (std::size_t i = 0; i < target.size(); ++i) {
        const double diff = predicted[i] - target[i];
        sum += diff * diff;
    }
    return sum / static_cast<double>(target.size());
}

/*
{
  "責務": { "build_node": "行の集合から回帰木の節を再帰的に作り、作った節の添字を返す" },
  "処理": [
    "節の値を残差の平均にする",
    "深さ上限か最小葉サイズに達したら葉にする",
    "特徴ごとに区切りを調べ、二乗誤差の減少が最大のものを選ぶ（同点は先の特徴・小さい区切り）",
    "減少が閾値以下なら葉にする。分かれたら左右の行を再帰で作る"
  ],
  "引数": {
    "x": "訓練の特徴行列",
    "residual": "各行の残差",
    "rows": "この節に属する行の添字",
    "depth": "現在の深さ",
    "config": "木の深さと葉の最小数の設定",
    "feature_count": "特徴の次元数",
    "nodes": "節の配列（末尾へ追加する）"
  },
  "戻り値": { "index": "作った節の添字" }
}
*/
std::size_t build_node(const Matrix& x, const std::vector<double>& residual, const std::vector<std::size_t>& rows,
                       std::size_t depth, const GradientBoostingConfig& config, std::size_t feature_count,
                       std::vector<RegressionTree::Node>& nodes) {
    const std::size_t index = nodes.size();
    nodes.emplace_back();

    double total = 0.0;
    for (std::size_t row : rows) {
        total += residual[row];
    }
    const double count = static_cast<double>(rows.size());
    nodes[index].leaf = true;
    nodes[index].value = total / count;

    if (depth >= config.max_depth || rows.size() < 2 * config.min_leaf) {
        return index;
    }

    bool found = false;
    double best_gain = kMinGain;
    std::size_t best_feature = 0;
    double best_threshold = 0.0;
    for (std::size_t feature = 0; feature < feature_count; ++feature) {
        std::vector<std::size_t> order = rows;
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t lhs, std::size_t rhs) { return x[lhs][feature] < x[rhs][feature]; });
        double left_sum = 0.0;
        for (std::size_t k = 0; k + 1 < order.size(); ++k) {
            left_sum += residual[order[k]];
            const std::size_t left_count = k + 1;
            const std::size_t right_count = order.size() - left_count;
            if (left_count < config.min_leaf || right_count < config.min_leaf) {
                continue;
            }
            const double lower = x[order[k]][feature];
            const double upper = x[order[k + 1]][feature];
            if (!(lower < upper)) {
                continue;
            }
            const double right_sum = total - left_sum;
            const double gain = left_sum * left_sum / static_cast<double>(left_count) +
                                right_sum * right_sum / static_cast<double>(right_count) - total * total / count;
            if (gain > best_gain) {
                best_gain = gain;
                best_feature = feature;
                double threshold = (lower + upper) / 2.0;
                /* 中点が丸めで上端に並ぶ場合は下端を使い、左右の分け方を訓練時と一致させる */
                if (!(threshold >= lower && threshold < upper)) {
                    threshold = lower;
                }
                best_threshold = threshold;
                found = true;
            }
        }
    }
    if (!found) {
        return index;
    }

    std::vector<std::size_t> left_rows;
    std::vector<std::size_t> right_rows;
    for (std::size_t row : rows) {
        if (x[row][best_feature] <= best_threshold) {
            left_rows.push_back(row);
        } else {
            right_rows.push_back(row);
        }
    }
    const std::size_t left = build_node(x, residual, left_rows, depth + 1, config, feature_count, nodes);
    const std::size_t right = build_node(x, residual, right_rows, depth + 1, config, feature_count, nodes);
    nodes[index].leaf = false;
    nodes[index].feature = best_feature;
    nodes[index].threshold = best_threshold;
    nodes[index].left = left;
    nodes[index].right = right;
    return index;
}

} // namespace

double RegressionTree::predict(const std::vector<double>& x) const {
    if (nodes.empty()) {
        throw std::invalid_argument("木の節が空である");
    }
    std::size_t current = 0;
    while (!nodes[current].leaf) {
        const Node& node = nodes[current];
        if (node.feature >= x.size()) {
            throw std::invalid_argument("特徴ベクトルが木の特徴番号より短い");
        }
        current = x[node.feature] <= node.threshold ? node.left : node.right;
    }
    return nodes[current].value;
}

GradientBoostingModel::GradientBoostingModel(double base, double learning_rate, std::size_t feature_count,
                                             std::vector<RegressionTree> trees)
    : base_(base), learning_rate_(learning_rate), feature_count_(feature_count), trees_(std::move(trees)) {
    require_finite(base_, "base");
    require_learning_rate(learning_rate_);
    if (feature_count_ == 0) {
        throw std::invalid_argument("特徴の次元数は 1 以上であること");
    }
    for (const RegressionTree& tree : trees_) {
        validate_tree(tree, feature_count_);
    }
}

double GradientBoostingModel::predict(const std::vector<double>& x) const {
    if (x.size() != feature_count_) {
        throw std::invalid_argument("特徴ベクトルの次元がモデルと一致しない");
    }
    double sum = 0.0;
    for (const RegressionTree& tree : trees_) {
        sum += tree.predict(x);
    }
    return base_ + learning_rate_ * sum;
}

std::string GradientBoostingModel::serialize() const {
    std::ostringstream out;
    out << kFormatHeader << '\n';
    out << "features " << feature_count_ << '\n';
    out << "learning_rate " << hex_text(learning_rate_) << '\n';
    out << "base " << hex_text(base_) << '\n';
    out << "trees " << trees_.size() << '\n';
    for (const RegressionTree& tree : trees_) {
        out << "tree " << tree.nodes.size() << '\n';
        for (const RegressionTree::Node& node : tree.nodes) {
            if (node.leaf) {
                out << "leaf " << hex_text(node.value) << '\n';
            } else {
                out << "split " << node.feature << ' ' << hex_text(node.threshold) << ' ' << node.left << ' '
                    << node.right << '\n';
            }
        }
    }
    return out.str();
}

GradientBoostingModel GradientBoostingModel::deserialize(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != kFormatHeader) {
        throw std::invalid_argument("モデルの形式名または版が不正である");
    }
    /* key で始まる次の行を読み、トークン数と key を確かめてトークン列を返す */
    auto expect = [&](const char* key, std::size_t token_count) {
        if (!std::getline(in, line)) {
            throw std::invalid_argument(std::string("行が不足している: ") + key);
        }
        std::vector<std::string> tokens = split_tokens(line);
        if (tokens.size() != token_count || tokens[0] != key) {
            throw std::invalid_argument(std::string("行の形式が不正である: ") + key);
        }
        return tokens;
    };

    const std::size_t feature_count = parse_count(expect("features", 2)[1]);
    const double learning_rate = parse_double(expect("learning_rate", 2)[1]);
    const double base = parse_double(expect("base", 2)[1]);
    const std::size_t tree_count = parse_count(expect("trees", 2)[1]);

    std::vector<RegressionTree> trees;
    trees.reserve(tree_count);
    for (std::size_t t = 0; t < tree_count; ++t) {
        const std::size_t node_count = parse_count(expect("tree", 2)[1]);
        if (node_count == 0) {
            throw std::invalid_argument("木の節が空である");
        }
        RegressionTree tree;
        /* 節は行を実際に読めた分だけ増やす。件数ぶんを先に確保すると、行が無い入力でも大きな領域を取ってしまうため reserve しない */
        for (std::size_t i = 0; i < node_count; ++i) {
            if (!std::getline(in, line)) {
                throw std::invalid_argument("節の行が不足している");
            }
            const std::vector<std::string> tokens = split_tokens(line);
            RegressionTree::Node node;
            if (!tokens.empty() && tokens[0] == "leaf" && tokens.size() == 2) {
                node.leaf = true;
                node.value = parse_double(tokens[1]);
            } else if (!tokens.empty() && tokens[0] == "split" && tokens.size() == 5) {
                node.leaf = false;
                node.feature = parse_count(tokens[1]);
                node.threshold = parse_double(tokens[2]);
                node.left = parse_count(tokens[3]);
                node.right = parse_count(tokens[4]);
            } else {
                throw std::invalid_argument("節の形式が不正である");
            }
            tree.nodes.push_back(node);
        }
        trees.push_back(std::move(tree));
    }
    if (std::getline(in, line) && !split_tokens(line).empty()) {
        throw std::invalid_argument("モデルの末尾に余分な行がある");
    }
    return GradientBoostingModel(base, learning_rate, feature_count, std::move(trees));
}

double GradientBoostingModel::base() const {
    return base_;
}

double GradientBoostingModel::learning_rate() const {
    return learning_rate_;
}

std::size_t GradientBoostingModel::feature_count() const {
    return feature_count_;
}

const std::vector<RegressionTree>& GradientBoostingModel::trees() const {
    return trees_;
}

GradientBoostingFit fit_gradient_boosting(const Matrix& train_x, const std::vector<double>& train_y,
                                          const Matrix& heldout_x, const std::vector<double>& heldout_y,
                                          const GradientBoostingConfig& config) {
    if (train_x.empty()) {
        throw std::invalid_argument("訓練データが空である");
    }
    if (train_y.size() != train_x.size()) {
        throw std::invalid_argument("訓練の特徴行数と目標値の数が一致しない");
    }
    const std::size_t feature_count = train_x.front().size();
    if (feature_count == 0) {
        throw std::invalid_argument("特徴の次元数は 1 以上であること");
    }
    for (std::size_t i = 0; i < train_x.size(); ++i) {
        if (train_x[i].size() != feature_count) {
            throw std::invalid_argument("訓練の特徴ベクトルの次元が揃っていない");
        }
        for (double value : train_x[i]) {
            require_finite(value, "訓練の特徴");
        }
        require_finite(train_y[i], "訓練の目標値");
    }
    if (heldout_y.size() != heldout_x.size()) {
        throw std::invalid_argument("検証の特徴行数と目標値の数が一致しない");
    }
    for (std::size_t j = 0; j < heldout_x.size(); ++j) {
        if (heldout_x[j].size() != feature_count) {
            throw std::invalid_argument("検証の特徴ベクトルの次元が訓練と一致しない");
        }
        for (double value : heldout_x[j]) {
            require_finite(value, "検証の特徴");
        }
        require_finite(heldout_y[j], "検証の目標値");
    }
    require_learning_rate(config.learning_rate);
    if (config.min_leaf == 0) {
        throw std::invalid_argument("min_leaf は 1 以上であること");
    }
    if (config.patience == 0) {
        throw std::invalid_argument("patience は 1 以上であること");
    }

    const bool has_heldout = !heldout_x.empty();
    const std::size_t n = train_x.size();
    const double base = std::accumulate(train_y.begin(), train_y.end(), 0.0) / static_cast<double>(n);
    std::vector<double> train_pred(n, base);
    std::vector<double> heldout_pred(heldout_x.size(), base);
    std::vector<double> residual(n);
    std::vector<std::size_t> all_rows(n);
    std::iota(all_rows.begin(), all_rows.end(), std::size_t{0});

    std::vector<RegressionTree> trees;
    std::vector<double> train_mse{mean_squared_error(train_pred, train_y)};
    std::vector<double> heldout_mse;
    double best_heldout = 0.0;
    std::size_t best_trees = 0;
    if (has_heldout) {
        heldout_mse.push_back(mean_squared_error(heldout_pred, heldout_y));
        best_heldout = heldout_mse.front();
    }

    std::size_t rounds_trained = 0;
    std::size_t since_best = 0;
    std::string stop_reason = "rounds_exhausted";
    for (std::size_t round = 0; round < config.rounds; ++round) {
        for (std::size_t i = 0; i < n; ++i) {
            residual[i] = train_y[i] - train_pred[i];
        }
        RegressionTree tree;
        build_node(train_x, residual, all_rows, 0, config, feature_count, tree.nodes);
        for (std::size_t i = 0; i < n; ++i) {
            train_pred[i] += config.learning_rate * tree.predict(train_x[i]);
        }
        for (std::size_t j = 0; j < heldout_x.size(); ++j) {
            heldout_pred[j] += config.learning_rate * tree.predict(heldout_x[j]);
        }
        trees.push_back(std::move(tree));
        rounds_trained = round + 1;
        train_mse.push_back(mean_squared_error(train_pred, train_y));

        if (has_heldout) {
            const double current = mean_squared_error(heldout_pred, heldout_y);
            heldout_mse.push_back(current);
            if (current < best_heldout - kMinImprovement) {
                best_heldout = current;
                best_trees = trees.size();
                since_best = 0;
            } else {
                ++since_best;
                if (since_best >= config.patience) {
                    stop_reason = "early_stopped";
                    break;
                }
            }
        }
    }
    if (has_heldout) {
        /* 検証 MSE が最良だった木数までに切り詰める。改善が無ければ木は残らない */
        trees.resize(best_trees);
    }

    const std::size_t trees_kept = trees.size();
    return GradientBoostingFit{GradientBoostingModel(base, config.learning_rate, feature_count, std::move(trees)),
                               rounds_trained,
                               trees_kept,
                               stop_reason,
                               std::move(train_mse),
                               std::move(heldout_mse)};
}

} // namespace kadoka::gradient_boosting
