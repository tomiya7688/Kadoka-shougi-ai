#include "kadoka/diffu_search/experiment.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace {

using namespace kadoka::diffu_search;
using kadoka::shogi::Position;

/*
{ "責務": { "check": "条件が偽なら失敗させる" }, "処理": ["例外を投げる"],
  "引数": { "ok": "条件", "what": "内容" }, "戻り値": [], "エラー": { "std::runtime_error": "条件が偽" } }
*/
void check(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}

/*
{ "責務": { "tiny": "試験用の小さいモデル設定を作る" }, "処理": ["幅と時刻数を小さくする"],
  "引数": { "horizon": "先読み手数", "layout": "系列の構成" }, "戻り値": { "config": "設定" } }
*/
ModelConfig tiny(int horizon = 2, Layout layout = Layout::state_action) {
    ModelConfig config;
    config.spec = {layout, horizon, 1};
    config.width = 8;
    config.hidden = 8;
    config.diffusion_steps = 4;
    config.learning_rate = 0.1;
    return config;
}

/*
{ "責務": { "record": "初手から3手の固定棋譜を作る" }, "処理": ["固定の指し手を設定する"],
  "引数": {}, "戻り値": { "record": "棋譜" } }
*/
GameRecord record() {
    GameRecord game;
    game.id = "fixture-1";
    game.sfen = Position::startpos().to_sfen();
    game.moves = {"7g7f", "3c3d", "8h2b+"};
    game.result = 1;
    return game;
}

/*
{ "責務": { "test_tokens": "局面と着手の往復（打ち・成りを含む）を検査する" }, "処理": ["SFEN と指し手を符号化して戻す"],
  "引数": {}, "戻り値": [] }
*/
void test_tokens() {
    for (const char* sfen : {"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
                             "4k4/9/4+P4/9/9/9/2+r6/9/4K4 w 2P3nbg 1"}) {
        const Position position = Position::from_sfen(sfen);
        const auto restored = decode_state_sfen(encode_state(position));
        check(restored && kadoka::shogi::detail::same_position(position, Position::from_sfen(*restored)),
              "state roundtrip");
        for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
            const auto tokens = encode_action(move);
            const auto back = decode_action(tokens[0], tokens[1], tokens[2]);
            check(back && kadoka::shogi::move_to_usi(*back) == kadoka::shogi::move_to_usi(move), "action roundtrip");
        }
    }
    check(!decode_action(kMask, kMask, kMask), "mask is not a move");
}

/*
{ "責務": { "test_dataset": "系列例・再生診断・漏洩・出典の保存・分割を検査する" }, "処理": ["固定棋譜から系列を作って照合する"],
  "引数": {}, "戻り値": [] }
*/
void test_dataset() {
    const SequenceSpec spec{Layout::state_action, 3, 2};
    const GameRecord game = record();
    const auto examples = make_examples(spec, game);
    check(examples.size() == 3, "example count");
    const std::vector<Position> start{Position::startpos()};
    const auto good = replay_future(spec, start, examples[0].future);
    check(good.legal_prefix == 3 && good.state_mismatches == 0 && good.state_tokens_checked == 192, "replay");
    auto broken = examples[0].future;
    broken[0] = kEnd;
    check(replay_future(spec, start, broken).first_illegal == 0, "illegal first move");
    broken = examples[0].future;
    broken[kActionTokens] = kEnd;
    check(replay_future(spec, start, broken).state_mismatches == 1, "state mismatch");
    check(examples[2].future.back() == kEnd, "terminal mask");

    // 未来だけが違う棋譜でも条件は同じ（漏洩しない）。
    GameRecord other = game;
    other.moves = {"2g2f", "8c8d"};
    other.result = -1;
    check(make_examples(spec, other)[0].condition == examples[0].condition, "no future leak");

    std::stringstream text;
    write_record(text, game);
    const auto restored = read_records(text);
    check(restored.size() == 1 && restored[0].moves == game.moves && restored[0].source == game.source, "records");
    check(split_of("a") == split_of("a"), "split");
}

/*
{ "責務": { "test_diffusion_and_gradient": "遷移の性質と逆伝播の正しさを検査する" },
  "処理": ["分布の合計と端の時刻を確かめる", "数値微分と解析勾配を比べる"], "引数": {}, "戻り値": [] }
*/
void test_diffusion_and_gradient() {
    const Schedule schedule(10);
    for (int t = 1; t <= 10; ++t)
        check(schedule.alpha_bar(t) < schedule.alpha_bar(t - 1), "monotone");
    const std::vector<double> x0{0.7, 0.2, 0.1};
    const auto last = schedule.reverse(2, x0, 1, 0);
    check(std::abs(std::accumulate(last.begin(), last.end(), 0.0) - 1.0) < 1e-9, "normalized");
    const auto middle = schedule.reverse(2, x0, 8, 4);
    check(std::abs(std::accumulate(middle.begin(), middle.end(), 0.0) - 1.0) < 1e-9, "normalized middle");

    Denoiser model(tiny());
    const auto example = make_examples(model.config().spec, record())[0];
    std::mt19937_64 rng(3);
    const auto noisy = model.corrupt_future(example.future, 2, rng);
    std::vector<double> gradient;
    static_cast<void>(model.loss_and_gradient(example, noisy, 2, &gradient));
    // 層ごとに当たるよう、勾配が大きい要素を配列の区間ごとに調べる。
    const std::size_t chunk = gradient.size() / 16;
    for (std::size_t part = 0; part < 16; ++part) {
        std::size_t best = part * chunk;
        for (std::size_t i = best; i < (part + 1) * chunk; ++i) {
            if (std::abs(gradient[i]) > std::abs(gradient[best]))
                best = i;
        }
        const double original = model.parameters()[best];
        model.parameters()[best] = original + 1e-5;
        const double up = model.loss_and_gradient(example, noisy, 2, nullptr);
        model.parameters()[best] = original - 1e-5;
        const double down = model.loss_and_gradient(example, noisy, 2, nullptr);
        model.parameters()[best] = original;
        check(std::abs((up - down) / 2e-5 - gradient[best]) < 1e-6, "gradient");
    }
}

