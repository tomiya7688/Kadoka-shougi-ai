/*
{
  "責務": "CFR・CFR+・DCFR の反復、平均戦略の計算、保存形式の読み書きを実装する（Issue #229）",
  "依存": ["標準ライブラリのみ"]
}
*/

#include "kadoka/cfr/cfr_solver.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::cfr {

namespace {

/* 節に情報集合が無いことを表す番号（Decision 以外の節に使う）。 */
constexpr std::size_t kNoInfoSet = std::numeric_limits<std::size_t>::max();

/* 機会の節の確率の合計が 1 からずれてよい最大値。 */
constexpr double kProbabilityTolerance = 1e-9;

/*
{
  "責務": { "require": "条件が偽なら不正入力として例外を投げる" },
  "処理": ["条件が偽なら std::invalid_argument を投げる"],
  "引数": { "condition": "満たすべき条件", "message": "失敗理由" },
  "エラー": { "std::invalid_argument": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": { "validate_config": "設定の値が範囲内かを検査する" },
  "処理": [
    "alpha・gamma は 0 以上の有限値、beta は 0 以下の有限値であることを確かめる"
  ],
  "引数": { "config": "検査する設定" },
  "エラー": { "std::invalid_argument": "範囲外の値があるとき" }
}
*/
void validate_config(const CfrConfig& config) {
    require(std::isfinite(config.alpha) && config.alpha >= 0.0, "DCFR の alpha は 0 以上の有限値にしてください");
    require(std::isfinite(config.beta) && config.beta <= 0.0, "DCFR の beta は 0 以下の有限値にしてください");
    require(std::isfinite(config.gamma) && config.gamma >= 0.0, "DCFR の gamma は 0 以上の有限値にしてください");
}

/*
{
  "責務": { "validate_tree": "ゲーム木の構造・確率・効用を検査する" },
  "処理": [
    "プレイヤー数が2以上で、節が1つ以上あることを確かめる",
    "子の番号が親より大きく範囲内で、根を除く各節が親を1つだけ持つことを確かめる",
    "機会の節は確率が非負で合計1、手番の節は手番と情報集合名が正しく子を持つことを確かめる",
    "終端の節は効用がプレイヤー数と同じ長さの有限値であることを確かめる"
  ],
  "引数": { "tree": "検査するゲーム木" },
  "エラー": { "std::invalid_argument": "上記のいずれかに違反したとき" }
}
*/
void validate_tree(const GameTree& tree) {
    require(tree.player_count >= 2, "プレイヤー数は 2 以上にしてください");
    require(!tree.nodes.empty(), "ゲーム木には根を含む節が1つ以上必要です");

    const std::size_t count = tree.nodes.size();
    std::vector<std::size_t> parent_count(count, 0);
    for (std::size_t index = 0; index < count; ++index) {
        const GameNode& node = tree.nodes[index];
        for (const std::size_t child : node.children) {
            require(child < count && child > index, "子の番号は親より大きく、節の範囲内にしてください");
            ++parent_count[child];
        }
        switch (node.kind) {
        case GameNodeKind::Chance: {
            require(!node.children.empty(), "機会の節は子を1つ以上持つ必要があります");
            require(node.probabilities.size() == node.children.size(), "機会の節は確率と子の数を一致させてください");
            double total = 0.0;
            for (const double probability : node.probabilities) {
                require(std::isfinite(probability) && probability >= 0.0, "機会の確率は 0 以上の有限値にしてください");
                total += probability;
            }
            require(std::fabs(total - 1.0) <= kProbabilityTolerance, "機会の確率の合計は 1 にしてください");
            break;
        }
        case GameNodeKind::Decision: {
            require(node.player < tree.player_count, "手番のプレイヤー番号が範囲外です");
            require(!node.info_set.empty(), "手番の節には情報集合の名前が必要です");
            require(!node.children.empty(), "手番の節は行動（子）を1つ以上持つ必要があります");
            break;
        }
        case GameNodeKind::Terminal: {
            require(node.children.empty(), "終端の節は子を持てません");
            require(node.utilities.size() == tree.player_count, "終端の効用はプレイヤー数と同じ長さにしてください");
            for (const double utility : node.utilities) {
                require(std::isfinite(utility), "終端の効用は有限値にしてください");
            }
            break;
        }
        }
    }
    for (std::size_t index = 1; index < count; ++index) {
        require(parent_count[index] == 1, "根を除く各節は親を1つだけ持つ必要があります");
    }
}

/*
{
  "責務": { "normalize_positive": "非負の値を合計で割って確率の列にする" },
  "処理": [
    "負の値は 0 として合計する",
    "合計が 0 より大きければ各値を合計で割る",
    "合計が 0 なら一様分布を返す"
  ],
  "引数": { "values": "非負の値の列（空は呼び出し側で防ぐ）" },
  "戻り値": { "probabilities": "合計1の確率の列" }
}
*/
std::vector<double> normalize_positive(const std::vector<double>& values) {
    std::vector<double> probabilities(values.size(), 0.0);
    double total = 0.0;
    for (const double value : values) {
        total += std::max(value, 0.0);
    }
    if (total > 0.0) {
        for (std::size_t action = 0; action < values.size(); ++action) {
            probabilities[action] = std::max(values[action], 0.0) / total;
        }
    } else {
        const double uniform = 1.0 / static_cast<double>(values.size());
        std::fill(probabilities.begin(), probabilities.end(), uniform);
    }
    return probabilities;
}

/*
{
  "責務": { "positive_discount": "DCFR の正の累積 regret に掛ける減衰係数 t^alpha / (t^alpha + 1) を返す" },
  "引数": { "t": "反復番号", "alpha": "正の regret の指数" },
  "戻り値": { "factor": "0 以上 1 未満の減衰係数" }
}
*/
double positive_discount(const double t, const double alpha) {
    const double power = std::pow(t, alpha);
    return power / (power + 1.0);
}

/*
{
  "責務": { "negative_discount": "DCFR の負の累積 regret に掛ける減衰係数 t^beta / (t^beta + 1) を返す" },
  "引数": { "t": "反復番号", "beta": "負の regret の指数（0 以下）" },
  "戻り値": { "factor": "0 より大きく 1 以下の減衰係数" }
}
*/
double negative_discount(const double t, const double beta) {
    const double power = std::pow(t, beta);
    return power / (power + 1.0);
}

/*
{
  "責務": { "strategy_weight": "反復 t の戦略の寄与に掛ける重みを返す" },
  "処理": [
    "Vanilla は 1（各反復を同じ重み）",
    "Plus は t（線形平均）",
    "Discounted は t の gamma 乗"
  ],
  "引数": { "config": "更新の種類と係数", "t": "反復番号" },
  "戻り値": { "weight": "反復 t の重み" }
}
*/
double strategy_weight(const CfrConfig& config, const double t) {
    switch (config.variant) {
    case CfrVariant::Vanilla:
        return 1.0;
    case CfrVariant::Plus:
        return t;
    case CfrVariant::Discounted:
        return std::pow(t, config.gamma);
    }
    return 1.0;
}

} /* namespace */

