#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka;
using merry_slime::DeterminismLevel;
using merry_slime::MerrySlimeConfig;
using merry_slime::MerrySlimeEngine;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [FuncScorer: 手の添字から値を決める差替え確認用のRootScorer],
//   フィールド: [fn_: 合法手の列挙順の添字から値を返す関数] [label_: 部品名]
// }
class FuncScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [FuncScorer: 関数と名前を受けて作る],
    //   引数: [label: 部品名] [fn: 添字から値を返す関数]
    // }
    FuncScorer(std::string label, std::function<double(std::size_t)> fn)
        : fn_(std::move(fn)), label_(std::move(label)) {}

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: 作成時の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return label_;
    }

    // {
    //   責務: [score: 候補手の列挙順の添字から値を作る],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 未使用] [node_limit: 未使用],
    //   戻り値: [input: scale=1・weight=1の入力]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int,
                                                  std::int64_t) const override {
        const auto moves = shogi::generate_legal_moves(position);
        for (std::size_t i = 0; i < moves.size(); ++i)
            if (same_move(moves[i], move)) {
                score_fusion::FusionInput input;
                input.value = fn_(i);
                return input;
            }
        return {};
    }

  private:
    std::function<double(std::size_t)> fn_;
    std::string label_;
};

// {
//   責務: [make_engine: 1つの関数scorerでEngineを作る],
//   引数: [config: 設定] [label: 部品名] [fn: 添字から値を返す関数],
//   戻り値: [engine: 作ったEngine]
// }
std::unique_ptr<MerrySlimeEngine> make_engine(const MerrySlimeConfig& config, const std::string& label,
                                              std::function<double(std::size_t)> fn) {
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
        std::make_shared<FuncScorer>(label, std::move(fn))};
    return std::make_unique<MerrySlimeEngine>(config, std::move(scorers));
}

// {
//   責務: [test_component_swap: 部品を差し替えると選ぶ手と設定hashが変わることを確かめる]
// }
void test_component_swap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto a = make_engine({}, "a", [](std::size_t i) { return i == 3 ? 10.0 : 0.0; });
    auto b = make_engine({}, "b", [](std::size_t i) { return i == 5 ? 10.0 : 0.0; });
    require(same_move(a->search(pos, {}).best_move, moves[3]), "scorer a should pick move 3");
    require(same_move(b->search(pos, {}).best_move, moves[5]), "scorer b should pick move 5");
    require(a->config_hash() != b->config_hash(), "swapping a component must change the config hash");
}

// {
//   責務: [test_aggregation: 複数部品がweight付きで統合されることを確かめる]
// }
void test_aggregation() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto make = [](std::size_t i, double w) {
        return std::make_shared<FuncScorer>("s" + std::to_string(i),
                                            [i, w](std::size_t k) { return k == i ? w : 0.0; });
    };
    MerrySlimeEngine engine({}, {make(1, 1.0), make(2, 3.0)});
    const auto result = engine.search(pos, {});
    require(same_move(result.best_move, moves[2]), "aggregated best should be move 2");
    require(engine.telemetry().candidates == moves.size(), "all candidates should be aggregated");
}

// {
//   責務: [ThrowingScorer: 必ず例外を投げる部品。障害隔離の試験に使う],
//   処理: [1: name で部品名を返す] [2: score で例外を投げる]
// }
class ThrowingScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: 固定の部品名]
    // }
    [[nodiscard]] std::string name() const override {
        return "throwing";
    }

    // {
    //   責務: [score: 常に例外を投げ、障害を模擬する],
    //   エラー: [std::runtime_error: 常に送出する]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position&, const shogi::Move&, int,
                                                  std::int64_t) const override {
        throw std::runtime_error("scorer failure");
    }
};

