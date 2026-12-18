#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_candidate_generator.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/obake_maru/maru_random.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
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
    std::uint64_t in_check_turns = 0;
    std::uint64_t in_check_proposals = 0;
    std::uint64_t in_check_illegal = 0;
    std::uint64_t in_check_pseudo = 0;
    std::uint64_t in_check_stops = 0;
    std::uint64_t stop_turns = 0;
    // 試行上限で止まった対局の拒否の内訳（原因別）
    std::map<std::string, std::uint64_t> stopped_kinds;
};

// 見落とし設定（測定の切り分けに使う。main で引数から決める）
std::uint32_t g_enemy_miss = 300;
std::uint32_t g_nifu_miss = 300;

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
//   責務: [rejection_kind: 拒否された提案の原因を、停止の切り分け用の名前で返す],
//   処理: [
//     1: 打ちなら、歩で自分の歩がある筋なら nifu、それ以外は drop_other
//     2: 盤上の移動で、途中に駒があれば slide_blocked（敵駒を越えた滑り）
//     3: 擬似合法手に含まれれば check_or_pin、それ以外は other_geometry
//   ],
//   引数: [position: 提案時の局面] [usi: 拒否された提案の USI]
//   戻り値: [kind: 原因の名前]
// }
std::string rejection_kind(const Position& position, const std::string& usi) {
    if (usi.size() < 4) {
        return "unknown";
    }
    const Color side = position.side_to_move();
    if (usi[1] == '*') {
        if (usi[0] == 'P') {
            const std::uint8_t file = static_cast<std::uint8_t>(usi[2] - '0');
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Piece piece = position.at(Square{file, rank});
                if (piece.type == PieceType::Pawn && piece.color == side) {
                    return "nifu";
                }
            }
        }
        return "drop_other";
    }
    const int from_file = usi[0] - '0';
    const int from_rank = usi[1] - 'a' + 1;
    const int to_file = usi[2] - '0';
    const int to_rank = usi[3] - 'a' + 1;
    const int df = (to_file > from_file) - (to_file < from_file);
    const int dr = (to_rank > from_rank) - (to_rank < from_rank);
    int f = from_file + df;
    int r = from_rank + dr;
    while (f != to_file || r != to_rank) {
        if (!position.at(Square{static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)}).empty()) {
            return "slide_blocked";
        }
        f += df;
        r += dr;
    }
    for (const Move& move : generate_pseudo_legal_moves(position)) {
        if (move_to_usi(move) == usi) {
            return "check_or_pin";
        }
    }
    return "other_geometry";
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
        config.enemy_blocker_miss_permille = g_enemy_miss;
        config.nifu_miss_permille = g_nifu_miss;
        MaruEngine engine(config);
        MaruRandom opponent(seed * 7 + 1);
        Position position = Position::startpos();
        ++stats.games;
        for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
            if (position.side_to_move() == Color::Black) {
                const bool in_check = is_in_check(position, position.side_to_move());
                const MaruTurnOutcome outcome = run_maru_turn(engine, position, SearchLimits{}, "measure");
                stats.proposals += outcome.attempts;
                if (in_check) {
                    stats.in_check_turns += 1;
                    stats.in_check_proposals += outcome.attempts;
                    stats.in_check_illegal += outcome.rejected_actions.size();
                    if (outcome.status == MaruTurnStatus::RetryLimitReached) {
                        stats.in_check_stops += 1;
                    }
                }
                if (outcome.status == MaruTurnStatus::RetryLimitReached) {
                    stats.stop_turns += 1;
                    for (const MaruRejectedActionRecord& record : outcome.rejected_actions) {
                        stats.stopped_kinds[rejection_kind(position, record.proposed_usi)] += 1;
                    }
                }
                stats.illegal += outcome.rejected_actions.size();
                for (const MaruRejectedActionRecord& record : outcome.rejected_actions) {
                    const std::uint64_t before = stats.rejected_check_or_pin;
                    classify_rejection(position, record.proposed_usi, stats);
                    if (in_check && stats.rejected_check_or_pin > before) {
                        stats.in_check_pseudo += 1;
                    }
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
    g_enemy_miss = argc > 3 ? static_cast<std::uint32_t>(std::strtoul(argv[3], nullptr, 10)) : g_enemy_miss;
    g_nifu_miss = argc > 4 ? static_cast<std::uint32_t>(std::strtoul(argv[4], nullptr, 10)) : g_nifu_miss;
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
    const double in_check_rate =
        stats.in_check_proposals == 0 ? 0.0 : 100.0 * stats.in_check_illegal / stats.in_check_proposals;
    const double out_check_rate =
        stats.proposals - stats.in_check_proposals == 0
            ? 0.0
            : 100.0 * (stats.illegal - stats.in_check_illegal) / (stats.proposals - stats.in_check_proposals);
    std::cout << "enemy_miss=" << g_enemy_miss << " nifu_miss=" << g_nifu_miss << "\n";
    std::cout << "in_check_turns=" << stats.in_check_turns << " in_check_proposals=" << stats.in_check_proposals
              << " in_check_illegal=" << stats.in_check_illegal << " in_check_illegal_rate_percent=" << in_check_rate
              << " in_check_pseudo_legal_rejections=" << stats.in_check_pseudo << "\n";
    std::cout << "not_in_check_illegal_rate_percent=" << out_check_rate << " stopped_turns=" << stats.stop_turns
              << " stopped_in_check=" << stats.in_check_stops << "\n";
    std::cout << "stopped_rejections";
    for (const auto& [kind, count] : stats.stopped_kinds) {
        std::cout << " " << kind << "=" << count;
    }
    std::cout << "\n";
    std::cout << "rejected_by_check_or_pin=" << stats.rejected_check_or_pin
              << " rejected_by_geometry=" << stats.rejected_geometry << " rejected_drop=" << stats.rejected_drop
              << "\n";
    // 合否は平手の初手だけで決める。違法率の帯は設計上の根拠がないため使わない（#203、設計書参照）
    const bool opening_ok = stats.first_total > 0 && stats.first_accepted == stats.first_total;
    std::cout << "opening_accepted_once=" << (opening_ok ? "yes" : "no") << "\n";
    std::cout << "startpos_candidates=" << startpos_candidates << " startpos_illegal_candidates=" << startpos_illegal
              << " (slide_through=" << startpos_slide << " drop=" << startpos_drop << ")\n";
    return opening_ok ? 0 : 1;
}
