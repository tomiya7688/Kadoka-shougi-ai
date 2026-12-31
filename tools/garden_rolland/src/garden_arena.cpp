#include "kadoka/garden/garden_arena.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace kadoka::shogi::garden {

namespace {

/* {"責務": {"policy_score": "相手の方針の点を返す。大きい手を選ぶ"}, "引数": {"kind": "種類", "position": "局面", "move": "手", "book": "定跡"}, "戻り値": "点"} */
double policy_score(OpponentKind kind, const Position& position, const Move& move, const TheoryBook* book) {
    const Color me = position.side_to_move();
    const PieceType type = move.from ? position.at(*move.from).type : move.drop_piece;
    const Square to = mirror_square(me, move.to);
    const Square from = move.from ? mirror_square(me, *move.from) : to;
    const bool forward = move.from && to.rank < from.rank;
    const BookEntry* entry = book == nullptr ? nullptr : book->find(position.to_sfen());
    switch (kind) {
    case OpponentKind::AntiBookDeviator:
        return entry != nullptr && entry->best_usi == move_to_usi(move) ? -100.0 : material_gain(position, move);
    case OpponentKind::EarlyHayakuriGin:
        return type == PieceType::Silver && forward && to.file <= 4 ? 10.0 - to.file : material_gain(position, move);
    case OpponentKind::BoginSwitch:
        if ((type == PieceType::Silver || type == PieceType::Pawn) && forward && to.file <= 2) {
            return type == PieceType::Silver ? 9.0 : 8.0;
        }
        return material_gain(position, move);
    case OpponentKind::UnusualKing:
        return type == PieceType::King ? 2.0 + std::abs(to.file - 5) + (9 - to.rank) : material_gain(position, move);
    case OpponentKind::EarlyKnight:
        return type == PieceType::Knight && move.from ? 10.0 : material_gain(position, move);
    case OpponentKind::DelayedAttack:
        return material_gain(position, move) == 0 && !gate_family(position, move, me) ? 1.0 : 0.0;
    case OpponentKind::WaitingMoveSpecialist:
        return wait_kind(position, move, me) == WaitKind::None ? 0.0 : 10.0 - wait_cost(wait_kind(position, move, me));
    default:
        return material_gain(position, move);
    }
}

/* {"責務": {"tally_json": "勝敗を JSON にする"}, "引数": {"tally": "勝敗"}, "戻り値": "JSON"} */
std::string tally_json(const Tally& tally) {
    return "{\"wins\":" + std::to_string(tally.wins) + ",\"losses\":" + std::to_string(tally.losses) +
           ",\"draws\":" + std::to_string(tally.draws) +
           ",\"tactical_failures\":" + std::to_string(tally.tactical_failures) + "}";
}

/* {"責務": {"add_result": "1 局の結果を候補側の勝敗に足す"}, "引数": {"tally": "勝敗", "record": "結果", "side": "候補の手番"}} */
void add_result(Tally& tally, const MatchRecord& record, Color side) {
    if (!record.winner) {
        ++tally.draws;
    } else if (*record.winner == side) {
        ++tally.wins;
    } else {
        ++tally.losses;
    }
    if (record.illegal_loser == side) {
        ++tally.tactical_failures;
    }
}

} /* namespace */

/* {"責務": {"OpponentPolicyEngine": "方針を保持する"}, "引数": {"kind": "種類", "seed": "種", "book": "定跡"}} */
OpponentPolicyEngine::OpponentPolicyEngine(OpponentKind kind, std::uint64_t seed,
                                           std::shared_ptr<const TheoryBook> book)
    : kind_(kind), seed_(seed), book_(std::move(book)) {}

/* {"責務": {"name": "名前を返す"}, "戻り値": "名前"} */
std::string OpponentPolicyEngine::name() const {
    return std::string(opponent_kind_name(kind_));
}