CfrSolver::CfrSolver(GameTree tree, CfrConfig config) : tree_(std::move(tree)), config_(config) {
    validate_config(config_);
    validate_tree(tree_);

    node_info_set_.assign(tree_.nodes.size(), kNoInfoSet);
    for (std::size_t index = 0; index < tree_.nodes.size(); ++index) {
        const GameNode& node = tree_.nodes[index];
        if (node.kind != GameNodeKind::Decision) {
            continue;
        }
        const auto found = index_by_name_.find(node.info_set);
        if (found == index_by_name_.end()) {
            index_by_name_.emplace(node.info_set, info_sets_.size());
            node_info_set_[index] = info_sets_.size();
            InfoSet info;
            info.name = node.info_set;
            info.player = node.player;
            info.actions = node.children.size();
            info.regret.assign(info.actions, 0.0);
            info.strategy_sum.assign(info.actions, 0.0);
            info_sets_.push_back(std::move(info));
        } else {
            /* 同じ名前の情報集合は、手番と行動数が一致していなければ別の情報集合を混ぜたことになる。 */
            const InfoSet& existing = info_sets_[found->second];
            require(existing.player == node.player && existing.actions == node.children.size(),
                    "同じ情報集合の名前に、手番または行動数が異なる節があります");
            node_info_set_[index] = found->second;
        }
    }

    sigma_.resize(info_sets_.size());
    pending_regret_.resize(info_sets_.size());
    pending_strategy_.resize(info_sets_.size());
    for (std::size_t set = 0; set < info_sets_.size(); ++set) {
        sigma_[set].assign(info_sets_[set].actions, 0.0);
        pending_regret_[set].assign(info_sets_[set].actions, 0.0);
        pending_strategy_[set].assign(info_sets_[set].actions, 0.0);
    }
}

