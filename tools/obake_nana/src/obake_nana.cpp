#include "kadoka/obake_nana/obake_nana.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_nana {

namespace {

// 住処の目標が無いときの距離。比較で必ず負けるように大きな値を使う
constexpr int kNoTargetDistance = 99;

/*
{
  "責務": { "CandidateScore": "合法手 1 つの昼夜の点数と、駒 ID・戻れない駒の情報を保持する" },
  "フィールド": {
    "move": "評価した合法手",
    "score": "点数。夜は前進と離脱の和（0〜2）、昼は住処への縮小 2、同距離 1、それ以外 0",
    "piece_id": "動かす追跡駒の ID。打ちと追跡外の駒は 0",
    "cannot_return": "戻れない駒が住処から離れている場合 true（昼の理由の判定に使う）"
  }
}
*/
struct CandidateScore {
    Move move{};
    int score{0};
    std::uint32_t piece_id{0};
    bool cannot_return{false};
};

/*
{
  "責務": { "find_transition_move": "連続する 2 局面を結ぶ合法手を、合法手の列挙から 1 つ探す" },
  "処理": [
    "prev の合法手を列挙順に試す",
    "after_move の結果が next と盤面・持ち駒・手番で一致する手を返す"
  ],
  "引数": {
    "prev": "着手前の局面",
    "next": "着手後の局面"
  },
  "戻り値": { "move": "一致する合法手。無ければ空" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::optional<Move> find_transition_move(const Position& prev, const Position& next) {
    for (const Move& move : generate_legal_moves(prev)) {
        if (detail::same_position(prev.after_move(move), next)) {
            return move;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "is_tracked_type": "追跡対象の駒種か（玉と空升は追跡しない）を判定する" },
  "引数": { "type": "判定する駒種" },
  "戻り値": { "tracked": "玉以外の駒種なら true" }
}
*/
bool is_tracked_type(PieceType type) {
    return type != PieceType::None && type != PieceType::King;
}

/*
{
  "責務": { "is_forward_only": "後退できない駒種（歩・香・桂）かを判定する。成った駒は金と同じ能力として扱う" },
  "引数": { "type": "判定する現在の駒種" },
  "戻り値": { "forward_only": "歩・香・桂の未成りなら true" }
}
*/
bool is_forward_only(PieceType type) {
    return type == PieceType::Pawn || type == PieceType::Lance || type == PieceType::Knight;
}

/*
{
  "責務": { "chebyshev": "2 升の間の盤上の距離（王の 1 手分の距離）を返す" },
  "引数": {
    "lhs": "一方の升",
    "rhs": "もう一方の升"
  },
  "戻り値": { "distance": "筋と段の差の大きい方" }
}
*/
int chebyshev(Square lhs, Square rhs) {
    const int file_gap = std::abs(static_cast<int>(lhs.file) - static_cast<int>(rhs.file));
    const int rank_gap = std::abs(static_cast<int>(lhs.rank) - static_cast<int>(rhs.rank));
    return file_gap > rank_gap ? file_gap : rank_gap;
}

/*
{
  "責務": { "advances": "移動が自分の前進方向か（先手は段が減る方向、後手は段が増える方向）を判定する" },
  "引数": {
    "own": "自分の手番",
    "from": "移動元",
    "to": "移動先"
  },
  "戻り値": { "forward": "前進なら true" }
}
*/
bool advances(Color own, Square from, Square to) {
    return own == Color::Black ? to.rank < from.rank : to.rank > from.rank;
}

/*
{
  "責務": { "home_is_behind": "駒の住処が、現在の升より後方にあるかを判定する" },
  "引数": {
    "own": "自分の手番",
    "current": "駒の現在升",
    "home": "駒の住処"
  },
  "戻り値": { "behind": "住処が後方なら true" }
}
*/
bool home_is_behind(Color own, Square current, Square home) {
    return own == Color::Black ? home.rank > current.rank : home.rank < current.rank;
}

/*
{
  "責務": { "can_return": "駒が住処へ戻れる可能性があるかを判定する。後退できない駒は住処が後方にあると戻れない" },
  "処理": [
    "玉以外で後退できる駒（金・銀・角・飛と成駒）は戻れるとみなす",
    "歩・香・桂は住処が後方にあれば戻れないとみなす"
  ],
  "引数": {
    "own": "自分の手番",
    "piece": "判定する追跡駒"
  },
  "戻り値": { "returnable": "戻れる可能性があれば true" },
  "補足": ["横方向の到達性は判定しない簡易規則（#467）"]
}
*/
bool can_return(Color own, const TrackedPiece& piece) {
    if (!is_forward_only(piece.type)) {
        return true;
    }
    return !home_is_behind(own, piece.current, piece.home);
}

/*
{
  "責務": { "home_targets": "駒の帰宅先の升の集合を返す。住処が他の駒で塞がれていれば近傍の空き升を帰宅先とする" },
  "処理": [
    "住処が空いている、または駒自身が住処にいれば、住処だけを帰宅先にする",
    "住処を他の駒が占有していれば、住処の周囲 8 升のうち空いている升を帰宅先にする"
  ],
  "引数": {
    "position": "判定に使う局面（移動前）",
    "piece": "帰宅先を求める追跡駒"
  },
  "戻り値": { "targets": "帰宅先の升の列。空なら帰宅不能" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::vector<Square> home_targets(const Position& position, const TrackedPiece& piece) {
    const Square home = piece.home;
    const bool blocked = !(home == piece.current) && !position.at(home).empty();
    std::vector<Square> targets;
    if (!blocked) {
        targets.push_back(home);
        return targets;
    }
    for (int file_step = -1; file_step <= 1; ++file_step) {
        for (int rank_step = -1; rank_step <= 1; ++rank_step) {
            if (file_step == 0 && rank_step == 0) {
                continue;
            }
            const int file = static_cast<int>(home.file) + file_step;
            const int rank = static_cast<int>(home.rank) + rank_step;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            if (position.at(square).empty()) {
                targets.push_back(square);
            }
        }
    }
    return targets;
}

/*
{
  "責務": { "target_distance": "升から帰宅先の集合までの最短距離を返す" },
  "引数": {
    "targets": "帰宅先の升の列",
    "square": "距離を測る升"
  },
  "戻り値": { "distance": "最短距離。帰宅先が無ければ kNoTargetDistance" }
}
*/
int target_distance(const std::vector<Square>& targets, Square square) {
    int best = kNoTargetDistance;
    for (const Square& target : targets) {
        best = std::min(best, chebyshev(square, target));
    }
    return best;
}

/*
{
  "責務": { "find_active_piece": "升にいる追跡中の自分の駒を探す（読み取り用）" },
  "引数": {
    "state": "対局状態",
    "square": "探す升"
  },
  "戻り値": { "piece": "見つかった駒。無ければ null" }
}
*/
const TrackedPiece* find_active_piece(const EpisodeState& state, Square square) {
    for (const TrackedPiece& piece : state.pieces) {
        if (piece.active && piece.current == square) {
            return &piece;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "find_active_piece_mut": "升にいる追跡中の自分の駒を探す（更新用）" },
  "引数": {
    "state": "更新する対局状態",
    "square": "探す升"
  },
  "戻り値": { "piece": "見つかった駒。無ければ null" }
}
*/
TrackedPiece* find_active_piece_mut(EpisodeState& state, Square square) {
    for (TrackedPiece& piece : state.pieces) {
        if (piece.active && piece.current == square) {
            return &piece;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "score_move": "合法手 1 つを、位相に応じた目的（夜は外出、昼は帰宅）で点数化する" },
  "処理": [
    "打ちと追跡外の駒は、夜は 0、昼は 1 とする",
    "夜は、前進なら 1、住処からの距離が増えるなら 1 を加えて点数にする",
    "昼は、戻れない駒の移動を 0 とし、住処への距離が縮むなら 2、同じなら 1、広がるなら 0 とする"
  ],
  "引数": {
    "position": "移動前の局面",
    "state": "対局状態",
    "move": "点数化する合法手",
    "phase": "現在の位相"
  },
  "戻り値": { "candidate": "点数と駒 ID などを含む評価結果" },
  "副作用": { "なし": "局面と状態は変更しない" }
}
*/
CandidateScore score_move(const Position& position, const EpisodeState& state, const Move& move, Phase phase) {
    CandidateScore candidate;
    candidate.move = move;
    const int neutral = phase == Phase::Night ? 0 : 1;
    if (move.is_drop()) {
        candidate.score = neutral;
        return candidate;
    }
    const TrackedPiece* piece = find_active_piece(state, *move.from);
    if (piece == nullptr) {
        candidate.score = neutral;
        return candidate;
    }
    candidate.piece_id = piece->id;
    const std::vector<Square> targets = home_targets(position, *piece);
    const int from_distance = target_distance(targets, *move.from);
    const int to_distance = target_distance(targets, move.to);
    if (phase == Phase::Night) {
        const int away = to_distance > from_distance ? 1 : 0;
        const int forward = advances(state.own, *move.from, move.to) ? 1 : 0;
        candidate.score = away + forward;
        return candidate;
    }
    if (!can_return(state.own, *piece)) {
        candidate.score = 0;
        candidate.cannot_return = from_distance > 0;
        return candidate;
    }
    if (to_distance < from_distance) {
        candidate.score = 2;
    } else if (to_distance == from_distance) {
        candidate.score = 1;
    } else {
        candidate.score = 0;
    }
    return candidate;
}

/*
{
  "責務": { "reason_line": "着手理由に対応する台詞を返す（未確定案、#467）" },
  "引数": { "reason": "着手理由" },
  "戻り値": { "line": "台詞。対応しない理由は空文字" }
}
*/
std::string reason_line(MoveReason reason) {
    switch (reason) {
    case MoveReason::Excursion:
        return "おそとにいくの";
    case MoveReason::Return:
        return "おうちにかえるの";
    case MoveReason::CannotReturn:
        return "かえれない……";
    default:
        return "";
    }
}

/*
{
  "責務": { "make_trace": "位相・理由・駒 ID・候補数を 1 行の固有 trace にまとめる" },
  "引数": {
    "state": "対局状態",
    "reason": "着手理由",
    "piece_id": "動かした追跡駒の ID",
    "candidates": "最終的に選ぶ候補の数"
  },
  "戻り値": { "trace": "key=value を ; で区切った文字列" }
}
*/
std::string make_trace(const EpisodeState& state, MoveReason reason, std::uint32_t piece_id, std::size_t candidates) {
    std::string trace = "phase=";
    trace += state.phase == Phase::Night ? "night" : "day";
    trace += ";own_turn=" + std::to_string(state.own_turn);
    trace += ";reason=";
    trace += reason_name(reason);
    trace += ";piece=" + std::to_string(piece_id);
    trace += ";pool=" + std::to_string(candidates);
    return trace;
}

/*
{
  "責務": { "initial_state": "開始局面にある指定色の駒（玉を除く）へ ID を振り、出発升を住処にした状態を作る" },
  "引数": { "first": "開始局面", "own": "追跡する色" },
  "戻り値": { "state": "0 手目の状態（位相は呼び出し側で設定する）" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
EpisodeState initial_state(const Position& first, Color own) {
    EpisodeState state;
    state.own = own;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            const Piece& piece = first.at(square);
            if (piece.color == own && is_tracked_type(piece.type)) {
                TrackedPiece tracked;
                tracked.id = state.next_id++;
                tracked.home = square;
                tracked.current = square;
                tracked.type = piece.type;
                state.pieces.push_back(tracked);
            }
        }
    }
    return state;
}

/*
{
  "責務": { "apply_transition": "合法手 1 つ分の着手を追跡状態へ反映する" },
  "処理": [
    "自分の手は既着手数を増やし、打ちは新しい ID を追加、移動は現在升と駒種を更新する",
    "相手の手で取られた自分の駒は active を false にする"
  ],
  "引数": { "state": "更新する状態", "prev": "着手前の局面", "move": "着手", "next": "着手後の局面" },
  "副作用": { "state": "駒の追跡と既着手数を更新する" }
}
*/
void apply_transition(EpisodeState& state, const Position& prev, const Move& move, const Position& next) {
    if (prev.side_to_move() == state.own) {
        ++state.own_turn;
        if (move.is_drop()) {
            TrackedPiece added;
            added.id = state.next_id++;
            added.home = move.to;
            added.current = move.to;
            added.type = next.at(move.to).type;
            state.pieces.push_back(added);
        } else if (TrackedPiece* piece = find_active_piece_mut(state, *move.from)) {
            piece->current = move.to;
            piece->type = next.at(move.to).type;
        }
        return;
    }
    const Piece& victim = prev.at(move.to);
    if (!victim.empty() && victim.color == state.own) {
        if (TrackedPiece* captured = find_active_piece_mut(state, move.to)) {
            captured->active = false;
        }
    }
}

/*
{
  "責務": { "same_move": "2 つの手が同じ着手かを判定する" },
  "引数": { "lhs": "一方の手", "rhs": "もう一方の手" },
  "戻り値": { "same": "移動元・移動先・打つ駒種・成りが一致すれば true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_winning_move": "Core の終端判定で、指した側の勝ちになる手かを判定する" },
  "引数": { "position": "着手前の局面", "move": "合法手" },
  "戻り値": { "winning": "勝ちになるなら true" }
}
*/
bool is_winning_move(const Position& position, const Move& move) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(position.after_move(move));
    return terminal.winner.has_value() && *terminal.winner == position.side_to_move();
}

/*
{
  "責務": { "Scoring": "全合法手の点数と、その最高点などの要約を保持する" },
  "フィールド": {
    "candidates": "合法手ごとの評価",
    "best": "最高点",
    "cannot_return_seen": "戻れない駒が住処を離れている候補があれば true"
  }
}
*/
struct Scoring {
    std::vector<CandidateScore> candidates;
    int best{0};
    bool cannot_return_seen{false};
};

/*
{
  "責務": { "score_all": "全合法手を現在の位相で点数化する" },
  "引数": { "position": "移動前の局面", "state": "対局状態", "legal": "合法手", "phase": "位相" },
  "戻り値": { "scoring": "候補ごとの点数と要約" },
  "副作用": { "なし": "局面と状態は変更しない" }
}
*/
Scoring score_all(const Position& position, const EpisodeState& state, const std::vector<Move>& legal, Phase phase) {
    Scoring scoring;
    scoring.candidates.reserve(legal.size());
    for (const Move& move : legal) {
        scoring.candidates.push_back(score_move(position, state, move, phase));
        scoring.best = std::max(scoring.best, scoring.candidates.back().score);
        scoring.cannot_return_seen = scoring.cannot_return_seen || scoring.candidates.back().cannot_return;
    }
    return scoring;
}

/*
{
  "責務": { "objective_possible": "位相の目的（夜は外出、昼は帰宅）を満たす合法手があるかを返す" },
  "引数": { "scoring": "候補の要約", "phase": "位相" },
  "戻り値": { "possible": "夜は最高点 1 以上、昼は 2 なら true" }
}
*/
bool objective_possible(const Scoring& scoring, Phase phase) {
    return phase == Phase::Night ? scoring.best >= 1 : scoring.best == 2;
}

/*
{
  "責務": { "fallback_reason": "目的を満たす手が無い時の理由を返す" },
  "引数": { "scoring": "候補の要約", "phase": "位相" },
  "戻り値": { "reason": "NoExcursion・CannotReturn・NoReturn のいずれか" }
}
*/
MoveReason fallback_reason(const Scoring& scoring, Phase phase) {
    if (phase == Phase::Night) {
        return MoveReason::NoExcursion;
    }
    return scoring.cannot_return_seen ? MoveReason::CannotReturn : MoveReason::NoReturn;
}

} // namespace

/*
{
  "責務": { "phase_of":"自分の既着手数から、設定された周期と初期位相で昼夜の位相を決める" },
  "処理": [
    "period が 0 なら std::invalid_argument を投げる",
    "own_turn を period で割った区間番号が偶数なら初期位相、奇数なら反対の位相を返す"
  ],
  "引数": {
    "own_turn": "自分の既着手数",
    "config": "周期と初期位相を含む設定"
  },
  "戻り値": { "phase": "その時点の位相" },
  "副作用": { "なし": "状態を変更しない" },
  "エラー": { "std::invalid_argument": "config.period が 0" }
}
*/
Phase phase_of(std::uint32_t own_turn, const ObakeNanaConfig& config) {
    if (config.period == 0) {
        throw std::invalid_argument("obake_nana period must be at least 1");
    }
    const std::uint32_t block = own_turn / config.period;
    if (block % 2 == 0) {
        return config.initial_phase;
    }
    return config.initial_phase == Phase::Night ? Phase::Day : Phase::Night;
}

/*
{
  "責務": { "reason_name": "着手理由の識別名を返す（trace とログに使う）" },
  "引数": { "reason": "着手理由" },
  "戻り値": { "name": "ASCII の識別名" }
}
*/
std::string_view reason_name(MoveReason reason) {
    switch (reason) {
    case MoveReason::Excursion:
        return "excursion";
    case MoveReason::Return:
        return "return";
    case MoveReason::CannotReturn:
        return "cannot_return";
    case MoveReason::NoExcursion:
        return "no_excursion";
    case MoveReason::NoReturn:
        return "no_return";
    case MoveReason::WinOpportunity:
        return "win_opportunity";
    case MoveReason::NoLegalMoves:
        return "no_legal_moves";
    case MoveReason::OffPurpose:
        return "off_purpose";
    }
    return "unknown";
}

/*
{
  "責務": { "build_episode_state": "履歴の着手差分から、自分の駒の ID・住処・捕獲・打ち・成りを追跡して対局状態を再構成する" },
  "処理": [
    "履歴の先頭局面にある自分の駒（玉を除く）へ ID を振り、出発升を住処にする",
    "連続する 2 局面の間で、履歴の着手を合法手の列挙から1つに決める",
    "自分の打ちは新しい ID と打った升を住処として追加する",
    "自分の駒の移動は現在升と駒種を更新し、成りも現在の駒種へ反映する",
    "相手の着手で捕獲された自分の駒は active を false にする",
    "自分の既着手数から位相を決める"
  ],
  "引数": {
    "history": "初期局面から探索対象の局面までの時系列の履歴。末尾の手番を自分とみなす",
    "config": "周期と初期位相を含む設定"
  },
  "戻り値": { "state": "再構成した対局状態" },
  "副作用": { "なし": "履歴は変更しない" },
  "エラー": {
    "std::invalid_argument": "履歴が空、または連続する 2 局面の間に合法手で結ばれる着手が無い"
  },
  "補足": ["履歴の先頭が途中局面の場合、その局面の駒は住処の起点として扱う（#467）"]
}
*/
EpisodeState build_episode_state(std::span<const Position> history, const ObakeNanaConfig& config) {
    if (history.empty()) {
        throw std::invalid_argument("obake_nana history must not be empty");
    }
    EpisodeState state = initial_state(history.front(), history.back().side_to_move());
    for (std::size_t index = 0; index + 1 < history.size(); ++index) {
        const Position& prev = history[index];
        const Position& next = history[index + 1];
        const std::optional<Move> move = find_transition_move(prev, next);
        if (!move.has_value()) {
            throw std::invalid_argument("obake_nana history transition must be a legal move");
        }
        apply_transition(state, prev, *move, next);
    }
    state.phase = phase_of(state.own_turn, config);
    return state;
}

/*
{
  "責務": { "choose_move": "対局状態と局面から、昼夜の目的に合う合法手を1つ選ぶ" },
  "処理": [
    "Core の generate_legal_moves の合法手だけを候補にする",
    "勝利機会優先が有効なら、Core の終端判定で自分の勝ちになる手を先に選ぶ",
    "夜は前進と住処からの離脱を、昼は住処への距離の縮小を点数化する",
    "戻れない駒（歩・香・桂で住処が後方のもの）は昼の帰宅候補から外す",
    "住処が他の自駒で占有されていれば、その近傍の空き升を帰宅先とみなす",
    "最高点の候補が目的を満たさなければ、合法手全体から fallback して理由を記録する",
    "同点の候補は seed と局面の手数から決まる乱数で選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面。手番が自分の手番",
    "state": "build_episode_state が作った対局状態。state.own は position の手番と一致すること",
    "config": "seed・勝利機会優先の設定"
  },
  "戻り値": { "decision": "選んだ手・理由・行動ログ・trace" },
  "副作用": { "なし": "局面と状態は変更しない" },
  "エラー": { "std::invalid_argument": "state.own と position の手番が一致しない" },
  "補足": ["千日手・王手回避は Core の合法手列挙に含まれるため、候補から外さない"]
}
*/
ObakeNanaDecision choose_move(const Position& position, const EpisodeState& state, const ObakeNanaConfig& config) {
    if (state.own != position.side_to_move()) {
        throw std::invalid_argument("obake_nana state owner must match the side to move");
    }
    ObakeNanaDecision decision;
    decision.record.own_turn = state.own_turn;
    decision.record.phase = state.phase;

    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        decision.reason = MoveReason::NoLegalMoves;
        decision.record.reason = MoveReason::NoLegalMoves;
        decision.trace = make_trace(state, MoveReason::NoLegalMoves, 0, 0);
        return decision;
    }

