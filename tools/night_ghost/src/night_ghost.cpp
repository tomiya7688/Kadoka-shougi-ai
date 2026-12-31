#include "kadoka/night_ghost/night_ghost.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::night_ghost {
namespace {

using shogi::Board;
using shogi::Color;
using shogi::Move;
using shogi::Position;
using shogi::SearchRequest;
using shogi::SearchResult;
using shogi::Square;

/* {
  "責務": "[index_of: 升を盤の添字（1一が0、9九が80）へ変換する]",
  "引数": "[square: 変換する升]",
  "戻り値": "[0 から 80 の添字]",
  "処理": "[1: 段の差に9を掛け、筋の差を足す]"
} */
std::size_t index_of(Square square) {
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

/* {
  "責務": "[square_at: 盤の添字を升へ戻す]",
  "引数": "[index: 0 から 80 の添字]",
  "戻り値": "[対応する升]",
  "処理": "[1: 9で割った余りから筋、商から段を求める]"
} */
Square square_at(std::size_t index) {
    return Square{static_cast<std::uint8_t>(index % 9U + 1U), static_cast<std::uint8_t>(index / 9U + 1U)};
}

/* {
  "責務": "[color_index: 手番を配列の添字へ変換する]",
  "引数": "[color: 手番]",
  "戻り値": "[先手は0、後手は1]",
  "処理": "[1: 先手なら0、それ以外は1を返す]"
} */
std::size_t color_index(Color color) {
    return color == Color::Black ? 0U : 1U;
}

/* {
  "責務": "[chebyshev: 2つの升のチェス盤距離（斜めも1）を求める]",
  "引数": "[lhs: 一方の升] [rhs: もう一方の升]",
  "戻り値": "[筋と段の差の大きい方]",
  "処理": "[1: 筋の差と段の差の絶対値を比べ、大きい方を返す]"
} */
int chebyshev(Square lhs, Square rhs) {
    const int file_gap = std::abs(static_cast<int>(lhs.file) - static_cast<int>(rhs.file));
    const int rank_gap = std::abs(static_cast<int>(lhs.rank) - static_cast<int>(rhs.rank));
    return std::max(file_gap, rank_gap);
}

/* {
  "責務": "[forward_progress: 1手が手番から見て前進かを段の差で表す。後手は段の向きを反転する]",
  "引数": "[owner: 動かす手番] [from: 出発升] [to: 到着升]",
  "戻り値": "[正なら前進、0なら横、負なら後退]",
  "処理": "[1: 先手は出発段から到着段を引く 2: 後手は到着段から出発段を引く]"
} */
int forward_progress(Color owner, Square from, Square to) {
    const int from_rank = static_cast<int>(from.rank);
    const int to_rank = static_cast<int>(to.rank);
    return owner == Color::Black ? from_rank - to_rank : to_rank - from_rank;
}

/* {
  "責務": "[home_distance: 駒の現在の升から住処までの距離を、盤面の占有を考えて求める]",
  "引数": "[board: 距離を測る盤面] [home: 住処の升] [current: 駒の現在の升]",
  "戻り値": "[距離。住処が他の駒で占有されていれば、その近傍の空いている升までの最短距離]",
  "処理": "[1: 住処が空いているか、駒自身の升なら住処までの距離を返す 2: 占有されていれば住処の周囲8升のうち、空いている升（駒自身の升を含む）までの最短距離を求める 3: 候補が無ければ住処までの距離を返す]",
  "補足": "[住処占有時の近傍への帰宅候補（Issue #467 の仕様）]"
} */
int home_distance(const Board& board, Square home, Square current) {
    const bool home_taken = !board[index_of(home)].empty() && !(current == home);
    if (!home_taken) {
        return chebyshev(current, home);
    }
    int best = -1;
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
            const Square neighbour{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            // 駒自身の升は、そこへ戻れば帰宅候補になるので空いているものとして数える。
            if (!(neighbour == current) && !board[index_of(neighbour)].empty()) {
                continue;
            }
            const int distance = chebyshev(current, neighbour);
            if (best < 0 || distance < best) {
                best = distance;
            }
        }
    }
    return best < 0 ? chebyshev(current, home) : best;
}

/* {
  "責務": "[add_piece: 新しいIDの駒を追跡状態へ追加する]",
  "引数": "[state: 追跡状態] [owner: 所有する手番] [home: 住処の升] [square: 盤上の升]",
  "戻り値": "[追加した駒のID]",
  "処理": "[1: 配列の末尾に駒を追加し、添字をIDにする 2: 盤上の升の占有者をIDにする]",
  "副作用": "[state の pieces と occupant を書き換える]"
} */
int add_piece(TrackerState& state, Color owner, Square home, Square square) {
    const int id = static_cast<int>(state.pieces.size());
    state.pieces.push_back(PieceIdentity{id, owner, home, square, true});
    state.occupant[index_of(square)] = id;
    return id;
}

/* {
  "責務": "[find_transition: 連続する2局面を結ぶ合法手を1つ見つける]",
  "引数": "[before: 手を指す前の局面] [after: 手を指した後の局面]",
  "戻り値": "[before の合法手で after になるもの]",
  "処理": "[1: before の合法手を順に after_move し、after と盤面・持ち駒・手番が一致するものを返す]",
  "エラー": "[一致する合法手が無ければ std::invalid_argument]"
} */
Move find_transition(const Position& before, const Position& after) {
    for (const Move& move : shogi::generate_legal_moves(before)) {
        if (shogi::detail::same_position(before.after_move(move), after)) {
            return move;
        }
    }
    throw std::invalid_argument("history transition is not a legal move");
}

/* {
  "責務": "[apply_move: 1手を追跡状態へ反映する]",
  "引数": "[state: 追跡状態] [mover: 指した手番] [move: 指した合法手]",
  "戻り値": "[なし]",
  "処理": "[1: 手番の着手数を増やす 2: 打ちは打った升を住処とする新IDにする 3: 移動は出発升の駒を到着升へ移し、成りでもIDを保つ 4: 到着升の相手の駒は捕獲として ID を終了する]",
  "副作用": "[state を書き換える]",
  "補足": "[出発升に追跡外の駒があれば出発升を住処とする新IDを作る]"
} */
void apply_move(TrackerState& state, Color mover, const Move& move) {
    state.own_turns[color_index(mover)] += 1U;
    if (move.is_drop()) {
        add_piece(state, mover, move.to, move.to);
        return;
    }
    const Square from = *move.from;
    int moving = state.occupant[index_of(from)];
    if (moving < 0) {
        moving = add_piece(state, mover, from, from);
    }
    const int captured = state.occupant[index_of(move.to)];
    if (captured >= 0) {
        PieceIdentity& victim = state.pieces[static_cast<std::size_t>(captured)];
        victim.alive = false;
        victim.square.reset();
    }
    state.occupant[index_of(from)] = -1;
    state.occupant[index_of(move.to)] = moving;
    state.pieces[static_cast<std::size_t>(moving)].square = move.to;
}

/* {
  "責務": "[Candidate: 合法手1つの優先値と動かす駒を保持する]",
  "フィールド": "[move: 合法手] [primary: 昼夜の規則による優先値（0は優先なし）] [key: 比較に使う総合値（primary の2倍に捕獲優先の1を足す）] [piece_id: 動かす追跡駒のID]",
  "補足": "[key が最大の手を同順位として seed で1つ選ぶ]"
} */
struct Candidate {
    Move move{};
    unsigned primary{0};
    unsigned key{0};
    std::optional<int> piece_id{};
};

/* {
  "責務": "[score_move: 合法手1つに夜昼の規則と捕獲優先による優先値を付ける]",
  "引数": "[position: 現局面] [state: 追跡状態] [config: 設定] [phase: 現在の昼夜] [move: 評価する合法手]",
  "戻り値": "[優先値を付けた候補]",
  "処理": "[1: 打ちと追跡外の駒は優先値0にする 2: 夜は住処から離れる手を2、前進を1として足す 3: 昼は住処への距離が縮む手を1にする 4: 捕獲優先が有効なら捕獲を key の1として足す]",
  "副作用": "[なし]"
} */
Candidate score_move(const Position& position, const TrackerState& state, const NightGhostConfig& config, Phase phase,
                     const Move& move) {
    Candidate candidate{};
    candidate.move = move;
    const bool capture = !move.is_drop() && !position.at(move.to).empty();
    if (!move.is_drop()) {
        const int id = state.occupant[index_of(*move.from)];
        if (id >= 0) {
            candidate.piece_id = id;
            const PieceIdentity& piece = state.pieces[static_cast<std::size_t>(id)];
            const Position next = position.after_move(move);
            const int before = home_distance(position.board(), piece.home, *move.from);
            const int after = home_distance(next.board(), piece.home, move.to);
            if (phase == Phase::Night) {
                const bool away = after > before;
                const bool forward = forward_progress(position.side_to_move(), *move.from, move.to) > 0;
                candidate.primary = (away ? 2U : 0U) + (forward ? 1U : 0U);
            } else {
                candidate.primary = after < before ? 1U : 0U;
            }
        }
    }
    const unsigned secondary = (config.prefer_captures && capture) ? 1U : 0U;
    candidate.key = candidate.primary * 2U + secondary;
    return candidate;
}

/* {
  "責務": "[reason_of: 選んだ候補の優先理由を決める]",
  "引数": "[phase: 現在の昼夜] [candidate: 選んだ候補]",
  "戻り値": "[優先理由]",
  "処理": "[1: 優先値が0なら FallbackNoPreferred 2: 夜は優先値が2以上なら外出、それ以外は前進 3: 昼は DayHomeward]"
} */
MoveReason reason_of(Phase phase, const Candidate& candidate) {
    if (candidate.primary == 0U) {
        return MoveReason::FallbackNoPreferred;
    }
    if (phase == Phase::Night) {
        return candidate.primary >= 2U ? MoveReason::NightOutward : MoveReason::NightForward;
    }
    return MoveReason::DayHomeward;
}

/* {
  "責務": "[reason_name: 優先理由を行動ログの固定名へ変換する]",
  "引数": "[reason: 優先理由]",
  "戻り値": "[固定名]",
  "処理": "[1: 既知の値を対応する名前へ変換する]"
} */
std::string reason_name(MoveReason reason) {
    switch (reason) {
    case MoveReason::NightOutward:
        return "night_outward";
    case MoveReason::NightForward:
        return "night_forward";
    case MoveReason::DayHomeward:
        return "day_homeward";
    case MoveReason::FallbackNoPreferred:
        return "fallback_no_preferred";
    }
    return "unknown";
}

/* {
  "責務": "[mix_seed: 設定の seed と手番の着手数から、その手だけの乱数seedを作る]",
  "引数": "[config: 設定] [own_turn: 手番の着手数] [side: 手番]",
  "戻り値": "[乱数生成器に渡す seed]",
  "処理": "[1: 着手数に黄金比の定数を掛けて seed と排他的論理和をとる 2: 後手は別の定数を混ぜる]",
  "補足": "[探索の内部状態に依存しないため、同じ履歴と seed なら同じ手になる]"
} */
std::uint64_t mix_seed(const NightGhostConfig& config, unsigned own_turn, Color side) {
    std::uint64_t mixed = config.seed ^ (static_cast<std::uint64_t>(own_turn) * 0x9E3779B97F4A7C15ULL);
    if (side == Color::White) {
        mixed ^= 0xD1B54A32D192ED03ULL;
    }
    return mixed;
}

} // namespace

