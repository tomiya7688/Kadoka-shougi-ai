#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/knn/knn.hpp"
#include "kadoka/knn/knn_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::knn;

namespace {

/*
{
  "責務": {
    "kBadMoveCp": "悪手と判定する αβ 評価の差の下限（駒価値の単位）。#480 の設計どおり 300 とする"
  }
}
*/
constexpr int kBadMoveCp = 300;

/*
{
  "責務": {
    "kAdjudicateCp": "手数上限で決着しなかった局を駒の差で判定する下限（駒価値の単位）。#482 の集計と同じ 100 とする"
  }
}
*/
constexpr int kAdjudicateCp = 100;

/*
{
  "責務": {
    "MoveRecord": "1 手の記録（局面、選んだ手、探索ノード数、着手時間）を保持する"
  },
  "フィールド": {
    "position": "探索した局面",
    "move": "選んだ手",
    "nodes": "探索の消費量",
    "ms": "着手にかかった時間（ミリ秒）",
    "by_knn": "kNN 側の着手なら true"
  }
}
*/
struct MoveRecord {
    Position position;
    Move move;
    std::uint64_t nodes{0};
    double ms{0.0};
    bool by_knn{false};
};

/*
{
  "責務": {
    "RecordingEngine": "内側の Engine の着手を記録して返す薄い包み（対局の計測用）"
  },
  "フィールド": {
    "inner_": "包む Engine",
    "records_": "記録の書き込み先",
    "is_knn_": "kNN 側の包みなら true"
  }
}
*/
class RecordingEngine final : public Engine {
  public:
    /*
    {
      "責務": {
        "RecordingEngine": "包む Engine と記録先を受け取る"
      },
      "引数": {
        "inner": "包む Engine",
        "records": "記録の書き込み先",
        "is_knn": "kNN 側なら true"
      }
    }
    */
    RecordingEngine(Engine& inner, std::vector<MoveRecord>& records, bool is_knn)
        : inner_(inner), records_(records), is_knn_(is_knn) {}

    /*
    {
      "責務": {
        "name": "内側の Engine の名前をそのまま返す"
      },
      "戻り値": {
        "name": "内側の名前"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /*
    {
      "責務": {
        "search": "内側の探索を時間計測して記録し、結果をそのまま返す"
      },
      "引数": {
        "position": "探索する局面",
        "limits": "探索の上限"
      },
      "戻り値": {
        "result": "内側の探索結果"
      },
      "副作用": {
        "records_": "1 手分の記録が末尾に追加される"
      }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        records_.push_back(MoveRecord{position, result.best_move, result.nodes, ms, is_knn_});
        return result;
    }

  private:
    Engine& inner_;
    std::vector<MoveRecord>& records_;
    bool is_knn_;
};

/*
{
  "責務": {
    "AlphaBetaBaseline": "同系統の標準評価器（固定の駒価値）で αβ 探索する比較用 Engine"
  },
  "フィールド": {
    "searcher_": "固定評価の αβ 探索器",
    "max_depth_": "探索の深さ上限（比較用の固定値）"
  }
}
*/
class AlphaBetaBaseline final : public Engine {
  public:
    /*
    {
      "責務": {
        "name": "比較用 Engine の名前を返す"
      },
      "戻り値": {
        "name": "baseline_alpha_beta"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta";
    }

    /*
    {
      "責務": {
        "search": "固定の駒価値評価で αβ 探索し、結果を Engine の形式へ詰める"
      },
      "処理": [
        "制限の node_limit と time_limit を αβ の上限へ写す"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "探索の上限"
      },
      "戻り値": {
        "result": "最善手・評価値・ノード数"
      }
    }
    */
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

/*
{
  "責務": {
    "make_baseline_participant": "比較用 αβ 基準の Registry 個体を作る（kNN とは別の ID）"
  },
  "戻り値": {
    "participant": "family と設定が αβ 基準を表す個体"
  }
}
*/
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

/*
{
  "責務": {
    "small_config": "試験用の小さい学習設定の kNN 個体の設定を作る（自己生成 4 局・最大 40 手）"
  },
  "引数": {
    "seed": "学習局の seed"
  },
  "戻り値": {
    "config": "小さい学習設定"
  }
}
*/
KnnConfig small_config(std::uint64_t seed) {
    KnnConfig config;
    config.training.seed = seed;
    config.training.games = 4;
    config.training.max_plies = 40;
    return config;
}

/*
{
  "責務": {
    "short_limits": "試験用の短い対局上限を作る"
  },
  "戻り値": {
    "limits": "両者 node 上限 6、最大 12 手"
  }
}
*/
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

/*
{
  "責務": {
    "expect_throws": "関数が例外を投げることを確かめる"
  },
  "引数": {
    "action": "試す処理"
  }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": {
    "test_registry_and_league": "Registry への登録、ID の安定、設定変更での ID 変化、リーグ対局の記録を確かめる"
  },
  "処理": [
    "1: 2 個体を対局させ、局数・不正手 0・手数を確かめる 2: Registry 文に pure_knn が入る 3: 1 件だけのリーグは例外"
  ]
}
*/
void test_registry_and_league() {
    const KnnConfig first_config = small_config(1);
    const KnnConfig second_config = small_config(2);
    assert(make_knn_participant(first_config).id.value == make_knn_participant(first_config).id.value);
    assert(make_knn_participant(first_config).id.value != make_knn_participant(second_config).id.value);

    KnnEngine first(first_config);
    KnnEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_knn_participant(first_config), &first},
                                              {make_knn_participant(second_config), &second}};
    const LeagueRun run =
        run_knn_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_knn") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_knn_league({entrants.front()}, {}, short_limits(), Position::startpos()); });
}

/*
{
  "責務": {
    "test_fixed_seed_league_reproducible": "固定 seed の対局は同じ結果と手数になることを確かめる"
  },
  "処理": [
    "1: 同じ設定・同じ計画で 2 回対局する 2: 結果・手数・不正手が一致する"
  ]
}
*/
void test_fixed_seed_league_reproducible() {
    const KnnConfig config = small_config(1);
    KnnEngine first(config);
    KnnEngine second(small_config(2));
    const std::vector<LeagueEntrant> entrants{{make_knn_participant(config), &first},
                                              {make_knn_participant(small_config(2)), &second}};
    const LeagueRun a =
        run_knn_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const LeagueRun b =
        run_knn_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
        assert(a.games[index].black_illegal == b.games[index].black_illegal);
        assert(a.games[index].white_illegal == b.games[index].white_illegal);
    }
}

