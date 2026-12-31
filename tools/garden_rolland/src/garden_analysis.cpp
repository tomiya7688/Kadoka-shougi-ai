#include "kadoka/garden/garden_analysis.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::garden {

namespace {

/* 手待ちの内訳の重み（#349 の既定値） */
constexpr double kKingSafetyWeight = 0.5;
constexpr double kRookMobilityWeight = 0.1;
constexpr double kExposureCost = 1.0;
constexpr double kOptionLossWeight = 0.05;
constexpr double kRepetitionWeight = 0.5;
/* GateValue の近似の重み（#349 の既定値） */
constexpr double kGateBaseWin = 0.5;
constexpr double kGateWinPerPoint = 0.05;
constexpr double kGateRiskPerThreat = 0.5;
constexpr double kNoveltyUncertainty = 0.1;
/* 角打ちの追加の重み（#349 の既定値） */
constexpr double kDropRookValue = 0.5;
constexpr double kDropForkValue = 0.5;
constexpr double kDropHorseValue = 0.25;
constexpr double kDropDefenseValue = 0.25;
constexpr double kDropDenialValue = 0.1;
constexpr double kDropUnsafePenalty = 0.5;

/* {"責務": {"position_key": "手数を除いた SFEN（転置を同じ局面にするキー）を返す"}, "引数": {"position": "局面"}, "戻り値": "キー"} */
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/* {"責務": {"king_square": "指定の側の玉の升を探す"}, "引数": {"position": "局面", "side": "側"}, "戻り値": "玉の升。無ければ無効な升"} */
Square king_square(const Position& position, Color side) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == side) {
                return Square{file, rank};
            }
        }
    }
    return Square{};
}

/* {"責務": {"attacked_around_king": "玉とその周りで相手の利きがある升を数える"}, "引数": {"position": "局面", "me": "玉の側"}, "戻り値": "升の数"} */
int attacked_around_king(const Position& position, Color me) {
    const Square king = king_square(position, me);
    if (!king.valid()) {
        return 0;
    }
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const Square square{static_cast<std::uint8_t>(king.file + df), static_cast<std::uint8_t>(king.rank + dr)};
            if (square.valid() && is_square_attacked(position, square, opposite(me))) {
                ++count;
            }
        }
    }
    return count;
}

/* {"責務": {"rook_moves": "合法手のうち飛車・竜の移動を数える"}, "引数": {"position": "局面", "legal": "合法手"}, "戻り値": "数"} */
int rook_moves(const Position& position, const std::vector<Move>& legal) {
    return static_cast<int>(std::count_if(legal.begin(), legal.end(), [&](const Move& move) {
        if (!move.from) {
            return false;
        }
        const PieceType type = position.at(*move.from).type;
        return type == PieceType::Rook || type == PieceType::Dragon;
    }));
}

/* {"責務": {"attacks_from_bishop": "角の斜めの利きが届く升を列挙する"}, "引数": {"position": "局面", "from": "角の升"}, "戻り値": "利きの升（最初の駒を含む）"} */
std::vector<Square> attacks_from_bishop(const Position& position, Square from) {
    std::vector<Square> result;
    for (const int df : {-1, 1}) {
        for (const int dr : {-1, 1}) {
            for (int step = 1; step <= 8; ++step) {
                const int file = from.file + df * step;
                const int rank = from.rank + dr * step;
                if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                    break;
                }
                const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
                result.push_back(square);
                if (!position.at(square).empty()) {
                    break;
                }
            }
        }
    }
    return result;
}

/* {"責務": {"formation_complete": "銀が枠にあり金と飛車が定位置の完成形かを判定する"}, "引数": {"position": "局面", "side": "側"}, "戻り値": "完成なら true"} */
bool formation_complete(const Position& position, Color side) {
    const TerritoryFeatures f = territory_features(position, side);
    return f.formation_silvers >= 1 && f.gold_placed && f.rook_placed;
}

} /* namespace */

