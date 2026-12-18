#include "kadoka/world_model/world_model.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::world_model {

namespace {

using shogi::Color;
using shogi::Piece;
using shogi::PieceType;
using shogi::Square;

// 保存形式の先頭行です。形式が変わったら版を上げます。
constexpr std::string_view kWeightsHeader = "mada-nai-sekai-weights v1";

/*
{
  "責務": { "piece_points": "駒の種類を簡易な駒点（歩1点）に変換する" },
  "処理": ["種類ごとの点を返す（玉は0点）"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "points": "駒点。取る駒の事前知識と材料の集計に使う" },
  "補足": ["簡易表。学習後の評価で置き換える余地がある（#301）"]
}
*/
double piece_points(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1.0;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3.0;
    case PieceType::Silver:
        return 5.0;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6.0;
    case PieceType::Bishop:
        return 8.0;
    case PieceType::Horse:
        return 9.0;
    case PieceType::Rook:
        return 10.0;
    case PieceType::Dragon:
        return 12.0;
    case PieceType::King:
    case PieceType::None:
        return 0.0;
    }
    return 0.0;
}

/*
{
  "責務": { "hand_points": "持ち駒の点を色ごとに合計する" },
  "処理": ["持ち駒の7種を順に点へ変換して足す"],
  "引数": { "counts": "持ち駒の枚数（歩から飛まで）" },
  "戻り値": { "points": "持ち駒の点の合計" }
}
*/
double hand_points(const std::array<std::uint8_t, 7>& counts) {
    double total = 0.0;
    for (std::size_t index = 0; index < counts.size(); ++index) {
        total += piece_points(static_cast<PieceType>(index + 1)) * counts[index];
    }
    return total;
}

/*
{
  "責務": { "clamp_unit": "値を区間 [lo, hi] に収める" },
  "引数": { "value": "収める値", "lo": "下限", "hi": "上限" },
  "戻り値": { "clamped": "区間内に収めた値" }
}
*/
double clamp_unit(double value, double lo, double hi) {
    return std::min(hi, std::max(lo, value));
}

/*
{
  "責務": { "find_king": "指定色の玉の位置を、正規化した筋と段（0から1）で返す" },
  "処理": ["盤の81マスを走査する", "玉が見つかれば筋と段を0から1へ正規化する", "見つからなければ中央の0.5を返す"],
  "引数": { "position": "局面", "color": "玉の色" },
  "戻り値": { "file": "筋の正規化値", "rank": "段の正規化値" }
}
*/
std::pair<double, double> find_king(const Position& position, Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color) {
                return {static_cast<double>(file - 1) / 8.0, static_cast<double>(rank - 1) / 8.0};
            }
        }
    }
    // 玉がない局面は通常ありえないが、中央の値で埋めて計算を続ける
    return {0.5, 0.5};
}

/*
{
  "責務": { "material_balance": "先手の駒点から後手の駒点を引いた値を返す（盤上の駒のみ）" },
  "処理": ["盤の81マスを走査する", "先手の駒点を足し、後手の駒点を引く"],
  "引数": { "position": "局面" },
  "戻り値": { "balance": "先手視点の盤上の駒点の差（点）" }
}
*/
double material_balance(const Position& position) {
    double balance = 0.0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const double points = piece_points(piece.type);
            balance += piece.color == Color::Black ? points : -points;
        }
    }
    return balance;
}

/*
{
  "責務": { "latent_distance": "2つの潜在状態の距離（ユークリッド）を返す" },
  "引数": { "lhs": "一方の潜在状態", "rhs": "もう一方の潜在状態" },
  "戻り値": { "distance": "各次元の差の二乗和の平方根" }
}
*/
double latent_distance(const Latent& lhs, const Latent& rhs) {
    double sum = 0.0;
    for (std::size_t index = 0; index < kLatentDim; ++index) {
        const double diff = lhs[index] - rhs[index];
        sum += diff * diff;
    }
    return std::sqrt(sum);
}