/*
{
  "責務": {
    "test_baseline_match": "同じ予算の固定評価 αβ 基準と対局し、両者の合法性と対局の完了を記録する"
  },
  "処理": [
    "1: 2 個体（kNN と αβ 基準）で往復 2 局 2: 不正手 0 と手数を確かめる 3: 結果名が既知の名前であることを確かめる"
  ]
}
*/
void test_baseline_match() {
    const KnnConfig config = small_config(1);
    KnnEngine knn_engine(config);
    AlphaBetaBaseline baseline;
    const std::vector<LeagueEntrant> entrants{{make_knn_participant(config), &knn_engine},
                                              {make_baseline_participant(), &baseline}};
    const LeagueRun run =
        run_knn_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }
}

/*
{
  "責務": {
    "is_bad_move": "親局面の αβ（深さ2）最善より、選んだ手の αβ（深さ1）評価が kBadMoveCp 以上悪いかを判定する"
  },
  "引数": {
    "record": "判定する 1 手の記録"
  },
  "戻り値": {
    "bad": "悪手なら true。合法手が無い局面と合法手の無い記録は false（違反は別に数える）"
  }
}
*/
bool is_bad_move(const MoveRecord& record) {
    const std::vector<Move> legal = generate_legal_moves(record.position);
    if (legal.empty()) {
        return false;
    }
    // Move に == が無いため、USI の文字列で合法手と照合する
    const std::string played = move_to_usi(record.move);
    const bool is_legal =
        std::any_of(legal.begin(), legal.end(), [&](const Move& move) { return move_to_usi(move) == played; });
    if (!is_legal) {
        return true;
    }
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
    kadoka::alpha_beta::SearchOptions root_options;
    root_options.max_depth = 2;
    root_options.node_limit = 1000000;
    const int best = searcher.search(record.position, root_options).score;
    kadoka::alpha_beta::SearchOptions reply_options;
    reply_options.max_depth = 1;
    reply_options.node_limit = 1000000;
    const Position after = record.position.after_move(record.move);
    // 手を指した後は相手の手番なので、符号を反転して指した側の視点に直す
    const int chosen = -searcher.search(after, reply_options).score;
    return best - chosen >= kBadMoveCp;
}