/* {"責務": {"search": "方針に沿う手を返す"}, "引数": {"position": "局面", "limits": "未使用"}, "戻り値": "結果"} */
SearchResult OpponentPolicyEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    SearchResult result;
    std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty() || adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        result.action = EngineAction::Resign;
        return result;
    }
    std::sort(legal.begin(), legal.end(),
              [](const Move& a, const Move& b) { return move_to_usi(a) < move_to_usi(b); });
    if (kind_ == OpponentKind::NoveltyGenerator) {
        /* 定跡の最善手を除き、種と手数から決定的に選ぶ */
        const BookEntry* entry = book_ ? book_->find(position.to_sfen()) : nullptr;
        std::size_t index = static_cast<std::size_t>((seed_ * 6364136223846793005ULL + position.ply()) % legal.size());
        if (entry != nullptr && move_to_usi(legal[index]) == entry->best_usi) {
            index = (index + 1) % legal.size();
        }
        result.best_move = legal[index];
        return result;
    }
    double best = 0.0;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const double score = policy_score(kind_, position, legal[i], book_.get());
        if (i == 0 || score > best) {
            best = score;
            result.best_move = legal[i];
        }
    }
    result.depth = 1;
    return result;
}

/* {"責務": {"make_opponent": "相手の Engine を作る"}, "引数": {"kind": "種類", "seed": "種", "book": "定跡"}, "戻り値": "Engine または nullptr"} */
std::unique_ptr<Engine> make_opponent(OpponentKind kind, std::uint64_t seed, std::shared_ptr<const TheoryBook> book) {
    if (kind == OpponentKind::StrongGeneralEngine || kind == OpponentKind::ExternalStrongEngine) {
        return nullptr;
    }
    if (kind == OpponentKind::SameSpecialist) {
        return std::make_unique<GardenRollandEngine>(GardenEngineConfig{}, std::move(book));
    }
    return std::make_unique<OpponentPolicyEngine>(kind, seed, std::move(book));
}

/* {"責務": {"play_match": "1 局を指す"}, "引数": {"black": "先手", "white": "後手", "start": "開始局面", "max_plies": "上限", "limits": "探索の上限"}, "戻り値": "結果"} */
MatchRecord play_match(Engine& black, Engine& white, const Position& start, std::size_t max_plies,
                       const SearchLimits& limits) {
    MatchRecord record;
    std::vector<Position> history{start};
    while (record.plies < max_plies) {
        const Position position = history.back();
        const TerminalPositionResult terminal = adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            record.winner = terminal.winner;
            return record;
        }
        const RepetitionResult repetition = adjudicate_repetition(history);
        if (repetition.status != RepetitionStatus::None) {
            if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
                record.winner = Color::White;
            } else if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
                record.winner = Color::Black;
            }
            return record;
        }
        const Color side = position.side_to_move();
        Engine& engine = side == Color::Black ? black : white;
        const SearchResult result = engine.search(SearchRequest{position, limits, SearchHistoryView{history}});
        if (result.action == EngineAction::Resign) {
            record.winner = opposite(side);
            return record;
        }
        const std::optional<Move> move = result.action == EngineAction::Move
                                             ? move_from_usi(position, move_to_usi(result.best_move))
                                             : std::nullopt;
        if (!move) {
            record.winner = opposite(side);
            record.illegal_loser = side;
            return record;
        }
        history.push_back(position.after_move(*move));
        ++record.plies;
    }
    return record;
}

/* {"責務": {"elo_from_tally": "Elo の差を求める"}, "引数": {"tally": "勝敗"}, "戻り値": "差"} */
double elo_from_tally(const Tally& tally) {
    const double games = static_cast<double>(tally.wins + tally.losses + tally.draws);
    if (games == 0.0) {
        return 0.0;
    }
    const double score = std::clamp((tally.wins + 0.5 * tally.draws) / games, 0.5 / games, 1.0 - 0.5 / games);
    return -400.0 * std::log10(1.0 / score - 1.0);
}

