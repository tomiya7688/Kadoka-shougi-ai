/* {"責務": "評価関数型AIの対局ベンチマーク（基準との棋力比較と、固定時間と信頼度つき時間管理の比較）を行う（Issue #206）",
    "依存": "[kadoka_shogi_search_time_manager]"} */
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/search_time/time_manager.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace kadoka;

/* {"責務": "片方の AI の集計を保持する",
    "フィールド": "[name: 名前] [wins: 勝ち] [times: 1手ごとの思考時間ms] [depth_sum: 到達深さの和] [nodes: ノード数] [overruns: 上限超過の手数] [forfeits: 持ち時間切れ] [changed: soft 後に最善手が変わった手数]"} */
struct Tally {
    std::string name;
    int wins = 0;
    std::vector<double> times{};
    std::uint64_t depth_sum = 0;
    std::uint64_t nodes = 0;
    int overruns = 0;
    int forfeits = 0;
    int changed = 0;
};

/* {"責務": "対局者の種類を表す", "フィールド": "[Baseline: 駒の価値と従来の探索] [Fixed: 評価関数型で固定時間] [Adaptive: 評価関数型で信頼度つき]"} */
enum class Kind { Baseline, Fixed, Adaptive };

/* {"責務": "1 手を選び、時間と深さを記録する",
    "処理": "[1: 種類ごとに探索する] [2: 上限超過を数える]",
    "引数": "[kind: 種類] [engine: 評価関数型 Engine] [history: 履歴] [limit: 1手の上限ms] [node_budget: 固定ノード数（0なら時間で比較）] [tally: 集計]",
    "戻り値": "指し手と経過ms"} */
std::pair<shogi::Move, double> choose(const Kind kind, search_time::EvaluationFunctionEngine& engine,
                                      const std::vector<shogi::Position>& history, const std::int64_t limit,
                                      const std::uint64_t node_budget, Tally& tally) {
    const auto started = std::chrono::steady_clock::now();
    shogi::Move move;
    int depth = 0;
    std::uint64_t nodes = 0;
    if (kind == Kind::Baseline) {
        const alpha_beta::MaterialEvaluator material;
        alpha_beta::SearchOptions options;
        options.max_depth = 64;
        options.node_limit = node_budget ? static_cast<std::int64_t>(node_budget) : 1000000000;
        if (!node_budget)
            options.time_limit_ms = std::max<std::int64_t>(1, limit - 10);
        options.time_check_interval = 1;
        const auto result = alpha_beta::AlphaBetaSearch(material).search(history.back(), options);
        move = *result.best_move;
        depth = result.depth_reached;
        nodes = result.nodes;
    } else {
        shogi::SearchLimits limits;
        if (node_budget)
            limits.node_limit = node_budget;
        else
            limits.time_limit = std::chrono::milliseconds(limit);
        const auto result = engine.search(shogi::SearchRequest{history.back(), limits, {history}});
        move = result.best_move;
        depth = static_cast<int>(result.depth);
        nodes = result.nodes;
        tally.changed += engine.last_report().changed_after_soft ? 1 : 0;
    }
    const double spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    tally.times.push_back(spent);
    tally.depth_sum += static_cast<std::uint64_t>(depth);
    tally.nodes += nodes;
    tally.overruns += !node_budget && spent > static_cast<double>(limit) ? 1 : 0;
    return {move, spent};
}

/* {"責務": "残りの持ち時間から 1 手の上限を決める（持ち時間の管理は対局側の責務）",
    "処理": "[1: 固定時間は基準msを上限にする] [2: 信頼度つきは残り時間を残り手数（80手の想定、下限20）で割った取り分の3倍を上限にする] [3: どちらも残り時間の4分の1を超えない]",
    "引数": "[kind: 種類] [remaining_ms: 残り時間] [own_moves: 指した手数] [base_ms: 1手の基準時間]",
    "戻り値": "1 以上の上限ms"} */
std::int64_t move_limit(const Kind kind, const double remaining_ms, const std::size_t own_moves,
                        const std::int64_t base_ms) {
    std::int64_t limit = base_ms;
    if (kind == Kind::Adaptive) {
        const auto moves_left = std::max<std::int64_t>(20, 80 - static_cast<std::int64_t>(own_moves));
        limit = static_cast<std::int64_t>(remaining_ms) / moves_left * 3;
    }
    return std::max<std::int64_t>(1, std::min(limit, static_cast<std::int64_t>(remaining_ms / 4)));
}

/* {"責務": "1 局を指し、勝った側（0 か 1、引き分けは -1）を返す",
    "処理": "[1: seed で決めた序盤 4 手を指す] [2: 持ち時間を管理して交互に指す] [3: 詰み・千日手・160手で終える]",
    "引数": "[kinds: 先手と後手の種類] [seed: 序盤の乱数] [base_ms: 1手の基準時間] [node_budget: 固定ノード数] [tallies: 先手と後手の集計] [ply_count: 手数の出力]",
    "戻り値": "勝った手番の番号"} */