/* {
  "責務": "[validate_config: 昼夜設定が使える値か検査する]",
  "引数": "[config: 検査する設定]",
  "戻り値": "[なし。不正なら例外を投げる]",
  "処理": "[1: period_turns が 0 なら不正とする]",
  "エラー": "[period_turns が 0 なら std::invalid_argument]"
} */
void validate_config(const NightGhostConfig& config) {
    if (config.period_turns == 0U) {
        throw std::invalid_argument("period_turns must be positive");
    }
}

/* {
  "責務": "[phase_of: 自分の着手数から昼夜を決める]",
  "引数": "[config: 昼夜の周期と位相の設定] [own_turn: 手番の着手数（対局開始からの自分の着手数）]",
  "戻り値": "[夜なら Phase::Night、昼なら Phase::Day]",
  "処理": "[1: 設定を検査する 2: (own_turn + phase_offset_turns) を period_turns で割り、奇偶で夜昼を決める 3: start_with_night が false なら夜昼を入れ替える]",
  "エラー": "[period_turns が 0 なら std::invalid_argument]"
} */
Phase phase_of(const NightGhostConfig& config, unsigned own_turn) {
    validate_config(config);
    const std::uint64_t shifted = static_cast<std::uint64_t>(own_turn) + config.phase_offset_turns;
    const bool even_cycle = (shifted / config.period_turns) % 2U == 0U;
    const bool night = config.start_with_night ? even_cycle : !even_cycle;
    return night ? Phase::Night : Phase::Day;
}