void CfrSolver::run(const std::size_t iterations) {
    const std::size_t slots = tree_.player_count + 1;
    for (std::size_t step = 0; step < iterations; ++step) {
        ++iteration_;
        const double t = static_cast<double>(iteration_);

        for (std::size_t set = 0; set < info_sets_.size(); ++set) {
            sigma_[set] = normalize_positive(info_sets_[set].regret);
            std::fill(pending_regret_[set].begin(), pending_regret_[set].end(), 0.0);
            std::fill(pending_strategy_[set].begin(), pending_strategy_[set].end(), 0.0);
        }

        /* 各プレイヤーについて、自分の情報集合の寄与を集める。機会の枠は末尾。 */
        std::vector<double> reach(slots, 1.0);
        for (std::size_t traverser = 0; traverser < tree_.player_count; ++traverser) {
            walk(0, traverser, reach);
        }

        const double weight = strategy_weight(config_, t);
        for (std::size_t set = 0; set < info_sets_.size(); ++set) {
            InfoSet& info = info_sets_[set];
            for (std::size_t action = 0; action < info.actions; ++action) {
                const double instant = pending_regret_[set][action];
                double& regret = info.regret[action];
                switch (config_.variant) {
                case CfrVariant::Vanilla:
                    regret += instant;
                    break;
                case CfrVariant::Plus:
                    regret = std::max(regret + instant, 0.0);
                    break;
                case CfrVariant::Discounted: {
                    const double factor =
                        regret > 0.0 ? positive_discount(t, config_.alpha) : negative_discount(t, config_.beta);
                    regret = factor * regret + instant;
                    break;
                }
                }
                info.strategy_sum[action] += weight * pending_strategy_[set][action];
            }
        }
    }
}

std::uint64_t CfrSolver::iterations() const noexcept {
    return iteration_;
}

std::size_t CfrSolver::info_set_count() const noexcept {
    return info_sets_.size();
}

std::size_t CfrSolver::find_info_set(const std::string& info_set) const {
    const auto found = index_by_name_.find(info_set);
    require(found != index_by_name_.end(), "木に無い情報集合の名前です: " + info_set);
    return found->second;
}

std::vector<double> CfrSolver::average_strategy(const std::string& info_set) const {
    return normalize_positive(info_sets_[find_info_set(info_set)].strategy_sum);
}

std::vector<double> CfrSolver::current_strategy(const std::string& info_set) const {
    return normalize_positive(info_sets_[find_info_set(info_set)].regret);
}

std::vector<double> CfrSolver::regret_sums(const std::string& info_set) const {
    return info_sets_[find_info_set(info_set)].regret;
}

std::vector<double> CfrSolver::average_expected_utility() const {
    return average_walk(0);
}

double CfrSolver::walk(const std::size_t node_index, const std::size_t traverser, std::vector<double>& reach) {
    const GameNode& node = tree_.nodes[node_index];
    const std::size_t chance_slot = tree_.player_count;

    if (node.kind == GameNodeKind::Terminal) {
        return node.utilities[traverser];
    }

    if (node.kind == GameNodeKind::Chance) {
        double value = 0.0;
        for (std::size_t choice = 0; choice < node.children.size(); ++choice) {
            const double saved = reach[chance_slot];
            reach[chance_slot] = saved * node.probabilities[choice];
            value += node.probabilities[choice] * walk(node.children[choice], traverser, reach);
            reach[chance_slot] = saved;
        }
        return value;
    }

    /* 手番の節。情報集合の現在の戦略で各行動の値を求める。 */
    const std::size_t set = node_info_set_[node_index];
    const std::vector<double>& sigma = sigma_[set];
    const std::size_t owner = node.player;
    const std::size_t actions = node.children.size();
    const double owner_reach = reach[owner];

    std::vector<double> action_values(actions, 0.0);
    double value = 0.0;
    for (std::size_t action = 0; action < actions; ++action) {
        reach[owner] = owner_reach * sigma[action];
        action_values[action] = walk(node.children[action], traverser, reach);
        value += sigma[action] * action_values[action];
    }
    reach[owner] = owner_reach;

    if (owner == traverser) {
        /* 反事実の重みは自分以外の到達確率（相手と機会）の積。戦略の和は自分の到達確率で重み付ける。 */
        double others = reach[chance_slot];
        for (std::size_t player = 0; player < tree_.player_count; ++player) {
            if (player != traverser) {
                others *= reach[player];
            }
        }
        for (std::size_t action = 0; action < actions; ++action) {
            pending_regret_[set][action] += others * (action_values[action] - value);
            pending_strategy_[set][action] += owner_reach * sigma[action];
        }
    }
    return value;
}

