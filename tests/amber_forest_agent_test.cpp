#undef NDEBUG
#include "kadoka/amber_forest/training.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::amber_forest;
using kadoka::shogi::Color;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

namespace {

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "実行する処理" }
}
*/
template <typename Action> void expect_invalid(Action action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": { "is_legal": "手が局面の合法手かを返す" },
  "引数": { "position": "局面", "move": "手" },
  "戻り値": { "legal": "合法なら true" }
}
*/
bool is_legal(const Position& position, const kadoka::shogi::Move& move) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    return std::any_of(moves.begin(), moves.end(), [&move](const kadoka::shogi::Move& m) {
        return m.from == move.from && m.to == move.to && m.drop_piece == move.drop_piece && m.promote == move.promote;
    });
}

/*
{
  "責務": { "trained": "初期局面と駒得局面の小さな対局から学習データとモデルを作る" },
  "引数": { "samples": "作った学習データの出力先" },
  "戻り値": { "model": "学習したモデル" }
}
*/
AmberForestModel trained(AmberForestSamples& samples) {
    const Position start = Position::startpos();
    const Position rook_up = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2R 1");
    std::vector<GameRecord> games{{"a", GameSource::Generated, {start}, std::nullopt},
                                  {"b", GameSource::Generated, {rook_up}, Color::Black}};
    samples = build_samples(games, alpha_beta_scorer(1, 1000), RecipeOptions{});
    kadoka::gradient_boosting::GradientBoostingConfig config;
    config.rounds = 8;
    config.learning_rate = 0.5;
    return train_amber_forest(samples, config).model;
}

// {"責務": {"test_features": "特徴の次元と視点の対称性を確かめる"}}
void test_features() {
    const Position start = Position::startpos();
    const auto black = position_features(start, Color::Black);
    assert(black.size() == kPositionFeatureCount);
    assert(black == position_features(start, Color::White));
    const auto moves = kadoka::shogi::generate_legal_moves(start);
    assert(move_features(start, moves.front()).size() == kMoveFeatureCount);
}

// {"責務": {"test_inference": "量子化の一致、温度校正、bundle の往復と拒否を確かめる"}, "引数": {"model": "学習済みモデル", "samples": "学習データ"}}
void test_inference(const AmberForestModel& model, const AmberForestSamples& samples) {
    const QuantizedForest rank(model.rank());
    assert(rank.byte_size() > 0);
    for (const auto& row : samples.rank_x) {
        const FeatureVector x(row.begin(), row.end());
        assert(std::abs(rank.predict(x) - model.predict_rank(row)) < 1e-4);
    }
    expect_invalid([&rank] { static_cast<void>(rank.predict(FeatureVector{1})); });

    const std::vector<WdlOutput> confident{{0.98, 0.01, 0.01}, {0.98, 0.01, 0.01}};
    const std::vector<int> mixed{0, 2};
    const double temperature = fit_temperature(confident, mixed);
    assert(temperature > 1.0);
    assert(wdl_log_loss(confident, mixed, temperature) < wdl_log_loss(confident, mixed, 1.0));
    expect_invalid([] { static_cast<void>(apply_temperature(WdlOutput{}, 0.0)); });

    AmberForestConfig config;
    config.model_version = "t1";
    config.data_recipe = "tiny";
    config.temperature = temperature;
    config.use_rank = false;
    const std::string text = serialize_bundle(config, model);
    const AmberForestBundle restored = deserialize_bundle(text);
    assert(restored.config.temperature == temperature && !restored.config.use_rank);
    assert(serialize_bundle(restored.config, restored.model) == text);
    expect_invalid([&text] { static_cast<void>(deserialize_bundle(text + "x")); });
    expect_invalid([] { static_cast<void>(deserialize_bundle("amber_forest_bundle v2\n")); });
}

// {"責務": {"test_engine": "合法手、制限と取消の fallback、詰み、ablation を確かめる"}, "引数": {"model": "学習済みモデル"}}
void test_engine(const AmberForestModel& model) {
    const Position start = Position::startpos();
    AmberForestEngine engine(model, AmberForestConfig{});
    const auto full = engine.search(start, SearchLimits{});
    assert(full.action == EngineAction::Move && is_legal(start, full.best_move));
    assert(full.depth == 2 && full.nodes > 0);

    SearchLimits few;
    few.node_limit = 1;
    const auto limited = engine.search(start, few);
    assert(is_legal(start, limited.best_move) && limited.depth == 0);

    AmberForestEngine cancelled(model, AmberForestConfig{}, [] { return true; });
    const auto stopped = cancelled.search(start, SearchLimits{});
    assert(is_legal(start, stopped.best_move) && stopped.depth == 0);

    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    for (const bool ablated : {false, true}) {
        AmberForestConfig config;
        config.use_rank = !ablated;
        config.use_wdl = !ablated;
        config.quantized = !ablated;
        config.depth = 1;
        AmberForestEngine variant(model, config);
        const auto result = variant.search(mate, SearchLimits{});
        assert(kadoka::shogi::generate_legal_moves(mate.after_move(result.best_move)).empty());
    }

    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    assert(engine.search(mated, SearchLimits{}).action == EngineAction::Resign);
    AmberForestConfig bad;
    bad.depth = 0;
    expect_invalid([&model, &bad] { AmberForestEngine invalid(model, bad); });
}

// {"責務": {"test_training": "教師値、外部棋譜の上限、採用判定、先後交換の比較を確かめる"}, "引数": {"model": "学習済みモデル", "samples": "学習データ"}}
void test_training(const AmberForestModel& model, const AmberForestSamples& samples) {
    assert(teacher_target(0) == 0.5 && teacher_target(1000000) == 1.0 && teacher_target(-999999) == 0.0);

    const Position start = Position::startpos();
    const ChildScorer zero = [](const Position&) { return 0; };
    const GameRecord external{"x", GameSource::External, {start}, Color::Black};
    expect_invalid([&] { static_cast<void>(build_samples({external}, zero, RecipeOptions{})); });
    const GameRecord own{"g", GameSource::Generated, {start}, std::nullopt};
    const auto capped = build_samples({own, own, own, own, external, external}, zero, RecipeOptions{});
    assert(capped.wdl_x.size() == 5 && capped.wdl_heldout_x.empty());
    assert(!should_adopt(model, model, capped));
    AmberForestSamples held = samples;
    held.wdl_heldout_x = samples.wdl_x;
    held.wdl_heldout_outcome = samples.wdl_outcome;
    held.rank_heldout_x = samples.rank_x;
    held.rank_heldout_target = samples.rank_target;
    assert(!should_adopt(model, model, held));

    AmberForestConfig config;
    config.depth = 1;
    AmberForestEngine candidate(model, config);
    config.use_rank = false;
    config.use_wdl = false;
    AmberForestEngine baseline(model, config);
    const std::vector<Position> openings{start};
    const auto comparison = compare_engines(candidate, baseline, openings, SearchLimits{}, 6);
    assert(comparison.wins + comparison.draws + comparison.losses == 2);
    assert(comparison.nodes[0] > 0 && comparison.nodes[1] > 0);
    const auto record = play_game(candidate, candidate, start, SearchLimits{}, 4, "self");
    assert(record.game.positions.size() == 4 && !record.game.winner);
}

} // namespace

// {"責務": {"main": "琥珀の森の特徴・推論・Engine・学習データの試験を順に実行する"}, "戻り値": {"code": "成功は 0"}}
int main() {
    AmberForestSamples samples;
    const AmberForestModel model = trained(samples);
    test_features();
    test_inference(model, samples);
    test_engine(model);
    test_training(model, samples);
    return 0;
}
