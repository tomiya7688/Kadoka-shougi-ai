#include "kadoka/fumkorogashi/kyumu_league.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::fumkorogashi {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;

/* { "責務": "相手の駒得の変化を盤と持ち駒の枚数から測る", "引数": { "before": "前", "after": "後", "color": "得をする側" }, "戻り値": "増えた持ち駒の数" } */
int hand_gain(const Position& before, const Position& after, const Color color) {
    int gain = 0;
    for (int type = static_cast<int>(PieceType::Pawn); type <= static_cast<int>(PieceType::Rook); ++type) {
        const auto piece = static_cast<PieceType>(type);
        gain += after.hand_count(color, piece) - before.hand_count(color, piece);
    }
    return gain;
}

/* { "責務": "種類ごとの目的の点を返す", "引数": { "kind": "種類", "before": "指す前", "move": "手" }, "戻り値": "大きいほど目的に合う" } */
double anti_score(const AntiKind kind, const Position& before, const Move& move) {
    const Color me = before.side_to_move();
    const Color prey = shogi::opposite(me);
    const Position after = before.after_move(move);
    const bool check = shogi::is_in_check(after, prey);
    const bool hanging = shogi::is_square_attacked(after, move.to, prey);
    const TerritoryFeatures target = king_forward_territory(after, prey);
    const auto king = find_king(after, prey);
    double score = hand_gain(before, after, me) - (hanging ? 0.5 : 0.0);
    switch (kind) {
    case AntiKind::ContinuousCheck:
        score += check ? 3.0 : 0.0;
        break;
    case AntiKind::SacrificeCheck:
        score += check ? (hanging ? 4.0 : 2.0) : 0.0;
        break;
    case AntiKind::RetreatLaneCut:
        score += 4.0 * (1.0 - evaluate_escort(after, prey).retreat_lane);
        break;
    case AntiKind::EscortRemoval:
        score += 2.0 * hand_gain(before, after, me) - evaluate_escort(after, prey).escorts;
        break;
    case AntiKind::LongRangeTargeting:
        if (king) {
            const PieceType type = after.at(move.to).type;
            const bool ranged = type == PieceType::Rook || type == PieceType::Bishop || type == PieceType::Horse ||
                                type == PieceType::Dragon;
            const bool aligned = move.to.file == king->file || move.to.rank == king->rank ||
                                 std::abs(move.to.file - king->file) == std::abs(move.to.rank - king->rank);
            score += ranged && aligned ? 3.0 : 0.0;
        }
        break;
    case AntiKind::MatingNet:
        score += 5.0 * target.mating_net_risk;
        break;
    case AntiKind::KingIsolation:
        score += 5.0 * (1.0 - target.friendly_cover);
        break;
    case AntiKind::FakeCorridor:
        // 前方は空けて誘い、横と後ろの利きを増やす
        score += 3.0 * target.corridor_safety + 3.0 * target.mating_net_risk;
        break;
    case AntiKind::ForwardKingTrap:
        score += target.forward_distance >= 3 ? 6.0 * (1.0 - target.escape_volume) : 2.0 * target.mating_net_risk;
        break;
    }
    return score;
}

/* { "責務": "得点率を Elo 差に換算する", "引数": { "score": "成績" }, "戻り値": "全勝・全敗は半局を加えた有限値" } */
double elo_of(const Score& score) {
    const double games = score.wins + score.losses + score.draws;
    const double rate = std::clamp((score.wins + 0.5 * score.draws) / games, 0.5 / games, 1.0 - 0.5 / games);
    return 400.0 * std::log10(rate / (1.0 - rate));
}

} // namespace

std::string_view anti_id(const AntiKind kind) {
    constexpr std::array<std::string_view, 9> ids{
        "anti_continuous_check", "anti_sacrifice_check", "anti_retreat_lane_cut",
        "anti_escort_removal",   "anti_long_range",      "anti_mating_net",
        "anti_king_isolation",   "anti_fake_corridor",   "anti_forward_king_trap"};
    return ids.at(static_cast<std::size_t>(kind));
}

