#include "kadoka/inaniwa/inaniwa_core.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::inaniwa {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 正規化の飽和値（#347 の初期値。実測の後に見直す）
constexpr double kWaitingSaturation = 4.0; // #347
constexpr double kBreakSaturation = 8.0;   // #347

/*
{
  "責務": { "relative_rank": "指定側の敵陣を1段目とした段を返す" },
  "引数": { "square": "升", "side": "指定側" },
  "戻り値": "1〜9"
}
*/
int relative_rank(Square square, Color side) {
    return side == Color::Black ? square.rank : 10 - square.rank;
}

/*
{ "責務": { "all_squares": "盤の81升を返す" }, "戻り値": "升の一覧" }
*/
std::vector<Square> all_squares() {
    std::vector<Square> squares;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            squares.push_back(Square{file, rank});
        }
    }
    return squares;
}

/*
{
  "責務": { "with_side": "手番だけを指定側にした局面を返す" },
  "引数": { "position": "局面", "side": "手番" },
  "戻り値": "局面"
}
*/
Position with_side(const Position& position, Color side) {
    std::string sfen = position.to_sfen();
    sfen[sfen.find(' ') + 1] = side == Color::Black ? 'b' : 'w';
    return Position::from_sfen(sfen);
}

/*
{
  "責務": { "is_capture": "着手が駒取りかを返す" },
  "引数": { "position": "着手前の局面", "move": "着手" },
  "戻り値": "駒取りなら true"
}
*/
bool is_capture(const Position& position, const Move& move) {
    return !position.at(move.to).empty();
}

/*
{
  "責務": { "is_irreversible": "打開を進める不可逆な手（駒取り・成り・歩香桂の移動・打ち）かを返す" },
  "引数": { "position": "着手前の局面", "move": "着手" },
  "戻り値": "不可逆なら true"
}
*/
bool is_irreversible(const Position& position, const Move& move) {
    if (move.is_drop() || move.promote || is_capture(position, move)) {
        return true;
    }
    const PieceType type = position.at(*move.from).type;
    return type == PieceType::Pawn || type == PieceType::Lance || type == PieceType::Knight;
}

/*
{
  "責務": { "is_reversible": "次の自分の手番で元の升へ戻れる手かを返す" },
  "引数": { "position": "着手前の局面", "move": "着手", "side": "指定側" },
  "戻り値": "戻れれば true"
}
*/
bool is_reversible(const Position& position, const Move& move, Color side) {
    if (is_irreversible(position, move)) {
        return false;
    }
    const Position back = with_side(position.after_move(move), side);
    const auto moves = shogi::generate_pseudo_legal_moves(back);
    return std::any_of(moves.begin(), moves.end(), [&](const Move& next) {
        return next.from && *next.from == move.to && next.to == *move.from && !next.promote;
    });
}

/*
{
  "責務": { "unit_scarcity": "数の少なさを 0〜1 にする" },
  "引数": { "count": "数" },
  "戻り値": "1 - min(1, count / 飽和値)"
}
*/
double unit_scarcity(int count) {
    return 1.0 - std::min(1.0, count / kBreakSaturation);
}

/*
{
  "責務": { "require_score": "評価関数の値が 0〜1 かを確認する" },
  "引数": { "value": "値" },
  "戻り値": "同じ値",
  "エラー": "範囲外は invalid_argument"
}
*/
double require_score(double value) {
    if (!(value >= 0.0 && value <= 1.0)) {
        throw std::invalid_argument("evaluator must return a value within 0..1");
    }
    return value;
}

/*
{
  "責務": { "occurrences": "反復の同一局面の出現数を返す" },
  "引数": { "history": "過去の局面", "next": "調べる局面" },
  "戻り値": "next を含む出現数"
}
*/
int occurrences(std::span<const Position> history, const Position& next) {
    const auto key = [](const Position& p) {
        const std::string sfen = p.to_sfen();
        return sfen.substr(0, sfen.rfind(' '));
    };
    const std::string target = key(next);
    return 1 + static_cast<int>(
                   std::count_if(history.begin(), history.end(), [&](const Position& p) { return key(p) == target; }));
}

/*
{ "責務": { "mix": "seed と添字から評価順の値を作る" }, "引数": { "x": "入力" }, "戻り値": "混合値" }
*/
std::uint64_t mix(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

} // namespace

