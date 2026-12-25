#undef NDEBUG
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/movegen.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::m2cts;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [same_move: Move に等値比較が無いため全フィールドを比べる],
//   引数: [lhs: 手1] [rhs: 手2],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal: 手が局面の合法手に含まれるかを判定する],
//   引数: [position: 局面] [move: 試す手],
//   戻り値: [合法ならtrue]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [ScriptedExpert: 試験用に出力を加工する専門家。呼び出し回数を数え、拒否・版の取り違え・遅延を再現する],
//   フィールド: [inner_: 実際の評価を行う専門家] [decline_: trueなら常に欠損を返す] [wrong_version_: trueなら版を取り違える] [delay_ms_: 評価ごとの遅延] [calls_: 呼び出し回数]
// }
class ScriptedExpert final : public Expert {
  public:
    // {
    //   責務: [ScriptedExpert: 内部の専門家と動作を受けて作る],
    //   引数: [inner: 実際の専門家] [decline: 欠損を返すか] [wrong_version: 版を取り違えるか] [delay_ms: 遅延(ms)]
    // }
    ScriptedExpert(std::shared_ptr<const Expert> inner, bool decline, bool wrong_version, int delay_ms)
        : inner_(std::move(inner)), decline_(decline), wrong_version_(wrong_version), delay_ms_(delay_ms) {}

    // {
    //   責務: [id: 内部の専門家のIDを返す],
    //   戻り値: [専門家ID]
    // }
    [[nodiscard]] ExpertId id() const override {
        return inner_->id();
    }

    // {
    //   責務: [bundle_version: 内部の専門家のbundle版を返す],
    //   戻り値: [bundle版]
    // }
    [[nodiscard]] std::string bundle_version() const override {
        return inner_->bundle_version();
    }

    // {
    //   責務: [evaluate: 呼び出しを数え、設定に応じて加工した出力を返す],
    //   引数: [query: 問い合わせ],
    //   戻り値: [出力。欠損設定なら空]
    // }
    [[nodiscard]] std::optional<ExpertOutput> evaluate(const ExpertQuery& query) const override {
        calls_.fetch_add(1);
        if (delay_ms_ > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms_));
        }
        if (decline_) {
            return std::nullopt;
        }
        std::optional<ExpertOutput> output = inner_->evaluate(query);
        if (output && wrong_version_) {
            output->bundle_version = "other-bundle";
        }
        return output;
    }

    // {
    //   責務: [calls: 呼び出し回数を返す],
    //   戻り値: [回数]
    // }
    [[nodiscard]] int calls() const {
        return calls_.load();
    }

  private:
    std::shared_ptr<const Expert> inner_;
    bool decline_;
    bool wrong_version_;
    int delay_ms_;
    mutable std::atomic<int> calls_{0};
};

// {
//   責務: [search_startpos: 初期局面を履歴なしで探索する],
//   引数: [config: 探索設定] [playouts: 評価回数の上限] [bundle: 専門家の組] [router: Router],
//   戻り値: [探索結果]
// }
M2ctsOutcome search_startpos(const M2ctsConfig& config, std::uint64_t playouts, const ExpertBundle& bundle,
                             const Router& router) {
    const Position position = Position::startpos();
    const Position history[1] = {position};
    SearchLimits limits;
    limits.node_limit = playouts;
    const std::atomic<bool> cancel{false};
    return run_m2cts(position, std::span<const Position>(history, 1), limits, config, bundle, router, cancel);
}

// {
//   責務: [test_calibration: 評価値の校正が [-1,1] に丸まり、尺度で変わり、不正な設定を拒否することを確かめる],
//   処理: [1: 0と大きな値 2: 尺度の違い 3: 偏り 4: 不正設定]
// }
void test_calibration() {
    assert(calibrate_value(0, {1000, 0.0}) == 0.0);
    assert(calibrate_value(100000, {1000, 0.0}) == 1.0);
    assert(calibrate_value(-100000, {1000, 0.0}) == -1.0);
    assert(std::abs(calibrate_value(500, {1000, 0.0}) - 0.5) < 1e-12);
    assert(std::abs(calibrate_value(500, {2000, 0.0}) - 0.25) < 1e-12);
    assert(std::abs(calibrate_value(0, {1000, 0.25}) - 0.25) < 1e-12);
    expect_throws([] { (void)calibrate_value(0, {0, 0.0}); });
    expect_throws([] { (void)calibrate_value(0, {1000, std::numeric_limits<double>::quiet_NaN()}); });
}