Policy make_anti_policy(const AntiKind kind) {
    return [kind](const Position& position, const std::vector<Position>&,
                  const std::uint32_t seed) -> std::optional<Move> {
        auto moves = shogi::generate_legal_moves(position);
        if (moves.empty()) {
            return std::nullopt;
        }
        std::mt19937 random(seed);
        std::rotate(moves.begin(), moves.begin() + static_cast<std::ptrdiff_t>(random() % moves.size()), moves.end());
        for (const Move& move : moves) {
            const Position child = position.after_move(move);
            if (shogi::is_in_check(child, child.side_to_move()) && shogi::generate_legal_moves(child).empty()) {
                return move;
            }
        }
        Move best = moves.front();
        double best_score = anti_score(kind, position, best);
        for (std::size_t i = 1; i < moves.size(); ++i) {
            const double score = anti_score(kind, position, moves[i]);
            if (score > best_score) {
                best = moves[i];
                best_score = score;
            }
        }
        return best;
    };
}

MatchRecord play_match(const Policy& black, const Policy& white, const Position& start, const int max_plies,
                       const std::uint32_t seed) {
    MatchRecord record;
    record.history.push_back(start);
    const auto win = [&](const Color color, const MatchEnd end) {
        record.winner = color;
        record.end = end;
        const auto king = find_king(record.history.back(), color);
        record.entering_king_win = king && forward_progress_of(*king, color) >= kEnemyCampProgress;
    };
    for (int ply = 0;; ++ply) {
        const Position current = record.history.back();
        const Color side = current.side_to_move();
        const auto repetition = shogi::adjudicate_repetition(record.history);
        if (repetition.status == shogi::RepetitionStatus::Draw) {
            record.end = MatchEnd::Repetition;
            return record;
        }
        if (repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
            win(Color::White, MatchEnd::PerpetualCheck);
            return record;
        }
        if (repetition.status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
            win(Color::Black, MatchEnd::PerpetualCheck);
            return record;
        }
        const auto legal = shogi::generate_legal_moves(current);
        if (legal.empty()) {
            win(shogi::opposite(side), MatchEnd::Checkmate);
            return record;
        }
        if (shogi::adjudicate_entering_king_declaration(current, side).verdict ==
            shogi::EnteringKingDeclarationVerdict::Win) {
            win(side, MatchEnd::Declaration);
            return record;
        }
        if (ply >= max_plies) {
            return record;
        }
        const Policy& player = side == Color::Black ? black : white;
        const auto move = player(current, record.history, seed + static_cast<std::uint32_t>(ply));
        if (!move) {
            win(shogi::opposite(side), MatchEnd::Resign);
            return record;
        }
        const bool is_legal = std::any_of(legal.begin(), legal.end(), [&](const Move& candidate) {
            return shogi::move_to_usi(candidate) == shogi::move_to_usi(*move);
        });
        if (!is_legal) {
            win(shogi::opposite(side), MatchEnd::IllegalMove);
            return record;
        }
        record.history.push_back(current.after_move(*move));
    }
}

DatasetBucket classify_bucket(const Position& position, const Color color, const KingHistory& history) {
    const auto king = find_king(position, color);
    if (!king) {
        return DatasetBucket::OutsideControl;
    }
    if (forward_progress_of(*king, color) >= kEnemyCampProgress) {
        return DatasetBucket::Entry;
    }
    switch (classify_dung_state(position, color, history)) {
    case DungBeetleState::Rolling:
        return DatasetBucket::Rolling;
    case DungBeetleState::EscortedRoll:
        return DatasetBucket::Escorted;
    case DungBeetleState::FrontKing:
        return DatasetBucket::FrontKing;
    case DungBeetleState::Contact:
        return DatasetBucket::Contact;
    case DungBeetleState::CheckStorm:
        return DatasetBucket::CheckStorm;
    case DungBeetleState::Trapped:
        return DatasetBucket::Trapped;
    case DungBeetleState::Retreating:
        return DatasetBucket::Retreat;
    case DungBeetleState::SecondAdvance:
        return DatasetBucket::SecondAdvance;
    case DungBeetleState::Descendant:
        return DatasetBucket::Descendant;
    case DungBeetleState::Nest:
    case DungBeetleState::Outside:
        break;
    }
    return shogi::is_in_check(position, color) ? DatasetBucket::MateEscape : DatasetBucket::OutsideControl;
}

std::vector<LabeledPosition> hard_positions(const MatchRecord& record, const Color color, const std::string_view source,
                                            const std::size_t tail) {
    std::vector<LabeledPosition> result;
    if (!record.winner || *record.winner == color) {
        return result;
    }
    const std::size_t first = record.history.size() > tail ? record.history.size() - tail : 0;
    for (std::size_t i = first; i < record.history.size(); ++i) {
        const std::vector<Position> line(record.history.begin(),
                                         record.history.begin() + static_cast<std::ptrdiff_t>(i + 1));
        result.push_back({record.history[i].to_sfen(),
                          classify_bucket(record.history[i], color, summarize_history(line, color)),
                          std::string(source)});
    }
    return result;
}

