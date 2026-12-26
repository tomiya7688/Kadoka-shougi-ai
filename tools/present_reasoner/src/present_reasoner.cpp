#include "kadoka/present_reasoner/present_reasoner.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::present_reasoner {
namespace {

using shogi::Color;
using shogi::Piece;

/*
{
  "責務": { "kHandTypes": "持ち駒の配列の添字と駒種の対応を表す（Hands の並びと一致させる）" },
  "補足": ["歩、香、桂、銀、金、角、飛の順"]
}
*/
constexpr std::array<PieceType, 7> kHandTypes{
    PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
    PieceType::Gold, PieceType::Bishop, PieceType::Rook,
};

/*
{
  "責務": { "base_value_cp": "駒種ごとの静的な駒価値（センチポーン相当）を返す" },
  "処理": [
    "未成りの駒は一般的な将棋の駒価値を返す",
    "成駒は金に近い値、馬と龍は角と飛より高い値を返す",
    "玉と空は0を返す"
  ],
  "引数": { "type": "評価する駒種" },
  "戻り値": { "value": "駒価値（センチポーン相当）" },
  "副作用": { "なし": "状態を持たない" },
  "補足": [
    "仮の値（#414）: 歩100 香350 桂400 銀550 金600 角850 飛1000 成駒600 馬1000 龍1200。本文に根拠の値が無いため仮置きし、設定化は後続",
    "玉の価値を0とするのは、玉が取られない前提のため"
  ]
}
*/
int base_value_cp(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 100;
    case PieceType::Lance:
        return 350;
    case PieceType::Knight:
        return 400;
    case PieceType::Silver:
        return 550;
    case PieceType::Gold:
        return 600;
    case PieceType::Bishop:
        return 850;
    case PieceType::Rook:
        return 1000;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 600;
    case PieceType::Horse:
        return 1000;
    case PieceType::Dragon:
        return 1200;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": { "unpromoted_type": "成駒を未成りの駒種に戻す（持ち駒になる時の駒種）" },
  "引数": { "type": "駒種" },
  "戻り値": { "base": "未成りの駒種。成駒でなければ入力のまま" },
  "副作用": { "なし": "状態を持たない" }
}
*/
PieceType unpromoted_type(PieceType type) {
    switch (type) {
    case PieceType::ProPawn:
        return PieceType::Pawn;
    case PieceType::ProLance:
        return PieceType::Lance;
    case PieceType::ProKnight:
        return PieceType::Knight;
    case PieceType::ProSilver:
        return PieceType::Silver;
    case PieceType::Horse:
        return PieceType::Bishop;
    case PieceType::Dragon:
        return PieceType::Rook;
    default:
        return type;
    }
}

/*
{
  "責務": { "promoted_type": "成れる駒種を成駒に変える" },
  "引数": { "type": "駒種" },
  "戻り値": { "promoted": "成駒の駒種。成れない駒種は入力のまま" },
  "副作用": { "なし": "状態を持たない" }
}
*/
PieceType promoted_type(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return PieceType::ProPawn;
    case PieceType::Lance:
        return PieceType::ProLance;
    case PieceType::Knight:
        return PieceType::ProKnight;
    case PieceType::Silver:
        return PieceType::ProSilver;
    case PieceType::Bishop:
        return PieceType::Horse;
    case PieceType::Rook:
        return PieceType::Dragon;
    default:
        return type;
    }
}

/*
{
  "責務": { "same_move": "2つの合法手が移動元・移動先・打つ駒・成りの指定で一致するかを判定する" },
  "引数": {
    "lhs": "比較する一方の手",
    "rhs": "比較するもう一方の手"
  },
  "戻り値": { "same": "一致すれば true" },
  "副作用": { "なし": "状態を持たない" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "best_action_index": "行動ごとのスコアから最善の行動の添字を選ぶ" },
  "処理": [
    "先頭から順に見て、より大きいスコアが現れた時だけ添字を更新する（同点は先頭）",
    "スコアが無ければ nullopt を返す"
  ],
  "引数": { "scores": "行動IDごとのスコア" },
  "戻り値": { "index": "最善の行動の添字。無ければ nullopt" },
  "副作用": { "なし": "状態を持たない" }
}
*/
std::optional<std::size_t> best_action_index(const std::vector<double>& scores) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (!best.has_value() || scores[i] > scores[*best]) {
            best = i;
        }
    }
    return best;
}

} // namespace