/* {"責務": {"garden_territory": "局面から領域特徴を作る"}, "引数": {"position": "局面", "me": "側"}, "戻り値": "領域特徴"} */
GardenTerritory garden_territory(const Position& position, Color me) {
    GardenTerritory result;
    result.base = territory_features(position, me);
    result.affinity = territory_confidence(result.base);
    result.king = king_square(position, me);
    result.bishop_in_hand = {position.hand_count(me, PieceType::Bishop) > 0,
                             position.hand_count(opposite(me), PieceType::Bishop) > 0};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.empty() || piece.color != me) {
                continue;
            }
            const Square seen = mirror_square(me, square);
            if (piece.type == PieceType::Rook || piece.type == PieceType::Dragon) {
                result.rook_depth = seen.rank;
            } else if (piece.type == PieceType::Pawn && seen.file >= 4 && seen.file <= 7) {
                std::uint8_t& best = result.pawn_ranks[seen.file - 4];
                best = best == 0 ? seen.rank : std::min(best, seen.rank);
            } else if (piece.type == PieceType::Knight && seen.rank == 7 && (seen.file == 3 || seen.file == 7)) {
                result.knight_ready = true;
            }
        }
    }
    if (position.side_to_move() == me) {
        for (const Move& move : generate_legal_moves(position)) {
            result.launch_ready = result.launch_ready || is_knight_launch(position, move, me);
        }
    }
    return result;
}

/* {"責務": {"with_side": "手番だけを差し替えた局面を作る"}, "引数": {"position": "局面", "side": "手番"}, "戻り値": "局面。作れなければ空"} */
std::optional<Position> with_side(const Position& position, Color side) {
    if (position.side_to_move() == side) {
        return position;
    }
    if (is_in_check(position, opposite(side))) {
        return std::nullopt;
    }
    std::istringstream in(position.to_sfen());
    std::string board;
    std::string turn;
    std::string hands;
    std::string ply;
    in >> board >> turn >> hands >> ply;
    return Position::from_sfen(board + (side == Color::Black ? " b " : " w ") + hands + " " + ply);
}

/* {"責務": {"assess_waits": "手待ちのコストの内訳を作る"}, "引数": {"position": "局面", "legal": "合法手", "me": "指す側", "history": "履歴"}, "戻り値": "内訳の列"} */
std::vector<WaitAssessment> assess_waits(const Position& position, const std::vector<Move>& legal, Color me,
                                         std::span<const Position> history) {
    std::vector<WaitAssessment> result;
    const int king_before = attacked_around_king(position, me);
    const int rook_before = rook_moves(position, legal);
    for (const WaitEdge& edge : waiting_move_graph(position, legal, me)) {
        const Position after = position.after_move(edge.move);
        if (is_in_check(after, opposite(me))) {
            continue;
        }
        WaitAssessment wait;
        wait.edge = edge;
        wait.king_safety = kKingSafetyWeight * std::max(0, attacked_around_king(after, me) - king_before);
        wait.tactical_exposure = is_square_attacked(after, edge.move.to, opposite(me)) ? kExposureCost : 0.0;
        if (const std::optional<Position> mine = with_side(after, me)) {
            const std::vector<Move> next = generate_legal_moves(*mine);
            wait.rook_efficiency = kRookMobilityWeight * std::max(0, rook_before - rook_moves(*mine, next));
            wait.option_loss = kOptionLossWeight *
                               std::max(0, static_cast<int>(legal.size()) - static_cast<int>(next.size()));
            wait.reversible = std::any_of(next.begin(), next.end(), [&](const Move& back) {
                return back.from && *back.from == edge.move.to && back.to == *edge.move.from && !back.promote;
            });
        }
        const auto seen = std::count_if(history.begin(), history.end(),
                                        [&](const Position& past) { return detail::same_position(past, after); });
        wait.repetition_risk = kRepetitionWeight * static_cast<double>(seen);
        wait.edge.cost += wait.king_safety + wait.rook_efficiency + wait.tactical_exposure + wait.option_loss +
                          wait.repetition_risk;
        result.push_back(wait);
    }
    return result;
}