// {
//   責務: [test_provider_failure: 部品の例外が候補単位の欠損になり、他の部品で統合できて探索全体は止まらないことを確かめる],
//   処理: [1: 例外部品と正常部品を並べる] [2: 正常部品の最善手が選ばれ障害数が候補数と一致することを確かめる] [3: 唯一の部品が失敗しても合法手の先頭へ戻ることを確かめる]
// }
void test_provider_failure() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> mixed{
        std::make_shared<ThrowingScorer>(),
        std::make_shared<FuncScorer>("good", [](std::size_t i) { return i == 4 ? 5.0 : 0.0; })};
    MerrySlimeEngine engine({}, std::move(mixed));
    const auto result = engine.search(pos, {});
    require(same_move(result.best_move, moves[4]), "healthy scorer should decide the move");
    require(engine.telemetry().provider_failures == moves.size(), "each failed call must be counted once");

    std::vector<std::shared_ptr<const merry_slime::RootScorer>> only{std::make_shared<ThrowingScorer>()};
    MerrySlimeEngine alone({}, std::move(only));
    const auto fallback = alone.search(pos, {});
    require(same_move(fallback.best_move, moves.front()), "all-failed search should return the first legal move");
    require(alone.telemetry().candidates == 0, "no candidate should be aggregated when all parts fail");
}

// {
//   責務: [test_deterministic_zero: randomizer=0で同じ入力から同じ出力になることを確かめる]
// }
void test_randomizer_zero() {
    const auto pos = shogi::Position::startpos();
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    std::vector<shogi::Move> picked;
    for (int run = 0; run < 3; ++run) {
        std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
            std::make_shared<merry_slime::AlphaBetaScorer>(evaluator, 100.0, 1.0)};
        MerrySlimeConfig config;
        config.seed = 100 + run; // seedを変えてもrandomizer=0なら結果は同じ
        MerrySlimeEngine engine(config, std::move(scorers));
        const auto result = engine.search(pos, {});
        picked.push_back(result.best_move);
        require(!engine.telemetry().randomized, "randomizer=0 must never randomize");
        if (run > 0)
            require(result.info.find("randomized=0") != std::string::npos, "info should record no randomization");
    }
    require(same_move(picked[0], picked[1]) && same_move(picked[1], picked[2]), "randomizer=0 must be reproducible");
}

// {
//   責務: [test_fixed_seed: randomizer>0でも固定seedなら再現し、同等候補内だけで選ぶことを確かめる]
// }
void test_fixed_seed() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.5;
    config.seed = 42;
    // 添字0〜3が同等（差0.1以内）、残りは明確に劣る。
    auto fn = [](std::size_t i) { return i < 4 ? 1.0 - 0.1 * static_cast<double>(i) : -5.0; };
    auto first = make_engine(config, "x", fn)->search(pos, {});
    auto second = make_engine(config, "x", fn)->search(pos, {});
    require(same_move(first.best_move, second.best_move), "fixed seed must reproduce");
    bool inside = false;
    for (std::size_t i = 0; i < 4; ++i)
        inside = inside || same_move(first.best_move, moves[i]);
    require(inside, "randomizer must stay within the near-best set");
    // seedを振ると同等集合内で複数の手が現れる。
    std::vector<bool> seen(4, false);
    for (std::uint64_t s = 1; s <= 64; ++s) {
        config.seed = s;
        const auto r = make_engine(config, "x", fn)->search(pos, {});
        for (std::size_t i = 0; i < 4; ++i)
            if (same_move(r.best_move, moves[i]))
                seen[i] = true;
    }
    int distinct = 0;
    for (const bool s : seen)
        distinct += s ? 1 : 0;
    require(distinct >= 2, "different seeds should spread across the near-best set");
}

// {
//   責務: [test_clear_gap: 明確な評価差ではrandomizerが不発になることを確かめる]
// }
void test_clear_gap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.3;
    for (std::uint64_t s = 1; s <= 32; ++s) {
        config.seed = s;
        auto engine = make_engine(config, "gap", [](std::size_t i) { return i == 7 ? 5.0 : 0.0; });
        const auto r = engine->search(pos, {});
        require(same_move(r.best_move, moves[7]), "clear gap must keep the best move");
        require(!engine->telemetry().randomized, "randomizer must not fire on a clear gap");
    }
}

// {
//   責務: [test_cancel_and_strict: 中断・時間上限・Strictでの時間上限の無視・合法手先頭への戻りを確かめる]
// }
void test_cancel_and_strict() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto engine = make_engine({}, "c", [](std::size_t) { return 1.0; });
    engine->request_cancel();
    const auto cancelled = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "cancel", "cancel should be recorded");
    require(same_move(cancelled.best_move, moves.front()), "cancel before any candidate falls back to first legal");
    engine->clear_cancel();
    shogi::SearchLimits zero;
    zero.time_limit = std::chrono::milliseconds{0};
    (void)engine->search(pos, zero);
    require(engine->telemetry().stop_reason == "time_limit", "logical mode honors the time limit");
    MerrySlimeConfig strict;
    strict.determinism = DeterminismLevel::Strict;
    auto strict_engine = make_engine(strict, "c", [](std::size_t) { return 1.0; });
    (void)strict_engine->search(pos, zero);
    require(strict_engine->telemetry().stop_reason == "complete", "strict mode ignores the time limit");
}

