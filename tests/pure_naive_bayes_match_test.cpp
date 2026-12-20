#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/naive_bayes/naive_bayes_engine.hpp"
#include "kadoka/naive_bayes/naive_bayes_league.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::naive_bayes;

namespace {

// {
//   責務: [AlphaBetaBaseline: 駒価値の評価関数の αβ 探索を、対局用の Engine として包む（同系統の基準）],
//   フィールド: [depth: 探索の深さ上限]
// }
class AlphaBetaBaseline final : public Engine {
  public:
    /*
    {
      "責務": { "AlphaBetaBaseline": "深さ上限を受けて基準 Engine を作る" },
      "引数": { "depth": "深さ上限" }
    }
    */
    explicit AlphaBetaBaseline(int depth) : depth_(depth) {}

    /*
    {
      "責務": { "name": "基準個体の名前を返す" },
      "戻り値": { "name": "baseline_alpha_beta_material" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta_material";
    }

    /*
    {
      "責務": { "search": "駒価値の評価関数の αβ 探索で最善手を求める" },
      "処理": [
        "αβ 探索を深さ上限と制限で行う",
        "最善手が無い局面では既定の結果を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "node_limit と time_limit を基準の上限に使う"
      },
      "戻り値": { "result": "最善手と消費量" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = depth_;
        options.node_limit = static_cast<std::int64_t>(limits.node_limit.value_or(1000000));
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const kadoka::alpha_beta::SearchResult baseline = search.search(position, options);
        SearchResult result;
        if (baseline.best_move) {
            result.best_move = *baseline.best_move;
        }
        result.nodes = baseline.nodes;
        result.depth = static_cast<unsigned>(baseline.depth_reached);
        result.info = "baseline_alpha_beta_material";
        return result;
    }

  private:
    int depth_;
};

// {
//   責務: [TimedEngine: 包んだ Engine の 1 手の時間と評価数を記録する（測定用の薄い包み）],
//   フィールド: [inner_: 包む Engine（寿命は呼び出し側）], [millis_: 1 手ごとの時間（ミリ秒）], [nodes_: 1 手ごとの消費量]
// }
class TimedEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TimedEngine": "測定対象の Engine を包む" },
      "引数": { "inner": "包む Engine" }
    }
    */
    explicit TimedEngine(Engine& inner) : inner_(inner) {}

    /*
    {
      "責務": { "name": "包んだ Engine の名前を返す" },
      "戻り値": { "name": "包んだ Engine の名前" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /*
    {
      "責務": { "search": "包んだ Engine の探索を呼び、時間と消費量を記録する" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限"
      },
      "戻り値": { "result": "包んだ Engine の結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto started = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        record(started, result);
        return result;
    }

    /*
    {
      "責務": { "history_aware": "包んだ Engine の履歴対応を返す" },
      "戻り値": { "aware": "包んだ Engine が履歴を使えば true" }
    }
    */
    [[nodiscard]] bool history_aware() const override {
        return inner_.history_aware();
    }

    /*
    {
      "責務": { "search": "履歴つき要求を包んだ Engine へ渡し、時間と消費量を記録する" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "包んだ Engine の結果" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        const auto started = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(request);
        record(started, result);
        return result;
    }

    /*
    {
      "責務": { "p95_ms": "記録した 1 手の時間の 95 パーセンタイル（ミリ秒）を返す" },
      "戻り値": { "p95": "記録が無ければ 0" }
    }
    */
    [[nodiscard]] double p95_ms() const {
        if (millis_.empty()) {
            return 0.0;
        }
        std::vector<double> sorted = millis_;
        std::sort(sorted.begin(), sorted.end());
        const std::size_t rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(sorted.size())));
        return sorted[std::min(sorted.size(), std::max<std::size_t>(rank, 1)) - 1];
    }

    /*
    {
      "責務": { "mean_nodes": "記録した 1 手の消費量の平均を返す" },
      "戻り値": { "mean": "記録が無ければ 0" }
    }
    */
    [[nodiscard]] double mean_nodes() const {
        if (nodes_.empty()) {
            return 0.0;
        }
        double sum = 0.0;
        for (const std::uint64_t value : nodes_) {
            sum += static_cast<double>(value);
        }
        return sum / static_cast<double>(nodes_.size());
    }

  private:
    /*
    {
      "責務": { "record": "1 手の時間と消費量を記録する" },
      "引数": {
        "started": "探索を始めた時刻",
        "result": "探索結果"
      },
      "副作用": { "millis_": "1 件増える", "nodes_": "1 件増える" }
    }
    */
    void record(std::chrono::steady_clock::time_point started, const SearchResult& result) {
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - started;
        millis_.push_back(elapsed.count());
        nodes_.push_back(result.nodes);
    }

    Engine& inner_;
    std::vector<double> millis_;
    std::vector<std::uint64_t> nodes_;
};