// {
//   責務: [test_expert_output_contract: 専門家の出力が合法手マスク・正規化・根視点の符号を満たすことを確かめる],
//   処理: [1: policyの長さと合計 2: 黒根と白根で値の符号が反転 3: 合法手が空なら欠損]
// }
void test_expert_output_contract() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const Position start = Position::startpos();
    const Position after = start.after_move(generate_legal_moves(start).front());
    const std::vector<Move> moves = generate_legal_moves(after);
    for (const auto& expert : bundle.experts) {
        const ExpertQuery black_root{&after, Color::Black, std::span<const Move>(moves)};
        const ExpertQuery white_root{&after, Color::White, std::span<const Move>(moves)};
        const std::optional<ExpertOutput> black = expert->evaluate(black_root);
        const std::optional<ExpertOutput> white = expert->evaluate(white_root);
        assert(black && white);
        assert(black->bundle_version == "b1");
        assert(black->policy.size() == moves.size());
        double sum = 0.0;
        for (double probability : black->policy) {
            assert(probability >= 0.0);
            sum += probability;
        }
        assert(std::abs(sum - 1.0) < 1e-9);
        assert(black->value_root >= -1.0 && black->value_root <= 1.0);
        // 同じ局面を黒根と白根から見ると、値は符号が反転する
        assert(std::abs(black->value_root + white->value_root) < 1e-12);
        assert(black->cost > 0.0);
        const ExpertQuery empty{&after, Color::Black, std::span<const Move>()};
        assert(!expert->evaluate(empty));
    }
    expect_throws([] { HeuristicExpert(ExpertId::Eldest, "", {}); });
    expect_throws([] {
        HeuristicExpertConfig config;
        config.policy_temperature_cp = 0;
        HeuristicExpert(ExpertId::Eldest, "b", config);
    });
}

// {
//   責務: [test_finalize_weights: 重み和1・欠損のマスク・極端な重み・全欠損を確かめる],
//   処理: [1: 通常の正規化 2: 欠損のマスク 3: 極端な重みと非有限値 4: 合計0は一様 5: 全欠損は空]
// }
void test_finalize_weights() {
    const std::array<bool, kExpertCount> all{true, true, true};
    const auto normal = finalize_weights({1.0, 1.0, 2.0}, all);
    assert(normal && std::abs((*normal)[2] - 0.5) < 1e-12);
    const auto masked = finalize_weights({1.0, 5.0, 1.0}, {true, false, true});
    assert(masked && (*masked)[1] == 0.0 && std::abs((*masked)[0] - 0.5) < 1e-12);
    const auto extreme = finalize_weights({1e300, 1e-300, 0.0}, all);
    assert(extreme && std::abs((*extreme)[0] + (*extreme)[1] + (*extreme)[2] - 1.0) < 1e-12);
    const auto dirty = finalize_weights({std::numeric_limits<double>::quiet_NaN(), -3.0, 2.0}, all);
    assert(dirty && (*dirty)[0] == 0.0 && (*dirty)[1] == 0.0 && (*dirty)[2] == 1.0);
    const auto zero = finalize_weights({0.0, 0.0, 0.0}, {true, false, true});
    assert(zero && std::abs((*zero)[0] - 0.5) < 1e-12 && (*zero)[1] == 0.0);
    const auto single = finalize_weights({0.0, 9.0, 0.0}, {false, true, false});
    assert(single && (*single)[1] == 1.0);
    assert(!finalize_weights({1.0, 1.0, 1.0}, {false, false, false}));
}

