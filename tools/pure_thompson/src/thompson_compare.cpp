#include "kadoka/movegen.hpp"
#include "kadoka/thompson/thompson_engine.hpp"
#include "kadoka/thompson/thompson_league.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::thompson;

namespace {

// 比較の固定条件。すべて実験用の暫定値（#541）
constexpr std::uint64_t kPositionSeed = 541;
constexpr std::size_t kPositionCount = 3;
constexpr int kOpeningPlies = 4;
constexpr std::uint64_t kBudgets[] = {50, 150};
constexpr std::uint32_t kPlyLimits[] = {60, 200};
constexpr std::uint32_t kGameMaxPlies = 100;
constexpr std::uint64_t kGameNodes = 20;

/*
{
  "責務": { "Policy": "比較する打ち切り方式と表示名の組" },
  "フィールド": { "name": "表示名", "value": "方式" }
}
*/
struct Policy {
    const char* name;
    TruncationPolicy value;
};

constexpr Policy kPolicies[] = {{"half", TruncationPolicy::Half},
                                {"exclude", TruncationPolicy::Exclude},
                                {"pessimistic", TruncationPolicy::Pessimistic},
                                {"optimistic", TruncationPolicy::Optimistic}};

/*
{
  "責務": { "openings": "固定 seed のランダム着手で比較用の開始局面を作る" },
  "戻り値": { "positions": "先頭は初期局面、残りは初期局面から数手進めた局面" }
}
*/
std::vector<Position> openings() {
    DeterministicRng rng(kPositionSeed);
    std::vector<Position> positions{Position::startpos()};
    while (positions.size() < kPositionCount) {
        Position current = Position::startpos();
        for (int ply = 0; ply < kOpeningPlies; ++ply) {
            const std::vector<Move> moves = generate_legal_moves(current);
            current = current.after_move(moves[rng.next_index(moves.size())]);
        }
        positions.push_back(current);
    }
    return positions;
}

/*
{
  "責務": { "compare_search": "局面・予算・上限・方式ごとに 1 回探索し、集計または候補別の CSV を出力する" },
  "引数": { "per_arm": "true なら候補ごとに 1 行、false なら探索ごとに 1 行" },
  "副作用": { "標準出力": "CSV を書く" }
}
*/
void compare_search(bool per_arm) {
    std::puts(per_arm ? "position,max_plies,nodes,policy,arm,attempts,wins,losses,draws,ply_limits,completion_rate,"
                        "truncation_rate,alpha,beta,selection_share"
                      : "position,max_plies,nodes,policy,completion_rate,truncation_rate,draw_rate,best_arm,"
                        "best_mean,best_share");
    const std::vector<Position> positions = openings();
    for (std::size_t index = 0; index < positions.size(); ++index) {
        for (const std::uint32_t max_plies : kPlyLimits) {
            for (const std::uint64_t nodes : kBudgets) {
                for (const Policy& policy : kPolicies) {
                    ThompsonEngineConfig config;
                    config.max_rollout_plies = max_plies;
                    config.truncation = policy.value;
                    ThompsonSamplingEngine engine(config);
                    SearchLimits limits;
                    limits.node_limit = nodes;
                    const Position history[1] = {positions[index]};
                    const ThompsonReport report = engine.search_report(SearchRequest{
                        positions[index], limits, SearchHistoryView{std::span<const Position>(history, 1)}});

                    const std::vector<Move> moves = generate_legal_moves(positions[index]);
                    std::uint64_t completed = 0;
                    std::uint64_t truncated = 0;
                    std::uint64_t draws = 0;
                    std::size_t best = 0;
                    for (std::size_t arm = 0; arm < report.arms.size(); ++arm) {
                        const ArmStats& stats = report.arms[arm];
                        completed += stats.wins + stats.losses + stats.draws;
                        truncated += stats.ply_limits;
                        draws += stats.draws;
                        if (moves[arm].from == report.result.best_move.from &&
                            moves[arm].to == report.result.best_move.to &&
                            moves[arm].drop_piece == report.result.best_move.drop_piece &&
                            moves[arm].promote == report.result.best_move.promote) {
                            best = arm;
                        }
                        if (per_arm) {
                            const double attempts = static_cast<double>(std::max<std::uint64_t>(stats.attempts(), 1));
                            std::printf("%zu,%u,%llu,%s,%zu,%llu,%llu,%llu,%llu,%llu,%.3f,%.3f,%.2f,%.2f,%.3f\n", index,
                                        max_plies, static_cast<unsigned long long>(nodes), policy.name, arm,
                                        static_cast<unsigned long long>(stats.attempts()),
                                        static_cast<unsigned long long>(stats.wins),
                                        static_cast<unsigned long long>(stats.losses),
                                        static_cast<unsigned long long>(stats.draws),
                                        static_cast<unsigned long long>(stats.ply_limits),
                                        static_cast<double>(stats.wins + stats.losses + stats.draws) / attempts,
                                        static_cast<double>(stats.ply_limits) / attempts, stats.posterior.alpha,
                                        stats.posterior.beta,
                                        static_cast<double>(stats.attempts()) / static_cast<double>(nodes));
                        }
                    }
                    if (!per_arm) {
                        const double total = static_cast<double>(nodes);
                        std::printf("%zu,%u,%llu,%s,%.3f,%.3f,%.3f,%zu,%.3f,%.3f\n", index, max_plies,
                                    static_cast<unsigned long long>(nodes), policy.name,
                                    static_cast<double>(completed) / total, static_cast<double>(truncated) / total,
                                    static_cast<double>(draws) / total, best, report.arms[best].posterior.mean(),
                                    static_cast<double>(report.arms[best].attempts()) / total);
                    }
                    // 長い実行でも途中経過を読めるようにする
                    std::fflush(stdout);
                }
            }
        }
    }
}

/*
{
  "責務": { "compare_games": "純粋参照版（half）と各方式を複数局面で先後を入れ替えて対局させ、勝敗を出力する" },
  "副作用": { "標準出力": "方式ごとの勝ち・負け・未決着の数と不正手の数を書く" }
}
*/
void compare_games() {
    std::puts("policy,wins,losses,draw_or_unresolved,illegal");
    for (const Policy& policy : kPolicies) {
        if (policy.value == TruncationPolicy::Half) {
            continue;
        }
        unsigned wins = 0;
        unsigned losses = 0;
        unsigned others = 0;
        std::uint64_t illegal = 0;
        for (const Position& opening : openings()) {
            ThompsonEngineConfig base;
            base.max_rollout_plies = 60;
            ThompsonEngineConfig variant = base;
            variant.truncation = policy.value;
            ThompsonSamplingEngine base_engine(base);
            ThompsonSamplingEngine variant_engine(variant);
            const std::string variant_id = make_thompson_participant(variant).id.value;
            runtime::MatchLimits limits;
            limits.black_search.node_limit = kGameNodes;
            limits.white_search.node_limit = kGameNodes;
            limits.max_plies = kGameMaxPlies;
            const LeagueRun run = run_thompson_league({{make_thompson_participant(base), &base_engine},
                                                       {make_thompson_participant(variant), &variant_engine}},
                                                      kadoka::league::SchedulerOptions{}, limits, opening);
            for (const LeagueGameLog& game : run.games) {
                const bool variant_black = game.black_id == variant_id;
                if (game.result == "black_win") {
                    ++(variant_black ? wins : losses);
                } else if (game.result == "white_win") {
                    ++(variant_black ? losses : wins);
                } else {
                    ++others;
                }
                illegal += game.black_illegal + game.white_illegal;
            }
        }
        std::printf("%s,%u,%u,%u,%llu\n", policy.name, wins, losses, others, static_cast<unsigned long long>(illegal));
        std::fflush(stdout);
    }
}

} // namespace

/*
{
  "責務": { "main": "引数で比較の種類を選んで実行する" },
  "引数": { "argc": "引数の数", "argv": "search（既定）、arms、games のいずれか" },
  "戻り値": { "code": "成功は 0、未知の引数は 2" }
}
*/
int main(int argc, char** argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "search";
    if (mode == "search" || mode == "arms") {
        compare_search(mode == "arms");
    } else if (mode == "games") {
        compare_games();
    } else {
        std::fputs("usage: kadoka_thompson_truncation_compare [search|arms|games]\n", stderr);
        return 2;
    }
    return 0;
}