/*
{
  "責務": { "format_double": "実数を17桁の文字列にする（保存と hash 用）" },
  "引数": { "value": "変換する実数" },
  "戻り値": { "text": "17桁の表記" }
}
*/
std::string format_double(double value) {
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

/*
{
  "責務": { "is_ascii_token": "ASCII の英数字と _ - . だけからなる空でない文字列か判定する" },
  "引数": { "value": "判定する文字列" },
  "戻り値": { "token": "識別子として使えれば true" }
}
*/
bool is_ascii_token(std::string_view value) {
    if (value.empty()) {
        return false;
    }
    for (char character : value) {
        const bool ok = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                        (character >= '0' && character <= '9') || character == '_' || character == '-' ||
                        character == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "parse_values": "保存形式の1行から名前・件数・数値の列を読む" },
  "処理": ["行を空白で分ける", "名前が期待どおりか調べる", "件数と数値の個数が一致するか調べる", "数値を実数にする"],
  "引数": { "line": "1行", "name": "期待する名前", "count": "期待する件数" },
  "戻り値": { "values": "読んだ数値の列" },
  "エラー": { "std::invalid_argument": "名前・件数・数値が不正な場合" }
}
*/
std::vector<double> parse_values(const std::string& line, std::string_view name, std::size_t count) {
    std::istringstream in(line);
    std::string token;
    in >> token;
    if (token != name) {
        throw std::invalid_argument("weights line name mismatch: " + std::string(name));
    }
    std::size_t declared = 0;
    if (!(in >> declared) || declared != count) {
        throw std::invalid_argument("weights line count mismatch: " + std::string(name));
    }
    std::vector<double> values;
    values.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        double value = 0.0;
        if (!(in >> value) || !std::isfinite(value)) {
            throw std::invalid_argument("weights value is invalid: " + std::string(name));
        }
        values.push_back(value);
    }
    if (in >> token) {
        throw std::invalid_argument("weights line has extra values: " + std::string(name));
    }
    return values;
}

/*
{
  "責務": { "append_values": "名前と数値の列を保存形式の1行にして追記する" },
  "引数": { "out": "出力先", "name": "行の名前", "values": "数値の列" },
  "副作用": { "out": "1行を追記する" }
}
*/
void append_values(std::ostringstream& out, std::string_view name, const std::vector<double>& values) {
    out << name << ' ' << values.size();
    for (double value : values) {
        out << ' ' << format_double(value);
    }
    out << '\n';
}

} // namespace

std::string_view profile_name(ModelProfile profile) noexcept {
    switch (profile) {
    case ModelProfile::standard:
        return "standard";
    case ModelProfile::strong:
        return "strong";
    case ModelProfile::experimental:
        return "experimental";
    }
    return "invalid";
}

std::string ModelWeights::to_text() const {
    std::ostringstream out;
    out << kWeightsHeader << '\n';
    append_values(out, "dynamics", std::vector<double>(dynamics.begin(), dynamics.end()));
    append_values(out, "reward", std::vector<double>(reward.begin(), reward.end()));
    append_values(out, "reward_bias", {reward_bias});
    append_values(out, "value", std::vector<double>(value.begin(), value.end()));
    append_values(out, "value_bias", {value_bias});
    append_values(out, "policy", std::vector<double>(policy.begin(), policy.end()));
    return out.str();
}