// {
//   責務: [test_routers: 単一・固定位相・三者平均・学習Routerの重みと不正設定の拒否を確かめる],
//   処理: [1: 単一はone-hot 2: 固定位相の境界 3: 三者平均 4: 未学習バケットの固定位相への戻り 5: 学習済みバケットと不正表の拒否]
// }
void test_routers() {
    const SingleExpertRouter single(ExpertId::Second, "b1");
    assert(single.route({}).weights[1] == 1.0 && single.version() == "single-second" &&
           single.bundle_version() == "b1");
    const FixedPhaseRouter phase("b1");
    RouterFeatures early;
    early.progress = 0.1;
    RouterFeatures middle;
    middle.progress = 0.4;
    RouterFeatures late;
    late.progress = 0.9;
    assert(phase.route(early).weights[0] == 1.0);
    assert(phase.route(middle).weights[1] == 1.0);
    assert(phase.route(late).weights[2] == 1.0);
    expect_throws([] { FixedPhaseRouter("b1", 0.6, 0.3); });
    expect_throws([] { FixedPhaseRouter("b1", 0.0, 0.3); });
    const UniformRouter uniform("b1");
    assert(std::abs(uniform.route({}).weights[0] - 1.0 / 3.0) < 1e-12);

    BucketRouterTable table;
    const std::size_t bucket = bucket_index(late);
    table.trained[bucket] = true;
    table.weights[bucket] = {0.2, 0.3, 0.5};
    table.version = "table-1";
    const BucketRouter learned("b1", table);
    assert(learned.version() == "table-1");
    assert(std::abs(learned.route(late).weights[2] - 0.5) < 1e-12);
    // 教師が無いバケットは固定位相へ戻る
    assert(learned.route(early).weights[0] == 1.0);
    BucketRouterTable broken = table;
    broken.weights[bucket] = {0.5, 0.5, 0.5};
    expect_throws([&] { BucketRouter("b1", broken); });
    broken.weights[bucket] = {-0.5, 1.0, 0.5};
    expect_throws([&] { BucketRouter("b1", broken); });
    assert(bucket_index(early) < kBucketCount && bucket_index(late) < kBucketCount);
}

// {
//   責務: [test_features: 局面特徴が [0,1] に収まり、進行度が手数で増えることを確かめる],
//   処理: [1: 初期局面の特徴 2: 手数が進むと進行度が増える 3: 不正な進行度手数を拒否]
// }
void test_features() {
    const Position start = Position::startpos();
    const RouterFeatures a = extract_router_features(start, 0, 0.0);
    assert(a.progress < 0.01 && a.exchange_tension == 0.0 && a.material_gap == 0.0);
    const RouterFeatures b = extract_router_features(start, 5, 2.0);
    assert(b.budget_fraction == 1.0 && b.depth == 5);
    const Position later = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2G3p 81");
    const RouterFeatures c = extract_router_features(later, 0, 0.0);
    assert(c.progress > a.progress && c.exchange_tension > 0.0 && c.material_gap > 0.0 && c.progress <= 1.0);
    expect_throws([&] { (void)extract_router_features(start, 0, 0.0, 0); });
}