PositionAnalysis analyze_position(const Position& position, Color side) {
    PositionAnalysis result;
    const Color enemy = shogi::opposite(side);
    result.in_check = shogi::is_in_check(position, side);
    int own_pawns = 0, home_pawns = 0, pieces = 0, low_pieces = 0, holes = 0, king_attacked = 0, king_area = 0;
    int advanced_pawns = 0, advanced = 0, enemy_pieces = 0;
    std::optional<Square> king, enemy_king;
    const auto squares = all_squares();
    for (const Square square : squares) {
        const auto& piece = position.at(square);
        const int rank = relative_rank(square, side);
        if (piece.empty()) {
            // 自陣側の6〜8段目で、味方の利きが無い空き升を穴とする
            if (rank >= 6 && rank <= 8 && !shogi::is_square_attacked(position, square, side)) {
                ++holes;
            }
            continue;
        }
        if (piece.color == side) {
            if (piece.type == PieceType::King) {
                king = square;
            }
            if (piece.type == PieceType::Pawn) {
                ++own_pawns;
                home_pawns += rank == 7 ? 1 : 0;
            } else {
                ++pieces;
                low_pieces += rank >= 8 ? 1 : 0;
            }
        } else {
            if (piece.type == PieceType::King) {
                enemy_king = square;
                continue;
            }
            const int theirs = relative_rank(square, enemy);
            ++enemy_pieces;
            advanced += theirs <= 5 ? 1 : 0;
            // 相手の歩が初期の段（相手から見て7段目）より進んだ数
            advanced_pawns += piece.type == PieceType::Pawn && theirs < 7 ? 1 : 0;
            result.breach = result.breach || rank >= 7;
        }
    }
    const auto near = [](Square a, Square b) {
        return std::abs(a.file - b.file) <= 1 && std::abs(a.rank - b.rank) <= 1;
    };
    int enemy_exposure = 0;
    for (const Square square : squares) {
        if (king && near(*king, square)) {
            ++king_area;
            king_attacked += shogi::is_square_attacked(position, square, enemy) ? 1 : 0;
        }
        if (enemy_king && near(*enemy_king, square) && shogi::is_square_attacked(position, square, side)) {
            ++enemy_exposure;
        }
    }

    const Position own_turn = with_side(position, side);
    int legal = 0, reversible = 0;
    // 相手が王手を受けている局面では、手番を入れ替えると玉が取れるため自分の手を数えない
    if (!shogi::is_in_check(position, enemy)) {
        for (const Move& move : shogi::generate_legal_moves(own_turn)) {
            ++legal;
            const bool safe = !shogi::is_square_attacked(own_turn.after_move(move), move.to, enemy);
            if (is_reversible(own_turn, move, side)) {
                ++reversible;
                if (safe) {
                    const PieceType type = own_turn.at(*move.from).type;
                    const bool shuffle = type == PieceType::King || type == PieceType::Rook || type == PieceType::Gold;
                    ++(shuffle ? result.waiting.safe_shuffles : result.waiting.safe_reversible);
                }
            } else if (safe && !is_irreversible(own_turn, move) && relative_rank(move.to, side) >= 8) {
                ++result.waiting.tempo_neutral;
            }
        }
    }
    int forcing = static_cast<int>(kBreakSaturation), breaks = static_cast<int>(kBreakSaturation);
    int enemy_safe = 0, enemy_waiting = 0;
    if (!result.in_check) {
        forcing = 0;
        breaks = 0;
        const Position enemy_turn = with_side(position, enemy);
        for (const Move& move : shogi::generate_legal_moves(enemy_turn)) {
            const Position next = enemy_turn.after_move(move);
            const bool forces = is_capture(enemy_turn, move) || shogi::is_in_check(next, side);
            forcing += forces ? 1 : 0;
            breaks += forces || move.promote || (move.is_drop() && relative_rank(move.to, side) >= 6) ? 1 : 0;
            if (!shogi::is_square_attacked(next, move.to, side)) {
                ++(is_irreversible(enemy_turn, move) ? enemy_safe : enemy_waiting);
            }
        }
    }

    const int reserve = waiting_reserve(result.waiting);
    auto& f = result.features;
    f.pawn_line_preservation = own_pawns == 0 ? 0.0 : home_pawns / 9.0;
    f.low_rank_compactness = pieces == 0 ? 0.0 : static_cast<double>(low_pieces) / pieces;
    f.own_camp_hole_freedom = 1.0 - holes / 27.0;
    f.waiting_availability = std::min(1.0, reserve / kWaitingSaturation);
    f.reversibility = legal == 0 ? 0.0 : static_cast<double>(reversible) / legal;
    f.opponent_break_scarcity = unit_scarcity(breaks);
    f.opponent_forcing_scarcity = unit_scarcity(forcing);
    f.king_safety = king_area == 0 ? 0.0 : 1.0 - static_cast<double>(king_attacked) / king_area;

    result.break_inputs.self_useful_waiting = reserve;
    result.break_inputs.self_structure_decay = 9 - std::min(9, home_pawns);
    result.break_inputs.opponent_useful_waiting = enemy_waiting;
    result.break_inputs.opponent_safe_improvements = enemy_safe;
    result.break_inputs.opponent_attack_preparation = advanced;

    result.commitment.irreversible_pawn_pushes = advanced_pawns;
    // 盤と持駒の差し引きで相手が減らした駒を犠牲の近似とする（初期の玉以外は19枚）
    int enemy_hand = 0;
    for (const auto count : enemy == Color::Black ? position.hands().black : position.hands().white) {
        enemy_hand += count;
    }
    result.commitment.sacrifices = std::max(0, 19 - enemy_pieces - enemy_hand);
    result.commitment.structure_weakening = advanced;
    result.commitment.king_exposure = enemy_exposure;
    result.commitment.overextension = std::max(0, advanced - 3); // #347 初期値: 3枚までは過伸びとしない
    return result;
}