/* {"責務": {"run_series": "先後を入れ替えて対局する"}, "引数": {"candidate": "候補", "opponent": "相手", "starts": "開始局面", "max_plies": "上限", "limits": "探索の上限"}, "戻り値": "勝敗"} */
Tally run_series(Engine& candidate, Engine& opponent, const std::vector<Position>& starts, std::size_t max_plies,
                 const SearchLimits& limits) {
    Tally tally;
    std::set<std::string> used;
    for (const Position& start : starts) {
        if (!used.insert(start.to_sfen()).second) {
            continue;
        }
        add_result(tally, play_match(candidate, opponent, start, max_plies, limits), Color::Black);
        add_result(tally, play_match(opponent, candidate, start, max_plies, limits), Color::White);
    }
    return tally;
}

/* {"責務": {"run_same_base_benchmark": "専門と汎用を比べて昇格を判定する"}, "引数": {"config": "設定", "book": "定跡", "starts": "開始局面", "population": "相手", "max_plies": "上限", "min_games": "必要な対局数", "limits": "探索の上限"}, "戻り値": "報告"} */
BenchmarkReport run_same_base_benchmark(const GardenEngineConfig& config, std::shared_ptr<const TheoryBook> book,
                                        const std::vector<Position>& starts,
                                        const std::vector<OpponentKind>& population, std::size_t max_plies,
                                        std::uint64_t min_games, const SearchLimits& limits) {
    BenchmarkReport report;
    std::vector<Position> territory;
    std::set<std::string> used;
    for (const Position& start : starts) {
        const TerritoryFeatures features = territory_features(start, start.side_to_move());
        if (territory_confidence(features) < config.territory_threshold) {
            ++report.starts_rejected;
        } else if (used.insert(start.to_sfen()).second) {
            territory.push_back(start);
        }
    }
    report.starts_used = territory.size();
    GardenRollandEngine specialist(config, book);
    GardenEngineConfig general_config = config;
    general_config.features = 0;
    GardenRollandEngine general(general_config);
    report.head_to_head = run_series(specialist, general, territory, max_plies, limits);
    report.delta = elo_from_tally(report.head_to_head);
    for (const OpponentKind kind : population) {
        if (const std::unique_ptr<Engine> opponent = make_opponent(kind, 1, book)) {
            report.population[kind] = run_series(specialist, *opponent, territory, max_plies, limits);
        }
    }
    const Tally& h = report.head_to_head;
    report.promoted =
        h.tactical_failures == 0 && promotion_gate_passes(report.delta, h.wins + h.losses + h.draws, min_games);
    return report;
}

