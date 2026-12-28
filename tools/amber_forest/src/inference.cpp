#include "kadoka/amber_forest/inference.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::amber_forest {
namespace {

constexpr std::uint16_t kLeaf = 0xFFFF;
constexpr double kLeafScale = 1048576.0; // 2^20
constexpr double kLeafLimit = 2000.0;    // int32 の固定小数に収まる寄与の上限
constexpr std::size_t kNodeLimit = std::size_t{1} << 22;
constexpr double kProbabilityFloor = 1e-6;

} // namespace

QuantizedForest::QuantizedForest(const gradient_boosting::GradientBoostingModel& model)
    : base_(model.base()), feature_count_(model.feature_count()) {
    if (feature_count_ >= kLeaf) {
        throw std::invalid_argument("量子化できる特徴の次元を超えています");
    }
    for (const auto& tree : model.trees()) {
        roots_.push_back(static_cast<std::uint32_t>(nodes_.size()));
        append(tree, 0, model.learning_rate());
    }
}

void QuantizedForest::append(const gradient_boosting::RegressionTree& tree, std::size_t index, double learning_rate) {
    if (nodes_.size() >= kNodeLimit) {
        throw std::invalid_argument("節の総数が量子化の上限を超えています");
    }
    const auto& node = tree.nodes.at(index);
    const std::size_t here = nodes_.size();
    if (node.leaf) {
        const double contribution = learning_rate * node.value;
        if (!(std::abs(contribution) < kLeafLimit)) {
            throw std::invalid_argument("葉の寄与が量子化の範囲外です");
        }
        nodes_.push_back({static_cast<std::int32_t>(std::llround(contribution * kLeafScale)), kLeaf, 0});
        return;
    }
    const double limit = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    const double threshold = std::clamp(std::floor(node.threshold), -limit - 1.0, limit);
    nodes_.push_back({static_cast<std::int32_t>(threshold), static_cast<std::uint16_t>(node.feature), 0});
    append(tree, node.left, learning_rate);
    nodes_[here].right = static_cast<std::uint32_t>(nodes_.size());
    append(tree, node.right, learning_rate);
}

double QuantizedForest::predict(const FeatureVector& x) const {
    if (x.size() != feature_count_) {
        throw std::invalid_argument("特徴ベクトルの次元がモデルと一致しない");
    }
    std::int64_t sum = 0;
    for (std::size_t index : roots_) {
        while (nodes_[index].feature != kLeaf) {
            const Node& node = nodes_[index];
            index = x[node.feature] <= node.value ? index + 1 : node.right;
        }
        sum += nodes_[index].value;
    }
    return base_ + static_cast<double>(sum) / kLeafScale;
}

std::size_t QuantizedForest::byte_size() const {
    return nodes_.size() * sizeof(Node) + roots_.size() * sizeof(std::uint32_t);
}

WdlOutput apply_temperature(const WdlOutput& wdl, double temperature) {
    if (!(temperature > 0.0) || !std::isfinite(temperature)) {
        throw std::invalid_argument("温度は正の有限値である必要があります");
    }
    if (temperature == 1.0) {
        return wdl;
    }
    const double power = 1.0 / temperature;
    const double win = std::pow(std::max(wdl.win, kProbabilityFloor), power);
    const double draw = std::pow(std::max(wdl.draw, kProbabilityFloor), power);
    const double loss = std::pow(std::max(wdl.loss, kProbabilityFloor), power);
    const double sum = win + draw + loss;
    return WdlOutput{win / sum, draw / sum, loss / sum};
}

double wdl_log_loss(const std::vector<WdlOutput>& predictions, const std::vector<int>& outcomes, double temperature) {
    if (predictions.empty() || predictions.size() != outcomes.size()) {
        throw std::invalid_argument("予測と結果の件数が不正です");
    }
    double total = 0.0;
    for (std::size_t i = 0; i < predictions.size(); ++i) {
        if (outcomes[i] < 0 || outcomes[i] > 2) {
            throw std::invalid_argument("結果は 0 から 2 の値である必要があります");
        }
        const WdlOutput wdl = apply_temperature(predictions[i], temperature);
        const double p = outcomes[i] == 0 ? wdl.win : outcomes[i] == 1 ? wdl.draw : wdl.loss;
        total -= std::log(std::max(p, kProbabilityFloor));
    }
    return total / static_cast<double>(predictions.size());
}

double fit_temperature(const std::vector<WdlOutput>& predictions, const std::vector<int>& outcomes) {
    double best = 1.0;
    double best_loss = wdl_log_loss(predictions, outcomes, best);
    for (int step = 1; step <= 24; ++step) {
        for (const int k : {step, -step}) {
            const double temperature = std::pow(2.0, k / 8.0);
            const double loss = wdl_log_loss(predictions, outcomes, temperature);
            if (loss < best_loss) {
                best = temperature;
                best_loss = loss;
            }
        }
    }
    return best;
}

} // namespace kadoka::amber_forest