/* {"責務": {"assessed_edges": "内訳から辺を取り出す"}, "引数": {"waits": "内訳"}, "戻り値": "辺の列"} */
std::vector<WaitEdge> assessed_edges(const std::vector<WaitAssessment>& waits) {
    std::vector<WaitEdge> edges;
    edges.reserve(waits.size());
    for (const WaitAssessment& wait : waits) {
        edges.push_back(wait.edge);
    }
    return edges;
}

/* {"責務": {"gate_family": "仕掛け口の系統を返す"}, "引数": {"position": "局面", "move": "手", "me": "側"}, "戻り値": "系統または空"} */
std::optional<GateFamily> gate_family(const Position& position, const Move& move, Color me) {
    if (is_knight_launch(position, move, me)) {
        return GateFamily::Knight45;
    }
    if (is_bishop_drop(move)) {
        return GateFamily::BishopDrop;
    }
    const bool pawn_drop = move.is_drop() && move.drop_piece == PieceType::Pawn;
    const bool pawn_move = move.from && position.at(*move.from).type == PieceType::Pawn;
    if (!pawn_drop && !pawn_move) {
        return std::nullopt;
    }
    const Square to = mirror_square(me, move.to);
    if (pawn_move) {
        if (to.rank == 5 && to.file == 3) {
            return GateFamily::Pawn35;
        }
        if (to.rank == 5 && to.file == 4) {
            return GateFamily::Pawn45;
        }
        if (to.rank == 4 && to.file == 2) {
            return GateFamily::Pawn24;
        }
        if (to.rank == 5 && (to.file == 6 || to.file == 7)) {
            return GateFamily::Files67;
        }
    }
    if (is_square_attacked(position.after_move(move), move.to, opposite(me))) {
        return GateFamily::Sacrifice;
    }
    return std::nullopt;
}

/* {"責務": {"gate_inputs": "GateValue の入力を作る"}, "引数": {"position": "局面", "move": "手", "me": "側", "book": "定跡"}, "戻り値": "入力"} */
GateInputs gate_inputs(const Position& position, const Move& move, Color me, const BookEntry* book) {
    const Position after = position.after_move(move);
    const std::int32_t gain = material_gain(position, move);
    const bool check = is_in_check(after, opposite(me));
    bool recaptured = false;
    bool counter_check = false;
    for (const Move& reply : generate_legal_moves(after)) {
        recaptured = recaptured || reply.to == move.to;
        counter_check = counter_check || is_in_check(after.after_move(reply), me);
    }
    GateInputs inputs;
    inputs.pwin_after_defense = std::clamp(kGateBaseWin + kGateWinPerPoint * gain, 0.0, 1.0);
    inputs.initiative = check ? 1.0 : 0.0;
    inputs.research_depth = research_frontier(book);
    inputs.tactical_forcingness = (check || gain > 0) ? 1.0 : 0.0;
    inputs.descendant_familiarity = territory_features(position, me).formation_silvers / 2.0;
    inputs.counterattack_risk = kGateRiskPerThreat * ((recaptured ? 1 : 0) + (counter_check ? 1 : 0));
    inputs.novelty_uncertainty = (book != nullptr && book->best_usi != move_to_usi(move)) ? kNoveltyUncertainty : 0.0;
    return inputs;
}

/* {"責務": {"attack_gate_candidates": "仕掛け候補を値の順に並べる"}, "引数": {"position": "局面", "legal": "合法手", "me": "側", "book": "定跡"}, "戻り値": "候補"} */
std::vector<GateCandidate> attack_gate_candidates(const Position& position, const std::vector<Move>& legal, Color me,
                                                  const BookEntry* book) {
    std::vector<GateCandidate> result;
    for (const Move& move : legal) {
        if (const std::optional<GateFamily> family = gate_family(position, move, me)) {
            result.push_back({move, *family, gate_value(gate_inputs(position, move, me, book))});
        }
    }
    if (const auto wait = best_wait(assessed_edges(assess_waits(position, legal, me)))) {
        result.push_back({wait->move, GateFamily::Delayed, gate_value(gate_inputs(position, wait->move, me, book))});
    }
    std::sort(result.begin(), result.end(), [](const GateCandidate& a, const GateCandidate& b) {
        return a.value != b.value ? a.value > b.value : move_to_usi(a.move) < move_to_usi(b.move);
    });
    return result;
}

