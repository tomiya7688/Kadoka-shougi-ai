/* {
  "責務": {"latent_jepa_engine_test": "特徴量・独立学習 recipe・Policy/WDL・停止遵守・複数未来・Registry・ablation と先後交換対局を検証し、測定値を出力する"},
  "依存": ["kadoka_shogi_latent_jepa_engine", "kadoka_shogi_alpha_beta"]
} */
#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/latent_jepa/jepa_engine.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numeric>
#include <stdexcept>

using namespace kadoka::shogi;
using namespace kadoka::latent_jepa;

namespace {

/* {
  "責務": {"MaterialBaseline": "学習に使っていない既存手法の相手（固定の駒価値の αβ、深さ1）"}
} */
class MaterialBaseline final : public Engine {
  public:
    /* {"責務": {"name": "名前を返す"}, "戻り値": {"name": "material_alpha_beta"}} */
    [[nodiscard]] std::string name() const override {
        return "material_alpha_beta";
    }

    /* {"責務": {"search": "駒価値の αβ で手を選ぶ"}, "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "最善手"}} */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = 1;
        if (limits.node_limit) {
            options.node_limit = static_cast<std::int64_t>(*limits.node_limit);
        }
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const auto found = searcher.search(position, options);
        SearchResult result;
        result.best_move = found.best_move.value_or(generate_legal_moves(position).front());
        result.nodes = static_cast<std::uint64_t>(found.nodes);
        return result;
    }
};

/* {"責務": {"small_recipe": "試験用の小さい学習条件を返す"}, "戻り値": {"recipe": "条件"}} */
JepaRecipe small_recipe() {
    JepaRecipe recipe;
    recipe.seed = 551;
    recipe.games = 4;
    recipe.max_plies = 60;
    recipe.epochs = 1;
    recipe.batch_size = 16;
    return recipe;
}

/* {"責務": {"is_legal": "手が合法かを返す"}, "引数": {"position": "局面", "move": "手"}, "戻り値": {"legal": "真偽"}} */
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": {"report_match": "ablation の1条件を先後交換で指して測定値を出力し、基本の不変条件を検査する"},
  "引数": {"label": "条件名", "subject": "対象", "opponent": "相手"}
} */
void report_match(const char* label, Engine& subject, Engine& opponent) {
    PairedMatchConfig config;
    config.pairs = 2;
    config.max_plies = 80;
    config.seed = 99;
    config.limits.node_limit = 600;
    config.limits.time_limit = std::chrono::milliseconds(200);
    config.grace_ms = 100.0;
    const MatchReport r = play_paired_matches(subject, opponent, config);
    assert(r.games == 4);
    assert(r.subject.wins + r.opponent.wins + r.draws == r.games);
    assert(r.subject.moves > 0 && r.opponent.moves > 0);
    std::printf("%s: W%zu L%zu D%zu mean_ms=%.2f max_ms=%.2f nodes/move=%.1f over=%zu\n", label, r.subject.wins,
                r.opponent.wins, r.draws, r.subject.total_ms / static_cast<double>(r.subject.moves), r.subject.max_ms,
                static_cast<double>(r.subject.nodes) / static_cast<double>(r.subject.moves), r.subject.over_deadline);
}

} // namespace