/*
{
  "責務": { "make_present_only_input": "現在局面から、推論器へ渡す入力（局面の複製と合法手の列）を作る" },
  "処理": ["局面を複製する", "コアの合法手生成で現在局面の合法手を列挙する"],
  "引数": { "current": "現在の局面。読み取りだけを行う" },
  "戻り値": { "input": "現在局面と合法手の入力" },
  "副作用": { "なし": "引数の局面は変更しない" },
  "補足": ["後続局面は作らない"]
}
*/
PresentOnlyInput make_present_only_input(const Position& current) {
    return PresentOnlyInput{current, shogi::generate_legal_moves(current)};
}

/*
{
  "責務": { "validate_present_only_input": "入力の合法手が現在局面の合法手生成結果と一致するかを確かめる" },
  "処理": [
    "現在局面の合法手を生成する",
    "入力の個数が生成結果と一致するかを調べる",
    "入力の各行動が生成結果に含まれ、重複が無いかを調べる"
  ],
  "引数": { "input": "検査する入力" },
  "戻り値": {},
  "副作用": { "なし": "入力は変更しない" },
  "エラー": { "std::invalid_argument": "個数が違う、合法手でない行動がある、または重複がある" },
  "補足": ["個数一致・全要素が合法・重複なし、の3条件で集合の一致を保証する"]
}
*/
void validate_present_only_input(const PresentOnlyInput& input) {
    const std::vector<Move> legal = shogi::generate_legal_moves(input.position);
    if (input.legal_actions.size() != legal.size()) {
        throw std::invalid_argument("present_reasoner: legal_actions size differs from legal moves");
    }
    for (std::size_t i = 0; i < input.legal_actions.size(); ++i) {
        bool found = false;
        for (const auto& candidate : legal) {
            if (same_move(input.legal_actions[i], candidate)) {
                found = true;
                break;
            }
        }
        if (!found) {
            throw std::invalid_argument("present_reasoner: action is not a legal move");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (same_move(input.legal_actions[i], input.legal_actions[j])) {
                throw std::invalid_argument("present_reasoner: duplicate action");
            }
        }
    }
}

/*
{
  "責務": { "static_material_value_cp": "現在局面の素材収支を、手番側から見た静的評価として返す" },
  "処理": [
    "盤上の駒を、手番側の駒は加算し相手側の駒は減算する",
    "持ち駒を未成りの駒価値で同じように加減する"
  ],
  "引数": { "position": "評価する現在局面" },
  "戻り値": { "value_cp": "手番側から見た素材収支（センチポーン相当）" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["玉は駒価値0のため収支に影響しない"]
}
*/
int static_material_value_cp(const Position& position) {
    const Color side = position.side_to_move();
    int value = 0;
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const int piece_value = base_value_cp(piece.type);
        value += piece.color == side ? piece_value : -piece_value;
    }
    const shogi::Hands& hands = position.hands();
    const auto& own = side == Color::Black ? hands.black : hands.white;
    const auto& opponent = side == Color::Black ? hands.white : hands.black;
    for (std::size_t i = 0; i < kHandTypes.size(); ++i) {
        const int hand_value = base_value_cp(kHandTypes[i]);
        value += static_cast<int>(own[i]) * hand_value;
        value -= static_cast<int>(opponent[i]) * hand_value;
    }
    return value;
}

/*
{
  "責務": { "hanging_balance_cp": "現在局面の、取られうるのに守られていない駒の収支を、手番側から見て返す（Pass 2 の現在の戦術的緊張）" },
  "処理": [
    "玉以外の盤上の駒を1枚ずつ調べる",
    "相手の駒で、手番側の利きがあり、相手側の利きが無いものは、駒価値を加える",
    "手番側の駒で、相手側の利きがあり、手番側の利きが無いものは、駒価値を引く",
    "合計を返す"
  ],
  "引数": { "position": "評価する現在局面。利きは現在の盤面だけから求める" },
  "戻り値": { "value_cp": "手番側から見たぶら下がり収支（センチポーン相当）" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": [
    "後続局面は作らない。合法手の適用も行わない",
    "利きの有無は is_square_attacked（現在の盤面の利き）だけで判定する",
    "持ち駒は対象外（盤上の駒だけを見る）"
  ]
}
*/
int hanging_balance_cp(const Position& position) {
    const Color side = position.side_to_move();
    const Color opponent = shogi::opposite(side);
    int value = 0;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.empty() || piece.type == shogi::PieceType::King) {
                continue;
            }
            const int piece_value = base_value_cp(piece.type);
            const bool attacked = shogi::is_square_attacked(position, square, shogi::opposite(piece.color));
            const bool defended = shogi::is_square_attacked(position, square, piece.color);
            if (!attacked || defended) {
                continue;
            }
            value += piece.color == opponent ? piece_value : -piece_value;
        }
    }
    return value;
}