// {
//   責務: [test_search_basics: 探索が合法手を返し、同一入力・seedで再現し、バッチ幅で結果が壊れないことを確かめる],
//   処理: [1: 合法手と停止理由 2: 同じ設定で同じ手 3: バッチ幅1と8でも合法 4: seedを変えても合法]
// }
void test_search_basics() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const FixedPhaseRouter router("b1");
    M2ctsConfig config;
    const M2ctsOutcome first = search_startpos(config, 60, bundle, router);
    assert(first.stop == "node_limit" && first.result.nodes == 60);
    assert(is_legal(Position::startpos(), first.result.best_move));
    assert(first.bundle_version == "b1" && first.router_version == "fixed-phase-v1");
    assert(first.root_moves.size() == generate_legal_moves(Position::startpos()).size());
    assert(first.nodes_allocated > 1 && first.approx_memory_bytes > 0);
    const M2ctsOutcome again = search_startpos(config, 60, bundle, router);
    assert(same_move(first.result.best_move, again.result.best_move));
    assert(first.result.score_cp == again.result.score_cp);
    assert(first.usage.node_counts == again.usage.node_counts);
    config.batch_size = 1;
    const M2ctsOutcome single_batch = search_startpos(config, 40, bundle, router);
    assert(single_batch.usage.max_batch == 1 && is_legal(Position::startpos(), single_batch.result.best_move));
    config.batch_size = 8;
    config.seed = 99;
    const M2ctsOutcome wide = search_startpos(config, 40, bundle, router);
    assert(wide.usage.max_batch <= 8 && wide.usage.batches < wide.usage.evaluated_nodes);
    assert(is_legal(Position::startpos(), wide.result.best_move));
    // 根の事前確率は合法手マスク後に正規化されている
    double prior_sum = 0.0;
    for (const RootMoveStats& stats : first.root_moves) {
        prior_sum += stats.prior;
    }
    assert(std::abs(prior_sum - 1.0) < 1e-9);
}

// {
//   責務: [test_node_records: nodeに版・重み・出力・費用が固定され、各専門家の評価が1 nodeにつき1回だけであることを確かめる],
//   処理: [1: 記録の版と重み和 2: 専門家の呼び出し回数と利用集計の一致（再評価・上書きが無い） 3: 費用の集計]
// }
void test_node_records_and_single_evaluation() {
    ExpertBundle bundle = make_default_bundle("b1");
    std::array<std::shared_ptr<ScriptedExpert>, kExpertCount> scripted;
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        scripted[index] = std::make_shared<ScriptedExpert>(bundle.experts[index], false, false, 0);
        bundle.experts[index] = scripted[index];
    }
    const UniformRouter router("b1");
    M2ctsConfig config;
    config.mode = SelectionMode::AllExperts;
    const M2ctsOutcome outcome = search_startpos(config, 50, bundle, router);
    assert(outcome.usage.multi_expert_nodes == outcome.usage.evaluated_nodes && outcome.usage.evaluated_nodes > 0);
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        assert(static_cast<std::uint64_t>(scripted[index]->calls()) == outcome.usage.node_counts[index]);
        assert(outcome.usage.cost[index] > 0.0);
    }
    assert(!outcome.traces.empty());
    for (const NodeTrace& trace : outcome.traces) {
        assert(trace.bundle_version == "b1" && trace.router_version == "uniform-v1");
        if (trace.exact) {
            continue;
        }
        const double sum = trace.weights[0] + trace.weights[1] + trace.weights[2];
        assert(std::abs(sum - 1.0) < 1e-9);
        assert(trace.cost > 0.0 && trace.mixed_value >= -1.0 && trace.mixed_value <= 1.0);
    }
}