Decision decide_fixed(std::span<const Position> history, const DecisionRequest& request) {
    if (history.empty() || !request.win_value || !request.tactical_safety || request.budget == 0) {
        throw std::invalid_argument("history, win_value, tactical_safety and budget are required");
    }
    const Genome& genome = request.genome;
    validate_preference(genome.preference);
    const Position& position = history.back();
    const Color side = position.side_to_move();
    Decision decision;
    decision.version = request.version;
    if (shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing ||
        shogi::adjudicate_repetition(history).status != shogi::RepetitionStatus::None) {
        decision.stop_reason = StopReason::Terminal;
        return decision;
    }
    std::vector<Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        decision.stop_reason = StopReason::NoCandidates;
        return decision;
    }
    std::vector<std::size_t> order(legal.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = index;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return mix(request.seed ^ mix(a)) < mix(request.seed ^ mix(b));
    });

    const PositionAnalysis current = analyze_position(position, side);
    const double affinity_now = inaniwa_affinity(current.features, genome.preference);
    const auto& commit = current.commitment;
    // 反撃の入力は 0〜1 に正規化する（飽和値は #347 の初期値）
    CounterattackFeatures counter;
    counter.opponent_overextension = std::min(1.0, commit.overextension / 3.0);
    counter.exposed_king = std::min(1.0, commit.king_exposure / 4.0);
    counter.exhausted_attackers = std::min(1.0, commit.sacrifices / 3.0);
    counter.identity_exit_cost = affinity_now;
    decision.counterattack = counterattack_trigger(counter, genome.counterattack).trigger;

    /*
    {
      "責務": { "Candidate": "評価中の候補手を表す" },
      "フィールド": { "move": "着手", "entry": "trace", "affinity_value": "稲庭の項の値", "reference_value": "参照の1項の値" }
    }
    */
    struct Candidate {
        Move move{};
        TraceEntry entry{};
        double affinity_value = 0.0;
        double reference_value = 0.0;
    };
    std::vector<Candidate> candidates;
    for (const std::size_t index : order) {
        if (request.is_cancelled && request.is_cancelled()) {
            decision.stop_reason = StopReason::Cancelled;
            break;
        }
        if (candidates.size() >= request.budget) {
            decision.stop_reason = StopReason::BudgetExhausted;
            break;
        }
        const Move& move = legal[index];
        const Position next = position.after_move(move);
        std::vector<Position> extended(history.begin(), history.end());
        extended.push_back(next);
        const auto repetition = shogi::adjudicate_repetition(extended);
        const PositionAnalysis after = analyze_position(next, side);

        Candidate c;
        c.move = move;
        c.entry.move = shogi::move_to_usi(move);
        c.entry.pwin = require_score(request.win_value(next, side));
        c.entry.safety = require_score(request.tactical_safety(next, side));
        if (repetition.status == shogi::RepetitionStatus::Draw) {
            c.entry.pwin = outcome_score(GameOutcome::Draw, request.repetition);
        } else if (repetition.status != shogi::RepetitionStatus::None) {
            const bool black_loses = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
            c.entry.pwin = black_loses == (side == Color::Black) ? 0.0 : 1.0;
        }
        c.entry.affinity = inaniwa_affinity(after.features, genome.preference);
        c.entry.break_responsibility = break_responsibility(after.break_inputs);
        c.entry.cycle =
            classify_waiting_cycle({occurrences(history, next), is_irreversible(position, move)}, request.repetition);
        c.affinity_value =
            genome.structure_weight * c.entry.affinity - genome.break_weight * c.entry.break_responsibility;
        if (request.reference) {
            const PureReferenceInputs inputs{after.features, genome.preference, after.waiting, after.break_inputs,
                                             after.commitment};
            c.reference_value = pure_reference_value(*request.reference, inputs, {});
            // 打開責任は小さいほど稲庭側に有利なので符号を反転する
            if (*request.reference == PureReference::BreakResponsibilityV1) {
                c.reference_value = -c.reference_value;
            }
        }
        candidates.push_back(std::move(c));
    }
    decision.crop = classify_crop_state({affinity_now, position.ply() <= 24, current.breach, current.in_check, false,
                                         decision.counterattack, false, false, current.features.opponent_break_scarcity,
                                         waiting_reserve(current.waiting)},
                                        genome.preference);
    if (candidates.empty()) {
        return decision;
    }

    // 他に候補がある場合に限り、反復稼ぎと安全床未満の手を除く
    const auto allowed = [&](const Candidate& c) {
        return c.entry.cycle != CycleVerdict::Forbidden && c.entry.safety >= genome.exit.tactical_safety_floor;
    };
    const bool filtered = std::any_of(candidates.begin(), candidates.end(), allowed);
    ExitValues values;
    bool has_territory = false;
    for (const Candidate& c : candidates) {
        if (filtered && !allowed(c)) {
            continue;
        }
        values.exit_value = std::max(values.exit_value, c.entry.pwin);
        if (in_inaniwa_territory(c.entry.affinity, genome.preference) && c.entry.pwin >= values.stay_value) {
            has_territory = true;
            values.stay_value = c.entry.pwin;
            values.tactical_safety = std::max(values.tactical_safety, c.entry.safety);
            values.identity_score = std::max(values.identity_score, c.entry.affinity);
        }
    }
    values.pwin = values.stay_value;
    // 領域内に残る候補が無ければ、床の判定ではなく価値による離脱とする
    decision.exit = has_territory ? decide_exit(values, genome.exit).decision : ExitDecision::ExitForValue;

    const bool by_win = decision.exit != ExitDecision::Stay || decision.counterattack;
    std::optional<double> best;
    for (Candidate& c : candidates) {
        // 勝率を主とし、稲庭の項は 0.1 倍で加える（#347 初期値）
        c.entry.value = request.reference ? c.reference_value
                        : by_win          ? c.entry.pwin
                                          : c.entry.pwin + 0.1 * c.affinity_value;
        decision.trace.push_back(c.entry);
        if (!request.reference && filtered && !allowed(c)) {
            continue;
        }
        // 同点は先に評価した手を残す
        if (!best || c.entry.value > *best) {
            best = c.entry.value;
            decision.move = c.move;
        }
    }
    return decision;
}