ModelWeights ModelWeights::from_text(std::string_view text) {
    std::vector<std::string> lines;
    std::string current;
    for (char character : text) {
        if (character == '\n') {
            lines.push_back(current);
            current.clear();
        } else {
            current.push_back(character);
        }
    }
    if (!current.empty()) {
        // 末尾が改行で終わらない形式は拒否する
        throw std::invalid_argument("weights text must end with a newline");
    }
    if (lines.size() != 7 || lines[0] != kWeightsHeader) {
        throw std::invalid_argument("weights header or line count is invalid");
    }
    ModelWeights weights;
    const auto dyn = parse_values(lines[1], "dynamics", kLatentDim * kJointDim);
    std::copy(dyn.begin(), dyn.end(), weights.dynamics.begin());
    const auto rew = parse_values(lines[2], "reward", kJointDim);
    std::copy(rew.begin(), rew.end(), weights.reward.begin());
    weights.reward_bias = parse_values(lines[3], "reward_bias", 1).front();
    const auto val = parse_values(lines[4], "value", kLatentDim);
    std::copy(val.begin(), val.end(), weights.value.begin());
    weights.value_bias = parse_values(lines[5], "value_bias", 1).front();
    const auto pol = parse_values(lines[6], "policy", kJointDim);
    std::copy(pol.begin(), pol.end(), weights.policy.begin());
    return weights;
}

bool ModelWeights::is_untrained() const noexcept {
    const auto all_zero = [](const auto& values) {
        return std::all_of(values.begin(), values.end(), [](double value) { return value == 0.0; });
    };
    return all_zero(dynamics) && all_zero(reward) && reward_bias == 0.0 && all_zero(value) && value_bias == 0.0 &&
           all_zero(policy);
}

LatentWorldModel::LatentWorldModel(ModelWeights weights) : weights_(std::move(weights)) {}

const ModelWeights& LatentWorldModel::weights() const noexcept {
    return weights_;
}

Latent LatentWorldModel::encode(const Position& position) const {
    Latent latent{};
    const Color mover = position.side_to_move();

    // 駒得と持ち駒差を先手視点で、材料の単位（点 / 40）にする
    latent[0] = material_balance(position) / kMaterialScale;
    latent[1] = (hand_points(position.hands().black) - hand_points(position.hands().white)) / kMaterialScale;

    const auto [black_file, black_rank] = find_king(position, Color::Black);
    const auto [white_file, white_rank] = find_king(position, Color::White);
    latent[2] = black_file;
    latent[3] = black_rank;
    latent[4] = white_file;
    latent[5] = white_rank;

    // 手番の符号（先手番 +1、後手番 -1）
    latent[6] = mover == Color::Black ? 1.0 : -1.0;
    // 合法手数は規則で数える。100手を1.0とし、極端な値は2.0で止める
    const double legal = static_cast<double>(shogi::generate_legal_moves(position).size());
    latent[7] = clamp_unit(legal / 100.0, 0.0, 2.0);
    return latent;
}

ActionFeatures LatentWorldModel::action_features(const Position& position, const Move& move) {
    ActionFeatures action{};
    action[0] = move.is_drop() ? 1.0 : 0.0;
    action[1] = move.promote ? 1.0 : 0.0;

    if (move.is_drop()) {
        // 打つ駒の点（持ち駒から盤へ移る）
        action[3] = piece_points(move.drop_piece) / kMaterialScale;
        action[2] = 0.0;
        return action;
    }
    const Piece& moved = position.at(*move.from);
    const Piece& target = position.at(move.to);
    // 取る駒は相手の駒だけを数える（自駒の上へは行けないため通常は相手の駒）
    if (!target.empty() && target.color != moved.color) {
        action[2] = piece_points(target.type) / kMaterialScale;
    } else {
        action[2] = 0.0;
    }
    action[3] = piece_points(moved.type) / kMaterialScale;
    return action;
}