// {
//   責務: [test_single_expert_and_missing: 一専門家のみ・専門家の欠損・全欠損・出力拒否の扱いを確かめる],
//   処理: [1: 一専門家だけの bundle 2: 欠損した専門家はマスクされる 3: 全欠損は開始しない 4: 出力を返さない専門家は固定評価へ戻る]
// }
void test_single_expert_and_missing() {
    const ExpertBundle full = make_default_bundle("b1");
    ExpertBundle only_third;
    only_third.version = "b1";
    only_third.experts[2] = full.experts[2];
    // Router は長女を選びたくても、欠損はマスクされて三女だけが使われる
    const SingleExpertRouter wants_eldest(ExpertId::Eldest, "b1");
    const M2ctsOutcome masked = search_startpos({}, 30, only_third, wants_eldest);
    assert(masked.usage.node_counts[0] == 0 && masked.usage.node_counts[1] == 0);
    assert(masked.usage.node_counts[2] == masked.usage.evaluated_nodes && masked.usage.evaluated_nodes > 0);
    assert(is_legal(Position::startpos(), masked.result.best_move));

    ExpertBundle none;
    none.version = "b1";
    expect_throws([&] { (void)search_startpos({}, 10, none, wants_eldest); });

    // 全専門家が出力を返さない時は、固定の駒価値評価へ戻っても合法手を返す
    ExpertBundle decliners;
    decliners.version = "b1";
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        decliners.experts[index] = std::make_shared<ScriptedExpert>(full.experts[index], true, false, 0);
    }
    const FixedPhaseRouter phase("b1");
    const M2ctsOutcome fallback = search_startpos({}, 20, decliners, phase);
    assert(fallback.usage.fallback_nodes > 0 && fallback.usage.evaluated_nodes == 0);
    assert(is_legal(Position::startpos(), fallback.result.best_move));
    bool saw_fallback = false;
    for (const NodeTrace& trace : fallback.traces) {
        saw_fallback = saw_fallback || trace.fallback;
    }
    assert(saw_fallback);

    // 一部の専門家だけが出力を返さない時は、返した専門家へ重みが寄る
    ExpertBundle partial = full;
    partial.experts[0] = std::make_shared<ScriptedExpert>(full.experts[0], true, false, 0);
    const UniformRouter uniform("b1");
    M2ctsConfig all;
    all.mode = SelectionMode::AllExperts;
    const M2ctsOutcome mixed = search_startpos(all, 20, partial, uniform);
    assert(mixed.usage.node_counts[0] == 0 && mixed.usage.node_counts[1] > 0 && mixed.usage.node_counts[2] > 0);
}

// {
//   責務: [test_version_pinning: bundle版の不一致・混在した出力・不正な設定を拒否することを確かめる],
//   処理: [1: Routerのbundle版違い 2: 専門家のbundle版違い 3: 実行中に版を取り違えた出力 4: 不正設定 5: 履歴の不一致]
// }
void test_version_pinning() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const FixedPhaseRouter other_router("b2");
    expect_throws([&] { (void)search_startpos({}, 10, bundle, other_router); });
    const ExpertBundle foreign = make_default_bundle("b2");
    ExpertBundle mixed_bundle = bundle;
    mixed_bundle.experts[1] = foreign.experts[1];
    const FixedPhaseRouter router("b1");
    expect_throws([&] { (void)search_startpos({}, 10, mixed_bundle, router); });
    // 実行中に別版の出力を返す専門家は拒否する（node に版混在を持ち込まない）
    ExpertBundle bad_output = bundle;
    bad_output.experts[0] = std::make_shared<ScriptedExpert>(bundle.experts[0], false, true, 0);
    expect_throws([&] { (void)search_startpos({}, 10, bad_output, router); });
    // 専門家IDが枠と違う bundle も拒否する
    ExpertBundle swapped = bundle;
    std::swap(swapped.experts[0], swapped.experts[1]);
    expect_throws([&] { (void)search_startpos({}, 10, swapped, router); });
    M2ctsConfig invalid;
    invalid.batch_size = 0;
    expect_throws([&] { (void)search_startpos(invalid, 10, bundle, router); });
    M2ctsConfig invalid_ratio;
    invalid_ratio.ambiguity_ratio = 0.0;
    expect_throws([&] { (void)search_startpos(invalid_ratio, 10, bundle, router); });
    const Position start = Position::startpos();
    const std::atomic<bool> cancel{false};
    expect_throws([&] { (void)run_m2cts(start, std::span<const Position>(), {}, {}, bundle, router, cancel); });
    const Position other = start.after_move(generate_legal_moves(start).front());
    const Position wrong[1] = {other};
    expect_throws([&] { (void)run_m2cts(start, std::span<const Position>(wrong, 1), {}, {}, bundle, router, cancel); });
}

