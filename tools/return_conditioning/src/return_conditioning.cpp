#include "kadoka/return_conditioning/return_conditioning.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::return_conditioning {

namespace {

/*
{
  "責務": {
    "require_finite": "値が有限な数であることを検査する"
  },
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す項目名"
  },
  "エラー": {
    "std::invalid_argument": "値が有限でない場合"
  }
}
*/
void require_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " は有限な値である必要があります");
}

/*
{
  "責務": {
    "require_gamma": "割引率が0より大きく1以下の有限値であることを検査する"
  },
  "引数": {
    "gamma": "検査する割引率"
  },
  "エラー": {
    "std::invalid_argument": "割引率が範囲外の場合"
  }
}
*/
void require_gamma(const double gamma) {
    if (!std::isfinite(gamma) || gamma <= 0.0 || gamma > 1.0)
        throw std::invalid_argument("gamma は0より大きく1以下である必要があります");
}

/*
{
  "責務": {
    "validate_source_policy": "データ源の重みと件数の上限を検査する"
  },
  "引数": {
    "policy": "検査するデータ源の方針"
  },
  "エラー": {
    "std::invalid_argument": "重みが有限でないか負の場合"
  }
}
*/
void validate_source_policy(const SourcePolicy& policy) {
    if (!std::isfinite(policy.weight) || policy.weight < 0.0)
        throw std::invalid_argument("weight は0以上の有限な値である必要があります");
}

/*
{
  "責務": {
    "validate_step": "1手分の記録を検査する"
  },
  "処理": [
    "局面の鍵と指した手が空でないか確認する",
    "合法手が空でなく重複が無いか確認する",
    "指した手が合法手に含まれるか確認する",
    "報酬が有限か確認する"
  ],
  "引数": {
    "step": "検査する手"
  },
  "エラー": {
    "std::invalid_argument": "いずれかの検査に失敗した場合"
  }
}
*/
void validate_step(const Step& step) {
    if (step.state_key.empty())
        throw std::invalid_argument("state_key は空にできません");
    if (step.move_usi.empty())
        throw std::invalid_argument("move_usi は空にできません");
    if (step.legal_moves.empty())
        throw std::invalid_argument("legal_moves は空にできません");
    const std::set<std::string> unique(step.legal_moves.begin(), step.legal_moves.end());
    if (unique.size() != step.legal_moves.size())
        throw std::invalid_argument("legal_moves に重複があります");
    if (unique.count(step.move_usi) == 0)
        throw std::invalid_argument("move_usi が legal_moves に含まれていません");
    require_finite(step.reward, "reward");
}

/*
{
  "責務": {
    "policy_for": "データ源に対応する方針を返す"
  },
  "引数": {
    "policy": "全体の方針",
    "source": "データ源の種類"
  },
  "戻り値": {
    "policy": "そのデータ源の方針への参照"
  }
}
*/
const SourcePolicy& policy_for(const SamplingPolicy& policy, const DataSourceKind source) {
    switch (source) {
    case DataSourceKind::league:
        return policy.league;
    case DataSourceKind::randomizer:
        return policy.randomizer;
    case DataSourceKind::external:
        break;
    }
    return policy.external;
}

/*
{
  "責務": {
    "return_bin_of": "return を区間の番号へ変換する"
  },
  "処理": [
    "return を区間幅で割って床関数で整数にする",
    "int64 に収まらない値は拒否する"
  ],
  "引数": {
    "value": "有限な return",
    "width": "区間幅（0より大きい有限値）"
  },
  "戻り値": {
    "bin": "区間の番号"
  },
  "エラー": {
    "std::invalid_argument": "区間番号が int64 の範囲を超える場合"
  }
}
*/
std::int64_t return_bin_of(const double value, const double width) {
    const double index = std::floor(value / width);
    constexpr double limit = 9.0e18;
    if (!(index > -limit && index < limit))
        throw std::invalid_argument("return が区間番号の範囲を超えています");
    return static_cast<std::int64_t>(index);
}

} /* namespace */

std::vector<double> compute_return_to_go(const std::span<const double> rewards, const double gamma) {
    require_gamma(gamma);
    for (const double reward : rewards)
        require_finite(reward, "reward");

    std::vector<double> returns(rewards.size(), 0.0);
    double running = 0.0;
    for (std::size_t index = rewards.size(); index > 0; --index) {
        running = rewards[index - 1] + gamma * running;
        returns[index - 1] = running;
    }
    return returns;
}

std::vector<ReturnConditionedSample> build_samples(const std::span<const Trajectory> trajectories,
                                                   const SamplingPolicy& policy) {
    require_gamma(policy.gamma);
    validate_source_policy(policy.league);
    validate_source_policy(policy.randomizer);
    validate_source_policy(policy.external);

    std::set<std::string> seen_ids;
    std::size_t counts[3] = {0, 0, 0};
    std::vector<ReturnConditionedSample> samples;

    for (const Trajectory& trajectory : trajectories) {
        if (trajectory.trajectory_id.empty())
            throw std::invalid_argument("trajectory_id は空にできません");
        if (!seen_ids.insert(trajectory.trajectory_id).second)
            throw std::invalid_argument("trajectory_id が重複しています: " + trajectory.trajectory_id);
        require_finite(trajectory.outcome, "outcome");
        for (const Step& step : trajectory.steps)
            validate_step(step);
        if (trajectory.steps.empty())
            continue;

        /* 終局の結果は最後の手の報酬に加えてから、return-to-go を計算する。 */
        std::vector<double> rewards;
        rewards.reserve(trajectory.steps.size());
        for (const Step& step : trajectory.steps)
            rewards.push_back(step.reward);
        rewards.back() += trajectory.outcome;
        const std::vector<double> returns = compute_return_to_go(rewards, policy.gamma);

        const auto source_index = static_cast<std::size_t>(trajectory.source);
        const SourcePolicy& source_policy = policy_for(policy, trajectory.source);
        for (std::size_t index = 0; index < trajectory.steps.size(); ++index) {
            if (source_policy.weight == 0.0)
                break;
            if (source_policy.max_samples != 0 && counts[source_index] >= source_policy.max_samples)
                break;

            const Step& step = trajectory.steps[index];
            ReturnConditionedSample sample;
            sample.trajectory_id = trajectory.trajectory_id;
            sample.step_index = index;
            sample.source = trajectory.source;
            sample.state_key = step.state_key;
            sample.legal_moves = step.legal_moves;
            sample.action = step.move_usi;
            sample.return_to_go = returns[index];
            sample.weight = source_policy.weight;
            samples.push_back(std::move(sample));
            ++counts[source_index];
        }
    }
    return samples;
}

