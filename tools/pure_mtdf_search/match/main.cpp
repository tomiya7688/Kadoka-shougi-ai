// {
//   責務: [kadoka_pure_mtdf_match: 固定seedの開始局面から、MTD(f)と対照（αβ・PVS・aspiration・置換表なし・初期推定なし）を同じ評価器と予算で先後交換対局させ、勝敗・速度・メモリ・停止遵守を表示する],
//   依存: [kadoka_shogi_pure_mtdf_search] [kadoka_shogi_population（PVS）] [kadoka_shogi_alpha_beta] [kadoka_shogi_runtime]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/mtdf/pure_mtdf_engine.hpp"
#include "kadoka/population/pvs_search.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>
#ifdef __linux__
#include <sys/resource.h>
#endif

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

// 時間超過と数える余裕（ミリ秒）。時刻の確認が一定ノードごとのため。
constexpr double kTimeToleranceMs = 50.0; // 暫定値 #554

// {
//   責務: [Stats: 片側の着手の時間・ノード数・停止違反・置換表の大きさを集計する],
//   フィールド: [times_ms: 各探索の所要時間] [nodes: ノード数の合計] [node_violations: ノード上限の超過の回数]
//   [time_violations: 時間上限と余裕の超過の回数] [max_tt_entries: 置換表の項目数の最大（MTD(f)系だけ）]
// }
struct Stats {
    std::vector<double> times_ms{};
    std::uint64_t nodes = 0;
    std::uint64_t node_violations = 0;
    std::uint64_t time_violations = 0;
    std::uint64_t max_tt_entries = 0;
};

// {
//   責務: [TimedEngine: 対局の局面列を保ちながら別のEngineへ委譲し、集計する],
//   フィールド: [inner_: 委譲先] [history_: 両者で共有する対局の局面列] [stats_: 集計先]
// }
class TimedEngine final : public Engine {
  public:
    using Engine::search;

    // {
    //   責務: [TimedEngine: 委譲先・共有の局面列・集計先を受け取る],
    //   引数: [inner: 委譲先] [history: 対局の局面列] [stats: 集計先],
    //   戻り値: [engine: 作った委譲器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    TimedEngine(Engine& inner, std::vector<Position>& history, Stats& stats)
        : inner_(inner), history_(history), stats_(stats) {}

    // {
    //   責務: [name: 委譲先の名前を返す],
    //   引数: [なし],
    //   戻り値: [name: 委譲先の表示名],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [search: 局面列に局面を足し、履歴つきで委譲して集計する],
    //   引数: [position: 局面] [limits: 制限],
    //   戻り値: [result: 委譲先の結果],
    //   処理: [1: runtime が履歴を渡さないので、呼ばれた局面を列に足す] [2: 時間・ノード・置換表を記録する],
    //   副作用: [history_ と stats_ を更新する],
    //   エラー: [委譲先の例外を送出する]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        if (history_.empty() || history_.back().ply() != position.ply()) {
            history_.push_back(position);
        }
        const auto start = std::chrono::steady_clock::now();
        const SearchResult result = inner_.search(SearchRequest{position, limits, {history_}});
        const double elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        stats_.times_ms.push_back(elapsed);
        stats_.nodes += result.nodes;
        if (limits.node_limit && result.nodes > *limits.node_limit) {
            ++stats_.node_violations;
        }
        if (limits.time_limit && elapsed > static_cast<double>(limits.time_limit->count()) + kTimeToleranceMs) {
            ++stats_.time_violations;
        }
        const auto at = result.info.find("tt_entries=");
        if (at != std::string::npos) {
            stats_.max_tt_entries = std::max<std::uint64_t>(stats_.max_tt_entries,
                                                            std::strtoull(result.info.c_str() + at + 11, nullptr, 10));
        }
        return result;
    }

  private:
    Engine& inner_;
    std::vector<Position>& history_;
    Stats& stats_;
};

// {
//   責務: [Baseline: 対照のαβまたはPVS（反復深化・駒得評価）をEngineとして動かす],
//   フィールド: [pvs_: PVSを使うか] [evaluator_: 駒の価値の評価関数]
// }
class Baseline final : public Engine {
  public:
    using Engine::search;

    // {
    //   責務: [Baseline: 対照の種類を受け取る],
    //   引数: [pvs: PVSならtrue],
    //   戻り値: [engine: 対照],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit Baseline(bool pvs) : pvs_(pvs) {}