// {
//   責務: [test_inference_limit: 推論回数上限が候補の評価試行数の停止として働き、設定hashへ反映されることを確かめる],
//   処理: [1: 上限3の設定で平初期局面（合法手多数）を探索する] [2: 停止理由がinference_limitで、評価候補が3件であることを確かめる] [3: 上限なしとhashが異なることを確かめる]
// }
void test_inference_limit() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig limited;
    limited.inference_limit = 3;
    auto engine = make_engine(limited, "limit", [](std::size_t i) { return static_cast<double>(i); });
    const auto result = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "inference_limit", "inference limit should stop the search");
    require(engine->telemetry().candidates == 3, "exactly three candidates should be evaluated");
    auto unlimited = make_engine({}, "limit", [](std::size_t i) { return static_cast<double>(i); });
    (void)unlimited->search(pos, {});
    require(unlimited->telemetry().stop_reason == "complete", "without a limit the search should complete");
    require(engine->config_hash() != unlimited->config_hash(), "the inference limit must change the config hash");
}

// {
//   責務: [test_confidence_stop: 確信度停止が評価済み候補から計算した確信度で働くことを確かめる],
//   処理: [1: 深さ2の確信度0.2を閾値0.19で超え、候補評価前に停止することを確かめる] [2: 閾値1.0では停止しないことを確かめる]
// }
void test_confidence_stop() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig stop;
    stop.confidence_stop = shogi::ai_package::ConfidenceStopConfig{0.19, 1};
    auto engine = make_engine(stop, "conf", [](std::size_t i) { return static_cast<double>(i); });
    const auto result = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "confidence", "confidence above threshold should stop the search");
    require(engine->telemetry().candidates == 0, "depth-only confidence should stop before any candidate");
    require(same_move(result.best_move, shogi::generate_legal_moves(pos).front()),
            "a search stopped before any candidate should fall back to the first legal move");

    MerrySlimeConfig strict_threshold;
    strict_threshold.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.0, 1};
    auto never = make_engine(strict_threshold, "conf", [](std::size_t i) { return static_cast<double>(i); });
    (void)never->search(pos, {});
    require(never->telemetry().stop_reason == "complete", "threshold 1.0 should not stop the search");
    require(never->config_hash() != engine->config_hash(), "the confidence rule must change the config hash");
}

