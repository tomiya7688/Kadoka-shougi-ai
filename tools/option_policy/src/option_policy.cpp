#include "kadoka/option_policy/option_policy.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::option_policy {

OptionRunner::OptionRunner(std::vector<OptionSpec> options, const double discount, const double exploration)
    : options_(std::move(options)), discount_(discount), exploration_(exploration), stats_(options_.size()) {
    /* option が空だと選べないので、構築時に拒否する。 */
    if (options_.empty())
        throw std::invalid_argument("OptionRunner requires at least one option");
    for (const auto& option : options_) {
        if (option.max_steps == 0)
            throw std::invalid_argument("OptionRunner option max_steps must be >= 1");
    }
    if (!std::isfinite(discount_) || discount_ < 0.0 || discount_ > 1.0)
        throw std::invalid_argument("OptionRunner discount must be finite and within [0, 1]");
    if (!std::isfinite(exploration_) || exploration_ < 0.0)
        throw std::invalid_argument("OptionRunner exploration must be finite and non-negative");
}

OptionIndex OptionRunner::ensure_active() {
    /* 実行中なら、その option を続けて使う。 */
    if (active_)
        return *active_;

    /* 未使用の option があれば、添字の小さい順に1回ずつ試す。 */
    OptionIndex chosen = 0;
    bool found_untried = false;
    for (OptionIndex i = 0; i < stats_.size(); ++i) {
        if (stats_[i].count == 0) {
            chosen = i;
            found_untried = true;
            break;
        }
    }

    /* 全て試し終えたら UCB1 で選ぶ。平均収益が高く、かつ試行の少ない option を優先する。 */
    if (!found_untried) {
        const double log_total = std::log(static_cast<double>(total_count_));
        double best_value = 0.0;
        for (OptionIndex i = 0; i < stats_.size(); ++i) {
            const double bonus = exploration_ * std::sqrt(log_total / static_cast<double>(stats_[i].count));
            const double value = stats_[i].mean_return + bonus;
            /* 同点は添字の小さい方を残すため、厳密に大きい時だけ更新する。 */
            if (i == 0 || value > best_value) {
                best_value = value;
                chosen = i;
            }
        }
    }

    active_ = chosen;
    steps_ = 0;
    return_ = 0.0;
    power_ = 1.0;
    return chosen;
}

void OptionRunner::observe(const double reward) {
    if (!active_)
        throw std::logic_error("OptionRunner::observe requires an active option");
    if (!std::isfinite(reward))
        throw std::invalid_argument("OptionRunner::observe reward must be finite");

    /* 報酬は、区間の中で何手目かに応じた割引係数を掛けて足す。 */
    return_ += power_ * reward;
    power_ *= discount_;
    ++steps_;

    /* 上限手数に達したら、option を自然終了させる。 */
    if (steps_ >= options_[*active_].max_steps)
        close_active();
}

void OptionRunner::interrupt() {
    /* 実行中でなければ、終了させる対象が無い。 */
    if (!active_)
        return;
    close_active();
}

std::optional<OptionIndex> OptionRunner::active() const {
    return active_;
}

const std::vector<OptionStats>& OptionRunner::stats() const {
    return stats_;
}

std::vector<OptionProbeRow> OptionRunner::probe() const {
    std::vector<OptionProbeRow> rows;
    rows.reserve(options_.size());
    for (OptionIndex i = 0; i < options_.size(); ++i) {
        rows.push_back(OptionProbeRow{options_[i].label, stats_[i].count, stats_[i].mean_return});
    }
    return rows;
}

void OptionRunner::close_active() {
    /* 1手も進めていない区間は、選んだだけで評価できないので統計に入れない。 */
    if (steps_ >= 1) {
        auto& stat = stats_[*active_];
        ++stat.count;
        ++total_count_;
        /* 平均は増分更新する。全履歴を保存しなくても、経験の平均が得られる。 */
        stat.mean_return += (return_ - stat.mean_return) / static_cast<double>(stat.count);
    }
    active_.reset();
    steps_ = 0;
    return_ = 0.0;
    power_ = 1.0;
}

} /* namespace kadoka::option_policy */