ReturnConditionedTable::ReturnConditionedTable(const double return_bin_width) : return_bin_width_(return_bin_width) {
    if (!std::isfinite(return_bin_width) || return_bin_width <= 0.0)
        throw std::invalid_argument("return_bin_width は0より大きい有限な値である必要があります");
}

void ReturnConditionedTable::add(const ReturnConditionedSample& sample) {
    if (sample.state_key.empty())
        throw std::invalid_argument("state_key は空にできません");
    if (sample.action.empty())
        throw std::invalid_argument("action は空にできません");
    require_finite(sample.return_to_go, "return_to_go");
    if (!std::isfinite(sample.weight) || sample.weight < 0.0)
        throw std::invalid_argument("weight は0以上の有限な値である必要があります");

    const std::int64_t bin = return_bin_of(sample.return_to_go, return_bin_width_);
    weights_[{sample.state_key, bin}][sample.action] += sample.weight;
    ++sample_count_;
}

std::optional<std::string> ReturnConditionedTable::choose(const std::string& state_key, const double target_return,
                                                          const std::span<const std::string> legal_moves) const {
    if (state_key.empty())
        throw std::invalid_argument("state_key は空にできません");
    require_finite(target_return, "target_return");
    if (legal_moves.empty())
        throw std::invalid_argument("legal_moves は空にできません");

    const auto row = weights_.find({state_key, return_bin_of(target_return, return_bin_width_)});
    if (row == weights_.end())
        return std::nullopt;

    std::optional<std::string> best;
    double best_weight = 0.0;
    for (const std::string& move : legal_moves) {
        const auto found = row->second.find(move);
        if (found == row->second.end() || found->second <= 0.0)
            continue;
        /* 同じ重みなら辞書順で小さい手を残す。合法手の並びに結果が依らないようにするため。 */
        if (!best || found->second > best_weight || (found->second == best_weight && move < *best)) {
            best = move;
            best_weight = found->second;
        }
    }
    return best;
}

std::size_t ReturnConditionedTable::sample_count() const noexcept {
    return sample_count_;
}

TargetAdjuster::TargetAdjuster(const double learning_rate, const double max_offset, const double min_target,
                               const double max_target)
    : learning_rate_(learning_rate), max_offset_(max_offset), min_target_(min_target), max_target_(max_target) {
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0 || learning_rate > 1.0)
        throw std::invalid_argument("learning_rate は0より大きく1以下である必要があります");
    if (!std::isfinite(max_offset) || max_offset < 0.0)
        throw std::invalid_argument("max_offset は0以上の有限な値である必要があります");
    require_finite(min_target, "min_target");
    require_finite(max_target, "max_target");
    if (min_target > max_target)
        throw std::invalid_argument("min_target は max_target 以下である必要があります");
}

void TargetAdjuster::observe(const double desired_return, const double achieved_return) {
    require_finite(desired_return, "desired_return");
    require_finite(achieved_return, "achieved_return");
    const double next = offset_ + learning_rate_ * (desired_return - achieved_return);
    offset_ = std::min(max_offset_, std::max(-max_offset_, next));
}

double TargetAdjuster::command(const double desired_return) const {
    require_finite(desired_return, "desired_return");
    return std::min(max_target_, std::max(min_target_, desired_return + offset_));
}

double TargetAdjuster::offset() const noexcept {
    return offset_;
}

AdoptionDecision judge_adoption(const AdoptionEvidence& evidence, const std::uint32_t min_league_games) {
    if (min_league_games == 0)
        throw std::invalid_argument("min_league_games は1以上である必要があります");
    require_finite(evidence.imitation_accuracy, "imitation_accuracy");
    if (evidence.imitation_accuracy < 0.0 || evidence.imitation_accuracy > 1.0)
        throw std::invalid_argument("imitation_accuracy は0以上1以下である必要があります");

    // 対局数は桁あふれを避けるため64ビットで数える
    const std::uint64_t games = static_cast<std::uint64_t>(evidence.wins) + evidence.draws + evidence.losses;
    if (games == 0)
        return AdoptionDecision{false, "リーグ対局が無いため採用しない", 0.0};

    const double score_rate =
        (static_cast<double>(evidence.wins) + 0.5 * static_cast<double>(evidence.draws)) / static_cast<double>(games);
    if (games < min_league_games)
        return AdoptionDecision{false, "リーグ対局数が下限に達しないため採用しない", score_rate};
    if (score_rate <= 0.5)
        return AdoptionDecision{false, "基準手法を上回らないため採用しない（模倣の一致率は採用の根拠にしない）",
                                score_rate};
    return AdoptionDecision{true, "基準手法を上回ったため採用する", score_rate};
}

} /* namespace kadoka::return_conditioning */