/* {
  "責務": "[track_pieces: 対局履歴から駒の追跡IDを再構成する]",
  "引数": "[history: 初期局面から現在局面までの局面列（末尾が現在局面）]",
  "戻り値": "[追跡状態。初期配置の駒は出発升を住処とする]",
  "処理": "[1: 先頭局面の駒にIDと住処を割り当てる 2: 連続する局面の組から合法手を1つ特定する 3: 捕獲はIDを終了し、打ちは打った升を住処とする新IDにする 4: 成りと移動は同じIDを保つ]",
  "エラー": "[履歴が空、または連続する局面の組が合法手で結ばれない場合は std::invalid_argument]",
  "補足": "[履歴は借用し、変更しない]"
} */
TrackerState track_pieces(std::span<const Position> history) {
    if (history.empty()) {
        throw std::invalid_argument("history must not be empty");
    }
    TrackerState state{};
    state.occupant.fill(-1);
    const Board& first = history.front().board();
    for (std::size_t index = 0; index < first.size(); ++index) {
        if (first[index].empty()) {
            continue;
        }
        const Square square = square_at(index);
        add_piece(state, first[index].color, square, square);
    }
    for (std::size_t step = 0; step + 1 < history.size(); ++step) {
        const Move move = find_transition(history[step], history[step + 1]);
        apply_move(state, history[step].side_to_move(), move);
    }
    return state;
}

