#include "kadoka/present_reasoner/present_reasoner.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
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
    "決めた値: 歩100 香350 桂400 銀550 金600 角850 飛1000 成駒600 馬1000 龍1200（#414 の初期値。設定化は後続）",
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

/*
{
  "責務": { "normalize_feature": "特徴の値を上限で割り、0以上1以下に丸める" },
  "処理": [
    "値を上限で割る",
    "0未満は0、1超は1に丸める"
  ],
  "引数": {
    "value": "正規化する値",
    "cap": "上限値（正の値）"
  },
  "戻り値": { "feature": "0以上1以下の値" },
  "副作用": { "なし": "状態を持たない" }
}
*/
double normalize_feature(double value, double cap) {
    return std::clamp(value / cap, 0.0, 1.0);
}

/*
{
  "責務": { "count_controlled_squares": "1色の利きが届く升数を数える" },
  "処理": ["81升の利きの真偽を走査し、真の数を返す"],
  "引数": { "control": "1色の81升の利き" },
  "戻り値": { "count": "利きが届く升数" },
  "副作用": { "なし": "状態を持たない" }
}
*/
int count_controlled_squares(const std::array<bool, 81>& control) {
    return static_cast<int>(std::count(control.begin(), control.end(), true));
}

/*
{
  "責務": { "smooth_state": "段ごとの固定係数の平滑化で、状態を1段進める（h_t = (1-α)h_{t-1} + αx）" },
  "処理": ["各項目について (1-α) 倍の前段の状態と α 倍の特徴を足す"],
  "引数": {
    "previous": "前段の状態 h_{t-1}（1段目は0）",
    "features": "現在局面の特徴 x"
  },
  "戻り値": { "next": "更新後の状態 h_t" },
  "副作用": { "なし": "引数は変更しない" },
  "補足": ["係数 α は kLatentAlpha（#414 仮の値 0.5）"]
}
*/
PresentFeatureVector smooth_state(const PresentFeatureVector& previous, const PresentFeatureVector& features) {
    PresentFeatureVector next{};
    for (std::size_t i = 0; i < kPresentFeatureDim; ++i) {
        next[i] = (1.0 - kLatentAlpha) * previous[i] + kLatentAlpha * features[i];
    }
    return next;
}

/*
{
  "責務": { "max_abs_diff": "2つの状態の各項目の差の絶対値の最大（L∞）を返す" },
  "処理": ["各項目の差の絶対値を求め、最大を返す"],
  "引数": {
    "lhs": "一方の状態",
    "rhs": "もう一方の状態"
  },
  "戻り値": { "delta": "最大の絶対差（L∞）" },
  "副作用": { "なし": "状態を持たない" }
}
*/
double max_abs_diff(const PresentFeatureVector& lhs, const PresentFeatureVector& rhs) {
    double delta = 0.0;
    for (std::size_t i = 0; i < kPresentFeatureDim; ++i) {
        delta = std::max(delta, std::abs(lhs[i] - rhs[i]));
    }
    return delta;
}

} // namespace