/*
{ "責務": { "test_learning_and_engine": "学習・one-step・推論の合法性・再現・停止・保存を検査する" },
  "処理": ["固定棋譜を過学習させる", "各停止条件を確かめる"], "引数": {}, "戻り値": [] }
*/
void test_learning_and_engine() {
    GameRecord game = record();
    game.moves = {"2g2f", "8c8d"};
    for (const bool one_step : {false, true}) {
        ModelConfig config = tiny(one_step ? 1 : 2, one_step ? Layout::action_only : Layout::state_action);
        config.one_step = one_step;
        Denoiser model(config);
        const auto examples = make_examples(config.spec, game);
        std::mt19937_64 rng(1);
        const double first = model.train_epoch(examples, rng);
        double loss = first;
        for (int epoch = 0; epoch < 150; ++epoch)
            loss = model.train_epoch(examples, rng);
        check(loss < first * 0.5, "loss decreases");
        DiffuSearchEngine engine(model, {});
        const auto result = engine.search(Position::startpos(), {});
        check(kadoka::shogi::move_to_usi(result.best_move) == "2g2f", "learned move");

        std::stringstream saved;
        model.save(saved);
        check(model_hash(Denoiser::load(saved)) == model_hash(model), "save and load");
    }

    for (const Layout layout : {Layout::state_action, Layout::action_only, Layout::state_action_value}) {
        const Denoiser model(tiny(3, layout));
        for (const Correction correction : {Correction::none, Correction::replay, Correction::rerank}) {
            InferenceConfig config;
            config.correction = correction;
            DiffuSearchEngine engine(model, config);
            const Position white =
                Position::startpos().after_move(*kadoka::shogi::move_from_usi(Position::startpos(), "7g7f"));
            const auto a = engine.search(white, {});
            const auto first = engine.trace().root_probability;
            const auto b = engine.search(white, {});
            check(kadoka::shogi::move_from_usi(white, kadoka::shogi::move_to_usi(a.best_move)).has_value(), "legal");
            check(first == engine.trace().root_probability &&
                      kadoka::shogi::move_to_usi(a.best_move) == kadoka::shogi::move_to_usi(b.best_move),
                  "same seed");
            check(engine.trace().samples_completed == 2 && !engine.trace().fallback, "completed");
        }
    }

    DiffuSearchEngine engine(Denoiser(tiny()), {});
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 1;
    check(engine.search(Position::startpos(), limits).nodes == 1 && engine.trace().stop == StopReason::node_limit &&
              !engine.trace().fallback,
          "keeps finished step");
    limits = {};
    limits.time_limit = std::chrono::milliseconds(0);
    static_cast<void>(engine.search(Position::startpos(), limits));
    check(engine.trace().stop == StopReason::time_limit && engine.trace().fallback, "time fallback");
    const std::atomic<bool> cancel{true};
    engine.set_cancel(&cancel);
    static_cast<void>(engine.search(Position::startpos(), {}));
    check(engine.trace().stop == StopReason::cancelled && engine.trace().fallback, "cancel");
    engine.set_cancel(nullptr);
    const auto mated = engine.search(Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1"), {});
    check(mated.action == kadoka::shogi::EngineAction::Resign, "terminal");
}

/*
{ "責務": { "test_experiment": "ablation・自己対局・Champion 判定・Registry 登録を検査する" }, "処理": ["小さい条件で一通り実行する"],
  "引数": {}, "戻り値": [] }
*/
void test_experiment() {
    const std::vector<Denoiser> models{Denoiser(tiny(2)), Denoiser(tiny(4))};
    const auto rows = run_ablation(models, {1, 2}, {}, {record()});
    check(rows.size() == 36, "grid");
    for (const auto& row : rows) {
        check(row.positions == 3 && row.replay_legality >= 0.0 && row.replay_legality <= 1.0 &&
                  row.state_consistency >= 0.0 && row.state_consistency <= 1.0,
              "metrics");
    }
    const std::string sfen = Position::startpos().to_sfen();
    const auto games = self_play(models[0], {}, 2, sfen, 4);
    check(games.size() == 2 && games[0].moves.size() == 4, "self play");
    check(!make_examples(models[0].config().spec, games[0]).empty(), "self play examples");

    kadoka::best::GateThresholds thresholds;
    thresholds.min_games_champion = 2;
    thresholds.min_games_candidate = 2;
    thresholds.min_score_rate = 0.55;
    const Denoiser candidate(tiny(4));
    const auto gate = champion_match(models[0], candidate, {}, 2, sfen, 4, thresholds);
    check(gate.decision && gate.decision->decision == kadoka::best::GateDecisionKind::keep_champion, "draws keep");

    kadoka::best::ParticipantRegistry registry;
    register_participant(registry, models[0], {});
    bool rejected = false;
    try {
        register_participant(registry, models[0], {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "duplicate");
}

} // namespace

/*
{ "責務": { "main": "全試験を実行する" }, "処理": ["順に実行し、失敗は終了コード1にする"], "引数": {}, "戻り値": { "code": "成功は0" } }
*/
int main() {
    try {
        test_tokens();
        test_dataset();
        test_diffusion_and_gradient();
        test_learning_and_engine();
        test_experiment();
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