/*
{
  "責務": { "action_score_cp": "現在局面の1手について、その手が現在の局面から得る静的な利得を返す" },
  "処理": [
    "成る手なら、成駒と元の駒の価値の差を加える",
    "移動先に相手の駒があれば、取る駒の未成りの価値を加える",
    "打つ手は移動元が無いため成り分を0とする"
  ],
  "引数": {
    "position": "現在局面。後続局面は作らない",
    "move": "評価する合法手"
  },
  "戻り値": { "score": "利得（センチポーン相当）" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["移動元の駒と移動先の駒だけを現在局面から読む"]
}
*/
double action_score_cp(const Position& position, const Move& move) {
    int score = 0;
    if (!move.is_drop()) {
        const PieceType moving = position.at(*move.from).type;
        if (move.promote) {
            score += base_value_cp(promoted_type(moving)) - base_value_cp(moving);
        }
    }
    const Piece& target = position.at(move.to);
    if (!target.empty() && target.color != position.side_to_move()) {
        score += base_value_cp(unpromoted_type(target.type));
    }
    return static_cast<double>(score);
}

/*
{
  "責務": { "is_pass_converged": "前段と今段の評価値・最善行動が両方一致したかを返す。収束による段の打ち切り規則（#414 の StaticConvergence の v0 版）" },
  "処理": [
    "評価値が前段と等しいかを調べる",
    "最善行動が前段と等しいかを調べる（両方が nullopt の場合も等しいとする）",
    "両方が等しい場合だけ真を返す"
  ],
  "引数": {
    "previous_value": "前段の評価値",
    "value": "今段の評価値",
    "previous_top": "前段の最善行動の添字",
    "top": "今段の最善行動の添字"
  },
  "戻り値": { "converged": "評価値と最善行動の両方が一致すれば真" },
  "副作用": { "なし": "引数を変更しない" }
}
*/
bool is_pass_converged(int previous_value, int value, std::optional<std::size_t> previous_top,
                       std::optional<std::size_t> top) {
    return previous_value == value && previous_top == top;
}

/*
{
  "責務": { "passes_within_budget": "段数の要求を、ノード数と時間の予算の内に収まる段数へ切り詰める純粋関数（#414 の時間・ノード予算）" },
  "処理": [
    "要求段数が 1 以上 kMaxPasses 以下かを検査する",
    "ノード予算があれば、1段あたりのノード数の検査をしてから、予算を割った段数を上限にする",
    "時間予算があれば、1段あたりの時間の検査をしてから、予算を割った段数を上限にする",
    "要求段数と上限の小さい方を取り、1 以上 kMaxPasses 以下に収める"
  ],
  "引数": {
    "requested_passes": "要求する段数",
    "node_budget": "全体のノード数の予算。nullopt なら制限しない",
    "nodes_per_pass": "1段あたりのノード数",
    "time_budget_ms": "全体の時間の予算（ミリ秒）。nullopt なら制限しない",
    "ms_per_pass": "1段あたりの時間（ミリ秒）"
  },
  "戻り値": { "passes": "予算内で回してよい段数。1 以上 kMaxPasses 以下" },
  "副作用": { "なし": "引数を変更しない。時計や計数器を読まない" },
  "エラー": { "std::invalid_argument": "要求段数が範囲外、または予算がある時に1段あたりの費用が 0" },
  "補足": [
    "予算が1段分に満たない場合も 1 を返す。判断には必ず1段を回すため。予算を超えうるので、呼び出し側は予算を別に検査すること",
    "ノード数と時間は呼び出し側が測る値。この関数は測定しない"
  ]
}
*/
unsigned passes_within_budget(unsigned requested_passes, std::optional<std::uint64_t> node_budget,
                              std::uint64_t nodes_per_pass, std::optional<std::uint64_t> time_budget_ms,
                              std::uint64_t ms_per_pass) {
    if (requested_passes < 1 || requested_passes > kMaxPasses) {
        throw std::invalid_argument("present_reasoner: requested passes must be in [1, kMaxPasses]");
    }
    std::uint64_t cap = kMaxPasses;
    if (node_budget.has_value()) {
        if (nodes_per_pass == 0) {
            throw std::invalid_argument("present_reasoner: nodes_per_pass must be at least 1 when node budget is set");
        }
        const std::uint64_t by_nodes = *node_budget / nodes_per_pass;
        cap = by_nodes < cap ? by_nodes : cap;
    }
    if (time_budget_ms.has_value()) {
        if (ms_per_pass == 0) {
            throw std::invalid_argument("present_reasoner: ms_per_pass must be at least 1 when time budget is set");
        }
        const std::uint64_t by_time = *time_budget_ms / ms_per_pass;
        cap = by_time < cap ? by_time : cap;
    }
    // 1段も回せない予算でも、判断には必ず1段を回す（#414 の安全側の既定値）。
    if (cap < 1) {
        cap = 1;
    }
    const std::uint64_t passes = requested_passes < cap ? requested_passes : cap;
    return static_cast<unsigned>(passes);
}

