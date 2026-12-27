#include "kadoka/successor/sf_gpi_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::successor {

namespace {

/*
{
  "責務": { "piece_value": "駒種ごとの駒得の価値を返す（王は 0、成駒は成る前の金相当か角・飛の価値）" },
  "処理": ["歩 1、香 3、桂 3、銀 5、金 6、角 8、飛 10、成駒は金相当 6、馬 9、龍 12"],
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒の価値。王と空は 0" },
  "補足": ["暫定の価値表（#552）。学習で変える前提の既定値"]
}
*/
double piece_value(PieceType type) {
    switch (type) {
    case PieceType::None:
    case PieceType::King:
        return 0.0;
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
    case PieceType::Rook:
        return 10.0;
    case PieceType::Horse:
        return 9.0;
    case PieceType::Dragon:
        return 12.0;
    }
    return 0.0;
}

/*
{
  "責務": { "hand_value": "持ち駒の種類ごとの価値を返す。持ち駒は盤上の同じ駒と同じ価値とする" },
  "引数": { "index": "持ち駒の添字。歩、香、桂、銀、金、角、飛の順" },
  "戻り値": { "value": "持ち駒 1 枚の価値。範囲外は 0" }
}
*/
double hand_value(std::size_t index) {
    static constexpr PieceType kHandTypes[7] = {
        PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
        PieceType::Gold, PieceType::Bishop, PieceType::Rook,
    };
    if (index >= 7) {
        return 0.0;
    }
    return piece_value(kHandTypes[index]);
}

/*
{
  "責務": { "material_balance": "盤上と持ち駒の価値の差を、根の手番から見て返す" },
  "処理": [
    "盤上の各駒の価値を、色に応じて根の手番側は正、相手側は負で足す",
    "持ち駒も同じ符号規則で足す"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番"
  },
  "戻り値": { "balance": "根の手番側の駒得。根側が多ければ正" }
}
*/
double material_balance(const Position& position, Color root) {
    double balance = 0.0;
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const double value = piece_value(piece.type);
        balance += piece.color == root ? value : -value;
    }
    const Hands& hands = position.hands();
    for (std::size_t i = 0; i < hands.black.size(); ++i) {
        const double value = hand_value(i) * static_cast<double>(hands.black[i]);
        balance += root == Color::Black ? value : -value;
    }
    for (std::size_t i = 0; i < hands.white.size(); ++i) {
        const double value = hand_value(i) * static_cast<double>(hands.white[i]);
        balance += root == Color::White ? value : -value;
    }
    return balance;
}

/*
{
  "責務": { "multiply": "行列と特徴量の積 M φ を返す" },
  "引数": {
    "matrix": "成功特徴量モデル M",
    "phi": "局面特徴量 φ"
  },
  "戻り値": { "psi": "成功特徴量 ψ = M φ" }
}
*/
FeatureVector multiply(const PolicyMatrix& matrix, const FeatureVector& phi) {
    FeatureVector psi{};
    for (std::size_t row = 0; row < kFeatureDim; ++row) {
        double sum = 0.0;
        for (std::size_t col = 0; col < kFeatureDim; ++col) {
            sum += matrix[row][col] * phi[col];
        }
        psi[row] = sum;
    }
    return psi;
}

/*
{
  "責務": { "dot": "重みと特徴量の内積を返す" },
  "引数": {
    "weights": "報酬の重み w",
    "psi": "特徴量"
  },
  "戻り値": { "value": "内積 w · ψ" }
}
*/
double dot(const FeatureVector& weights, const FeatureVector& psi) {
    double sum = 0.0;
    for (std::size_t i = 0; i < kFeatureDim; ++i) {
        sum += weights[i] * psi[i];
    }
    return sum;
}

} // namespace

/*
{
  "責務": { "feature_vector": "根の手番から見た局面特徴量 φ を作る" },
  "処理": [
    "φ0 は駒得（盤上と持ち駒の価値の差。根の手番側が正）",
    "φ1 は相手が王手されていれば 1、そうでなければ 0",
    "φ2 は相手の合法手数を 100 で割った値（暫定の正規化、#552）"
  ],
  "引数": {
    "after": "根の手を指した後の局面。手番は相手",
    "root": "根局面の手番"
  },
  "戻り値": { "phi": "根の手番から見た特徴量" },
  "補足": ["合法手の列挙と王手判定は Core の関数だけを使う"]
}
*/
FeatureVector feature_vector(const Position& after, Color root) {
    const Color opponent = opposite(root);
    FeatureVector phi{};
    phi[0] = material_balance(after, root);
    phi[1] = is_in_check(after, opponent) ? 1.0 : 0.0;
    phi[2] = static_cast<double>(generate_legal_moves(after).size()) / 100.0;
    return phi;
}