/* {"責務": {"garden_detail_json": "詳細表示の JSON を作る"}, "引数": {"position": "局面", "history": "履歴", "book": "定跡", "observation": "観測値", "benchmark": "測定結果"}, "戻り値": "JSON"} */
std::string garden_detail_json(const Position& position, std::span<const Position> history, const TheoryBook* book,
                               const PreparationObservation& observation, const BenchmarkReport* benchmark) {
    const Color me = position.side_to_move();
    const std::vector<Move> legal = generate_legal_moves(position);
    const GardenTerritory territory = garden_territory(position, me);
    const BookEntry* entry = book == nullptr ? nullptr : book->find(position.to_sfen());
    const TempoState tempo = tempo_state(position, legal, me);
    const std::uint32_t own_depth = entry == nullptr ? 0 : entry->theory_depth;
    std::ostringstream out;
    out << std::boolalpha << "{\"territory\":{\"affinity\":" << territory.affinity
        << ",\"angle_exchanged\":" << territory.base.angle_exchanged
        << ",\"silvers\":" << static_cast<int>(territory.base.formation_silvers)
        << ",\"rook_depth\":" << static_cast<int>(territory.rook_depth)
        << ",\"knight_ready\":" << territory.knight_ready << "},\"state\":\""
        << garden_state_name(classify_garden_state(position, history, book)) << "\",\"theory_depth\":" << own_depth
        << ",\"research_frontier\":" << research_frontier(entry) << ",\"branch\":";
    if (book == nullptr) {
        out << "null";
    } else {
        const BranchStats stats = branch_stats(position, *book);
        out << "{\"explored\":" << stats.explored << ",\"legal\":" << stats.legal
            << ",\"saturation\":" << stats.saturation << "}";
    }
    out << ",\"tempo\":{\"parity\":" << tempo.parity << ",\"useful_waits\":" << tempo.useful_waits
        << ",\"king_waits\":" << tempo.king_waits << ",\"rook_waits\":" << tempo.rook_waits
        << ",\"opponent_waits\":" << tempo.opponent_waits << ",\"forced\":" << tempo.forced_commitment
        << ",\"attack_timing\":" << tempo.desired_attack_timing << "},\"waits\":[";
    const char* separator = "";
    for (const WaitAssessment& wait : assess_waits(position, legal, me, history)) {
        out << separator << "{\"move\":\"" << move_to_usi(wait.edge.move) << "\",\"cost\":" << wait.edge.cost
            << ",\"reversible\":" << wait.reversible << "}";
        separator = ",";
    }
    out << "],\"gates\":[";
    separator = "";
    for (const GateCandidate& gate : attack_gate_candidates(position, legal, me, entry)) {
        out << separator << "{\"move\":\"" << move_to_usi(gate.move)
            << "\",\"family\":" << static_cast<int>(gate.family) << ",\"value\":" << gate.value << "}";
        separator = ",";
    }
    out << "],\"bishop_drops\":[";
    separator = "";
    const BishopDropGraph graph = bishop_drop_graph(position, me);
    for (const BishopDropNode& node : graph.own) {
        out << separator << "{\"move\":\"" << move_to_usi(node.move) << "\",\"value\":" << node.value << "}";
        separator = ",";
    }
    out << "],\"bishop_threats\":" << graph.opponent_threats.size() << ",\"knight_launch\":[";
    separator = "";
    for (const Move& move : legal) {
        if (is_knight_launch(position, move, me)) {
            out << separator << "{\"move\":\"" << move_to_usi(move)
                << "\",\"value\":" << knight_launch_score(position, move, me) << "}";
            separator = ",";
        }
    }
    out << "],\"preparation_asymmetry\":" << preparation_asymmetry(own_depth, estimate_opponent_depth(observation))
        << ",\"known_move\":";
    if (entry != nullptr && move_from_usi(position, entry->best_usi)) {
        out << "\"" << entry->best_usi << "\"";
    } else {
        out << "null";
    }
    out << ",\"specialist_cache\":" << (book == nullptr ? 0 : book->size()) << ",\"benchmark\":";
    if (benchmark == nullptr) {
        out << "null";
    } else {
        out << "{\"specialist_elo_delta\":" << benchmark->delta
            << ",\"head_to_head\":" << tally_json(benchmark->head_to_head) << "}";
    }
    out << "}";
    return out.str();
}

/* {"責務": {"expert_opinion": "専門家の意見を作る"}, "引数": {"engine": "Engine", "position": "局面", "prefer_threshold": "閾値"}, "戻り値": "意見"} */
ExpertOpinion expert_opinion(GardenRollandEngine& engine, const Position& position, double prefer_threshold) {
    ExpertOpinion opinion;
    opinion.expert_id = std::string(kGardenRegistryId);
    opinion.territory_confidence = territory_confidence(territory_features(position, position.side_to_move()));
    opinion.prefer_over_general = opinion.territory_confidence >= prefer_threshold;
    opinion.state = classify_garden_state(position, {}, nullptr, engine.config().territory_threshold);
    const SearchResult result = engine.search(position, SearchLimits{});
    if (move_from_usi(position, move_to_usi(result.best_move))) {
        opinion.move_usi = move_to_usi(result.best_move);
    }
    return opinion;
}

} /* namespace kadoka::shogi::garden */
