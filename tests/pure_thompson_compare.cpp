#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/thompson/thompson_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::thompson;

namespace {

// {
//   責務: [random_opening: 初期局面から seed 付きの一様ランダムな合法手を指定手数進め、履歴を返す（#541）],
//   引数: [plies: 進める手数] [seed: 乱数の種],
//   戻り値: [初期局面を含む局面履歴。合法手が無くなればそこで止める]
// }
std::vector<Position> random_opening(int plies, std::uint64_t seed) {
    std::vector<Position> history{Position::startpos()};
    DeterministicRng rng(seed);
    for (int ply = 0; ply < plies; ++ply) {
        const std::vector<Move> moves = generate_legal_moves(history.back());
        if (moves.empty()) {
            break;
        }
        history.push_back(history.back().after_move(moves[rng.next_index(moves.size())]));
    }
    return history;
}

// {
//   責務: [swap_case: 駒文字の大文字と小文字を入れ替える],
//   引数: [text: 対象の文字列],
//   戻り値: [入れ替えた文字列]
// }
std::string swap_case(std::string text) {
    for (char& letter : text) {
        const auto code = static_cast<unsigned char>(letter);
        letter = static_cast<char>(std::isupper(code) ? std::tolower(code) : std::toupper(code));
    }
    return text;
}

// {
//   責務: [mirrored: 盤を180度回して先後を入れ替えた局面を返す（先後交換、#541）],
//   引数: [position: 元の局面],
//   戻り値: [先後を交換した局面]
// }
Position mirrored(const Position& position) {
    const std::string sfen = position.to_sfen();
    const std::size_t first = sfen.find(' ');
    const std::size_t second = sfen.find(' ', first + 1);
    const std::size_t third = sfen.find(' ', second + 1);
    const std::string board = sfen.substr(0, first);
    // 盤の文字列を駒1個（成りは2文字）ずつに分け、逆順に並べると180度回転になる
    std::string rotated;
    for (std::size_t index = board.size(); index > 0; --index) {
        const std::size_t at = index - 1;
        if (at > 0 && board[at - 1] == '+') {
            rotated += '+';
            rotated += board[at];
            --index;
        } else {
            rotated += board[at];
        }
    }
    const std::string side = sfen.substr(first + 1, second - first - 1) == "b" ? "w" : "b";
    const std::string hands = sfen.substr(second + 1, third - second - 1);
    return Position::from_sfen(swap_case(rotated) + " " + side + " " + swap_case(hands) + sfen.substr(third));
}

// {
//   責務: [compare_budgets: 局面・予算・未完了の扱いごとに、打ち切り率と最良手を出力する（#541）],
//   引数: [budgets: rollout 数の一覧] [openings: 開始局面の履歴の一覧]
// }
void compare_budgets(const std::vector<std::uint64_t>& budgets, const std::vector<std::vector<Position>>& openings) {
    const std::array<IncompletePolicy, 4> policies{IncompletePolicy::NeutralHalf, IncompletePolicy::Exclude,
                                                   IncompletePolicy::AsLoss, IncompletePolicy::AsWin};
    std::printf("position swapped budget policy best completed draws truncated arm_trunc_min arm_trunc_max "
                "max_share best_share robust\n");
    for (std::size_t opening = 0; opening < openings.size(); ++opening) {
        for (const bool swapped : {false, true}) {
            std::vector<Position> history = openings[opening];
            if (swapped) {
                // 先後交換は履歴全体を回すと手番の対応も保たれる
                for (Position& position : history) {
                    position = mirrored(position);
                }
            }
            for (const std::uint64_t budget : budgets) {
                for (const IncompletePolicy policy : policies) {
                    ThompsonEngineConfig config;
                    config.seed = 541;
                    config.incomplete_policy = policy;
                    ThompsonSamplingEngine engine(config);
                    SearchLimits limits;
                    limits.node_limit = budget;
                    const ThompsonSearchReport report =
                        engine.search_report(SearchRequest{history.back(), limits, SearchHistoryView{history}});
                    std::uint64_t completed = 0;
                    std::uint64_t draws = 0;
                    std::uint64_t truncated = 0;
                    double low = 1.0;
                    double high = 0.0;
                    double max_share = 0.0;
                    double best_share = 0.0;
                    for (const ArmReport& arm : report.arms) {
                        completed += arm.tally.completed();
                        draws += arm.tally.true_draws;
                        truncated += arm.tally.truncated;
                        max_share = std::max(max_share, arm.selection_share);
                        if (move_to_usi(arm.move) == move_to_usi(report.result.best_move)) {
                            best_share = arm.selection_share;
                        }
                        if (arm.truncation_rate) {
                            low = std::min(low, *arm.truncation_rate);
                            high = std::max(high, *arm.truncation_rate);
                        }
                    }
                    std::printf("p%zu %d %llu %s %s %llu %llu %llu %.2f %.2f %.3f %.3f %d\n", opening, swapped ? 1 : 0,
                                static_cast<unsigned long long>(budget), incomplete_policy_name(policy).data(),
                                move_to_usi(report.result.best_move).c_str(),
                                static_cast<unsigned long long>(completed), static_cast<unsigned long long>(draws),
                                static_cast<unsigned long long>(truncated), low, high, max_share, best_share,
                                report.sensitivity.robust ? 1 : 0);
                    std::fflush(stdout);
                }
            }
        }
    }
}

// {
//   責務: [play_matches: 対照 neutral_half と他の扱いを、同じ予算で先後を入れ替えて対局させる（#541）],
//   引数: [openings: 開始局面の履歴の一覧] [nodes: 1 手の rollout 数] [max_plies: 打ち切り手数]
// }
void play_matches(const std::vector<std::vector<Position>>& openings, std::uint64_t nodes, std::uint32_t max_plies) {
    std::printf("challenger wins losses draws_or_unfinished illegal\n");
    for (const IncompletePolicy policy : {IncompletePolicy::Exclude, IncompletePolicy::AsLoss}) {
        int wins = 0;
        int losses = 0;
        int others = 0;
        std::uint32_t illegal = 0;
        std::uint64_t game = 0;
        for (const std::vector<Position>& history : openings) {
            for (const Color challenger_color : {Color::Black, Color::White}) {
                ThompsonEngineConfig base;
                // 同じ開始局面の2局は同じ seed の組を使う
                base.seed = 900 + game / 2;
                ThompsonEngineConfig other = base;
                other.seed = 1900 + game / 2;
                other.incomplete_policy = policy;
                ++game;
                ThompsonSamplingEngine control(base);
                ThompsonSamplingEngine challenger(other);
                runtime::MatchLimits limits;
                limits.black_search.node_limit = nodes;
                limits.white_search.node_limit = nodes;
                limits.max_plies = max_plies;
                const bool black = challenger_color == Color::Black;
                const runtime::MatchResult result = runtime::run_headless_match(
                    black ? static_cast<Engine&>(challenger) : control,
                    black ? static_cast<Engine&>(control) : challenger, history.back(), limits);
                illegal += result.black_illegal_outputs + result.white_illegal_outputs;
                if (!result.outcome.winner) {
                    ++others;
                } else if (*result.outcome.winner == challenger_color) {
                    ++wins;
                } else {
                    ++losses;
                }
                std::printf("game %llu %s challenger_%s plies=%zu winner=%s\n", static_cast<unsigned long long>(game),
                            incomplete_policy_name(policy).data(), black ? "black" : "white",
                            result.accepted_moves.size(),
                            !result.outcome.winner                       ? "none"
                            : *result.outcome.winner == challenger_color ? "challenger"
                                                                         : "control");
                std::fflush(stdout);
            }
        }
        std::printf("%s %d %d %d %u\n", incomplete_policy_name(policy).data(), wins, losses, others, illegal);
    }
}

} // namespace