/*
{
  "責務": { "gpi_value": "複数の policy の max により、特徴量 φ の価値を返す（Generalized Policy Improvement）" },
  "処理": [
    "policy ごとに ψ_i = M_i φ を作り、w と内積を取る",
    "内積の最大値を返す"
  ],
  "引数": {
    "config": "policy の集合と報酬の重み",
    "phi": "局面特徴量"
  },
  "戻り値": { "value": "policy 間の最大値。policy が空なら 0" }
}
*/
double gpi_value(const SuccessorFeatureGpiConfig& config, const FeatureVector& phi) {
    if (config.policies.empty()) {
        return 0.0;
    }
    double best = -std::numeric_limits<double>::infinity();
    for (const PolicyMatrix& matrix : config.policies) {
        const double value = dot(config.reward_weights, multiply(matrix, phi));
        if (value > best) {
            best = value;
        }
    }
    return best;
}

/*
{
  "責務": { "SuccessorFeatureGpiEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "policy と報酬の重み。既定値は暫定 preset（#552）" }
}
*/
SuccessorFeatureGpiEngine::SuccessorFeatureGpiEngine(SuccessorFeatureGpiConfig config) : config_(config) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_successor_features_gpi" }
}
*/
std::string SuccessorFeatureGpiEngine::name() const {
    return "pure_successor_features_gpi";
}

/*
{
  "責務": { "search": "GPI で候補手を評価し、価値が最大の合法手を返す" },
  "処理": [
    "根の終端判定が終端なら指さずに終える",
    "合法手を列挙し、先頭を fallback として最初に確保する",
    "候補を列挙順に評価する。各候補の前に中断旗・時間上限・node 上限を確かめる",
    "評価済みの候補のうち価値が最大の手を返す。同点は先に列挙された手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "time_limit は時間上限、node_limit は評価する候補数の上限。depth_limit は使わない"
  },
  "戻り値": {
    "result": "best_move は合法手。nodes は評価した候補数。score_cp は 0。info は停止理由"
  },
  "補足": ["評価が 1 件も無いまま止まった場合は fallback の先頭手を返す"]
}
*/
SearchResult SuccessorFeatureGpiEngine::search(const Position& position, const SearchLimits& limits) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    /*
    {
      "責務": "根が終端なら指す手が無いため、理由だけ返す"
    }
    */
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_successor_features_gpi stop=terminal";
        return result;
    }

    /*
    {
      "責務": "合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する"
    }
    */
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_successor_features_gpi stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = 1;

    const Color root = position.side_to_move();
    const std::optional<std::uint64_t> node_budget = limits.node_limit;
    double best_value = -std::numeric_limits<double>::infinity();
    std::size_t best_index = 0;
    std::uint64_t evaluated = 0;
    std::string stop = "complete";
    for (std::size_t index = 0; index < moves.size(); ++index) {
        /*
        {
          "責務": "各候補の前に中断旗・時間上限・node 上限を確かめる"
        }
        */
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            stop = "time_limit";
            break;
        }
        if (node_budget && evaluated >= *node_budget) {
            stop = "node_limit";
            break;
        }
        const Position after = position.after_move(moves[index]);
        const double value = gpi_value(config_, feature_vector(after, root));
        if (value > best_value) {
            best_value = value;
            best_index = index;
        }
        ++evaluated;
    }

    /*
    {
      "責務": "評価済みの候補が無ければ fallback のまま。あれば価値が最大の手を選ぶ"
    }
    */
    if (evaluated > 0) {
        result.best_move = moves[best_index];
    }
    result.nodes = evaluated;
    result.info = "pure_successor_features_gpi stop=" + stop + " evaluated=" + std::to_string(evaluated);
    return result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void SuccessorFeatureGpiEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void SuccessorFeatureGpiEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool SuccessorFeatureGpiEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::successor
