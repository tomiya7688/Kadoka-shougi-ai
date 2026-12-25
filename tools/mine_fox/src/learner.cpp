#include "kadoka/mine_fox/learner.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "TabularReturnLearner": "設定を検証して learner を作る" },
  "引数": { "config": "設定" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
TabularReturnLearner::TabularReturnLearner(LearnerConfig config) : config_(config) {
    if (!(config_.discount > 0.0 && config_.discount <= 1.0) || config_.n_step == 0 ||
        !(config_.min_learning_rate >= 0.0 && config_.min_learning_rate <= 1.0) || !(config_.confidence_k > 0.0)) {
        throw std::invalid_argument("invalid learner config");
    }
}

/*
{
  "責務": { "compute_targets": "各手の教師値を、現在の store を読んで計算する" },
  "引数": { "store": "読むだけの store", "trajectory": "指した順の経験" },
  "戻り値": { "targets": "各手の教師値 [0,1]" }
}
*/
std::vector<double> TabularReturnLearner::compute_targets(const ExperienceStore& store,
                                                          std::span<const PositionExperience> trajectory) const {
    const std::size_t length = trajectory.size();
    std::size_t horizon = length;
    if (config_.mode == ReturnMode::Td) {
        horizon = 1;
    } else if (config_.mode == ReturnMode::NStep) {
        horizon = config_.n_step;
    }
    std::vector<double> targets(length, 0.5);
    for (std::size_t t = 0; t < length; ++t) {
        const std::size_t remaining = length - t;
        if (remaining <= horizon) {
            // 終局まで届く。終局までの手数ぶん割引して 0.5 へ寄せる
            const double decay = std::pow(config_.discount, static_cast<double>(remaining - 1));
            targets[t] = 0.5 + (trajectory[t].outcome - 0.5) * decay;
            continue;
        }
        // 届かない。horizon 手先の局面価値を手番の偶奇で揃えて使う
        const PositionExperience& ahead = trajectory[t + horizon];
        double bootstrap = store.state_value(ahead.position_key, config_.weights, config_.confidence_k).value;
        if (horizon % 2 == 1) {
            bootstrap = 1.0 - bootstrap;
        }
        const double decay = std::pow(config_.discount, static_cast<double>(horizon));
        targets[t] = 0.5 + (bootstrap - 0.5) * decay;
    }
    return targets;
}

/*
{
  "責務": { "learn": "経験列から store を更新する" },
  "引数": { "store": "更新対象", "trajectory": "指した順の経験" },
  "副作用": { "store": "更新される" },
  "エラー": { "std::invalid_argument": "経験の値が不正" }
}
*/
void TabularReturnLearner::learn(ExperienceStore& store, std::span<const PositionExperience> trajectory) {
    for (const PositionExperience& experience : trajectory) {
        if (experience.position_key.empty() || experience.selected_action.empty() ||
            !(experience.outcome >= 0.0 && experience.outcome <= 1.0) ||
            !(experience.confidence >= 0.0 && experience.confidence <= 1.0)) {
            throw std::invalid_argument("invalid position experience");
        }
    }
    // 先に全教師値を計算し、更新の順序が教師値へ影響しないようにする
    const std::vector<double> targets = compute_targets(store, trajectory);
    for (std::size_t index = 0; index < trajectory.size(); ++index) {
        const PositionExperience& experience = trajectory[index];
        const std::size_t source = static_cast<std::size_t>(experience.source);
        PositionRecord& record = store.record_experience(experience.position_key);
        const double value_target = experience.value_target.value_or(targets[index]);
        const double action_target = experience.action_target.value_or(targets[index]);
        ExperienceStore::update_estimate(record.value[source], value_target, experience.visit_count,
                                         experience.confidence, config_.min_learning_rate);
        ActionRecord& action = record.actions[experience.selected_action];
        ExperienceStore::update_estimate(action.by_source[source], action_target, experience.visit_count,
                                         experience.confidence, config_.min_learning_rate);
    }
}

} // namespace kadoka::shogi::mine_fox