/*
{
  "責務": { "PresentStaticReasoner": "設定を受け取り、段数の範囲を検査して推論器を作る" },
  "引数": { "config": "段数などの設定" },
  "副作用": { "設定": "内部の設定を保存する" },
  "エラー": { "std::invalid_argument": "段数が 1 未満、または kMaxPasses を超える" }
}
*/
PresentStaticReasoner::PresentStaticReasoner(PresentReasonerConfig config) : config_(config) {
    if (config_.passes < 1 || config_.passes > kMaxPasses) {
        throw std::invalid_argument("present_reasoner: passes must be in [1, kMaxPasses]");
    }
}

/*
{
  "責務": { "decide": "現在局面と合法手だけから、行動と評価を決める" },
  "処理": [
    "入力を検査する",
    "段ごとに取消の旗を見る。真なら行動を返さずに止める",
    "段数だけ静的評価と合法手の静的スコアを回す。評価値と最善行動が前段と一致した段で収束とし、そこで止める（#414 の StaticConvergence の v0 版）",
    "最後に段で得た合法手のスコアから最大のものを選ぶ（同点は先頭の行動）"
  ],
  "引数": {
    "input": "現在局面と合法手の入力",
    "cancel": "取消要求の旗。nullptr なら取消を見ない。真になったら次の段の前に止める"
  },
  "戻り値": { "decision": "行動、スコア、評価、段数の記録、停止理由、版" },
  "副作用": { "なし": "入力も推論器の状態も変更しない（取消の旗は読むだけ）" },
  "エラー": { "std::invalid_argument": "入力が合法手生成結果と一致しない" },
  "補足": [
    "#414 の Pass 2 以降の関係解析は未実装。現段階の各段は素材評価の再計算である",
    "合法手が無ければ action_index は nullopt になる",
    "取消で止めた場合は行動と候補スコアを返さない（安全側の既定値）"
  ]
}
*/
PresentDecision PresentStaticReasoner::decide(const PresentOnlyInput& input, const std::atomic<bool>* cancel) const {
    validate_present_only_input(input);

    PresentDecision decision;
    decision.pass_values.reserve(config_.passes);
    decision.pass_top_actions.reserve(config_.passes);
    decision.stop_reason = StopReason::PassLimit;
    std::vector<double> scores;
    for (unsigned pass = 1; pass <= config_.passes; ++pass) {
        if (cancel != nullptr && cancel->load()) {
            decision.stop_reason = StopReason::Cancelled;
            return decision;
        }
        const int value = static_material_value_cp(input.position);
        scores.clear();
        scores.reserve(input.legal_actions.size());
        for (const Move& action : input.legal_actions) {
            scores.push_back(action_score_cp(input.position, action));
        }
        const std::optional<std::size_t> top = best_action_index(scores);
        decision.pass_values.push_back(value);
        decision.pass_top_actions.push_back(top);
        decision.value_cp = value;
        decision.passes_run = pass;
        if (pass >= 2 &&
            is_pass_converged(decision.pass_values[pass - 2], value, decision.pass_top_actions[pass - 2], top)) {
            decision.converged = true;
            decision.stop_reason = StopReason::Converged;
            break;
        }
    }

    decision.action_scores = std::move(scores);
    decision.action_index = best_action_index(decision.action_scores);
    return decision;
}

/*
{
  "責務": { "config": "設定の読み取り専用の参照を返す" },
  "戻り値": { "config": "段数などの設定" },
  "副作用": { "なし": "状態を変更しない" }
}
*/
const PresentReasonerConfig& PresentStaticReasoner::config() const noexcept {
    return config_;
}

} // namespace kadoka::present_reasoner