/*
{
  "責務": { "encode_present_features": "現在局面から固定次元の特徴ベクトルを作る（重みは使わない）" },
  "処理": [
    "extract_features で両色の盤面特徴量を得る",
    "手番側の9項目（盤上の駒価値、持駒の価値、利きの升数、擬似合法手数、合法手数、玉の危険度、敵の利きに入る駒数、成り駒数、歩の無い筋数）を並べる",
    "相手側の同じ9項目を並べる",
    "末尾に両色の攻撃の辺の数を置く",
    "各項目を上限値で割り、0〜1 に丸める"
  ],
  "引数": { "position": "特徴を作る現在局面。読み取りだけを行う" },
  "戻り値": { "features": "次元 kPresentFeatureDim の正規化済み特徴ベクトル" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": [
    "後続局面は作らない。手番は色ごとに付け替えて数えるため、引数の手番は結果の並びに影響しない",
    "上限値は利きの升数81、手数100、玉の危険度18、敵の利きに入る駒数40、成り駒数4、歩の無い筋数9、攻撃の辺40、駒価値2000（#414 仮の値）",
    "駒価値は extract_features の単位（歩=1）のまま上限 2000 で割る。単位の統一は後続の決定（#414）"
  ]
}
*/
PresentFeatureVector encode_present_features(const Position& position) {
    constexpr double kCapSquares = 81.0;     // #414 仮の上限: 利きの升数
    constexpr double kCapMoves = 100.0;      // #414 仮の上限: 手数
    constexpr double kCapKingDanger = 18.0;  // #414 仮の上限: 玉の危険度
    constexpr double kCapThreatened = 40.0;  // #414 仮の上限: 敵の利きに入る駒数
    constexpr double kCapPromoted = 4.0;     // #414 仮の上限: 成り駒数
    constexpr double kCapFiles = 9.0;        // #414 仮の上限: 歩の無い筋数
    constexpr double kCapEdges = 40.0;       // #414 仮の上限: 攻撃の辺
    constexpr double kCapMaterial = 2000.0;  // #414 仮の上限: 駒価値

    const dynamic_machine::PositionFeatures features = dynamic_machine::extract_features(position);
    const std::size_t side = position.side_to_move() == Color::Black ? 0 : 1;
    const std::size_t opponent = 1 - side;

    PresentFeatureVector encoded{};
    std::size_t index = 0;
    for (const std::size_t color : {side, opponent}) {
        encoded[index++] = normalize_feature(features.material_on_board[color], kCapMaterial);
        encoded[index++] = normalize_feature(features.material_in_hand[color], kCapMaterial);
        encoded[index++] = normalize_feature(count_controlled_squares(features.control[color]), kCapSquares);
        encoded[index++] = normalize_feature(features.pseudo_mobility[color], kCapMoves);
        encoded[index++] = normalize_feature(features.legal_moves[color], kCapMoves);
        encoded[index++] = normalize_feature(features.king_danger[color], kCapKingDanger);
        encoded[index++] = normalize_feature(features.threatened_pieces[color], kCapThreatened);
        encoded[index++] = normalize_feature(features.promoted_pieces[color], kCapPromoted);
        encoded[index++] = normalize_feature(features.open_files[color], kCapFiles);
    }
    encoded[index] = normalize_feature(features.attack_edges, kCapEdges);
    return encoded;
}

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
    "入力を検査し、現在局面の特徴ベクトルを作る",
    "段ごとに取消の旗を見る。真なら行動を返さずに止める",
    "段ごとに状態を h_t = (1-α)h_{t-1} + αx で進め、前段との L∞ 差を求める",
    "段ごとに静的評価と合法手の静的スコアを求め、最善行動を記録する",
    "評価値と最善行動が前段と一致し、かつ差が ε 以下の段で収束とし、そこで止める（#414 の StaticConvergence）",
    "段数の上限に達したら止める。最後に合法手のスコアから最大のものを選ぶ（同点は先頭の行動）",
    "静的評価の回数を、実行段数と合法手数の積として記録する"
  ],
  "引数": {
    "input": "現在局面と合法手の入力",
    "cancel": "取消要求の旗。nullptr なら取消を見ない。真になったら次の段の前に止める"
  },
  "戻り値": { "decision": "行動、スコア、評価、段数の記録、停止理由、版" },
  "副作用": { "なし": "入力も推論器の状態も変更しない（取消の旗は読むだけ）" },
  "エラー": { "std::invalid_argument": "入力が合法手生成結果と一致しない" },
  "補足": [
    "#414 の Pass 2 以降の関係解析は未実装。段の評価は素材評価と利得の再計算である",
    "潜在状態 h は収束の判定だけに使い、評価値と最善行動は変えない",
    "合法手が無ければ action_index は nullopt になる",
    "取消で止めた場合は行動と候補スコアを返さず、静的評価の回数は 0 になる（安全側の既定値）"
  ]
}
*/
PresentDecision PresentStaticReasoner::decide(const PresentOnlyInput& input, const std::atomic<bool>* cancel) const {
    validate_present_only_input(input);
    const PresentFeatureVector features = encode_present_features(input.position);

    PresentDecision decision;
    decision.pass_values.reserve(config_.passes);
    decision.pass_top_actions.reserve(config_.passes);
    decision.pass_latent_deltas.reserve(config_.passes);
    decision.stop_reason = StopReason::PassLimit;
    std::vector<double> scores;
    PresentFeatureVector state{}; // h_0 = 0
    for (unsigned pass = 1; pass <= config_.passes; ++pass) {
        if (cancel != nullptr && cancel->load()) {
            decision.stop_reason = StopReason::Cancelled;
            return decision;
        }
        const PresentFeatureVector next = smooth_state(state, features);
        const double delta = max_abs_diff(next, state);
        state = next;

        const int value = static_material_value_cp(input.position);
        scores.clear();
        scores.reserve(input.legal_actions.size());
        for (const Move& action : input.legal_actions) {
            scores.push_back(action_score_cp(input.position, action));
        }
        const std::optional<std::size_t> top = best_action_index(scores);
        decision.pass_values.push_back(value);
        decision.pass_top_actions.push_back(top);
        decision.pass_latent_deltas.push_back(delta);
        decision.value_cp = value;
        decision.passes_run = pass;
        if (pass >= 2 && decision.pass_values[pass - 2] == value && decision.pass_top_actions[pass - 2] == top &&
            delta <= kLatentEpsilon) {
            decision.converged = true;
            decision.stop_reason = StopReason::Converged;
            break;
        }
    }
    decision.static_evaluations = static_cast<std::size_t>(decision.passes_run) * input.legal_actions.size();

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