/*
{
  "責務": {
    "percentile95": "値の 95 パーセンタイル（最近傍順位）を返す"
  },
  "引数": {
    "values": "値の列（コピーして並べ替える）"
  },
  "戻り値": {
    "p95": "空なら 0"
  }
}
*/
double percentile95(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const auto rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size())));
    return values[std::min(values.size(), std::max<std::size_t>(rank, 1)) - 1];
}

/*
{
  "責務": {
    "index_bytes": "学習索引の大きさを推定する（平均・標準偏差と各標本の本体・特徴の要素の合計）"
  },
  "引数": {
    "index": "計測する索引"
  },
  "戻り値": {
    "bytes": "推定のバイト数"
  }
}
*/
std::size_t index_bytes(const KnnIndex& index) {
    std::size_t bytes = (index.mean.size() + index.scale.size()) * sizeof(double) + sizeof(KnnIndex);
    for (const KnnSample& sample : index.samples) {
        bytes += sizeof(KnnSample) + sample.feature.size() * sizeof(double);
    }
    return bytes;
}

/*
{
  "責務": {
    "ConditionStats": "1 条件の対局成績と、両者の着手記録（ply 順）を保持する"
  },
  "フィールド": {
    "wins・draws・losses": "kNN 側の結果の数",
    "adjudicated": "手数上限で駒の差により判定した局の数",
    "illegal": "不正出力の合計",
    "index_bytes": "学習索引の推定サイズの合計",
    "records": "両者の着手記録（ply 順）"
  }
}
*/
struct ConditionStats {
    int wins{0};
    int draws{0};
    int losses{0};
    int adjudicated{0};
    std::size_t illegal{0};
    std::size_t index_bytes{0};
    std::vector<MoveRecord> records;
};

/*
{
  "責務": {
    "print_side": "1 個体の着手指標（悪手率・p95 時間・平均ノード数）を標準出力へ書く"
  },
  "引数": {
    "condition": "条件名",
    "side": "個体名",
    "records": "着手の記録"
  }
}
*/
void print_side(const std::string& condition, const std::string& side, const std::vector<MoveRecord>& records) {
    std::size_t bad = 0;
    std::uint64_t nodes = 0;
    std::vector<double> times;
    times.reserve(records.size());
    for (const MoveRecord& record : records) {
        if (is_bad_move(record)) {
            ++bad;
        }
        nodes += record.nodes;
        times.push_back(record.ms);
    }
    const double moves = static_cast<double>(records.size());
    std::cout << std::fixed << std::setprecision(3) << "pure_knn_metrics condition=" << condition << " side=" << side
              << " moves=" << records.size() << " bad_move_rate=" << (moves > 0 ? bad / moves : 0.0)
              << " p95_ms=" << percentile95(times) << " mean_nodes=" << (moves > 0 ? nodes / moves : 0.0) << "\n";
}

/*
{
  "責務": {
    "adjudicate_by_material": "手数上限で決着しなかった局を駒の価値の差で判定する（差が kAdjudicateCp 以上なら勝ち、未満は引き分け）"
  },
  "引数": {
    "last": "最後の着手の記録",
    "plies": "指した手数"
  },
  "戻り値": {
    "outcome": "black_win・white_win・draw のいずれか"
  }
}
*/
std::string adjudicate_by_material(const MoveRecord& last, std::size_t plies) {
    const Position final_position = last.position.after_move(last.move);
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    // evaluate は次に指す側（手番側）の視点。開始局面は先手番なので、指した手数が偶数なら次は先手
    const int score = evaluator.evaluate(final_position);
    const int black_view = plies % 2 == 0 ? score : -score;
    if (black_view >= kAdjudicateCp) {
        return "black_win";
    }
    if (black_view <= -kAdjudicateCp) {
        return "white_win";
    }
    return "draw";
}

