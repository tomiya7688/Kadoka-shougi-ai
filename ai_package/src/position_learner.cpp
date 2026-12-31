#include "kadoka/ai_package/position_learner.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::shogi::ai_package {

namespace {

// 終局結果を、指定した手番側の視点の値（勝ち +1、負け -1、引き分け 0）へ変換する
double outcome_for_side(GameOutcome outcome, bool black_to_move) {
    if (outcome == GameOutcome::draw) {
        return 0.0;
    }
    const bool black_won = outcome == GameOutcome::black_win;
    return black_won == black_to_move ? 1.0 : -1.0;
}

} // namespace

TabularMonteCarloLearner::TabularMonteCarloLearner(double discount) : discount_(discount) {
    // 割引率は終局から遡る重みなので、0以上1以下の有限値だけを許す
    if (!std::isfinite(discount) || discount < 0.0 || discount > 1.0) {
        throw std::invalid_argument("割引率は0以上1以下の有限値である必要があります");
    }
}

std::string_view TabularMonteCarloLearner::learner_id() const noexcept {
    return "tabular_monte_carlo";
}

void TabularMonteCarloLearner::learn_episode(ExperienceStore& store, const Episode& episode, ExperienceSource source) {
    if (episode.steps.empty()) {
        throw std::invalid_argument("着手列が空の対局は学習できません");
    }
    // 途中の手だけ統計が更新されないよう、全手の入力を先に検証する
    for (const EpisodeStep& step : episode.steps) {
        validate_visit_input(step.legal_actions, step.selected_action);
    }
    const std::size_t last = episode.steps.size() - 1;
    for (std::size_t t = 0; t < episode.steps.size(); ++t) {
        const EpisodeStep& step = episode.steps[t];
        // 到達と選択を記録する（ここで N(s) と N(s,a) が1増える）
        store.record_visit(step.key, step.legal_actions, step.selected_action, source);

        // 終局から遡った手数に応じて割引した、この手番側の目標値
        const double terminal = outcome_for_side(episode.outcome, step.key.side_to_move_is_black());
        const double target = terminal * std::pow(discount_, static_cast<double>(last - t));

        PositionStats* stats = store.find_mutable(step.key);
        // record_visit直後のため必ず存在する
        if (stats == nullptr) {
            throw std::logic_error("記録直後の局面統計が見つかりません");
        }
        // 標本平均: 新しい値 = 旧値 + (目標 - 旧値) / 回数
        stats->value += (target - stats->value) / static_cast<double>(stats->visit_count);
        ActionStats& action = stats->actions[step.selected_action];
        action.q_value += (target - action.q_value) / static_cast<double>(action.visit_count);
    }
    store.advance_learning_version();
}

double TabularMonteCarloLearner::value(const ExperienceStore& store, const PositionKey& key) const {
    const PositionStats* stats = store.find(key);
    return stats == nullptr ? 0.0 : stats->value;
}

double TabularMonteCarloLearner::action_value(const ExperienceStore& store, const PositionKey& key,
                                              std::string_view action) const {
    const PositionStats* stats = store.find(key);
    if (stats == nullptr) {
        return 0.0;
    }
    const auto found = stats->actions.find(action);
    return found == stats->actions.end() ? 0.0 : found->second.q_value;
}

} // namespace kadoka::shogi::ai_package