std::vector<LabeledPosition> stress_positions(std::span<const MatchRecord> records, const Color color) {
    std::vector<LabeledPosition> result;
    std::set<std::string> seen;
    for (const MatchRecord& record : records) {
        std::vector<Position> line;
        for (const Position& position : record.history) {
            line.push_back(position);
            const auto king = find_king(position, color);
            if (king && forward_progress_of(*king, color) >= 3 && seen.insert(position.to_sfen()).second) {
                result.push_back({position.to_sfen(), classify_bucket(position, color, summarize_history(line, color)),
                                  "fumkorogashi_self_play"});
            }
        }
    }
    return result;
}

MatchMetrics measure_match(const MatchRecord& record, const Color color) {
    MatchMetrics result;
    std::set<std::pair<int, int>> squares;
    std::vector<int> progress;
    int counted = 0;
    int front = 0;
    int trapped = 0;
    int corridors = 0;
    int taxed = 0;
    for (std::size_t i = 0; i < record.history.size(); ++i) {
        const Position& position = record.history[i];
        const auto king = find_king(position, color);
        if (!king) {
            continue;
        }
        ++counted;
        const int at = forward_progress_of(*king, color);
        progress.push_back(at);
        squares.insert({king->file, king->rank});
        result.max_forward = std::max(result.max_forward, at);
        front += at >= 4 ? 1 : 0;
        trapped += king_forward_territory(position, color).escape_volume == 0.0 && at > 0 ? 1 : 0;
        corridors += find_forward_corridor(position, color).reaches_camp ? 1 : 0;
        result.active_king += active_king_value(active_king_features(position, color));
        result.escort_coverage += evaluate_escort(position, color).coverage;
        if (position.side_to_move() != color) {
            result.check_tax += check_tax(analyze_checks(position, color).tax);
            ++taxed;
        } else if (shogi::is_in_check(position, color)) {
            ++result.checks_received;
            result.checks_survived += i + 1 < record.history.size() ? 1 : 0;
        }
    }
    int correct = 0;
    int second = 0;
    int second_success = 0;
    int peak = 0;
    for (std::size_t i = 1; i < progress.size(); ++i) {
        peak = std::max(peak, progress[i - 1]);
        if (progress[i] >= progress[i - 1]) {
            continue;
        }
        ++result.retreats;
        const auto rest = progress.begin() + static_cast<std::ptrdiff_t>(i);
        const int later = *std::max_element(rest, progress.end());
        correct += later > peak ? 1 : 0;
        second += later > progress[i] ? 1 : 0;
        second_success += later >= kEnemyCampProgress ? 1 : 0;
    }
    if (counted > 0) {
        result.front_duration = static_cast<double>(front) / counted;
        result.active_king /= counted;
        result.escort_coverage /= counted;
        result.corridor_rate = static_cast<double>(corridors) / counted;
        result.trapped_rate = static_cast<double>(trapped) / counted;
    }
    result.check_tax = taxed == 0 ? 0.0 : result.check_tax / taxed;
    result.retreat_correctness = result.retreats == 0 ? 0.0 : static_cast<double>(correct) / result.retreats;
    result.second_advance_success = second == 0 ? 0.0 : static_cast<double>(second_success) / second;
    result.catastrophic_mate = record.end == MatchEnd::Checkmate && record.winner && *record.winner != color;
    result.entered = result.max_forward >= kEnemyCampProgress;
    result.rare_coverage = squares.size() / 81.0;
    return result;
}

double calibration_error(std::span<const double> predictions, std::span<const int> outcomes) {
    if (predictions.empty() || predictions.size() != outcomes.size()) {
        throw std::invalid_argument("予測と結果は同じ長さで1件以上必要です");
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < predictions.size(); ++i) {
        if (!(predictions[i] >= 0.0 && predictions[i] <= 1.0) || (outcomes[i] != 0 && outcomes[i] != 1)) {
            throw std::invalid_argument("予測は [0, 1]、結果は 0 か 1 である必要があります");
        }
        sum += (predictions[i] - outcomes[i]) * (predictions[i] - outcomes[i]);
    }
    return sum / static_cast<double>(predictions.size());
}