/* {
  "責務": "[decide_move: 夜昼の規則と駒の住処から、局面の合法手を1つ選ぶ]",
  "引数": "[position: 手を選ぶ局面] [history: 対局の局面履歴（末尾が position と一致）] [config: 昼夜の設定]",
  "戻り値": "[選んだ手と行動ログの要素]",
  "処理": "[1: 設定と履歴を検査し、駒の追跡状態を作る 2: 自分の着手数から昼夜を決める 3: 各合法手に優先値を付ける 4: 最高の総合値の手から seed で同順位の手を1つ選ぶ 5: 優先値が0なら理由を FallbackNoPreferred とする]",
  "エラー": "[設定・履歴が不正、または合法手が無い場合は std::invalid_argument]",
  "副作用": "[なし。履歴と局面は読み取るだけ]"
} */
MoveDecision decide_move(const Position& position, std::span<const Position> history, const NightGhostConfig& config) {
    validate_config(config);
    if (history.empty()) {
        throw std::invalid_argument("history must not be empty");
    }
    if (!shogi::detail::same_position(history.back(), position)) {
        throw std::invalid_argument("history must end at the position");
    }
    const TrackerState state = track_pieces(history);
    const Color side = position.side_to_move();
    const unsigned own_turn = state.own_turns[color_index(side)];
    const Phase phase = phase_of(config, own_turn);
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        throw std::invalid_argument("no legal move to choose from");
    }
    std::vector<Candidate> candidates;
    candidates.reserve(legal.size());
    unsigned best_key = 0U;
    for (const Move& move : legal) {
        candidates.push_back(score_move(position, state, config, phase, move));
        best_key = std::max(best_key, candidates.back().key);
    }
    std::vector<std::size_t> ties;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (candidates[index].key == best_key) {
            ties.push_back(index);
        }
    }
    std::mt19937_64 rng(mix_seed(config, own_turn, side));
    std::uniform_int_distribution<std::size_t> pick(0U, ties.size() - 1U);
    const Candidate& chosen = candidates[ties[pick(rng)]];

    MoveDecision decision{};
    decision.move = chosen.move;
    decision.phase = phase;
    decision.own_turn = own_turn;
    decision.reason = reason_of(phase, chosen);
    decision.piece_id = chosen.piece_id;
    decision.legal_count = legal.size();
    decision.tie_count = ties.size();
    return decision;
}

/* {
  "責務": "[speech_for: 昼夜と理由から表示用の台詞を決める（案。未確定）]",
  "引数": "[phase: 昼夜] [reason: 優先理由]",
  "戻り値": "[UTF-8の台詞。夜は「おそとにいくの」、昼の帰宅は「おうちにかえるの」、帰れない時は「かえれない……」]",
  "処理": "[1: 夜は外出の台詞を返す 2: 昼は理由が帰宅なら帰宅の台詞、そうでなければ帰れない台詞を返す]",
  "補足": "[台詞は #467 の未確定の提案]"
} */
std::string speech_for(Phase phase, MoveReason reason) {
    if (phase == Phase::Night) {
        return "おそとにいくの"; // 未確定の台詞案 #467
    }
    if (reason == MoveReason::DayHomeward) {
        return "おうちにかえるの"; // 未確定の台詞案 #467
    }
    return "かえれない……"; // 未確定の台詞案 #467
}

/* {
  "責務": "[action_log_line: 1手の行動ログを1行の文字列にする]",
  "引数": "[decision: 記録する選択結果]",
  "戻り値": "[night_ghost phase=... own_turn=... piece=... reason=... legal=... ties=... の1行]",
  "処理": "[1: 各項目を固定の名前で並べる 2: 駒がない時は piece=none とする]"
} */
std::string action_log_line(const MoveDecision& decision) {
    const std::string phase = decision.phase == Phase::Night ? "night" : "day";
    const std::string piece = decision.piece_id ? std::to_string(*decision.piece_id) : std::string("none");
    return "night_ghost phase=" + phase + " own_turn=" + std::to_string(decision.own_turn) + " piece=" + piece +
           " reason=" + reason_name(decision.reason) + " legal=" + std::to_string(decision.legal_count) +
           " ties=" + std::to_string(decision.tie_count);
}