// {
//   責務: [match_limits: 短い対局用の上限を作る],
//   引数: [black_nodes: 先手の評価上限] [white_nodes: 後手の評価上限] [max_plies: 手数上限],
//   戻り値: [limits: 対局上限]
// }
runtime::MatchLimits match_limits(std::uint64_t black_nodes, std::uint64_t white_nodes, std::uint32_t max_plies) {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = black_nodes;
    limits.white_search.node_limit = white_nodes;
    limits.max_plies = max_plies;
    return limits;
}

// {
//   責務: [small_config: 試験用の小さい学習設定を作る],
//   引数: [seed: 学習の seed],
//   戻り値: [config: 学習局数などを小さくした設定]
// }
NaiveBayesEngineConfig small_config(std::uint64_t seed) {
    NaiveBayesEngineConfig config;
    config.training.seed = seed;
    config.training.train_games = 12;
    config.training.heldout_every = 3;
    config.training.max_selfplay_plies = 400;
    return config;
}

// {
//   責務: [test_league_harness: 2 個体の総当たりが ai_league の計画どおりに進み、不正手が 0 であることを確かめる],
//   処理: [
//     "seed の違う 2 個体を Registry へ登録して対局する",
//     "対局数・不正手・Registry の内容を確かめる"
//   ]
// }
void test_league_harness() {
    const NaiveBayesEngineConfig first_config = small_config(1);
    const NaiveBayesEngineConfig second_config = small_config(7);
    NaiveBayesEngine first(first_config);
    NaiveBayesEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_naive_bayes_participant(first_config), &first},
                                              {make_naive_bayes_participant(second_config), &second}};
    const runtime::MatchLimits limits = match_limits(20, 20, 40);
    const LeagueRun run =
        run_naive_bayes_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_naive_bayes") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
}

// {
//   責務: [test_fixed_match_reproducible: 同じ個体と同じ開始局面の対局が、同じ手順になることを確かめる],
//   処理: ["同じ 2 個体で 2 回対局し、採用された手の列を比べる"]
// }
void test_fixed_match_reproducible() {
    NaiveBayesEngine black(small_config(3));
    NaiveBayesEngine white(small_config(4));
    const runtime::MatchLimits limits = match_limits(30, 30, 30);
    const runtime::MatchResult first = runtime::run_headless_match(black, white, Position::startpos(), limits);
    const runtime::MatchResult second = runtime::run_headless_match(black, white, Position::startpos(), limits);
    assert(first.accepted_moves.size() == second.accepted_moves.size());
    for (std::size_t index = 0; index < first.accepted_moves.size(); ++index) {
        const Move& a = first.accepted_moves[index];
        const Move& b = second.accepted_moves[index];
        assert(a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote);
    }
    assert(first.black_illegal_outputs == 0 && first.white_illegal_outputs == 0);
}

// {
//   責務: [test_against_alpha_beta: 同じ評価関数の αβ 基準と、同じ評価数の条件で対局し、合法性と記録を出す],
//   処理: [
//     "先後を入れ替えた 2 局を、Naive Bayes（評価数 200）と αβ（深さ 2）で行う",
//     "勝敗、不正手、1 手の消費量の平均、p95 時間を標準出力へ記録する",
//     "どちらの個体にも不正手が無いことを確かめる"
//   ]
// }
void test_against_alpha_beta() {
    NaiveBayesEngine naive(small_config(42));
    AlphaBetaBaseline baseline(2);
    TimedEngine timed_naive(naive);
    TimedEngine timed_baseline(baseline);
    const runtime::MatchLimits limits = match_limits(200, 200, 60);

    int naive_wins = 0;
    int baseline_wins = 0;
    int draws = 0;
    std::uint64_t illegal = 0;
    for (int game = 0; game < 2; ++game) {
        const bool naive_black = game == 0;
        Engine& black = naive_black ? static_cast<Engine&>(timed_naive) : static_cast<Engine&>(timed_baseline);
        Engine& white = naive_black ? static_cast<Engine&>(timed_baseline) : static_cast<Engine&>(timed_naive);
        const runtime::MatchResult played = runtime::run_headless_match(black, white, Position::startpos(), limits);
        illegal += played.black_illegal_outputs + played.white_illegal_outputs;
        const bool black_won = played.outcome.result == runtime::GameResult::BlackWin;
        const bool white_won = played.outcome.result == runtime::GameResult::WhiteWin;
        if (!black_won && !white_won) {
            ++draws;
        } else if (black_won == naive_black) {
            ++naive_wins;
        } else {
            ++baseline_wins;
        }
    }
    assert(illegal == 0);

    std::printf("pure_naive_bayes vs alpha_beta(depth2): naive_wins=%d baseline_wins=%d draws=%d\n", naive_wins,
                baseline_wins, draws);
    std::printf("pure_naive_bayes: mean_nodes=%.1f p95_ms=%.3f\n", timed_naive.mean_nodes(), timed_naive.p95_ms());
    std::printf("alpha_beta: mean_nodes=%.1f p95_ms=%.3f\n", timed_baseline.mean_nodes(), timed_baseline.p95_ms());
}

} // namespace

int main() {
    test_league_harness();
    test_fixed_match_reproducible();
    test_against_alpha_beta();
    return 0;
}