    // {
    //   責務: [name: 対照の表示名を返す],
    //   引数: [なし],
    //   戻り値: [name: "pvs" か "alpha_beta"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return pvs_ ? "pvs" : "alpha_beta";
    }

    // {
    //   責務: [search: 対照の探索で最善手を選ぶ],
    //   引数: [position: 局面] [limits: ノード数と時間の上限],
    //   戻り値: [result: 合法手・評価値・ノード数・深さ],
    //   処理: [1: 上限を写して探索する] [2: 手が無ければ合法手の先頭を返す],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        kadoka::alpha_beta::SearchOptions options;
        options.node_limit = static_cast<std::int64_t>(limits.node_limit.value_or(20000));
        if (limits.time_limit) {
            options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
        }
        const auto result = pvs_ ? kadoka::population::pvs_search(evaluator_, position, options)
                                 : kadoka::alpha_beta::AlphaBetaSearch(evaluator_).search(position, options);
        SearchResult out;
        out.best_move = result.best_move ? *result.best_move : generate_legal_moves(position).front();
        out.score_cp = result.score;
        out.nodes = static_cast<std::uint64_t>(result.nodes);
        out.depth = static_cast<unsigned>(result.depth_reached);
        return out;
    }

  private:
    bool pvs_;
    kadoka::alpha_beta::MaterialEvaluator evaluator_{};
};

// {
//   責務: [make_opponent: 名前から対照のEngineを作る],
//   引数: [name: alpha_beta・pvs・aspiration・no_tt・no_guess のいずれか],
//   戻り値: [engine: 対照（未知の名前は空）],
//   処理: [1: 外部の対照は Baseline、ablation は MTD(f) の設定を1つだけ変える],
//   副作用: [なし],
//   エラー: [なし]
// }
std::unique_ptr<Engine> make_opponent(const std::string& name) {
    if (name == "alpha_beta" || name == "pvs") {
        return std::make_unique<Baseline>(name == "pvs");
    }
    kadoka::mtdf::PureMtdfOptions options;
    if (name == "aspiration") {
        options.driver = kadoka::mtdf::Driver::Aspiration;
    } else if (name == "no_tt") {
        options.use_transposition_table = false;
    } else if (name == "no_guess") {
        options.use_previous_guess = false;
    } else {
        return nullptr;
    }
    return std::make_unique<kadoka::mtdf::PureMtdfSearchEngine>(options);
}

// {
//   責務: [opening_position: seedから決まる数手の開始局面を作る],
//   引数: [seed: 乱数seed] [plies: 合法手を指す手数],
//   戻り値: [開始局面],
//   処理: [1: 初期局面から mt19937_64 で合法手を選んで指す] [2: 合法手が無ければそこで止める]
// }
Position opening_position(std::uint64_t seed, int plies) {
    std::mt19937_64 engine(seed);
    Position position = Position::startpos();
    for (int ply = 0; ply < plies; ++ply) {
        const auto legal = generate_legal_moves(position);
        if (legal.empty()) {
            break;
        }
        position = position.after_move(legal[engine() % legal.size()]);
    }
    return position;
}

// {
//   責務: [percentile95: 所要時間の95パーセンタイルを返す],
//   引数: [times: 所要時間の列],
//   戻り値: [95パーセンタイル（空なら0）],
//   処理: [1: 昇順に並べる] [2: 順位の切り上げで値を選ぶ]
// }
double percentile95(std::vector<double> times) {
    if (times.empty()) {
        return 0.0;
    }
    std::sort(times.begin(), times.end());
    const auto index = static_cast<std::size_t>((times.size() * 95 + 99) / 100) - 1;
    return times[std::min(index, times.size() - 1)];
}

} // namespace

