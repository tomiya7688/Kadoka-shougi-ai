#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/gbm/gradient_boosting.hpp"
#include "kadoka/gbm/gradient_boosting_league.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::gbm;

namespace {

// {
//   責務: [AlphaBetaBaseline: 同系統の標準評価器（固定の駒価値）で αβ 探索する比較用 Engine],
//   フィールド: [max_depth: 探索の深さ上限（比較用の固定値 2）]
// }
class AlphaBetaBaseline final : public Engine {
  public:
    // {
    //   責務: [name: 比較用 Engine の名前を返す],
    //   戻り値: [name: baseline_alpha_beta]
    // }
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta";
    }

    // {
    //   責務: [search: 固定の駒価値評価で αβ 探索し、結果を Engine の形式へ詰める],
    //   処理: [制限の node_limit と time_limit を αβ の上限へ写す],
    //   引数: [position: 探索する局面] [limits: 探索の上限],
    //   戻り値: [result: 最善手・評価値・ノード数]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = 2;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : 100000;
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const kadoka::alpha_beta::SearchResult found = searcher.search(position, options);
        SearchResult result;
        result.best_move = found.best_move.value_or(Move{});
        result.score_cp = found.score;
        result.nodes = found.nodes;
        result.depth = static_cast<unsigned>(found.depth_reached);
        result.info = "baseline_alpha_beta depth=2";
        return result;
    }
};

// {
//   責務: [TimedEngine: 別の Engine へ転送し、1 手ごとの探索時間と探索数を記録する計測用の包み],
//   フィールド: [inner_: 転送先の Engine] [millis_: 1 手ごとの時間（ミリ秒）] [nodes_: 1 手ごとの探索数]
// }
class TimedEngine final : public Engine {
  public:
    // {
    //   責務: [TimedEngine: 転送先を受け取って包みを作る],
    //   引数: [inner: 転送先の Engine（寿命は呼び出し側が保証する）]
    // }
    explicit TimedEngine(Engine& inner) : inner_(inner) {}

    // {
    //   責務: [name: 転送先の名前を返す],
    //   戻り値: [name: 転送先の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [history_aware: 転送先の履歴の扱いをそのまま返す],
    //   戻り値: [aware: 転送先の値]
    // }
    [[nodiscard]] bool history_aware() const override {
        return inner_.history_aware();
    }

    // {
    //   責務: [search: 局面と上限を転送し、経過時間と探索数を記録する],
    //   引数: [position: 探索する局面] [limits: 探索の上限],
    //   戻り値: [result: 転送先の結果]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto started = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        record(started, result);
        return result;
    }

    // {
    //   責務: [search: 履歴つき要求を転送し、経過時間と探索数を記録する],
    //   引数: [request: 局面・上限・履歴],
    //   戻り値: [result: 転送先の結果]
    // }
    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        const auto started = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(request);
        record(started, result);
        return result;
    }

    // {
    //   責務: [p95_millis: 記録した 1 手の時間の 95 パーセンタイル（最近傍順位）を返す],
    //   戻り値: [p95: ミリ秒。記録が無ければ 0]
    // }
    [[nodiscard]] double p95_millis() const {
        if (millis_.empty()) {
            return 0.0;
        }
        std::vector<double> sorted = millis_;
        std::sort(sorted.begin(), sorted.end());
        const std::size_t rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(sorted.size())));
        return sorted[std::max<std::size_t>(rank, 1) - 1];
    }

    // {
    //   責務: [mean_nodes: 記録した 1 手の探索数の平均を返す],
    //   戻り値: [mean: 探索数の平均。記録が無ければ 0]
    // }
    [[nodiscard]] double mean_nodes() const {
        if (nodes_.empty()) {
            return 0.0;
        }
        double sum = 0.0;
        for (const std::uint64_t nodes : nodes_) {
            sum += static_cast<double>(nodes);
        }
        return sum / static_cast<double>(nodes_.size());
    }

  private:
    // {
    //   責務: [record: 1 手の経過時間と探索数を記録する],
    //   引数: [started: 探索の開始時刻] [result: 転送先の結果],
    //   副作用: [millis_ と nodes_ へ 1 件ずつ追加する]
    // }
    void record(std::chrono::steady_clock::time_point started, const SearchResult& result) {
        const auto elapsed = std::chrono::steady_clock::now() - started;
        millis_.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        nodes_.push_back(result.nodes);
    }

    Engine& inner_;
    std::vector<double> millis_{};
    std::vector<std::uint64_t> nodes_{};
};