/* {"責務": {"main": "全検査を実行する"}, "戻り値": {"code": "成功は0"}} */
int main() {
    const Position start = Position::startpos();

    /* 特徴量: 初期局面は両視点で同じになり、応手の有無が欄に出る */
    const auto black = observation_features(start, Color::Black);
    assert(black.size() == kObservationDim);
    assert(black == observation_features(start, Color::White));
    assert(std::accumulate(black.begin(), black.end(), 0.0) == 40.0);
    const Move first = generate_legal_moves(start).front();
    const Position second_position = start.after_move(first);
    const Move reply = generate_legal_moves(second_position).front();
    assert(action_features(first, nullptr, Color::Black)[2 * kMoveDim] == 0.0);
    assert(action_features(first, &reply, Color::Black)[2 * kMoveDim] == 1.0);

    /* recipe: 同じ条件は同じ重み、違う seed は違う重み、不正値は拒否 */
    const JepaModel model = train_model(small_recipe());
    assert(model.transitions >= 2);
    assert(train_model(small_recipe()).model_hash == model.model_hash);
    JepaRecipe other = small_recipe();
    other.seed = 552;
    assert(train_model(other).model_hash != model.model_hash);
    JepaRecipe invalid = small_recipe();
    invalid.batch_size = 1;
    try {
        (void)train_model(invalid);
        assert(false);
    } catch (const std::invalid_argument&) {
    }

    /* Policy/WDL: 確率の和は1、選んだ手は合法で、複数の未来を評価する */
    const Wdl p = model.wdl(model.core.encode(black));
    assert(std::fabs(p.win + p.draw + p.loss - 1.0) < 1e-9);
    JepaEngine engine(model);
    const SearchResult full = engine.search(start, {});
    assert(is_legal(start, full.best_move));
    assert(full.depth == 2);
    double total = 0.0;
    for (const PolicyEntry& entry : engine.policy()) {
        total += entry.probability;
        assert(entry.futures > 1);
    }
    assert(std::fabs(total - 1.0) < 1e-9);
    assert(engine.search(start, {}).best_move.to == full.best_move.to);

    /* 停止遵守: node・取消・期限で打ち切っても合法手を返し、浅い完了結果を使う */
    SearchLimits limits;
    limits.node_limit = 40;
    const SearchResult limited = engine.search(start, limits);
    assert(limited.nodes <= 40 && limited.depth == 1 && is_legal(start, limited.best_move));
    limits.node_limit = 0;
    const SearchResult none = engine.search(start, limits);
    assert(none.nodes == 0 && is_legal(start, none.best_move));
    engine.set_cancel([] { return true; });
    const SearchResult cancelled = engine.search(start, {});
    assert(cancelled.nodes == 0 && is_legal(start, cancelled.best_move));
    engine.set_cancel({});
    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    assert(engine.search(start, expired).nodes == 0);

    /* 詰みは Core の判定を使う（頭金の一手詰み）。詰まされた側は投了する */
    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    const SearchResult mated = engine.search(mate, {});
    assert(generate_legal_moves(mate.after_move(mated.best_move)).empty());
    assert(engine.search(mate.after_move(mated.best_move), {}).action == EngineAction::Resign);

    /* Registry: 条件が違えば別の個体になる */
    kadoka::best::ParticipantRegistry registry;
    JepaSearchConfig mean;
    mean.aggregation = ReplyAggregation::mean;
    const auto worst_id = register_jepa_participant(registry, model, {});
    const auto mean_id = register_jepa_participant(registry, model, mean);
    assert(!(worst_id == mean_id) && registry.participants().size() == 2);

    /* ablation と測定: 同じ node・時間の予算で、未学習の相手（αβ）と先後交換する */
    JepaRecipe plain = small_recipe();
    plain.variance_weight = 0.0;
    plain.covariance_weight = 0.0;
    JepaRecipe untrained = small_recipe();
    untrained.games = 1;
    untrained.max_plies = 2;
    untrained.batch_size = 2;
    JepaSearchConfig shallow_config;
    shallow_config.reply_limit = 1;
    MaterialBaseline baseline;
    JepaEngine no_regularization(train_model(plain));
    JepaEngine near_untrained(train_model(untrained));
    JepaEngine one_future(model, shallow_config);
    report_match("full", engine, baseline);
    report_match("no_regularization", no_regularization, baseline);
    report_match("near_untrained", near_untrained, baseline);
    report_match("one_future", one_future, baseline);
    report_match("mean_future", *std::make_unique<JepaEngine>(model, mean), baseline);
    std::printf("memory_bytes=%zu transitions=%zu decisive=%zu\n", model.memory_bytes(), model.transitions,
                model.decisive_games);
    return 0;
}