/* {"責務": {"bishop_drop_node": "角打ち 1 手の性質と値を作る"}, "引数": {"position": "局面", "move": "手", "me": "側"}, "戻り値": "節点"} */
BishopDropNode bishop_drop_node(const Position& position, const Move& move, Color me) {
    BishopDropNode node;
    node.move = move;
    if (!is_bishop_drop(move)) {
        return node;
    }
    const Color them = opposite(me);
    const Position after = position.after_move(move);
    const Square king = king_square(position, me);
    node.gives_check = is_in_check(after, them);
    int targets = 0;
    for (const Square square : attacks_from_bishop(after, move.to)) {
        const Piece& piece = after.at(square);
        node.makes_horse = node.makes_horse || (piece.empty() && mirror_square(me, square).rank <= 3);
        node.defensive = node.defensive || (king.valid() && std::abs(square.file - king.file) <= 1 &&
                                            std::abs(square.rank - king.rank) <= 1);
        if (piece.empty() || piece.color != them) {
            continue;
        }
        const bool rook = piece.type == PieceType::Rook || piece.type == PieceType::Dragon;
        node.attacks_rook = node.attacks_rook || rook;
        if (rook || piece.type == PieceType::King || piece.type == PieceType::Gold ||
            piece.type == PieceType::Silver) {
            ++targets;
        }
    }
    node.fork = targets >= 2;
    const Square seen = mirror_square(me, move.to);
    node.makes_horse = node.makes_horse || seen.rank <= 3;
    node.long_diagonal = std::abs(seen.file - 5) == std::abs(seen.rank - 5);
    node.denies_drop = position.hand_count(them, PieceType::Bishop) > 0;
    node.safe = !is_square_attacked(after, move.to, them);
    node.value = bishop_drop_score(position, move, me) + (node.attacks_rook ? kDropRookValue : 0.0) +
                 (node.fork ? kDropForkValue : 0.0) + (node.makes_horse ? kDropHorseValue : 0.0) +
                 (node.defensive ? kDropDefenseValue : 0.0) + (node.denies_drop ? kDropDenialValue : 0.0) -
                 (node.safe ? 0.0 : kDropUnsafePenalty);
    return node;
}

/* {"責務": {"bishop_drop_graph": "両者の角打ちの節点を作る"}, "引数": {"position": "局面", "me": "自分"}, "戻り値": "グラフ"} */
BishopDropGraph bishop_drop_graph(const Position& position, Color me) {
    BishopDropGraph graph;
    for (const Color side : {me, opposite(me)}) {
        const std::optional<Position> turn = with_side(position, side);
        if (!turn) {
            continue;
        }
        for (const Move& move : generate_legal_moves(*turn)) {
            if (!is_bishop_drop(move)) {
                continue;
            }
            const BishopDropNode node = bishop_drop_node(*turn, move, side);
            if (side == me) {
                graph.own.push_back(node);
            } else if (node.gives_check || node.fork || node.attacks_rook) {
                graph.opponent_threats.push_back(node);
            }
        }
    }
    return graph;
}