MatchRecord play_match(const Position& start, const DecisionRequest& request, std::string_view opponent_name,
                       bool inaniwa_is_black,
                       const std::function<std::optional<Move>(std::span<const Position>)>& opponent, int max_plies) {
    if (!opponent || max_plies < 0) {
        throw std::invalid_argument("opponent and max_plies >= 0 are required");
    }
    const Color side = inaniwa_is_black ? Color::Black : Color::White;
    MatchRecord record;
    record.opponent = opponent_name;
    record.inaniwa_is_black = inaniwa_is_black;
    record.seed = request.seed;
    std::vector<Position> history{start};
    const auto finish = [&](Color winner) { record.outcome = winner == side ? GameOutcome::Win : GameOutcome::Loss; };
    for (int ply = 1; ply <= max_plies; ++ply) {
        const Position position = history.back();
        const Color mover = position.side_to_move();
        const auto terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.winner) {
            finish(*terminal.winner);
            return record;
        }
        const auto repetition = shogi::adjudicate_repetition(history);
        if (repetition.status == shogi::RepetitionStatus::Draw) {
            return record;
        }
        if (repetition.status != shogi::RepetitionStatus::None) {
            finish(repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? Color::White
                                                                                          : Color::Black);
            return record;
        }
        PlyRecord observed;
        observed.ply = ply;
        observed.by_inaniwa = mover == side;
        std::optional<Move> move;
        if (mover == side) {
            const Decision decision = decide_fixed(history, request);
            move = decision.move;
            observed.counterattack = decision.counterattack;
            observed.exited = decision.exit != ExitDecision::Stay;
        } else {
            move = opponent(history);
        }
        if (!move) {
            // 取消で手が無い場合は勝敗を付けずに終える
            if (!(mover == side && request.is_cancelled && request.is_cancelled())) {
                finish(shogi::opposite(mover));
            }
            return record;
        }
        const auto legal = shogi::generate_legal_moves(position);
        const std::string usi = shogi::move_to_usi(*move);
        if (std::none_of(legal.begin(), legal.end(), [&](const Move& m) { return shogi::move_to_usi(m) == usi; })) {
            throw std::invalid_argument("illegal move in match");
        }
        const Position next = position.after_move(*move);
        const PositionAnalysis after = analyze_position(next, side);
        observed.affinity = inaniwa_affinity(after.features, request.genome.preference);
        observed.pawn_line_preservation = after.features.pawn_line_preservation;
        observed.waiting_reserve = waiting_reserve(after.waiting);
        observed.break_responsibility = break_responsibility(after.break_inputs);
        observed.forced_commitment = forced_commitment(after.commitment);
        observed.opponent_overextension = after.commitment.overextension;
        observed.irreversible = is_irreversible(position, *move);
        observed.repeated = occurrences(history, next) > 1;
        record.plies.push_back(observed);
        history.push_back(next);
    }
    const auto terminal = shogi::adjudicate_terminal_position(history.back());
    if (terminal.winner) {
        finish(*terminal.winner);
    }
    return record;
}