Latent LatentWorldModel::transition(const Latent& latent, const ActionFeatures& action) const {
    Latent next{};
    const double side = latent[6];
    const bool drop = action[0] > 0.5;

    // 構造的な更新: 取った駒は動く側の持ち駒になり、相手の盤上の駒が減る
    // 打ちは持ち駒から盤へ移るため、材料と持ち駒の差を反対に動かす
    next[0] = latent[0] + side * (action[2] + (drop ? action[3] : 0.0));
    next[1] = latent[1] + side * (action[2] - (drop ? action[3] : 0.0));
    // 玉の位置は指し手の特徴量に含まれないため、構造的には変えない（残差で補正する）
    next[2] = latent[2];
    next[3] = latent[3];
    next[4] = latent[4];
    next[5] = latent[5];
    // 手番は必ず反転する（実局面の規則）
    next[6] = -latent[6];
    next[7] = latent[7];

    // 残差: 結合ベクトル [潜在状態, 指し手] との積を足す
    std::array<double, kJointDim> joint{};
    std::copy(latent.begin(), latent.end(), joint.begin());
    std::copy(action.begin(), action.end(), joint.begin() + static_cast<std::ptrdiff_t>(kLatentDim));
    for (std::size_t row = 0; row < kLatentDim; ++row) {
        double residual = 0.0;
        for (std::size_t column = 0; column < kJointDim; ++column) {
            residual += weights_.dynamics[row * kJointDim + column] * joint[column];
        }
        next[row] += residual;
    }
    return next;
}

double LatentWorldModel::reward(const Latent& latent, const ActionFeatures& action) const {
    std::array<double, kJointDim> joint{};
    std::copy(latent.begin(), latent.end(), joint.begin());
    std::copy(action.begin(), action.end(), joint.begin() + static_cast<std::ptrdiff_t>(kLatentDim));
    double residual = weights_.reward_bias;
    for (std::size_t index = 0; index < kJointDim; ++index) {
        residual += weights_.reward[index] * joint[index];
    }
    // 取った駒の点は規則で分かるため、事前知識として足す
    return action[2] + residual;
}

double LatentWorldModel::value(const Latent& latent) const {
    // 先手視点の駒得を事前知識にし、学習残差を足す
    double absolute = latent[0] + weights_.value_bias;
    for (std::size_t index = 0; index < kLatentDim; ++index) {
        absolute += weights_.value[index] * latent[index];
    }
    // 手番側の視点へ変える
    return latent[6] * absolute;
}

double LatentWorldModel::policy_logit(const Latent& latent, const ActionFeatures& action) const {
    std::array<double, kJointDim> joint{};
    std::copy(latent.begin(), latent.end(), joint.begin());
    std::copy(action.begin(), action.end(), joint.begin() + static_cast<std::ptrdiff_t>(kLatentDim));
    double logit = 0.0;
    for (std::size_t index = 0; index < kJointDim; ++index) {
        logit += weights_.policy[index] * joint[index];
    }
    return logit;
}

unsigned profile_max_horizon(ModelProfile profile) noexcept {
    switch (profile) {
    case ModelProfile::standard:
        return 1;
    case ModelProfile::strong:
        return 2;
    case ModelProfile::experimental:
        return 3;
    }
    return 1;
}

unsigned profile_default_horizon(ModelProfile profile) noexcept {
    // 既定の段数は構成の上限と同じにする（#301 暫定）
    return profile_max_horizon(profile);
}

double profile_policy_weight(ModelProfile profile) noexcept {
    switch (profile) {
    case ModelProfile::standard:
        // 基準線の standard は方策を使わない
        return 0.0;
    case ModelProfile::strong:
    case ModelProfile::experimental:
        // 方策の事前分布の重み（#301 仮の値。学習後に実測して決める）
        return 0.01;
    }
    return 0.0;
}

namespace {

/*
{
  "責務": { "SearchControl": "計画中の停止要求（時間・取消）と評価した局面数を共有する" },
  "フィールド": {
    "deadline": "打ち切り時刻。無ければ無制限",
    "cancel": "取消フラグ。空なら取消しない",
    "stopped": "停止が要求されたか",
    "reason": "停止理由（time_limit か cancelled）",
    "nodes": "評価した局面の数"
  }
}
*/
struct SearchControl {
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel{nullptr};
    bool stopped{false};
    std::string reason{};
    std::uint64_t nodes{0};