int play(const Kind (&kinds)[2], const unsigned seed, const std::int64_t base_ms, const std::uint64_t node_budget,
         Tally* (&tallies)[2], std::size_t& ply_count) {
    constexpr std::size_t kMaxPlies = 160;
    std::mt19937 random(seed);
    std::vector<shogi::Position> history{shogi::Position::startpos()};
    for (int ply = 0; ply < 4; ++ply) {
        const auto moves = shogi::generate_legal_moves(history.back());
        history.push_back(history.back().after_move(moves[random() % moves.size()]));
    }
    search_time::EngineConfig fixed_config;
    fixed_config.time.mode = search_time::TimeMode::FixedPerMove;
    search_time::EngineConfig adaptive_config;
    adaptive_config.time.soft_fraction = 1.0 / 3.0;
    search_time::EvaluationFunctionEngine fixed(fixed_config);
    search_time::EvaluationFunctionEngine adaptive(adaptive_config);
    // 持ち時間は両者同じ（基準時間 × 80 手分）。
    double clock[2] = {base_ms * 80.0, base_ms * 80.0};
    while (history.size() <= kMaxPlies) {
        ply_count = history.size() - 1;
        const int side = static_cast<int>(history.back().side_to_move());
        if (shogi::generate_legal_moves(history.back()).empty())
            return 1 - side;
        const auto status = shogi::adjudicate_repetition(history).status;
        if (status == shogi::RepetitionStatus::Draw)
            return -1;
        if (status == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
            return 1;
        if (status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
            return 0;
        const Kind kind = kinds[side];
        const auto [move, spent] =
            choose(kind, kind == Kind::Adaptive ? adaptive : fixed, history,
                   move_limit(kind, clock[side], (history.size() - 1) / 2, base_ms), node_budget, *tallies[side]);
        clock[side] -= spent;
        if (!node_budget && clock[side] < 0) {
            ++tallies[side]->forfeits;
            return 1 - side;
        }
        history.push_back(history.back().after_move(move));
    }
    return -1;
}

/* {"責務": "集計の平均・p95・p99 などを 1 行で出力する", "引数": "[tally: 集計]", "戻り値": "なし", "副作用": "標準出力"} */
void print(Tally tally) {
    std::sort(tally.times.begin(), tally.times.end());
    double sum = 0;
    for (const double value : tally.times)
        sum += value;
    const auto count = std::max<std::size_t>(1, tally.times.size());
    const auto at = [&](const double q) {
        return tally.times.empty() ? 0.0 : tally.times[static_cast<std::size_t>(q * (tally.times.size() - 1))];
    };
    std::cout << tally.name << " wins=" << tally.wins << " moves=" << tally.times.size() << " mean_ms=" << sum / count
              << " p95_ms=" << at(0.95) << " p99_ms=" << at(0.99)
              << " mean_depth=" << static_cast<double>(tally.depth_sum) / count << " nodes=" << tally.nodes
              << " nps=" << static_cast<std::uint64_t>(tally.nodes * 1000.0 / std::max(1.0, sum))
              << " hard_overruns=" << tally.overruns << " forfeits=" << tally.forfeits
              << " changed_after_soft=" << tally.changed << '\n';
}

} // namespace

/* {"責務": "引数で選んだ比較を、同じ序盤を先後入れ替えて指す",
    "引数": "[argv: 比較名（strength / time）、組数、strength は1手の固定ノード数・time は1手の基準ms]", "戻り値": "引数が不正なら 2、上限超過があれば 1、それ以外 0"} */
int main(int argc, char** argv) {
    if (argc != 4 || (std::string(argv[1]) != "strength" && std::string(argv[1]) != "time")) {
        std::cerr << "usage: bench strength|time <pairs> <nodes|base_ms>\n";
        return 2;
    }
    const bool strength = std::string(argv[1]) == "strength";
    const int pairs = std::stoi(argv[2]);
    const std::int64_t base_ms = strength ? 0 : std::stoll(argv[3]);
    // 棋力比較は固定ノードで行い、CPU の負荷に左右されない決定論比較にする。
    const std::uint64_t node_budget = strength ? std::stoull(argv[3]) : 0;
    const Kind first = strength ? Kind::Fixed : Kind::Adaptive;
    const Kind second = strength ? Kind::Baseline : Kind::Fixed;
    Tally a{strength ? "handcrafted_v2" : "confidence_aware"};
    Tally b{strength ? "material_v1" : "fixed_time"};
    int draws = 0;
    for (int game = 0; game < pairs * 2; ++game) {
        const bool swapped = game % 2 == 1;
        const Kind kinds[2] = {swapped ? second : first, swapped ? first : second};
        Tally* tallies[2] = {swapped ? &b : &a, swapped ? &a : &b};
        std::size_t plies = 0;
        const int winner = play(kinds, static_cast<unsigned>(game / 2 + 1), base_ms, node_budget, tallies, plies);
        if (winner < 0)
            ++draws;
        else
            ++tallies[winner]->wins;
        std::cout << "game=" << game << " winner=" << (winner < 0 ? "draw" : tallies[winner]->name)
                  << " plies=" << plies << std::endl;
    }
    std::cout << "games=" << pairs * 2 << " draws=" << draws << '\n';
    print(a);
    print(b);
    return a.overruns + (strength ? 0 : b.overruns) > 0 ? 1 : 0;
}