Score run_series(const Policy& subject, const Policy& opponent, const Position& start, const int pairs,
                 const int max_plies, const std::uint32_t seed) {
    if (pairs < 1 || max_plies < 1) {
        throw std::invalid_argument("pairs と max_plies は 1 以上である必要があります");
    }
    Score score;
    for (int game = 0; game < pairs * 2; ++game) {
        const Color color = game % 2 == 0 ? Color::Black : Color::White;
        const std::uint32_t game_seed = seed + static_cast<std::uint32_t>(game / 2) * 1000U;
        const MatchRecord record = color == Color::Black ? play_match(subject, opponent, start, max_plies, game_seed)
                                                         : play_match(opponent, subject, start, max_plies, game_seed);
        if (!record.winner) {
            ++score.draws;
        } else if (*record.winner == color) {
            ++score.wins;
            ++(record.entering_king_win ? score.entering_wins : score.normal_wins);
        } else {
            ++score.losses;
        }
    }
    score.elo = elo_of(score);
    return score;
}

SupremacyReport run_constrained_supremacy(const Policy& subject, std::span<const Policy> constrained,
                                          const Policy& general, const Position& start, const int pairs,
                                          const int max_plies, const std::uint32_t seed) {
    SupremacyReport report;
    report.supreme = !constrained.empty();
    for (const Policy& opponent : constrained) {
        report.constrained.push_back(run_series(subject, opponent, start, pairs, max_plies, seed));
        report.supreme = report.supreme && report.constrained.back().wins > report.constrained.back().losses;
    }
    report.general = run_series(subject, general, start, pairs, max_plies, seed);
    report.general_gap = -report.general.elo;
    return report;
}

std::string visualization_json(const MatchRecord& record, const Color color,
                               const std::optional<SupremacyReport>& report) {
    std::ostringstream out;
    out << "{\"version\":\"" << kKyumuVersion << "\",\"frames\":[";
    std::vector<Position> line;
    for (std::size_t i = 0; i < record.history.size(); ++i) {
        const Position& position = record.history[i];
        line.push_back(position);
        const auto king = find_king(position, color);
        const KingHistory history = summarize_history(line, color);
        const EscortReport escort = evaluate_escort(position, color);
        const Corridor corridor = find_forward_corridor(position, color);
        const ActiveKingFeatures active = active_king_features(position, color);
        out << (i == 0 ? "" : ",") << "{\"ply\":" << i << ",\"king\":[" << (king ? king->file : 0) << ','
            << (king ? king->rank : 0) << "],\"state\":\"" << to_string(classify_dung_state(position, color, history))
            << "\",\"corridor\":[";
        for (std::size_t step = 0; step < corridor.path.size(); ++step) {
            out << (step == 0 ? "" : ",") << '[' << static_cast<int>(corridor.path[step].file) << ','
                << static_cast<int>(corridor.path[step].rank) << ']';
        }
        out << "],\"escort\":{\"coverage\":" << escort.coverage << ",\"count\":" << escort.escorts
            << "},\"checked\":" << (shogi::is_in_check(position, color) ? "true" : "false")
            << ",\"mate_risk\":" << active.mate_risk
            << ",\"retreating\":" << (king && forward_progress_of(*king, color) < history.previous ? "true" : "false")
            << ",\"active_king\":{\"total\":" << active_king_value(active) << ",\"support\":" << active.support_value
            << ",\"capture\":" << active.capture_value << ",\"space\":" << active.space_gain
            << ",\"restriction\":" << active.opponent_restriction << ",\"synergy\":" << active.escort_synergy
            << ",\"endgame\":" << active.endgame_activation << ",\"check_exposure\":" << active.check_exposure
            << ",\"escape_loss\":" << active.escape_loss << ",\"fragility\":" << active.tactical_fragility << "}}";
    }
    out << "],\"rare_coverage\":" << measure_match(record, color).rare_coverage;
    if (report) {
        out << ",\"general_elo\":" << report->general.elo << ",\"general_gap\":" << report->general_gap
            << ",\"constrained_elo\":[";
        for (std::size_t i = 0; i < report->constrained.size(); ++i) {
            out << (i == 0 ? "" : ",") << report->constrained[i].elo;
        }
        out << ']';
    }
    out << '}';
    return out.str();
}

} // namespace kadoka::fumkorogashi