    // 同じ局面・seed なら同じ手になるよう、乱数は手数と seed から作る（#467）
    std::mt19937_64 rng(config.seed + position.ply());
    std::vector<Move> pool;
    std::uint32_t piece_id = 0;
    MoveReason reason = MoveReason::NoLegalMoves;

    if (config.prefer_win_opportunity) {
        for (const Move& move : legal) {
            if (is_winning_move(position, move)) {
                pool.push_back(move);
            }
        }
        if (!pool.empty()) {
            reason = MoveReason::WinOpportunity;
        }
    }

    if (pool.empty()) {
        const Scoring scoring = score_all(position, state, legal, state.phase);
        if (!objective_possible(scoring, state.phase)) {
            reason = fallback_reason(scoring, state.phase);
        } else {
            reason = state.phase == Phase::Night ? MoveReason::Excursion : MoveReason::Return;
        }
        // 目的を満たす候補が無いときは合法手全体から fallback する
        for (const CandidateScore& candidate : scoring.candidates) {
            if (scoring.best == 0 || candidate.score == scoring.best) {
                pool.push_back(candidate.move);
            }
        }
        // 選んだ手の駒 ID を記録するため、最初に同じ手を探す
        const Move chosen = pool[static_cast<std::size_t>(rng() % pool.size())];
        for (const CandidateScore& candidate : scoring.candidates) {
            if (same_move(candidate.move, chosen)) {
                piece_id = candidate.piece_id;
                break;
            }
        }
        decision.move = chosen;
    } else {
        decision.move = pool[static_cast<std::size_t>(rng() % pool.size())];
        // 勝ち手でも、動かした追跡駒の ID を行動ログに残す（#467）
        piece_id = score_move(position, state, decision.move, state.phase).piece_id;
    }