    /*
    {
      "責務": { "should_stop": "停止の要求を確かめ、要求があれば stopped を立てる" },
      "処理": ["停止済みなら true", "取消フラグを見る", "時刻を見る"],
      "戻り値": { "stop": "停止するなら true" }
    }
    */
    bool should_stop() {
        if (stopped) {
            return true;
        }
        // 取消を時間より先に確かめる（理由を正しく残すため）
        if (cancel != nullptr && cancel->load()) {
            stopped = true;
            reason = "cancelled";
            return true;
        }
        if (deadline.has_value() && std::chrono::steady_clock::now() >= *deadline) {
            stopped = true;
            reason = "time_limit";
            return true;
        }
        return false;
    }
};

// 相互再帰のため先に宣言します。
double negamax_value(const LatentWorldModel& model, const Position& position, const Latent& latent, unsigned depth,
                     const PlanOptions& options, SearchControl& control);

/*
{
  "責務": { "score_move": "指し手1つを、動く側の視点で点数化する（報酬・方策の事前分布・相手の評価の割引）" },
  "処理": [
    "指した後の局面を規則で作り、終局なら勝ち負けの点を返す",
    "報酬と方策の事前分布を潜在モデルで計算する",
    "遷移で次の潜在状態を予測し、相手の評価を段数を1つ減らして求める",
    "停止要求が出ていれば無効の点（nullopt）を返す"
  ],
  "引数": {
    "model": "潜在モデル",
    "position": "指す前の実局面",
    "latent": "指す前の潜在状態",
    "move": "合法手",
    "depth": "この手を含めて残りの段数",
    "options": "割引と方策の重み",
    "control": "停止要求と集計"
  },
  "戻り値": { "score": "動く側の視点の点数。停止した場合は nullopt" }
}
*/
std::optional<double> score_move(const LatentWorldModel& model, const Position& position, const Latent& latent,
                                 const Move& move, unsigned depth, const PlanOptions& options, SearchControl& control) {
    control.nodes++;
    const Position next = position.after_move(move);
    // 終局は規則で判定する（モデルの予測に任せない）
    const auto terminal = shogi::adjudicate_terminal_position(next);
    const shogi::Color mover = position.side_to_move();
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        if (terminal.winner.has_value() && *terminal.winner == mover) {
            return kTerminalScore;
        }
        if (terminal.loser.has_value() && *terminal.loser == mover) {
            return -kTerminalScore;
        }
        return 0.0;
    }

    const ActionFeatures action = LatentWorldModel::action_features(position, move);
    const double reward = model.reward(latent, action);
    const double prior = options.policy_weight * model.policy_logit(latent, action);
    const Latent predicted = model.transition(latent, action);
    // 相手の評価は相手の視点なので、割り引いて引く
    const double child = negamax_value(model, next, predicted, depth - 1, options, control);
    if (control.stopped) {
        return std::nullopt;
    }
    return reward + prior - options.discount * child;
}

/*
{
  "責務": { "negamax_value": "局面の評価を手番側の視点で、残りの段数まで読んで返す" },
  "処理": [
    "段数が0か停止要求があれば、潜在モデルの評価を返す",
    "合法手を列挙し、各手を score_move で点数化する",
    "最大の点数を返す"
  ],
  "引数": {
    "model": "潜在モデル",
    "position": "実局面",
    "latent": "潜在状態",
    "depth": "残りの段数",
    "options": "割引と方策の重み",
    "control": "停止要求と集計"
  },
  "戻り値": { "value": "手番側の視点の評価" }
}
*/
double negamax_value(const LatentWorldModel& model, const Position& position, const Latent& latent, unsigned depth,
                     const PlanOptions& options, SearchControl& control) {
    if (depth == 0 || control.should_stop()) {
        return model.value(latent);
    }
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    // 指せる手が無い局面は、呼び出し側が終局として扱うはずの場合（念のため負けとする）
    if (legal.empty()) {
        return -kTerminalScore;
    }
    bool has_best = false;
    double best = 0.0;
    for (const Move& move : legal) {
        const auto score = score_move(model, position, latent, move, depth, options, control);
        if (!score.has_value()) {
            // 途中で止まったら、この局面の評価は潜在モデルの評価で代用する（呼び出し側は採用しない）
            return model.value(latent);
        }
        if (!has_best || *score > best) {
            has_best = true;
            best = *score;
        }
    }
    return best;
}

} // namespace

