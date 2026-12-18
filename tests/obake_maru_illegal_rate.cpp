#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_candidate_generator.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/obake_maru/maru_random.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_maru;

// {
//   責務: [same_move: 2つの指し手が全項目で一致するかを判定する],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [same: 一致するか]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal: 指し手が Core の合法手か],
//   処理: [1: 合法手を生成する 2: 一致するものがあるか調べる],
//   引数: [position: 局面] [move: 指し手],
//   戻り値: [legal: 合法手なら真]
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
//   責務: [Stats: 測定の集計値を保持する],
//   フィールド: [proposals: 提案の総数] [illegal: 拒否された提案の数] [first_total: 初手の試行数]
//   [first_accepted: 初手を 1 回目で受理した数] [first_applied: 初手が上限内で受理された数]
//   [games: 対局数] [stopped: 試行上限で停止した対局数] [ended: 手番側に合法手がなく終わった対局数]
//   [candidates: 生成した候補の総数] [illegal_candidates: 生成した候補のうち違法なもの]
//   [illegal_slide: 違法候補のうち滑りで駒を越えたもの] [illegal_drop: 違法候補のうち打ち]
// }
struct Stats {
    std::uint64_t proposals = 0;
    std::uint64_t illegal = 0;
    std::uint64_t first_total = 0;
    std::uint64_t first_accepted = 0;
    std::uint64_t first_applied = 0;
    std::uint64_t games = 0;
    std::uint64_t stopped = 0;
    std::uint64_t ended = 0;
    std::uint64_t candidates = 0;
    std::uint64_t illegal_candidates = 0;
    std::uint64_t illegal_slide = 0;
    std::uint64_t illegal_drop = 0;
    std::uint64_t rejected_check_or_pin = 0;
    std::uint64_t rejected_geometry = 0;
    std::uint64_t rejected_drop = 0;
};

// {
//   責務: [count_candidates: 局面で生成される候補の違法数を種類別に数える],
//   処理: [1: 候補を生成する 2: 各候補の合法性を確かめる 3: 違法なものを滑り・打ちに分類する],
//   引数: [position: 局面] [config: 設定] [stats: 集計先],
//   戻り値: []
// }
void count_candidates(const Position& position, const MaruConfig& config, Stats& stats) {
    MaruRandom rng(config.seed);
    const std::vector<MaruCandidate> candidates = MaruCandidateGenerator{}.generate(position, config, rng);
    for (const MaruCandidate& candidate : candidates) {
        ++stats.candidates;
        if (is_legal(position, candidate.move)) {
            continue;
        }
        ++stats.illegal_candidates;
        if (candidate.is_drop) {
            ++stats.illegal_drop;
            continue;
        }
        const int df = std::abs(static_cast<int>(candidate.move.to.file) - static_cast<int>(candidate.move.from->file));
        const int dr = std::abs(static_cast<int>(candidate.move.to.rank) - static_cast<int>(candidate.move.from->rank));
        // 1 歩より遠く、桂馬の跳びでもない移動は滑りの途中を越えた候補
        if (std::max(df, dr) > 1 && !(df == 1 && dr == 2)) {
            ++stats.illegal_slide;
        }
    }
}

// {
//   責務: [classify_rejection: 拒否された提案を原因別に数える],
//   処理: [1: 提案の USI から指し手を探す 2: 擬似合法手に含まれるなら王手放置・ピンの見落とし 3: 打ちなら打ちの制限 4: それ以外は駒の利きの誤認],
//   引数: [position: 提案時の局面] [usi: 拒否された提案の USI] [stats: 集計先],
//   戻り値: []
// }
void classify_rejection(const Position& position, const std::string& usi, Stats& stats) {
    if (usi.empty()) {
        return;
    }
    // 提案の USI を候補の指し手へ戻す（擬似合法手の中から探す）
    for (const Move& move : generate_pseudo_legal_moves(position)) {
        if (move_to_usi(move) == usi) {
            ++stats.rejected_check_or_pin;
            return;
        }
    }
    if (usi.find('*') != std::string::npos) {
        ++stats.rejected_drop;
    } else {
        ++stats.rejected_geometry;
    }
}