// {
//   責務: [main: 固定 seed・先後交換・複数局面・複数予算の比較を実行する（#541）],
//   処理: [1: 引数が無ければ小さい確認用の条件で動かす] [2: compare なら打ち切り率の比較を行う] [3: match なら棋力比較の対局を行う],
//   引数: [argv: 第1引数に compare または match。match の第2引数は1手の rollout 数、第3引数は開始局面の数],
//   戻り値: [成功なら 0、引数が不明なら 2]
// }
int main(int argc, char** argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "smoke";
    if (mode == "smoke") {
        compare_budgets({8}, {random_opening(8, 1)});
        play_matches({random_opening(4, 2)}, 2, 6);
        return 0;
    }
    if (mode == "compare") {
        compare_budgets({100, 400},
                        {random_opening(0, 1), random_opening(12, 2), random_opening(30, 3), random_opening(60, 4)});
        return 0;
    }
    if (mode == "match") {
        const std::uint64_t nodes = argc > 2 ? std::stoull(argv[2]) : 32;
        const std::uint64_t count = argc > 3 ? std::stoull(argv[3]) : 4;
        std::vector<std::vector<Position>> openings;
        for (std::uint64_t index = 0; index < count; ++index) {
            openings.push_back(random_opening(4, 11 + index));
        }
        play_matches(openings, nodes, 200);
        return 0;
    }
    std::fprintf(stderr, "usage: pure_thompson_compare [smoke|compare|match [nodes] [openings]]\n");
    return 2;
}