// {
//   責務: [make_baseline_participant: 比較用 αβ 基準の Registry 個体を作る（Gradient Boosting とは別の ID）],
//   戻り値: [participant: family と設定が αβ 基準を表す個体]
// }
kadoka::best::Participant make_baseline_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "baseline_alpha_beta";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "baseline_alpha_beta";
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "2"}, {"evaluator", "material"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

// {
//   責務: [short_limits: 試験用の短い対局上限を作る],
//   戻り値: [limits: 両者 node 上限 6、最大 12 手]
// }
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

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
//   責務: [learned_model: 自己生成の標本（seed 固定、対局単位の分割）で学習したモデルを作る（試験用）],
//   戻り値: [model: 学習済みモデル（木を 1 本以上含む）]
// }
GradientBoostingModel learned_model() {
    // 対局単位で分けた標本で学習する。打ち切りの引分ばかりにならないよう手数の上限を大きくする
    const std::vector<TrainingSample> samples = generate_selfplay_samples(3, 12, 512);
    const TrainHeldoutSplit split = split_by_game(samples, 3);
    const GradientBoostingModel model = train_gradient_boosting(split.train, split.heldout).model;
    assert(!model.trees.empty());
    return model;
}

// {
//   責務: [test_registry_and_training_record: 学習の記録が個体 ID に入り、同じ記録では ID が安定することを確かめる],
//   処理: [1: 同じモデルと記録で ID が一致する 2: 記録を変えると ID が変わる 3: 重複登録を拒否する]
// }
void test_registry_and_training_record() {
    const GradientBoostingModel model = learned_model();
    const std::map<std::string, std::string> record{{"seed", "3"}, {"games", "12"}, {"max_plies", "512"}};
    const std::map<std::string, std::string> other{{"seed", "4"}, {"games", "12"}, {"max_plies", "512"}};
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_gradient_boosting_participant(registry, model, {}, record);
    assert(registered.family == "pure_gradient_boosting");
    assert(make_gradient_boosting_participant(model, {}, record).id == registered.id);
    assert(!(make_gradient_boosting_participant(model, {}, other).id == registered.id));
    assert(kadoka::best::validate_participant(registered).empty());
    expect_throws([&] { (void)register_gradient_boosting_participant(registry, model, {}, record); });
}

// {
//   責務: [test_league_with_learned_model: 学習済み個体と木なしの個体が ai_league の計画で対局し、不正手が 0 であることを確かめる],
//   処理: [1: 2 個体を登録して往復 2 局を短い上限で対局 2: 不正手 0 と手数を確かめる 3: 個体 1 件を拒否する]
// }
void test_league_with_learned_model() {
    const GradientBoostingModel model = learned_model();
    const GradientBoostingModel baseline;
    GradientBoostingEngine trained(model);
    GradientBoostingEngine base_only(baseline);
    const std::vector<LeagueEntrant> entrants{{make_gradient_boosting_participant(model), &trained},
                                              {make_gradient_boosting_participant(baseline), &base_only}};
    const LeagueRun run = run_gradient_boosting_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(),
                                                       Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws(
        [&] { (void)run_gradient_boosting_league({entrants.front()}, {}, short_limits(), Position::startpos()); });
}

// {
//   責務: [test_fixed_seed_reproducible: 固定 seed の学習と対局は、モデルの保存形式・結果・手数が一致することを確かめる],
//   処理: [1: 同じ seed で 2 回学習し保存形式を比べる 2: 同じ計画で 2 回対局し結果と手数を比べる]
// }
void test_fixed_seed_reproducible() {
    const GradientBoostingModel first = learned_model();
    const GradientBoostingModel second = learned_model();
    assert(serialize_model(first) == serialize_model(second));

    const GradientBoostingModel baseline;
    GradientBoostingEngine trained(first);
    GradientBoostingEngine base_only(baseline);
    const std::vector<LeagueEntrant> entrants{{make_gradient_boosting_participant(first), &trained},
                                              {make_gradient_boosting_participant(baseline), &base_only}};
    const LeagueRun a = run_gradient_boosting_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(),
                                                     Position::startpos());
    const LeagueRun b = run_gradient_boosting_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(),
                                                     Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
        assert(a.games[index].black_illegal == b.games[index].black_illegal);
        assert(a.games[index].white_illegal == b.games[index].white_illegal);
    }
}

// {
//   責務: [test_baseline_match_record: 学習済み個体と同予算の固定評価 αβ 基準を往復対局し、勝敗・不正手・p95 着手時間・探索数を記録して確かめる],
//   処理: [1: 計測用の包みで 2 局対局する 2: 不正手 0 と結果名の既知性を確かめる 3: 勝率・p95・平均探索数を 1 行で出す]
// }
void test_baseline_match_record() {
    const GradientBoostingModel model = learned_model();
    GradientBoostingEngine trained(model);
    AlphaBetaBaseline baseline;
    TimedEngine timed_trained(trained);
    TimedEngine timed_baseline(baseline);
    const std::vector<LeagueEntrant> entrants{{make_gradient_boosting_participant(model), &timed_trained},
                                              {make_baseline_participant(), &timed_baseline}};
    const LeagueRun run = run_gradient_boosting_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(),
                                                       Position::startpos());
    assert(run.games.size() == 2);
    double points = 0.0;
    std::string gbm_id = make_gradient_boosting_participant(model).id.value;
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
        const bool gbm_black = game.black_id == gbm_id;
        if (game.result == "draw") {
            points += 0.5;
        } else if ((game.result == "black_win") == gbm_black) {
            points += 1.0;
        }
    }
    std::printf("pure_gradient_boosting vs baseline_alpha_beta: score=%.2f/2 p95_ms=%.3f mean_nodes=%.1f\n", points,
                timed_trained.p95_millis(), timed_trained.mean_nodes());
}

} // namespace

int main() {
    test_registry_and_training_record();
    test_league_with_learned_model();
    test_fixed_seed_reproducible();
    test_baseline_match_record();
    return 0;
}