// {
//   責務: [test_selection_modes: Top1・三者平均・適応top-kの選択が費用と曖昧さで変わることを確かめる],
//   処理: [1: Top1は常に1体 2: 適応top-kは費用が低ければ追加 3: 費用が高ければ追加しない 4: 重みが極端なら追加しない]
// }
void test_selection_modes() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const UniformRouter uniform("b1");
    M2ctsConfig top1;
    top1.mode = SelectionMode::Top1;
    const M2ctsOutcome one = search_startpos(top1, 30, bundle, uniform);
    assert(one.usage.multi_expert_nodes == 0);

    M2ctsConfig adaptive;
    adaptive.mode = SelectionMode::AdaptiveTopK;
    adaptive.extra_cost_weight = 0.01;
    const M2ctsOutcome cheap = search_startpos(adaptive, 30, bundle, uniform);
    assert(cheap.usage.multi_expert_nodes == cheap.usage.evaluated_nodes && cheap.usage.evaluated_nodes > 0);

    adaptive.extra_cost_weight = 100.0;
    const M2ctsOutcome expensive = search_startpos(adaptive, 30, bundle, uniform);
    assert(expensive.usage.multi_expert_nodes == 0);

    // 重みが極端に偏る Router では、曖昧でないため追加しない
    adaptive.extra_cost_weight = 0.01;
    const FixedPhaseRouter phase("b1");
    const M2ctsOutcome skewed = search_startpos(adaptive, 30, bundle, phase);
    assert(skewed.usage.multi_expert_nodes == 0);
}

// {
//   責務: [test_select_expert_set: 純粋な選択規則が Top1・三者平均・適応 top-k の境界と欠損を正しく扱うことを確かめる（#435）],
//   処理: [1: Top1 は最大の有効な1体 2: 同点は添字が小さい方 3: 有効な専門家が無ければ空 4: 全員は有効なものだけ 5: 曖昧さの境界 6: 最小重み 7: 費用と専門家別の費用 8: 欠損と1体だけの合成]
// }
void test_select_expert_set() {
    const std::array<bool, kExpertCount> all{true, true, true};
    const std::array<bool, kExpertCount> none{false, false, false};

    M2ctsConfig top1;
    top1.mode = SelectionMode::Top1;
    // 1: 最大の有効な1体のみ（#435）
    const auto first = select_expert_set({0.2, 0.5, 0.3}, all, top1);
    assert(!first[0] && first[1] && !first[2]);
    // 3: 欠損した専門家は重みが大きくても選ばない（#435）
    const auto masked_top = select_expert_set({0.0, 0.9, 0.1}, {true, false, true}, top1);
    assert(!masked_top[1] && masked_top[2] && !masked_top[0]);
    // 2: 同点は添字が小さい方（#435）
    const auto tie = select_expert_set({0.5, 0.5, 0.0}, all, top1);
    assert(tie[0] && !tie[1] && !tie[2]);
    // 3: 有効な専門家が1体も無ければ空（#435）
    const auto empty = select_expert_set({0.3, 0.3, 0.4}, none, top1);
    assert(!empty[0] && !empty[1] && !empty[2]);

    // 4: 三者平均は有効なものだけを選ぶ（#435）
    M2ctsConfig everyone;
    everyone.mode = SelectionMode::AllExperts;
    const auto mixed = select_expert_set({0.5, 0.0, 0.5}, {true, false, true}, everyone);
    assert(mixed[0] && !mixed[1] && mixed[2]);

    // 5〜8: 適応 top-k（既定の閾値: ambiguity 0.8・最小重み 0.2・尺度 1.0・費用重み 0.1）（#435）
    M2ctsConfig adaptive;
    adaptive.mode = SelectionMode::AdaptiveTopK;
    // 5: 次点の重みが最大の 0.8 倍以上なら曖昧として追加する（#435）
    const auto ambiguous = select_expert_set({0.5, 0.45, 0.05}, all, adaptive);
    assert(ambiguous[0] && ambiguous[1] && !ambiguous[2]);
    // 5: 次点が 0.8 倍未満なら追加しない（#435）
    const auto clear = select_expert_set({0.5, 0.3, 0.2}, all, adaptive);
    assert(clear[0] && !clear[1] && !clear[2]);
    // 6: 最小重み未満は曖昧でも追加しない（ambiguity を下げて重みだけで判定。#435）
    M2ctsConfig light = adaptive;
    light.ambiguity_ratio = 0.1;
    const auto lightweight = select_expert_set({0.5, 0.15, 0.0}, all, light);
    assert(lightweight[0] && !lightweight[1]);
    // 7: 費用重みが期待改善を上回れば追加しない（#435）
    M2ctsConfig costly = adaptive;
    costly.extra_cost_weight = 0.6;
    const auto expensive = select_expert_set({0.5, 0.45, 0.05}, all, costly);
    assert(expensive[0] && !expensive[1]);
    // 7: 専門家別の費用見積もりを使う（#435）
    M2ctsConfig per_expert = adaptive;
    per_expert.expert_cost_estimate = {1.0, 10.0, 1.0};
    const auto pricey = select_expert_set({0.5, 0.45, 0.05}, all, per_expert);
    assert(pricey[0] && !pricey[1]);
    // 8: 欠損を除いた次点で曖昧さを判定する（#435）
    const auto with_gap = select_expert_set({0.5, 0.0, 0.5}, {true, false, true}, adaptive);
    assert(with_gap[0] && !with_gap[1] && with_gap[2]);
    // 6: 最大重みが0なら曖昧さを判定せず先頭の1体だけ（#435）
    const auto zero_top = select_expert_set({0.0, 0.0, 0.0}, all, adaptive);
    assert(zero_top[0] && !zero_top[1] && !zero_top[2]);

    // 8: 1体だけ有効な合成（正規化の後に選択。#435）
    const auto single_weights = finalize_weights({0.0, 9.0, 0.0}, {false, true, false});
    assert(single_weights);
    const auto single_chosen = select_expert_set(*single_weights, {false, true, false}, adaptive);
    assert(!single_chosen[0] && single_chosen[1] && !single_chosen[2]);
}