// {
//   責務: [test_invalid: 不正設定とSearchLimitsの予算反映を確かめる]
// }
void test_invalid() {
    MerrySlimeConfig bad_inference;
    bad_inference.inference_limit = 0;
    bool inference_thrown = false;
    try {
        make_engine(bad_inference, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        inference_thrown = true;
    }
    require(inference_thrown, "inference limit 0 must throw");
    MerrySlimeConfig bad_threshold;
    bad_threshold.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.5, 1};
    bool threshold_thrown = false;
    try {
        make_engine(bad_threshold, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        threshold_thrown = true;
    }
    require(threshold_thrown, "confidence threshold above 1 must throw");
    MerrySlimeConfig bad;
    bad.randomizer = 1.5;
    bool thrown = false;
    try {
        make_engine(bad, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "randomizer out of range must throw");
    thrown = false;
    try {
        MerrySlimeEngine({}, {});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty scorers must throw");
    shogi::SearchLimits limits;
    limits.depth_limit = 1;
    auto engine = make_engine({}, "d", [](std::size_t) { return 0.0; });
    require(engine->search(shogi::Position::startpos(), limits).depth == 1, "depth_limit should cap depth");
}

/*
{
  "責務": { "append_move": "履歴の末尾の局面から指し手で進めた局面を履歴へ足す" },
  "引数": {
    "history": "追記する履歴（空であってはならない）",
    "move": "末尾の局面に対する合法手"
  },
  "副作用": "history へ1局面を追加する"
}
*/
void append_move(std::vector<shogi::Position>& history, const shogi::Move& move) {
    history.push_back(history.back().after_move(move));
}

/*
{
  "責務": { "append_quiet_king_cycle": "先後の玉の往復4手（千日手の周期）を履歴へ足す" },
  "引数": { "history": "追記する履歴" },
  "副作用": "history へ4局面を追加する"
}
*/
void append_quiet_king_cycle(std::vector<shogi::Position>& history) {
    append_move(history, shogi::Move{shogi::Square{5, 9}, shogi::Square{4, 9}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{5, 1}, shogi::Square{4, 1}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{4, 9}, shogi::Square{5, 9}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{4, 1}, shogi::Square{5, 1}, shogi::PieceType::None, false});
}

/*
{
  "責務": { "append_black_check_cycle": "先手の飛車が王手を繰り返す4手（連続王手の周期）を履歴へ足す" },
  "引数": { "history": "追記する履歴" },
  "副作用": "history へ4局面を追加する"
}
*/
void append_black_check_cycle(std::vector<shogi::Position>& history) {
    append_move(history, shogi::Move{shogi::Square{4, 2}, shogi::Square{5, 2}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{5, 1}, shogi::Square{4, 1}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{5, 2}, shogi::Square{4, 2}, shogi::PieceType::None, false});
    append_move(history, shogi::Move{shogi::Square{4, 1}, shogi::Square{5, 1}, shogi::PieceType::None, false});
}

/*
{
  "責務": { "find_move_to": "根の合法手のうち、着手後の局面が目標と盤面・持ち駒・手番で一致する手を探す" },
  "引数": {
    "root": "根の局面",
    "target": "到達させたい局面"
  },
  "戻り値": { "move": "一致する合法手" },
  "エラー": { "std::runtime_error": "一致する合法手が無い" }
}
*/
shogi::Move find_move_to(const shogi::Position& root, const shogi::Position& target) {
    for (const shogi::Move& move : shogi::generate_legal_moves(root)) {
        if (shogi::detail::same_position(root.after_move(move), target)) {
            return move;
        }
    }
    throw std::runtime_error("no legal move reaches the target position");
}

/*
{
  "責務": { "index_of": "合法手の列の中で指定の手の添字を返す" },
  "引数": {
    "moves": "合法手の列",
    "move": "探す手"
  },
  "戻り値": { "index": "添字" },
  "エラー": { "std::runtime_error": "列に無い" }
}
*/
std::size_t index_of(const std::vector<shogi::Move>& moves, const shogi::Move& move) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (same_move(moves[i], move)) {
            return i;
        }
    }
    throw std::runtime_error("move is not in the legal move list");
}

/*
{
  "責務": { "HistoryOutcome": "同じ局面・同じ部品で、履歴なしと履歴つきの選択を並べて持つ" },
  "フィールド": {
    "legacy": "履歴なしの search(position, limits) が選んだ手",
    "with_history": "履歴つき search(request) が選んだ手",
    "rule_decided": "履歴つき探索で規則値が固定した候補数"
  }
}
*/
struct HistoryOutcome {
    shogi::Move legacy{};
    shogi::Move with_history{};
    std::size_t rule_decided = 0;
};

/*
{
  "責務": { "run_history_case": "末尾を根とする履歴に対し、指定の手だけを高く評価する部品で、履歴なしと履歴つきの選択を比べる" },
  "処理": [
    "根の合法手の中で favored の添字を求め、その手を favored_value、他を other_value とする部品を作る",
    "履歴なしで探索し、規則値が使われないことを確かめる",
    "履歴つきで探索し、選んだ手と規則値の件数を返す"
  ],
  "引数": {
    "history": "末尾が根の局面である履歴（3局面以上）",
    "favored": "部品が高く評価する根の合法手",
    "favored_value": "favored の部品値",
    "other_value": "それ以外の部品値"
  },
  "戻り値": { "outcome": "履歴なしと履歴つきの結果" },
  "エラー": { "std::runtime_error": "試験の前提が崩れた場合（規則値が使われないはずの履歴なし探索で規則値が出た場合を含む）" }
}
*/
HistoryOutcome run_history_case(const std::vector<shogi::Position>& history, const shogi::Move& favored,
                                double favored_value, double other_value) {
    const shogi::Position& root = history.back();
    const std::size_t favored_index = index_of(shogi::generate_legal_moves(root), favored);
    auto engine = make_engine({}, "favor", [favored_index, favored_value, other_value](std::size_t i) {
        return i == favored_index ? favored_value : other_value;
    });
    HistoryOutcome outcome;
    outcome.legacy = engine->search(root, {}).best_move;
    require(engine->telemetry().rule_decided == 0, "legacy search must not apply the history rule");
    const shogi::SearchRequest request{root, {}, shogi::SearchHistoryView{std::span<const shogi::Position>(history)}};
    outcome.with_history = engine->search(request).best_move;
    outcome.rule_decided = engine->telemetry().rule_decided;
    return outcome;
}

// {
//   責務: [test_history_draw: 同一局面の4回目への着手が引き分け（0）として扱われ、部品の高評価より劣ることを確かめる]
// }
void test_history_draw() {
    std::vector<shogi::Position> history{shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
    for (int i = 0; i < 3; ++i) {
        append_quiet_king_cycle(history);
    }
    const shogi::Position& root = history.back();
    const shogi::Move repeat = find_move_to(root, history[1]);
    std::vector<shogi::Position> after = history;
    after.push_back(root.after_move(repeat));
    require(shogi::adjudicate_repetition(after).status == shogi::RepetitionStatus::Draw,
            "the test premise must be a draw by repetition");

    const HistoryOutcome outcome = run_history_case(history, repeat, 5.0, 1.0);
    require(same_move(outcome.legacy, repeat), "without history the favored move should win");
    require(!same_move(outcome.with_history, repeat), "a draw by repetition must not be chosen over 1.0");
    require(outcome.rule_decided == 1, "exactly the repeating move should be rule-decided");
}

// {
//   責務: [test_history_perpetual_loss: 連続王手をしている側の手番で4回目へ進むと反則負けとして扱われ、高評価でも選ばれないことを確かめる]
// }
void test_history_perpetual_loss() {
    std::vector<shogi::Position> history{shogi::Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};
    for (int i = 0; i < 3; ++i) {
        append_black_check_cycle(history);
    }
    const shogi::Position& root = history.back();
    const shogi::Move repeat = find_move_to(root, history[1]);
    std::vector<shogi::Position> after = history;
    after.push_back(root.after_move(repeat));
    require(shogi::adjudicate_repetition(after).status == shogi::RepetitionStatus::BlackLosesPerpetualCheck,
            "the test premise must be a perpetual check by black");

    const HistoryOutcome outcome = run_history_case(history, repeat, 5.0, 1.0);
    require(same_move(outcome.legacy, repeat), "without history the favored move should win");
    require(!same_move(outcome.with_history, repeat), "the checking side's perpetual check must lose");
    require(outcome.rule_decided == 1, "exactly the perpetual-check move should be rule-decided");
}

// {
//   責務: [test_history_perpetual_win: 相手が連続王手をしていた4回目への着手が勝ちとして扱われ、低評価でも選ばれることを確かめる]
// }
void test_history_perpetual_win() {
    std::vector<shogi::Position> history{shogi::Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};
    for (int i = 0; i < 3; ++i) {
        append_black_check_cycle(history);
    }
    // 末尾を1局面戻し、白番の局面を根にする。白の着手で先頭の局面が4回目になる。
    history.pop_back();
    const shogi::Position& root = history.back();
    const shogi::Move repeat = find_move_to(root, history[0]);

    const HistoryOutcome outcome = run_history_case(history, repeat, -5.0, 1.0);
    require(same_move(outcome.legacy, repeat) == false, "without history the disfavored move should lose");
    require(same_move(outcome.with_history, repeat), "the opponent's perpetual check must make the move a win");
    require(outcome.rule_decided == 1, "exactly the winning move should be rule-decided");
}

// {
//   責務: [test_history_contract: 履歴つき探索の入口が履歴の不正を拒否し、短い履歴では履歴なしと同じ結果になることを確かめる]
// }
void test_history_contract() {
    auto engine = make_engine({}, "c", [](std::size_t) { return 0.0; });
    require(engine->history_aware(), "merry slime must report history awareness");

    const shogi::Position start = shogi::Position::startpos();
    std::vector<shogi::Position> empty;
    bool thrown = false;
    try {
        (void)engine->search(
            shogi::SearchRequest{start, {}, shogi::SearchHistoryView{std::span<const shogi::Position>(empty)}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "an empty history must be rejected");

    const shogi::Position other = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    std::vector<shogi::Position> mismatch{other};
    thrown = false;
    try {
        (void)engine->search(
            shogi::SearchRequest{start, {}, shogi::SearchHistoryView{std::span<const shogi::Position>(mismatch)}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "a history that does not end at the position must be rejected");

    std::vector<shogi::Position> single{start};
    const auto legacy = engine->search(start, {}).best_move;
    const auto with_single = engine
                                 ->search(shogi::SearchRequest{
                                     start, {}, shogi::SearchHistoryView{std::span<const shogi::Position>(single)}})
                                 .best_move;
    require(same_move(legacy, with_single), "a single-position history must match the legacy result");
    require(engine->telemetry().rule_decided == 0, "a short history must not apply the rule");
}

// {
//   責務: [test_runtime_match: 賢者メリースライム同士を既存のRuntime対局経路（run_headless_match）で対局させ、Engine境界だけで合法手を指せることを確かめる],
//   処理: [1: 既定設定の2つのEngineを作る] [2: 4手上限でヘッドレス対局を行う] [3: 不正な出力が無く、全手が受理され、停止理由が無いことを確かめる],
//   補足: [対局の合法性検査は Runtime 側の正本に任せ、ここではEngineの出力が不正扱いにならないことだけを見る]
// }
void test_runtime_match() {
    MerrySlimeConfig config;
    auto black = make_engine(config, "black_scorer", [](std::size_t index) { return static_cast<double>(index % 3); });
    auto white = make_engine(config, "white_scorer", [](std::size_t index) { return static_cast<double>(index % 2); });

    shogi::runtime::MatchLimits limits;
    limits.max_engine_attempts_per_turn = 1;
    limits.max_plies = 4;
    const shogi::runtime::MatchResult result =
        shogi::runtime::run_headless_match(*black, *white, shogi::Position::startpos(), limits);

    require(!result.stopped_side.has_value(), "the match must not stop on either side");
    require(result.black_illegal_outputs == 0 && result.white_illegal_outputs == 0,
            "the merry slime engine must not output illegal moves through the runtime path");
    require(result.accepted_moves.size() == 4, "all four plies must be accepted by the runtime");
    require(result.outcome.reason == shogi::runtime::GameEndReason::PlyLimit, "the match must end by the ply limit");
}

// {
//   責務: [test_terminal: 合法手が無い終局局面では探索せず投了を返し、候補を作らないことを確かめる],
//   処理: [1: 後手玉が1aで詰んでいる局面を作り合法手が無いことを確かめる] [2: 探索結果が投了で停止理由がno_legal_movesになることを確かめる]
// }
void test_terminal() {
    // 後手玉1aは、先手の飛1cの王手、歩2c援護の金2bで詰んでいる。
    const auto mated = shogi::Position::from_sfen("8k/7G1/7PR/9/9/9/9/9/4K4 w - 1");
    require(shogi::generate_legal_moves(mated).empty(), "the test position must have no legal move");
    auto engine = make_engine({}, "t", [](std::size_t) { return 1.0; });
    const auto result = engine->search(mated, {});
    require(result.action == shogi::EngineAction::Resign, "a position without legal moves must resign");
    require(engine->telemetry().stop_reason == "no_legal_moves", "stop reason should be no_legal_moves");
    require(engine->telemetry().candidates == 0, "no candidate should be scored in a terminal position");
}

// {
//   責務: [test_tie_order: 全候補が同点のときrandomizer=0では合法手の列挙順の先頭を、何度呼んでも同じ手として選ぶことを確かめる],
//   処理: [1: 全候補に同じ値を与える] [2: 3回の探索で先頭の合法手が選ばれることを確かめる] [3: seedを変えても同じ手になることを確かめる]
// }
void test_tie_order() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    for (int run = 0; run < 3; ++run) {
        MerrySlimeConfig config;
        config.seed = 7 + run;
        auto engine = make_engine(config, "tie", [](std::size_t) { return 0.5; });
        const auto result = engine->search(pos, {});
        require(same_move(result.best_move, moves.front()), "a tie at randomizer=0 must pick the first legal move");
        require(!engine->telemetry().randomized, "randomizer=0 must not randomize on ties");
    }
}

// {
//   責務: [test_all_failed_info: 全部品が失敗したときの合法手先頭への戻りが、理由と停止情報として記録されることを確かめる],
//   処理: [1: 全部品を例外にする] [2: 探索情報にfallback=first_legalが含まれることを確かめる] [3: 失敗数が候補数（合法手数）と一致することを確かめる]
// }
void test_all_failed_info() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> only{std::make_shared<ThrowingScorer>()};
    MerrySlimeEngine engine({}, std::move(only));
    const auto result = engine.search(pos, {});
    require(result.info.find("fallback=first_legal") != std::string::npos,
            "info should record the first-legal fallback");
    require(engine.telemetry().provider_failures == moves.size(), "each failed candidate must be counted once");
    require(engine.telemetry().stop_reason == "complete", "provider failures must not stop the search");
}

// {
//   責務: [swap_letter_case: 英字の大文字と小文字を入れ替える（英字以外は変えない）],
//   引数: [c: 対象の文字],
//   戻り値: [swapped: 入れ替え後の文字]
// }
char swap_letter_case(char c) {
    if (c >= 'a' && c <= 'z')
        return static_cast<char>(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z')
        return static_cast<char>(c - 'A' + 'a');
    return c;
}

// {
//   責務: [color_flip_sfen: SFENの局面を先後反転（盤を180度回転し駒の色・持駒の色・手番を入れ替える）したSFENを返す],
//   引数: [sfen: 反転前のSFEN（盤・手番・持駒・手数の4項目）],
//   戻り値: [flipped: 反転後のSFEN。二度適用すると元に戻る],
//   エラー: [項目が4つ未満、盤が9段でない、手番がb/wでない場合はinvalid_argument]
// }
std::string color_flip_sfen(const std::string& sfen) {
    std::vector<std::string> fields;
    std::string field;
    for (const char c : sfen + " ") {
        if (c == ' ') {
            if (!field.empty())
                fields.push_back(field);
            field.clear();
        } else {
            field += c;
        }
    }
    if (fields.size() < 4)
        throw std::invalid_argument("SFEN must have four fields");

    std::vector<std::string> rows;
    std::string row;
    for (const char c : fields[0] + "/") {
        if (c == '/') {
            rows.push_back(row);
            row.clear();
        } else {
            row += c;
        }
    }
    if (rows.size() != 9)
        throw std::invalid_argument("SFEN board must have nine ranks");

    // 盤: 段の順を逆にし、各段の駒の並びも逆にして色を入れ替える（+ は駒の直前に付く）。
    std::string board;
    for (std::size_t k = 0; k < 9; ++k) {
        if (k > 0)
            board += '/';
        const std::string& source = rows[8 - k];
        std::vector<std::string> tokens;
        for (std::size_t i = 0; i < source.size(); ++i) {
            std::string token(1, source[i]);
            if (source[i] == '+' && i + 1 < source.size())
                token += source[++i];
            tokens.push_back(token);
        }
        for (auto it = tokens.rbegin(); it != tokens.rend(); ++it)
            for (char& c : *it)
                c = swap_letter_case(c);
        for (const auto& token : tokens)
            board += token;
    }

    std::string side;
    if (fields[1] == "b")
        side = "w";
    else if (fields[1] == "w")
        side = "b";
    else
        throw std::invalid_argument("SFEN side must be b or w");

    // 持駒: 駒の英字だけを入れ替える（枚数の数字と "-" は変えない）。
    std::string hands = fields[2];
    for (char& c : hands)
        c = swap_letter_case(c);

    return board + " " + side + " " + hands + " " + fields[3];
}

// {
//   責務: [rotate_square: マスを盤の中心に対して180度回転させる],
//   引数: [square: 対象のマス],
//   戻り値: [rotated: 回転後のマス（筋は10-f、段は10-r）]
// }
shogi::Square rotate_square(shogi::Square square) {
    return shogi::Square{static_cast<std::uint8_t>(10 - square.file), static_cast<std::uint8_t>(10 - square.rank)};
}

// {
//   責務: [rotate_move: 指し手の始点と終点を180度回転させ、先後反転した局面での同じ手を作る],
//   引数: [move: 対象の指し手],
//   戻り値: [rotated: 回転後の指し手（駒種・成りは保つ）]
// }
shogi::Move rotate_move(const shogi::Move& move) {
    shogi::Move rotated = move;
    if (move.from)
        rotated.from = rotate_square(*move.from);
    rotated.to = rotate_square(move.to);
    return rotated;
}

// {
//   責務: [relative_square: 手番側から見たマスを返す（先手は同じマス、後手は180度回転したマス）],
//   引数: [position: 手番を持つ局面] [square: 盤上のマス],
//   戻り値: [relative: 手番側視点のマス]
// }
shogi::Square relative_square(const shogi::Position& position, shogi::Square square) {
    return position.side_to_move() == shogi::Color::Black ? square : rotate_square(square);
}

// {
//   責務: [RelativeTargetScorer: 手番側視点の目標マスへ向かう手に1、それ以外に0を与える部品。先後反転の対称性試験に使う],
//   フィールド: [target_: 手番側視点の目標マス]
// }
class RelativeTargetScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [RelativeTargetScorer: 目標マスを受けて作る],
    //   引数: [target: 手番側視点の目標マス]
    // }
    explicit RelativeTargetScorer(shogi::Square target) : target_(target) {}

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: 部品名]
    // }
    [[nodiscard]] std::string name() const override {
        return "relative_target";
    }

    // {
    //   責務: [score: 候補手の終点が手番側視点の目標マスなら1、それ以外は0の入力を作る],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 未使用] [node_limit: 未使用],
    //   戻り値: [input: scale=1・weight=1の入力]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int,
                                                  std::int64_t) const override {
        score_fusion::FusionInput input;
        input.value = relative_square(position, move.to) == target_ ? 1.0 : 0.0;
        return input;
    }

  private:
    shogi::Square target_;
};

// {
//   責務: [test_color_flip_symmetry: 先後反転した局面で、手番側視点で同じ評価を受ける手を選ぶと、回転した手が選ばれることを確かめる],
//   処理: [1: SFENの反転を二度適用すると元に戻ることを確かめる] [2: 局面の一意な目標マスを決める] [3: 元の局面で選んだ手を回転した手が反転局面で選ばれることを確かめる]
// }
void test_color_flip_symmetry() {
    const std::vector<std::string> sfens{"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
                                         "4k4/9/9/9/9/9/9/9/4K4 b 2P 1"};
    for (const auto& sfen : sfens) {
        require(color_flip_sfen(color_flip_sfen(sfen)) == sfen, "flipping twice must restore the SFEN");
        const auto black_pos = shogi::Position::from_sfen(sfen);
        const auto white_pos = shogi::Position::from_sfen(color_flip_sfen(sfen));
        const auto moves = shogi::generate_legal_moves(black_pos);
        require(moves.size() == shogi::generate_legal_moves(white_pos).size(),
                "the flipped position must have the same number of legal moves");

        // 目標マスは、先手の合法手のうち終点が1手だけに定まるものを選ぶ（同点で選び方が変わらないため）。
        std::optional<shogi::Move> chosen;
        for (const auto& move : moves) {
            const auto same_to = std::count_if(moves.begin(), moves.end(),
                                               [&](const shogi::Move& other) { return other.to == move.to; });
            if (same_to == 1) {
                chosen = move;
                break;
            }
        }
        require(chosen.has_value(), "the test position must have a unique destination");
        const auto target = chosen->to;

        std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
            std::make_shared<RelativeTargetScorer>(target)};
        MerrySlimeEngine black_engine({}, scorers);
        MerrySlimeEngine white_engine({}, scorers);
        require(same_move(black_engine.search(black_pos, {}).best_move, *chosen),
                "the black engine should pick the move to the target");
        require(same_move(white_engine.search(white_pos, {}).best_move, rotate_move(*chosen)),
                "the flipped engine should pick the rotated move to the same relative target");
    }
}

} // namespace

// {
//   責務: [main: 全テストを実行し、失敗があれば非0で終了する],
//   戻り値: [code: 成功0・失敗1]
// }
int main() {
    try {
        test_component_swap();
        test_aggregation();
        test_provider_failure();
        test_randomizer_zero();
        test_fixed_seed();
        test_clear_gap();
        test_cancel_and_strict();
        test_inference_limit();
        test_confidence_stop();
        test_invalid();
        test_history_draw();
        test_history_perpetual_loss();
        test_history_perpetual_win();
        test_history_contract();
        test_terminal();
        test_runtime_match();
        test_tie_order();
        test_all_failed_info();
        test_color_flip_symmetry();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_engine_test OK\n";
    return 0;
}