PlanResult plan_root(const LatentWorldModel& model, const Position& position, const PlanOptions& options) {
    PlanResult result{};
    // 段数は1以上にする（0 は1段として扱う）
    result.trace.horizon = std::max(1U, options.horizon);

    // 根が終局なら計画せず停止する（規則で判定する）
    if (shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing) {
        result.trace.stop_reason = "terminal_root";
        return result;
    }

    // 合法根手だけを対象にする（列挙の順序で同点を決める）
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    result.trace.legal_moves = legal.size();
    if (legal.empty()) {
        result.trace.stop_reason = "no_candidates";
        return result;
    }

    // 予算は評価する根手数。少なくとも1手は評価の対象にする（投了しないため）
    std::size_t limit = legal.size();
    if (options.node_limit.has_value()) {
        const auto capped = static_cast<std::size_t>(
            std::min<std::uint64_t>(*options.node_limit, static_cast<std::uint64_t>(legal.size())));
        limit = std::max<std::size_t>(1, capped);
    }

    SearchControl control{};
    control.cancel = options.cancel;
    if (options.time_limit.has_value()) {
        control.deadline = std::chrono::steady_clock::now() + *options.time_limit;
    }

    const Latent root = model.encode(position);
    bool has_best = false;
    double best_score = 0.0;
    std::optional<Move> best_move{};
    std::size_t completed = 0;

    for (std::size_t index = 0; index < limit; ++index) {
        if (control.should_stop()) {
            break;
        }
        const auto score = score_move(model, position, root, legal[index], result.trace.horizon, options, control);
        // 途中で止まった根手は採用しない（不完全な点数で選ばない）
        if (!score.has_value()) {
            break;
        }
        ++completed;
        // 同点は先に列挙された手を残す（厳密に大きい時だけ置き換える）
        if (!has_best || *score > best_score) {
            has_best = true;
            best_score = *score;
            best_move = legal[index];
        }
    }

    result.trace.evaluated = completed;
    result.trace.nodes = control.nodes;
    if (control.stopped) {
        result.trace.stop_reason = control.reason;
    } else if (limit < legal.size()) {
        result.trace.stop_reason = "node_limit";
    } else {
        result.trace.stop_reason = "completed";
    }

    if (!has_best) {
        // 停止で完了した根手が無い場合は、最初の合法手を点数0で返す（投了しない）
        best_move = legal.front();
        best_score = 0.0;
    }
    result.best = best_move;
    result.score = best_score;
    return result;
}

std::map<std::string, std::string> planner_config_map(const OfficialAiDefinition& definition) {
    return {
        {"profile", std::string(profile_name(definition.profile))},
        {"horizon", std::to_string(definition.horizon)},
        {"discount", format_double(definition.discount)},
        {"policy_weight", format_double(definition.policy_weight)},
    };
}

OfficialAiDefinition make_definition(const LatentWorldModel& model, ModelProfile profile) {
    OfficialAiDefinition definition{};
    definition.profile = profile;
    definition.horizon = profile_default_horizon(profile);
    definition.policy_weight = profile_policy_weight(profile);
    // 重みが未学習か、学習済みかを状態として残す
    definition.training_state = model.weights().is_untrained() ? "untrained" : "loaded";
    definition.weights_hash = kadoka::best::compute_config_hash({{"weights", model.weights().to_text()}});
    return definition;
}