// {
//   責務: [main: 先後交換の対局を行い、勝敗・非合法出力・速度・メモリ・停止遵守を表示する],
//   引数: [対照名（必須）] [対局数（既定4、偶数）] [seed（既定1）] [ノード上限（既定20000）] [手数の上限（既定200）] [1手の時間ms（既定0=ノード上限のみ）],
//   戻り値: [正常なら0、非合法出力や停止違反があれば1、引数が不正なら2],
//   処理: [1: 2局ごとに同じ開始局面を作る] [2: 色を入れ替えて対局する] [3: 集計を表示する]
// }
int main(int argc, char** argv) {
    const std::string opponent_name = argc > 1 ? argv[1] : "";
    const int games = argc > 2 ? std::atoi(argv[2]) : 4;
    const std::uint64_t seed = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1;
    const std::uint64_t node_limit = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 20000;
    const auto max_plies = static_cast<std::uint32_t>(argc > 5 ? std::strtoul(argv[5], nullptr, 10) : 200);
    const std::int64_t time_ms = argc > 6 ? std::strtoll(argv[6], nullptr, 10) : 0;
    if (!make_opponent(opponent_name) || games <= 0 || games % 2 != 0 || node_limit == 0 || max_plies == 0 ||
        time_ms < 0) {
        std::cerr << "usage: kadoka_pure_mtdf_match <alpha_beta|pvs|aspiration|no_tt|no_guess> [games(even)] [seed] "
                     "[node_limit] [max_plies] [time_ms]\n";
        return 2;
    }

    int wins = 0;
    int losses = 0;
    int draws = 0;
    std::uint32_t illegal_outputs = 0;
    Stats mtdf_stats;
    Stats opponent_stats;
    for (int game = 0; game < games; ++game) {
        const std::uint64_t opening_seed = seed + static_cast<std::uint64_t>(game / 2);
        const Position start = opening_position(opening_seed, 4);
        kadoka::mtdf::PureMtdfSearchEngine mtdf;
        const auto opponent = make_opponent(opponent_name);
        std::vector<Position> history;
        TimedEngine timed_mtdf(mtdf, history, mtdf_stats);
        TimedEngine timed_opponent(*opponent, history, opponent_stats);
        const bool mtdf_black = game % 2 == 0;
        Engine& black = mtdf_black ? timed_mtdf : timed_opponent;
        Engine& white = mtdf_black ? timed_opponent : timed_mtdf;

        MatchLimits limits;
        // 時間の比較では、ノード上限を実質無効にして時間だけで止める
        const std::uint64_t nodes = time_ms > 0 ? 100000000ULL : node_limit;
        limits.black_search.node_limit = nodes;
        limits.white_search.node_limit = nodes;
        if (time_ms > 0) {
            limits.black_search.time_limit = std::chrono::milliseconds(time_ms);
            limits.white_search.time_limit = std::chrono::milliseconds(time_ms);
        }
        limits.max_plies = max_plies;
        const MatchResult match = run_headless_match(black, white, start, limits);
        illegal_outputs += match.black_illegal_outputs + match.white_illegal_outputs;

        std::string who = "draw";
        if (match.outcome.winner) {
            const bool mtdf_won = (*match.outcome.winner == Color::Black) == mtdf_black;
            who = mtdf_won ? "pure_mtdf_search" : opponent_name;
            (mtdf_won ? wins : losses) += 1;
        } else {
            ++draws;
        }
        std::cout << "game=" << game << " opening_seed=" << opening_seed
                  << " mtdf_color=" << (mtdf_black ? "black" : "white") << " plies=" << match.accepted_moves.size()
                  << " winner=" << who << " reason=" << static_cast<int>(match.outcome.reason) << "\n";
    }

    std::cout << "summary opponent=" << opponent_name << " games=" << games << " node_limit=" << node_limit
              << " time_ms=" << time_ms << " mtdf_wins=" << wins << " opponent_wins=" << losses << " draws=" << draws
              << " illegal_outputs=" << illegal_outputs;
    const auto print = [](const char* label, const Stats& stats) {
        const auto moves = stats.times_ms.size();
        std::cout << " " << label << "_p95_ms=" << percentile95(stats.times_ms) << " " << label
                  << "_nodes_per_move=" << (moves == 0 ? 0 : stats.nodes / moves) << " " << label
                  << "_node_violations=" << stats.node_violations << " " << label
                  << "_time_violations=" << stats.time_violations << " " << label
                  << "_max_tt_entries=" << stats.max_tt_entries;
    };
    print("mtdf", mtdf_stats);
    print("opponent", opponent_stats);
#ifdef __linux__
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    std::cout << " process_peak_rss_kb=" << usage.ru_maxrss;
#endif
    std::cout << "\n";
    const auto violations = mtdf_stats.node_violations + mtdf_stats.time_violations;
    return illegal_outputs == 0 && violations == 0 ? 0 : 1;
}