/*
{
  "責務": {
    "run_metrics_condition": "1 条件で kNN と αβ 基準を seed ごとに対局させ、勝率・悪手率・p95・ノード数・索引の大きさを記録する"
  },
  "引数": {
    "condition": "条件名",
    "limits": "両者共通の対局上限",
    "seeds": "学習局の seed の列"
  },
  "処理": [
    "1: seed ごとに 2 局ずつ対局し、着手を ply 順に記録する 2: 手数上限の局は駒の差で判定する 3: 結果を勝ち・引き分け・負けに数える 4: 不正出力 0 と局数を確かめる 5: 指標を表示する"
  ],
  "副作用": {
    "出力": "標準出力へ計測結果を書く"
  }
}
*/
void run_metrics_condition(const std::string& condition, const runtime::MatchLimits& limits,
                           const std::vector<std::uint64_t>& seeds) {
    ConditionStats stats;
    for (const std::uint64_t seed : seeds) {
        KnnConfig config = small_config(seed);
        config.training.games = 8;
        config.training.max_plies = 60;
        const std::string knn_id = make_knn_participant(config).id.value;
        KnnEngine knn_engine(config);
        AlphaBetaBaseline baseline;
        RecordingEngine knn_recorder(knn_engine, stats.records, true);
        RecordingEngine baseline_recorder(baseline, stats.records, false);
        const std::vector<LeagueEntrant> entrants{{make_knn_participant(config), &knn_recorder},
                                                  {make_baseline_participant(), &baseline_recorder}};
        const std::size_t run_begin = stats.records.size();
        const LeagueRun run =
            run_knn_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
        // 1 手に 1 回だけ探索が呼ばれるので、局ごとの記録は手数の分だけ ply 順に続く
        std::size_t cursor = run_begin;
        for (const LeagueGameLog& game : run.games) {
            assert(game.plies > 0 && cursor + game.plies <= stats.records.size());
            const MoveRecord& last = stats.records[cursor + game.plies - 1];
            cursor += game.plies;
            std::string outcome = game.result;
            if (outcome != "black_win" && outcome != "white_win" && outcome != "draw") {
                outcome = adjudicate_by_material(last, game.plies);
                ++stats.adjudicated;
            }
            const bool knn_is_black = game.black_id == knn_id;
            stats.illegal += game.black_illegal + game.white_illegal;
            if (outcome == "draw") {
                ++stats.draws;
            } else if ((outcome == "black_win") == knn_is_black) {
                ++stats.wins;
            } else {
                ++stats.losses;
            }
        }
        assert(cursor == stats.records.size());
        stats.index_bytes += index_bytes(build_knn_index(config.training));
    }
    std::vector<MoveRecord> knn_records;
    std::vector<MoveRecord> baseline_records;
    for (const MoveRecord& record : stats.records) {
        (record.by_knn ? knn_records : baseline_records).push_back(record);
    }
    const int decided = stats.wins + stats.draws + stats.losses;
    const double win_rate = decided > 0 ? (stats.wins + 0.5 * stats.draws) / decided : 0.0;
    std::cout << std::fixed << std::setprecision(3) << "pure_knn_metrics condition=" << condition
              << " games=" << decided << " wins=" << stats.wins << " draws=" << stats.draws
              << " losses=" << stats.losses << " adjudicated=" << stats.adjudicated << " win_rate=" << win_rate
              << " illegal=" << stats.illegal << " index_bytes_estimate=" << stats.index_bytes << "\n";
    print_side(condition, "pure_knn", knn_records);
    print_side(condition, "baseline_alpha_beta", baseline_records);
    assert(stats.illegal == 0);
    assert(decided == static_cast<int>(2 * seeds.size()));
}

/*
{
  "責務": {
    "test_metrics_vs_baseline": "同一ノード上限と同一時間上限の 2 条件で、kNN と αβ 基準の勝率・悪手率・p95・ノード数・索引の大きさを記録する"
  },
  "処理": [
    "1: 両者のノード上限 60 で対局する 2: 両者の時間上限 10 ミリ秒で対局する 3: 不正出力 0 と局数を確かめる"
  ]
}
*/
void test_metrics_vs_baseline() {
    runtime::MatchLimits node_limits;
    node_limits.black_search.node_limit = 60;
    node_limits.white_search.node_limit = 60;
    node_limits.max_plies = 40;
    run_metrics_condition("same_node", node_limits, {1, 2, 3});

    runtime::MatchLimits time_limits;
    time_limits.black_search.time_limit = std::chrono::milliseconds(10);
    time_limits.white_search.time_limit = std::chrono::milliseconds(10);
    time_limits.max_plies = 40;
    run_metrics_condition("same_time", time_limits, {1, 2, 3});
}

} // namespace

int main() {
    test_registry_and_league();
    test_fixed_seed_league_reproducible();
    test_baseline_match();
    test_metrics_vs_baseline();
    return 0;
}