std::vector<std::string> validate_definition(const OfficialAiDefinition& definition) {
    std::vector<std::string> errors;
    if (!is_ascii_token(definition.id)) {
        errors.emplace_back("id must be a non-empty ASCII token");
    }
    if (!is_ascii_token(definition.version)) {
        errors.emplace_back("version must be a non-empty ASCII token");
    }
    if (!is_ascii_token(definition.representation_version) || !is_ascii_token(definition.dynamics_version) ||
        !is_ascii_token(definition.prediction_version)) {
        errors.emplace_back("component versions must be non-empty ASCII tokens");
    }
    if (profile_name(definition.profile) == "invalid") {
        errors.emplace_back("profile is unknown");
    }
    if (!std::isfinite(definition.discount) || definition.discount < 0.0 || definition.discount > 1.0) {
        errors.emplace_back("discount must be a finite value in [0, 1]");
    }
    // 段数は1以上で、構成の上限以下にする（構成ごとの重さで決める）
    if (definition.horizon < 1 || definition.horizon > profile_max_horizon(definition.profile)) {
        errors.emplace_back("horizon must be between 1 and the profile maximum");
    }
    if (!std::isfinite(definition.policy_weight) || definition.policy_weight < 0.0) {
        errors.emplace_back("policy_weight must be a finite value of 0 or more");
    }
    if (definition.training_state != "untrained" && definition.training_state != "loaded") {
        errors.emplace_back("training_state must be untrained or loaded");
    }
    if (definition.preset_dependency != "none") {
        // 公式AIは汎用 preset に依存しない（PRESET_CONTRACT_V1 と分離する）
        errors.emplace_back("official AI must not depend on a generic preset");
    }
    return errors;
}

std::string definition_identity(const OfficialAiDefinition& definition) {
    const auto errors = validate_definition(definition);
    if (!errors.empty()) {
        throw std::invalid_argument("invalid official AI definition: " + errors.front());
    }
    const std::map<std::string, std::string> config = {
        {"name", definition.name},
        {"id", definition.id},
        {"version", definition.version},
        {"profile", std::string(profile_name(definition.profile))},
        {"representation_version", definition.representation_version},
        {"dynamics_version", definition.dynamics_version},
        {"prediction_version", definition.prediction_version},
        {"discount", format_double(definition.discount)},
        {"horizon", std::to_string(definition.horizon)},
        {"policy_weight", format_double(definition.policy_weight)},
        {"training_state", definition.training_state},
        {"weights_hash", definition.weights_hash},
        {"preset_dependency", definition.preset_dependency},
    };
    return kadoka::best::compute_config_hash(config);
}

WorldModelEngine::WorldModelEngine(OfficialAiDefinition definition, LatentWorldModel model)
    : definition_(std::move(definition)), model_(std::move(model)) {
    identity_ = definition_identity(definition_);
    // 定義の重み hash が渡されたモデルと一致するか確かめる（取り違えを防ぐ）
    const std::string expected = kadoka::best::compute_config_hash({{"weights", model_.weights().to_text()}});
    if (definition_.weights_hash != expected) {
        throw std::invalid_argument("official AI definition does not match the model weights");
    }
}

std::string WorldModelEngine::name() const {
    return definition_.name;
}