    decision.reason = reason;
    decision.record.piece_id = piece_id;
    decision.record.reason = reason;
    decision.record.line = reason_line(reason);
    decision.trace = make_trace(state, reason, piece_id, pool.size());
    return decision;
}

/*
{
  "責務": { "ObakeNanaEngine": "夜のおばけ なな の昼夜行動を Engine として提供する。履歴つき探索で駒の追跡を行う" },
  "処理": [
    "search(SearchRequest) は履歴から対局状態を再構成し、choose_move で 1 手選ぶ",
    "search(Position, SearchLimits) は履歴を局面 1 つとみなして探索する",
    "探索器は木を作らず、対局ごとの状態を保持しない"
  ],
  "フィールド": {
    "config_": "周期・初期位相・seed・勝利機会優先の設定",
    "last_decision_": "直前の選択結果（行動ログの取得に使う）"
  },
  "補足": ["limits は使わない。合法手の列挙は Core の結果だけを使う（#217）"]
}
*/
ObakeNanaEngine::ObakeNanaEngine(ObakeNanaConfig config) : config_(config) {
    if (config_.period == 0) {
        throw std::invalid_argument("obake_nana period must be at least 1");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "obake_nana" }
}
*/
std::string ObakeNanaEngine::name() const {
    return "obake_nana";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面 1 つを履歴とみなし、自分の既着手数は 0 として扱う" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
  "戻り値": { "result": "選んだ手と trace を含む探索結果" }
}
*/
SearchResult ObakeNanaEngine::search(const Position& position, const SearchLimits& limits) {
    (void)limits;
    const SearchRequest request{position, SearchLimits{}, SearchHistoryView{std::span<const Position>(&position, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴から駒の追跡を行うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool ObakeNanaEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つき探索。履歴から対局状態を再構成して 1 手選ぶ" },
  "処理": [
    "履歴が空なら std::invalid_argument を投げる",
    "履歴の末尾と request.position が一致しなければ std::invalid_argument を投げる",
    "build_episode_state と choose_move で手を選ぶ",
    "選択結果を last_decision_ へ保存する"
  ],
  "引数": { "request": "探索対象の局面と履歴" },
  "戻り値": { "result": "選んだ手と trace を含む探索結果" },
  "副作用": { "last_decision_": "直前の選択結果を上書きする" },
  "エラー": { "std::invalid_argument": "履歴が空、または履歴の末尾と局面が不一致、または履歴に合法手で結ばれない着手がある" }
}
*/
SearchResult ObakeNanaEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("obake_nana search request history must not be empty");
    }
    if (!detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("obake_nana search request history must end at the searched position");
    }
    const EpisodeState state = build_episode_state(request.history.positions, config_);
    last_decision_ = choose_move(request.position, state, config_);

    SearchResult result;
    result.best_move = last_decision_.move;
    result.score_cp = 0;
    result.nodes = 0;
    result.depth = 0;
    result.info = last_decision_.trace;
    result.action = EngineAction::Move;
    return result;
}

/*
{
  "責務": { "last_decision": "直前の選択結果を返す（行動ログと台詞の取得に使う）" },
  "戻り値": { "decision": "直前の選択結果。まだ選んでいない場合は既定値" }
}
*/
const ObakeNanaDecision& ObakeNanaEngine::last_decision() const noexcept {
    return last_decision_;
}

/*
{
  "責務": { "add": "別の対局の件数を足して、複数局の集計にする" },
  "引数": { "other": "足す件数" },
  "副作用": { "フィールド": "other の件数を加算する" }
}
*/
void ObakeNanaMetrics::add(const ObakeNanaMetrics& other) noexcept {
    games += other.games;
    wins += other.wins;
    losses += other.losses;
    draws += other.draws;
    own_turns += other.own_turns;
    illegal_outputs += other.illegal_outputs;
    night_turns += other.night_turns;
    night_forward_moves += other.night_forward_moves;
    day_turns += other.day_turns;
    day_return_moves += other.day_return_moves;
    cannot_return_turns += other.cannot_return_turns;
    fallback_turns += other.fallback_turns;
    objective_turns += other.objective_turns;
    compliant_turns += other.compliant_turns;
    outings_started += other.outings_started;
    outings_returned += other.outings_returned;
}

/*
{
  "責務": { "ratio": "件数の割合を返す" },
  "引数": { "count": "分子", "total": "分母" },
  "戻り値": { "ratio": "count / total。total が 0 なら空" }
}
*/
std::optional<double> ratio(std::uint64_t count, std::uint64_t total) noexcept {
    if (total == 0) {
        return std::nullopt;
    }
    return static_cast<double>(count) / static_cast<double>(total);
}

/*
{
  "責務": { "analyze_game": "棋譜を再生し、なな の着手の行動ログと固有評価の件数を作る" },
  "処理": [
    "開始局面で駒を追跡し、着手を順に合法手と照合して適用する",
    "なな の着手は Engine と同じ点数化で理由を決める。目的の手があるのに外した手は OffPurpose にする",
    "住処にいた追跡駒が離れたら外出、外出中の駒が住処へ着いたら帰宅として数える"
  ],
  "引数": { "game": "解析する棋譜", "config": "対局で使った設定" },
  "戻り値": { "report": "行動ログと件数" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "config.period が 0、または着手列に非合法手がある" }
}
*/
ObakeNanaGameReport analyze_game(const ObakeNanaGame& game, const ObakeNanaConfig& config) {
    (void)phase_of(0, config); // 着手が無い棋譜でも周期 0 は拒否する
    ObakeNanaGameReport report;
    ObakeNanaMetrics& metrics = report.metrics;
    metrics.games = 1;
    metrics.wins = game.score == GameScore::Win ? 1 : 0;
    metrics.losses = game.score == GameScore::Loss ? 1 : 0;
    metrics.draws = game.score == GameScore::Draw ? 1 : 0;
    metrics.illegal_outputs = game.illegal_outputs;

    Position position = game.initial;
    EpisodeState state = initial_state(position, game.color);
    std::set<std::uint32_t> away_pieces;
    for (const Move& move : game.moves) {
        const std::vector<Move> legal = generate_legal_moves(position);
        if (std::none_of(legal.begin(), legal.end(), [&move](const Move& item) { return same_move(item, move); })) {
            throw std::invalid_argument("obake_nana game record contains an illegal move");
        }
        const Position next = position.after_move(move);
        if (position.side_to_move() == state.own) {
            state.phase = phase_of(state.own_turn, config);
            const bool night = state.phase == Phase::Night;
            const Scoring scoring = score_all(position, state, legal, state.phase);
            const CandidateScore chosen = score_move(position, state, move, state.phase);
            const bool won = config.prefer_win_opportunity && is_winning_move(position, move);
            const bool possible = objective_possible(scoring, state.phase);

            MoveReason reason = MoveReason::OffPurpose;
            if (won) {
                reason = MoveReason::WinOpportunity;
            } else if (chosen.score >= (night ? 1 : 2)) {
                reason = night ? MoveReason::Excursion : MoveReason::Return;
            } else if (!possible && chosen.score == scoring.best) {
                reason = fallback_reason(scoring, state.phase);
            }
            report.records.push_back(
                ExcursionRecord{state.own_turn, state.phase, chosen.piece_id, reason, reason_line(reason)});

            ++metrics.own_turns;
            if (night) {
                ++metrics.night_turns;
                if (!move.is_drop() && advances(state.own, *move.from, move.to)) {
                    ++metrics.night_forward_moves;
                }
            } else {
                ++metrics.day_turns;
                metrics.day_return_moves += reason == MoveReason::Return ? 1 : 0;
            }
            metrics.cannot_return_turns += reason == MoveReason::CannotReturn ? 1 : 0;
            if (reason == MoveReason::NoExcursion || reason == MoveReason::NoReturn ||
                reason == MoveReason::CannotReturn) {
                ++metrics.fallback_turns;
            }
            if (!won && possible) {
                ++metrics.objective_turns;
                metrics.compliant_turns += chosen.score == scoring.best ? 1 : 0;
            }

            const TrackedPiece* piece = move.is_drop() ? nullptr : find_active_piece(state, *move.from);
            if (piece != nullptr) {
                const std::vector<Square> targets = home_targets(position, *piece);
                const bool from_home = target_distance(targets, *move.from) == 0;
                const bool to_home = target_distance(targets, move.to) == 0;
                if (from_home && !to_home && away_pieces.insert(piece->id).second) {
                    ++metrics.outings_started;
                } else if (to_home && away_pieces.erase(piece->id) != 0) {
                    ++metrics.outings_returned;
                }
            }
        }
        apply_transition(state, position, move, next);
        position = next;
    }
    return report;
}

/*
{
  "責務": { "format_game_report": "棋譜に添える特殊行動データを文字列にする" },
  "処理": [
    "設定の metadata を key=value の行で書く",
    "行動ログを 1 手 1 行のタブ区切りで書く",
    "件数を key=value の行で書く"
  ],
  "引数": { "report": "解析結果", "config": "対局で使った設定" },
  "戻り値": { "text": "改行区切りの文字列" },
  "副作用": { "なし": "引数を変更しない" }
}
*/
std::string format_game_report(const ObakeNanaGameReport& report, const ObakeNanaConfig& config) {
    std::string text;
    const auto field = [&text](std::string_view key, const std::string& value) {
        text += key;
        text += '=';
        text += value;
        text += '\n';
    };
    const auto phase_name = [](Phase phase) { return std::string(phase == Phase::Night ? "night" : "day"); };
    field("period", std::to_string(config.period));
    field("initial_phase", phase_name(config.initial_phase));
    field("seed", std::to_string(config.seed));
    field("prefer_win_opportunity", config.prefer_win_opportunity ? "1" : "0");
    for (const ExcursionRecord& record : report.records) {
        text += "move\t" + std::to_string(record.own_turn) + '\t' + phase_name(record.phase) + '\t' +
                std::to_string(record.piece_id) + '\t';
        text += reason_name(record.reason);
        text += '\t' + record.line + '\n';
    }
    const ObakeNanaMetrics& metrics = report.metrics;
    field("games", std::to_string(metrics.games));
    field("wins", std::to_string(metrics.wins));
    field("losses", std::to_string(metrics.losses));
    field("draws", std::to_string(metrics.draws));
    field("own_turns", std::to_string(metrics.own_turns));
    field("illegal_outputs", std::to_string(metrics.illegal_outputs));
    field("night_turns", std::to_string(metrics.night_turns));
    field("night_forward_moves", std::to_string(metrics.night_forward_moves));
    field("day_turns", std::to_string(metrics.day_turns));
    field("day_return_moves", std::to_string(metrics.day_return_moves));
    field("cannot_return_turns", std::to_string(metrics.cannot_return_turns));
    field("fallback_turns", std::to_string(metrics.fallback_turns));
    field("objective_turns", std::to_string(metrics.objective_turns));
    field("compliant_turns", std::to_string(metrics.compliant_turns));
    field("outings_started", std::to_string(metrics.outings_started));
    field("outings_returned", std::to_string(metrics.outings_returned));
    return text;
}

} // namespace kadoka::shogi::obake_nana