/* {
  "責務": "[NightGhostEngine: 設定を受け取り探索器を作る]",
  "引数": "[config: 昼夜の設定]",
  "処理": "[1: 設定を検査して保持する]",
  "エラー": "[設定が不正なら std::invalid_argument]"
} */
NightGhostEngine::NightGhostEngine(NightGhostConfig config) : config_(config) {
    validate_config(config_);
}

/* {
  "責務": "[name: 探索器の名前を返す]",
  "戻り値": "[night_ghost]"
} */
std::string NightGhostEngine::name() const {
    return "night_ghost";
}

/* {
  "責務": "[search: 履歴なしの局面を対局の開始として扱って手を選ぶ]",
  "引数": "[position: 手を選ぶ局面] [limits: 制限（この探索器では使わない）]",
  "戻り値": "[選んだ手を含む探索結果。info に行動ログを入れる]",
  "処理": "[1: 局面だけを履歴にする 2: 履歴つきの search へ委譲する]"
} */
SearchResult NightGhostEngine::search(const Position& position, const shogi::SearchLimits&) {
    const std::vector<Position> history{position};
    const SearchRequest request{position, shogi::SearchLimits{}, shogi::SearchHistoryView{history}};
    return search(request);
}

/* {
  "責務": "[search: 履歴つき探索要求を処理する]",
  "引数": "[request: 局面・制限・履歴]",
  "戻り値": "[選んだ手を含む探索結果。nodes は合法手の数、info は行動ログ]",
  "処理": "[1: 履歴の末尾と局面の一致を検査する 2: decide_move で手を選ぶ 3: 結果を作る]",
  "エラー": "[履歴が空、末尾が局面と一致しない、または合法手が無い場合は std::invalid_argument]"
} */
SearchResult NightGhostEngine::search(const SearchRequest& request) {
    const MoveDecision decision = decide_move(request.position, request.history.positions, config_);
    SearchResult result{};
    result.best_move = decision.move;
    result.score_cp = 0;
    result.nodes = decision.legal_count;
    result.depth = 0;
    result.info = action_log_line(decision) + " speech=" + speech_for(decision.phase, decision.reason);
    result.action = shogi::EngineAction::Move;
    return result;
}

/* {
  "責務": "[history_aware: 履歴を使うため true を返す]",
  "戻り値": "[true]"
} */
bool NightGhostEngine::history_aware() const {
    return true;
}

/* {
  "責務": "[make_night_ghost_participant: 夜おばけなな の競技個体（ID付き）を作る]",
  "引数": "[config: 登録する昼夜設定]",
  "戻り値": "[kind=experimental、family=night_ghost、layer=raw、model_id=night_ghost の個体。各 config hash は設定から計算する]",
  "処理": "[1: 設定を検査する 2: 設定の内容から search_config_hash を計算する 3: participant_id で ID を作る]",
  "エラー": "[設定が不正なら std::invalid_argument]"
} */
best::Participant make_night_ghost_participant(const NightGhostConfig& config) {
    validate_config(config);
    best::Participant participant{};
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "night_ghost";
    participant.layer = best::LayerType::raw;
    participant.model_id = "night_ghost";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"period_turns", std::to_string(config.period_turns)},
        {"phase_offset_turns", std::to_string(config.phase_offset_turns)},
        {"start_with_night", config.start_with_night ? "true" : "false"},
        {"seed", std::to_string(config.seed)},
        {"prefer_captures", config.prefer_captures ? "true" : "false"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "not_used"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/* {
  "責務": "[register_night_ghost_participant: 夜おばけなな の個体を ParticipantRegistry へ登録する]",
  "引数": "[registry: 登録先] [config: 登録する昼夜設定]",
  "戻り値": "[登録した個体の ParticipantId]",
  "処理": "[1: make_night_ghost_participant で個体を作る 2: register_participant で登録する]",
  "副作用": "[registry に個体を1件追加する]",
  "エラー": "[設定が不正、または同じIDの登録済みは std::invalid_argument]"
} */
best::ParticipantId register_night_ghost_participant(best::ParticipantRegistry& registry,
                                                     const NightGhostConfig& config) {
    best::Participant participant = make_night_ghost_participant(config);
    const best::ParticipantId id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

} // namespace kadoka::night_ghost