shogi::SearchResult WorldModelEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    // 前回の取消要求を下ろしてから探索する
    cancel_.store(false);

    PlanOptions options{};
    options.discount = definition_.discount;
    options.policy_weight = definition_.policy_weight;
    options.node_limit = limits.node_limit;
    options.time_limit = limits.time_limit;
    options.cancel = &cancel_;
    // 段数は要求があれば使い、構成の上限と1以上の範囲に収める。無ければ定義の段数
    options.horizon = definition_.horizon;
    if (limits.depth_limit.has_value()) {
        const unsigned requested = std::max(1U, *limits.depth_limit);
        options.horizon = std::min(requested, profile_max_horizon(definition_.profile));
    }

    const PlanResult plan = plan_root(model_, position, options);

    shogi::SearchResult result{};
    result.nodes = plan.trace.nodes;
    result.depth = plan.trace.horizon;
    // 点数は1点を100cpとして丸め、極端な値は int32 の範囲に収める
    const double centipawns = std::round(plan.score * kMaterialScale * 100.0);
    const double clamped = std::clamp(centipawns, -1.0e8, 1.0e8);
    result.score_cp = static_cast<std::int32_t>(clamped);
    if (plan.best.has_value()) {
        result.best_move = *plan.best;
        result.action = shogi::EngineAction::Move;
    } else {
        // 候補が無い（終局済みなど）場合は投了を返す
        result.action = shogi::EngineAction::Resign;
    }
    std::ostringstream info;
    info << "{\"stop\":\"" << plan.trace.stop_reason << "\",\"legal\":" << plan.trace.legal_moves
         << ",\"evaluated\":" << plan.trace.evaluated << ",\"horizon\":" << plan.trace.horizon
         << ",\"nodes\":" << plan.trace.nodes << ",\"identity\":\"" << identity_ << "\"}";
    result.info = info.str();
    return result;
}

void WorldModelEngine::request_cancel() noexcept {
    cancel_.store(true);
}

const OfficialAiDefinition& WorldModelEngine::definition() const noexcept {
    return definition_;
}

std::vector<DriftStep> measure_drift(const LatentWorldModel& model, const Position& start,
                                     std::span<const std::string> usi_moves) {
    std::vector<DriftStep> steps;
    steps.reserve(usi_moves.size());
    Position real = start;
    // 連鎖誤差は、開始局面の潜在状態から予測だけで進める
    Latent chain = model.encode(start);
    for (std::size_t index = 0; index < usi_moves.size(); ++index) {
        const auto move = shogi::move_from_usi(real, usi_moves[index]);
        if (!move.has_value()) {
            throw std::invalid_argument("drift move is not legal: " + usi_moves[index]);
        }
        const ActionFeatures action = LatentWorldModel::action_features(real, *move);
        const Latent real_latent = model.encode(real);
        const Position next = real.after_move(*move);
        const Latent actual_next = model.encode(next);

        // 1手誤差: 実際の潜在状態から1手だけ予測する
        const Latent one_step = model.transition(real_latent, action);
        // 連鎖誤差: 予測を次の手へ引き継ぐ
        chain = model.transition(chain, action);

        DriftStep step{};
        step.step = index + 1;
        step.one_step_error = latent_distance(one_step, actual_next);
        step.k_step_error = latent_distance(chain, actual_next);
        steps.push_back(step);
        real = next;
    }
    return steps;
}

kadoka::best::ParticipantId register_official_ai(kadoka::best::ParticipantRegistry& registry,
                                                 const OfficialAiDefinition& definition) {
    const auto errors = validate_definition(definition);
    if (!errors.empty()) {
        throw std::invalid_argument("invalid official AI definition: " + errors.front());
    }
    kadoka::best::Participant participant{};
    // 公式AIは学習済みモデルを持つため、実験系の個体として登録する（分類は未確定、#301）
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "world_model";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = definition.id;
    participant.model_version = definition.version;
    participant.search_config_hash = kadoka::best::compute_config_hash(planner_config_map(definition));
    // Orchestrator は未定義のため、直接探索の設定として登録する（#301）
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"orchestrator", "direct"}});
    // 時間管理は未統合のため、時間制御なしとして登録する（#301）
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_limit", "unused"}});
    participant.id = kadoka::best::participant_id(participant);
    const kadoka::best::ParticipantId id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

} // namespace kadoka::world_model