/* {"責務": {"classify_garden_state": "局面の段階を判定する"}, "引数": {"position": "局面", "history": "履歴", "book": "定跡", "threshold": "閾値"}, "戻り値": "段階"} */
GardenState classify_garden_state(const Position& position, std::span<const Position> history, const TheoryBook* book,
                                  double threshold) {
    const Color me = position.side_to_move();
    const TerritoryFeatures mine = territory_features(position, me);
    if (territory_confidence(mine) < threshold) {
        return GardenState::Outside;
    }
    bool was_book = false;
    bool was_complete = false;
    for (const Position& past : history) {
        if (detail::same_position(past, position)) {
            continue;
        }
        was_book = was_book || (book != nullptr && book->find(past.to_sfen()) != nullptr);
        was_complete = was_complete || formation_complete(past, me);
    }
    if (was_book && book->find(position.to_sfen()) == nullptr) {
        return GardenState::DeepGarden;
    }
    if (is_in_check(position, me)) {
        return GardenState::CollapseLine;
    }
    bool horse = false;
    bool bloom = false;
    bool bishop_on_board = false;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            horse = horse || piece.type == PieceType::Horse;
            bishop_on_board = bishop_on_board || piece.type == PieceType::Bishop;
            if (piece.type == PieceType::Knight) {
                const Square seen = mirror_square(piece.color, Square{file, rank});
                bloom = bloom || (seen.rank == 5 && (seen.file == 4 || seen.file == 6));
            }
        }
    }
    const bool one_bishop_dropped = bishop_on_board && (position.hand_count(Color::Black, PieceType::Bishop) +
                                                        position.hand_count(Color::White, PieceType::Bishop)) == 1;
    if (horse || one_bishop_dropped) {
        return GardenState::AirBattle;
    }
    if (bloom) {
        return GardenState::Bloom;
    }
    const bool complete = formation_complete(position, me);
    if (was_complete && !complete) {
        return GardenState::Replant;
    }
    if (complete) {
        if (!formation_complete(position, opposite(me))) {
            return GardenState::FloatingGarden;
        }
        return garden_territory(position, me).launch_ready ? GardenState::GateSelection : GardenState::TempoDance;
    }
    if (mine.formation_silvers > 0) {
        return GardenState::Terrace;
    }
    return mine.angle_exchanged ? GardenState::Foundation : GardenState::Descendant;
}

/* {"責務": {"branch_stats": "定跡にある子を数える"}, "引数": {"position": "局面", "book": "定跡"}, "戻り値": "集計"} */
BranchStats branch_stats(const Position& position, const TheoryBook& book) {
    std::set<std::string> known;
    for (const auto& [sfen, entry] : book.entries()) {
        known.insert(sfen.substr(0, sfen.rfind(' ')));
    }
    BranchStats stats;
    for (const Move& move : generate_legal_moves(position)) {
        ++stats.legal;
        if (known.count(position_key(position.after_move(move))) != 0) {
            ++stats.explored;
        } else {
            stats.unresolved.push_back(move_to_usi(move));
        }
    }
    std::sort(stats.unresolved.begin(), stats.unresolved.end());
    stats.saturation = branch_saturation_ratio(stats.explored, stats.legal);
    return stats;
}

/* {"責務": {"estimate_opponent_depth": "相手の研究の深さを推定する"}, "引数": {"observation": "観測値"}, "戻り値": "深さ"} */
std::uint32_t estimate_opponent_depth(const PreparationObservation& observation) {
    /* 上乗せの手数（#349 の既定値） */
    const double extra = 8.0 * std::clamp(observation.fast_reply_ratio, 0.0, 1.0) +
                         std::min<std::uint32_t>(observation.branch_usage, 10) +
                         (observation.koshikakegin_specialist ? 10.0 : 0.0) +
                         8.0 * std::clamp(observation.cached_probability, 0.0, 1.0);
    return observation.familiar_plies + static_cast<std::uint32_t>(std::lround(extra));
}

/* {"責務": {"deposit": "時間を積む"}, "引数": {"milliseconds": "時間"}} */
void FrontierComputeBank::deposit(std::uint64_t milliseconds) noexcept {
    balance_ += milliseconds;
}

/* {"責務": {"withdraw": "残高を引き出す"}, "引数": {"fraction": "割合"}, "戻り値": "時間"} */
std::uint64_t FrontierComputeBank::withdraw(double fraction) noexcept {
    const auto amount = static_cast<std::uint64_t>(static_cast<double>(balance_) * std::clamp(fraction, 0.0, 1.0));
    balance_ -= amount;
    return amount;
}