std::vector<double> CfrSolver::average_walk(const std::size_t node_index) const {
    const GameNode& node = tree_.nodes[node_index];
    if (node.kind == GameNodeKind::Terminal) {
        return node.utilities;
    }

    std::vector<double> value(tree_.player_count, 0.0);
    if (node.kind == GameNodeKind::Chance) {
        for (std::size_t choice = 0; choice < node.children.size(); ++choice) {
            const std::vector<double> child = average_walk(node.children[choice]);
            for (std::size_t player = 0; player < tree_.player_count; ++player) {
                value[player] += node.probabilities[choice] * child[player];
            }
        }
        return value;
    }

    const std::vector<double> strategy = normalize_positive(info_sets_[node_info_set_[node_index]].strategy_sum);
    for (std::size_t action = 0; action < node.children.size(); ++action) {
        const std::vector<double> child = average_walk(node.children[action]);
        for (std::size_t player = 0; player < tree_.player_count; ++player) {
            value[player] += strategy[action] * child[player];
        }
    }
    return value;
}

std::string CfrSolver::serialize() const {
    std::ostringstream out;
    out.precision(std::numeric_limits<double>::max_digits10);
    out << "kadoka_cfr " << kCheckpointSchemaVersion << "\n";
    out << "variant " << static_cast<int>(config_.variant) << " " << config_.alpha << " " << config_.beta << " "
        << config_.gamma << "\n";
    out << "iteration " << iteration_ << "\n";
    out << "info_sets " << info_sets_.size() << "\n";
    for (const InfoSet& info : info_sets_) {
        /* 名前は空白を含みうるので、長さを先に書く。 */
        out << info.name.size() << " " << info.name << " " << info.player << " " << info.actions;
        for (const double regret : info.regret) {
            out << " " << regret;
        }
        for (const double sum : info.strategy_sum) {
            out << " " << sum;
        }
        out << "\n";
    }
    return out.str();
}

void CfrSolver::deserialize(const std::string& text) {
    std::istringstream in(text);

    std::string magic;
    std::uint32_t version = 0;
    in >> magic >> version;
    require(in && magic == "kadoka_cfr" && version == kCheckpointSchemaVersion, "保存形式のバージョンが一致しません");

    std::string label;
    int variant = 0;
    double alpha = 0.0;
    double beta = 0.0;
    double gamma = 0.0;
    in >> label >> variant >> alpha >> beta >> gamma;
    require(in && label == "variant" && variant == static_cast<int>(config_.variant) && alpha == config_.alpha &&
                beta == config_.beta && gamma == config_.gamma,
            "保存された設定が現在の設定と一致しません");

    std::uint64_t iteration = 0;
    in >> label >> iteration;
    require(in && label == "iteration", "反復数の行が読めません");

    std::size_t count = 0;
    in >> label >> count;
    require(in && label == "info_sets" && count == info_sets_.size(), "情報集合の数が現在の木と一致しません");

    std::vector<std::vector<double>> regrets(count);
    std::vector<std::vector<double>> sums(count);
    for (std::size_t set = 0; set < count; ++set) {
        std::size_t length = 0;
        in >> length;
        require(in && length > 0, "情報集合の名前の長さが読めません");
        in.get(); /* 名前の前の空白を読み捨てる */
        std::string name(length, '\0');
        in.read(name.data(), static_cast<std::streamsize>(length));

        std::size_t player = 0;
        std::size_t actions = 0;
        in >> player >> actions;
        const InfoSet& expected = info_sets_[set];
        require(in && name == expected.name && player == expected.player && actions == expected.actions,
                "情報集合が現在の木と一致しません");

        regrets[set].assign(actions, 0.0);
        sums[set].assign(actions, 0.0);
        for (std::size_t action = 0; action < actions; ++action) {
            in >> regrets[set][action];
        }
        for (std::size_t action = 0; action < actions; ++action) {
            in >> sums[set][action];
        }
        require(static_cast<bool>(in), "regret または戦略の和の数値が読めません");
        for (std::size_t action = 0; action < actions; ++action) {
            require(std::isfinite(regrets[set][action]) && std::isfinite(sums[set][action]) && sums[set][action] >= 0.0,
                    "regret または戦略の和の値が不正です");
        }
    }

    /* 全て読めてから状態を置き換える。 */
    iteration_ = iteration;
    for (std::size_t set = 0; set < count; ++set) {
        info_sets_[set].regret = std::move(regrets[set]);
        info_sets_[set].strategy_sum = std::move(sums[set]);
    }
}

} /* namespace kadoka::cfr */