// {
//   責務: [test_mate_priority: 詰みの証明が専門家の推定より優先され、終局局面は指さずに返ることを確かめる],
//   処理: [1: 1手詰みの局面で詰ます手が証明つきで選ばれる 2: 専門家が誤った推定でも結果は変わらない 3: 詰まされた局面は terminal]
// }
void test_mate_priority() {
    // 先手は5二への金打ちで詰み（5三の金が支える）
    const Position mate = Position::from_sfen("4k4/9/4G4/9/9/9/9/9/4K4 b G 1");
    const Position history[1] = {mate};
    const ExpertBundle bundle = make_default_bundle("b1");
    const FixedPhaseRouter router("b1");
    const std::atomic<bool> cancel{false};
    SearchLimits limits;
    limits.node_limit = 400;
    const M2ctsOutcome outcome =
        run_m2cts(mate, std::span<const Position>(history, 1), limits, {}, bundle, router, cancel);
    Move expected;
    expected.to = Square{5, 2};
    expected.drop_piece = PieceType::Gold;
    assert(same_move(outcome.result.best_move, expected));
    assert(outcome.stop == "proven" && outcome.usage.exact_nodes > 0 && outcome.usage.proven_nodes > 0);
    bool proven_move = false;
    for (const RootMoveStats& stats : outcome.root_moves) {
        if (same_move(stats.move, expected)) {
            proven_move = stats.proven && *stats.proven == 1.0;
        }
    }
    assert(proven_move);

    // 専門家が全員「後手有利」と誤推定しても、詰みの証明が優先される
    ExpertBundle wrong;
    wrong.version = "b1";
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        HeuristicExpertConfig config;
        config.calibration = {1000, -1.0};
        wrong.experts[index] = std::make_shared<HeuristicExpert>(static_cast<ExpertId>(index), "b1", config);
    }
    const M2ctsOutcome biased =
        run_m2cts(mate, std::span<const Position>(history, 1), limits, {}, wrong, router, cancel);
    assert(same_move(biased.result.best_move, expected) && biased.stop == "proven");

    // 詰まされた側の手番では指す手が無い
    const Position mated = Position::from_sfen("4k4/4G4/4G4/9/9/9/9/9/4K4 w - 1");
    const Position mated_history[1] = {mated};
    const M2ctsOutcome terminal =
        run_m2cts(mated, std::span<const Position>(mated_history, 1), limits, {}, bundle, router, cancel);
    assert(terminal.stop == "terminal" && terminal.result.nodes == 0);
}

