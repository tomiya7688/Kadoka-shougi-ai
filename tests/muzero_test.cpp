#include "kadoka/movegen.hpp"
#include "kadoka/muzero/search.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <iostream>
#include <memory>

using namespace kadoka::shogi;

namespace {
int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗を数えて名前を出力する" },
  "引数": { "condition": "条件", "name": "検査名" }
}
*/
void check(bool condition, const char* name) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}

/*
{
  "責務": { "is_legal": "探索の結果が合法手かを調べる" },
  "引数": { "position": "局面", "result": "結果" },
  "戻り値": { "legal": "合法なら true" }
}
*/
bool is_legal(const Position& position, const SearchResult& result) {
    const auto moves = generate_legal_moves(position);
    return result.action == EngineAction::Move && std::any_of(moves.begin(), moves.end(), [&](const Move& m) {
               return move_to_usi(m) == move_to_usi(result.best_move);
           });
}
} // namespace

/*
{
  "責務": { "main": "3部分の分離、学習、潜在探索と既知ルール探索の Engine 接続、比較対局を検証する" },
  "戻り値": { "code": "全て成功なら 0" }
}
*/
int main() {
    auto model = std::make_shared<muzero::ReferenceModel>(8, 7);
    const Position start = Position::startpos();
    muzero::SearchConfig config;
    config.simulations = 40;
    config.max_children = 8;
    muzero::PlanningEngine latent(model, model, model, config);
    muzero::PlanningEngine rules(model, nullptr, model, config);

    const auto latent_outcome = latent.plan(start, {});
    check(latent_outcome.simulations == 40, "latent simulations");
    check(latent_outcome.rule_calls == 0, "latent search does not call rules below the root");
    check(rules.plan(start, {}).rule_calls > 0, "known-rules search calls rules");
    check(is_legal(start, latent.search(start, {})), "latent move is legal");
    check(is_legal(start, rules.search(start, {})), "rules move is legal");
    SearchLimits limits;
    limits.node_limit = 5;
    check(latent.search(start, limits).nodes == 5, "node limit");

    // 後手番は盤を回すので、対称な初期配置の観測は同じになる
    const Position white = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    check(model->represent(muzero::encode_observation(white)) == model->represent(muzero::encode_observation(start)),
          "observation is side relative");

    // 1手詰め: 既知ルール探索は終局の報酬で詰みを選ぶ
    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    muzero::SearchConfig wide = config;
    wide.simulations = 600;
    muzero::PlanningEngine solver(model, nullptr, model, wide);
    check(move_to_usi(solver.search(mate, {}).best_move) == "G*5b", "rules search finds mate in one");

    const auto samples = muzero::self_play_samples(rules, 3, 12, 3);
    check(samples.size() == 12 && samples.front().steps.size() == 4, "self play samples");
    float first = 0.0F;
    float last = 0.0F;
    for (int epoch = 0; epoch < 30; ++epoch) {
        last = 0.0F;
        for (const auto& sample : samples) {
            last += model->train(sample, 0.01F);
        }
        if (epoch == 0) {
            first = last;
        }
    }
    check(last < first, "training reduces loss");

    // 報酬を持つ標本で dynamics の報酬予測が目標へ近づく
    muzero::TrainingSample reward_sample{muzero::encode_observation(start), {{}, {}}};
    reward_sample.steps[0].action = {60, 51, false};
    reward_sample.steps[0].reward = 1.0F;
    for (int i = 0; i < 200; ++i) {
        model->train(reward_sample, 0.05F);
    }
    const auto state = model->represent(reward_sample.observation);
    check(model->step(state, {60, 51, false}).reward > 0.5F, "dynamics learns reward");

    const auto report = muzero::play_match(latent, rules, 2, 4, 10, 1, {});
    check(report.first.wins + report.second.wins + report.draws == 2, "match games");
    check(report.first.nodes > 0 && report.second.nodes > 0, "match nodes");
    return failures == 0 ? 0 : 1;
}