void register_inaniwa_presets(kadoka::best::ParticipantRegistry& registry, std::string_view model_version) {
    const Genome genome;
    std::ostringstream config;
    config.precision(17);
    for (const double weight : genome.preference.feature_weights) {
        config << weight << ';';
    }
    config << genome.preference.territory_threshold << ';' << genome.structure_weight << ';' << genome.break_weight
           << ';' << genome.counterattack.trigger_threshold << ';' << genome.exit.pwin_floor << ';'
           << genome.exit.tactical_safety_floor << ';' << genome.exit.exit_margin;
    const auto hash = [](const std::string& text) { return "sha256:" + kadoka::dataset::sha256_hex(text); };
    const auto add = [&](std::string model_id, const std::string& orchestrator) {
        kadoka::best::Participant participant;
        participant.kind = kadoka::best::ParticipantKind::classical;
        participant.family = "inaniwa";
        participant.layer = kadoka::best::LayerType::raw;
        participant.model_id = std::move(model_id);
        participant.model_version = std::string(model_version);
        participant.search_config_hash = hash(config.str());
        participant.orchestrator_config_hash = hash(orchestrator);
        participant.time_control_config_hash = hash("inaniwa:candidate_budget_per_decision");
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    };
    add("inaniwa", "inaniwa:decide_fixed:v1");
    for (const PureReference reference :
         {PureReference::InaniwaHistoricalV1, PureReference::WaitingMoveEconomyV1, PureReference::BreakResponsibilityV1,
          PureReference::LowStructureDefenseV1, PureReference::ForcedCommitmentV1}) {
        const std::string name(pure_reference_name(reference));
        add(name, "inaniwa:" + name);
    }
}

} // namespace kadoka::inaniwa