// {
//   責務: [test_deadline_and_cancel: 時間上限0・中断旗・遅い専門家で期限を超過しないことを確かめる],
//   処理: [1: 時間上限0はfallbackの合法手 2: 中断旗はcancel 3: 遅い専門家でも期限近くで破棄して返る]
// }
void test_deadline_and_cancel() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const FixedPhaseRouter router("b1");
    const Position start = Position::startpos();
    const Position history[1] = {start};
    std::atomic<bool> cancel{false};
    SearchLimits zero;
    zero.time_limit = std::chrono::milliseconds(0);
    const M2ctsOutcome timed =
        run_m2cts(start, std::span<const Position>(history, 1), zero, {}, bundle, router, cancel);
    assert(timed.stop == "time_limit" && timed.result.nodes == 0 && is_legal(start, timed.result.best_move));

    cancel.store(true);
    const M2ctsOutcome cancelled =
        run_m2cts(start, std::span<const Position>(history, 1), {}, {}, bundle, router, cancel);
    assert(cancelled.stop == "cancel" && is_legal(start, cancelled.result.best_move));
    cancel.store(false);

    ExpertBundle slow = bundle;
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        slow.experts[index] = std::make_shared<ScriptedExpert>(bundle.experts[index], false, false, 5);
    }
    SearchLimits limited;
    limited.time_limit = std::chrono::milliseconds(60);
    limited.node_limit = 100000;
    M2ctsConfig config;
    config.batch_size = 16;
    const auto begin = std::chrono::steady_clock::now();
    const M2ctsOutcome slow_outcome =
        run_m2cts(start, std::span<const Position>(history, 1), limited, config, slow, router, cancel);
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    assert(slow_outcome.stop == "time_limit");
    // 1回の推論（5ms）程度の超過に収まる。バッチ全体を待ち続けない
    assert(elapsed < std::chrono::milliseconds(60 + 100));
    assert(is_legal(start, slow_outcome.result.best_move));
}

// {
//   責務: [test_engine_boundary: Engineの名前・履歴対応・固定版・履歴検証・中断旗・合法手を確かめる],
//   処理: [1: 名前と履歴対応 2: 固定版 3: 履歴つき探索 4: 履歴不一致の拒否 5: 版不一致の構築を拒否 6: 中断旗]
// }
void test_engine_boundary() {
    M2ctsEngine engine;
    assert(engine.name() == "ryumon_m2cts" && engine.history_aware());
    assert(engine.pinned_bundle_version() == "bundle-v1" && engine.pinned_router_version() == "fixed-phase-v1");
    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 20;
    const SearchResult legacy = engine.search(start, limits);
    assert(is_legal(start, legacy.best_move) && legacy.info.rfind("m2cts stop=node_limit", 0) == 0);
    const Position other = start.after_move(generate_legal_moves(start).front());
    const Position history[1] = {other};
    const SearchRequest mismatch{start, limits, SearchHistoryView{std::span<const Position>(history, 1)}};
    expect_throws([&] { (void)engine.search(mismatch); });
    expect_throws([] {
        M2ctsEngine broken({}, std::make_shared<const ExpertBundle>(make_default_bundle("b1")),
                           std::make_shared<const FixedPhaseRouter>("b2"));
    });
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, limits);
    assert(is_legal(start, cancelled.best_move) && cancelled.info.find("stop=cancel") != std::string::npos);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

} // namespace

int main() {
    test_calibration();
    test_expert_output_contract();
    test_finalize_weights();
    test_routers();
    test_features();
    test_search_basics();
    test_node_records_and_single_evaluation();
    test_single_expert_and_missing();
    test_version_pinning();
    test_selection_modes();
    test_select_expert_set();
    test_mate_priority();
    test_deadline_and_cancel();
    test_engine_boundary();
    return 0;
}