/* {"責務": {"balance": "残高を返す"}, "戻り値": "ミリ秒"} */
std::uint64_t FrontierComputeBank::balance() const noexcept {
    return balance_;
}

/* {"責務": {"ingest": "手順 1 本を集計する"}, "引数": {"record": "手順", "threshold": "閾値"}, "戻り値": "局面の数"} */
std::size_t TheoryCorpus::ingest(const TheoryRecord& record, double threshold) {
    const Provenance& source = record.source;
    if (source.source_game.empty() || source.player.empty() || source.date_event.empty() ||
        source.source_kind.empty()) {
        throw std::invalid_argument("theory record needs complete provenance");
    }
    std::vector<Position> positions{Position::from_sfen(record.start_sfen)};
    for (const std::string& usi : record.moves) {
        const std::optional<Move> move = move_from_usi(positions.back(), usi);
        if (!move) {
            throw std::invalid_argument("theory record has an illegal move: " + usi);
        }
        positions.push_back(positions.back().after_move(*move));
    }
    if (games_.count(source.source_game) != 0) {
        return 0;
    }
    games_[source.source_game] = true;
    std::size_t added = 0;
    std::string line;
    for (std::size_t i = 0; i < record.moves.size(); ++i) {
        const Position& position = positions[i];
        line += (i == 0 ? "" : " ") + record.moves[i];
        if (territory_confidence(territory_features(position, position.side_to_move())) < threshold) {
            continue;
        }
        ++added;
        Node& node = nodes_[position_key(position)];
        if (node.sfen.empty()) {
            node.sfen = position.to_sfen();
            node.source = source;
            node.source.exact_line = line;
        }
        if (source.source_kind == "engine") {
            ++node.density.engine;
        } else if (source.source_kind == "self_play") {
            ++node.density.self_play;
        } else {
            ++node.density.professional;
        }
        node.density.depth =
            std::max(node.density.depth, static_cast<std::uint32_t>(record.moves.size() - i));
        MoveStats& stats = node.moves[record.moves[i]];
        ++stats.count;
        if (std::count(record.engine_agrees.begin(), record.engine_agrees.end(), i) != 0) {
            ++stats.agreed;
        }
    }
    return added;
}

/* {"責務": {"density": "研究密度を返す"}, "引数": {"position": "局面"}, "戻り値": "密度"} */
TheoryDensity TheoryCorpus::density(const Position& position) const {
    const auto found = nodes_.find(position_key(position));
    if (found == nodes_.end()) {
        return {};
    }
    TheoryDensity density = found->second.density;
    std::uint32_t total = 0;
    std::uint32_t top = 0;
    for (const auto& [usi, stats] : found->second.moves) {
        total += stats.count;
        top = std::max(top, stats.count);
    }
    density.agreement = static_cast<double>(top) / total;
    density.alternatives = static_cast<std::uint32_t>(found->second.moves.size() - 1);
    density.novelty_frontier = total == 1;
    return density;
}

/* {"責務": {"build_book": "集計から定跡を作る"}, "戻り値": "定跡"} */
TheoryBook TheoryCorpus::build_book() const {
    TheoryBook book;
    for (const auto& [key, node] : nodes_) {
        const auto best = std::max_element(node.moves.begin(), node.moves.end(), [](const auto& a, const auto& b) {
            return a.second.count != b.second.count ? a.second.count < b.second.count : a.first > b.first;
        });
        BookEntry entry;
        entry.sfen = node.sfen;
        entry.best_usi = best->first;
        entry.branch_confidence = static_cast<double>(best->second.agreed) / best->second.count;
        entry.theory_depth = node.density.depth;
        entry.engine_agreement = entry.branch_confidence;
        entry.branch_saturation =
            branch_saturation_ratio(node.moves.size(), generate_legal_moves(Position::from_sfen(node.sfen)).size());
        entry.provenance = node.source;
        entry.provenance.theory_depth = entry.theory_depth;
        entry.provenance.branch_confidence = entry.branch_confidence;
        book.add(std::move(entry));
    }
    return book;
}

} /* namespace kadoka::shogi::garden */