// {
//   責務: [play_games: 固定条件で、まるの対局を複数回進めて集計する],
//   処理: [
//     1: seed ごとにまるを作り、先手（まる）と後手（乱数で合法手を指す相手）で対局する
//     2: まるの手は run_maru_turn で提案し、拒否の数と初手の結果を集計する
//     3: 試行上限で止まった対局は停止として別に数える
//   ],
//   引数: [games: 対局数] [max_plies: 1 対局の最大手数] [stats: 集計先]
//   戻り値: []
// }
void play_games(std::uint64_t games, std::uint32_t max_plies, Stats& stats) {
    for (std::uint64_t seed = 1; seed <= games; ++seed) {
        MaruConfig config;
        config.seed = seed;
        MaruEngine engine(config);
        MaruRandom opponent(seed * 7 + 1);
        Position position = Position::startpos();
        ++stats.games;
        for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
            if (position.side_to_move() == Color::Black) {
                const MaruTurnOutcome outcome = run_maru_turn(engine, position, SearchLimits{}, "measure");
                stats.proposals += outcome.attempts;
                stats.illegal += outcome.rejected_actions.size();
                for (const MaruRejectedActionRecord& record : outcome.rejected_actions) {
                    classify_rejection(position, record.proposed_usi, stats);
                }
                if (ply == 0) {
                    ++stats.first_total;
                    if (outcome.status == MaruTurnStatus::Applied && outcome.attempts == 1) {
                        ++stats.first_accepted;
                    }
                    if (outcome.status == MaruTurnStatus::Applied) {
                        ++stats.first_applied;
                    }
                }
                if (outcome.status == MaruTurnStatus::Applied) {
                    position = *outcome.next_position;
                    continue;
                }
                if (outcome.status == MaruTurnStatus::RetryLimitReached) {
                    ++stats.stopped;
                } else {
                    ++stats.ended;
                }
                break;
            }
            // 相手は合法手からランダムに指す（固定 seed）
            const std::vector<Move> legal = generate_legal_moves(position);
            if (legal.empty()) {
                ++stats.ended;
                break;
            }
            position = position.after_move(legal[opponent.next_below(static_cast<std::uint32_t>(legal.size()))]);
        }
        engine.reset_retry_state();
    }
}

// {
//   責務: [main: 固定条件の違法手率・初手受理率・停止数を表示する],
//   処理: [1: 引数の対局数を読む 2: 初手の候補の違法内訳を集める 3: 対局を進めて集計を表示する],
//   引数: [argc: 引数の数] [argv: 引数（省略時は 200 対局・120 手）],
//   戻り値: [終了コード]
// }
int main(int argc, char** argv) {
    const std::uint64_t games = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 200;
    const std::uint32_t max_plies = argc > 2 ? static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10)) : 120;
    Stats stats;
    count_candidates(Position::startpos(), MaruConfig{}, stats);
    const std::uint64_t startpos_candidates = stats.candidates;
    const std::uint64_t startpos_illegal = stats.illegal_candidates;
    const std::uint64_t startpos_slide = stats.illegal_slide;
    const std::uint64_t startpos_drop = stats.illegal_drop;
    stats = Stats{};
    play_games(games, max_plies, stats);

    const double illegal_rate = stats.proposals == 0 ? 0.0 : 100.0 * stats.illegal / stats.proposals;
    std::cout << "games=" << stats.games << " max_plies=" << max_plies << "\n";
    std::cout << "proposals=" << stats.proposals << " illegal=" << stats.illegal
              << " illegal_rate_percent=" << illegal_rate << "\n";
    std::cout << "first_move_total=" << stats.first_total << " first_accepted_once=" << stats.first_accepted
              << " first_applied_within_limit=" << stats.first_applied << "\n";
    std::cout << "stopped_at_retry_limit=" << stats.stopped << " ended_without_legal_moves=" << stats.ended << "\n";
    std::cout << "rejected_by_check_or_pin=" << stats.rejected_check_or_pin
              << " rejected_by_geometry=" << stats.rejected_geometry << " rejected_drop=" << stats.rejected_drop
              << "\n";
    // 目安の範囲（#203 仮の値）。範囲外、または平手の初手が 1 回で受理されないなら失敗にする
    constexpr double kMinIllegalPercent = 5.0;
    constexpr double kMaxIllegalPercent = 25.0;
    const bool rate_in_band = illegal_rate >= kMinIllegalPercent && illegal_rate <= kMaxIllegalPercent;
    const bool opening_ok = stats.first_total > 0 && stats.first_accepted == stats.first_total;
    std::cout << "band_percent=" << kMinIllegalPercent << "-" << kMaxIllegalPercent
              << " rate_in_band=" << (rate_in_band ? "yes" : "no")
              << " opening_accepted_once=" << (opening_ok ? "yes" : "no") << "\n";
    std::cout << "startpos_candidates=" << startpos_candidates << " startpos_illegal_candidates=" << startpos_illegal
              << " (slide_through=" << startpos_slide << " drop=" << startpos_drop << ")\n";
    return rate_in_band && opening_ok ? 0 : 1;
}
