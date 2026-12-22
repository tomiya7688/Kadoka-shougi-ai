#include "kadoka/maze/maze_entrance.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::maze {
namespace {

// 勝ち・負け（詰みを含む）を表す評価値。材料差の通常の範囲より十分大きい
constexpr double kWinValue = 1000.0;
constexpr double kLossValue = -1000.0;

// 持駒として数える駒種（成らない駒のみ）
constexpr std::array<shogi::PieceType, 7> kHandTypes{
    shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
    shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook,
};

/*
{
  "責務": {
    "piece_value": "駒種の材料価値（歩=1）を返す"
  },
  "処理": [
    "成駒は元の駒より高い固定値を返す。王は 0"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": [
    "材料価値"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double piece_value(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 1.0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::Knight:
        return 3.0;
    case shogi::PieceType::Silver:
        return 5.0;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 6.0;
    case shogi::PieceType::Bishop:
        return 8.0;
    case shogi::PieceType::Horse:
        return 9.0;
    case shogi::PieceType::Rook:
        return 10.0;
    case shogi::PieceType::Dragon:
        return 12.0;
    case shogi::PieceType::King:
    case shogi::PieceType::None:
        return 0.0;
    }
    return 0.0;
}

/*
{
  "責務": {
    "child_value": "手後の局面を、指定した色の視点の評価値にする。詰みと投了は大きな値にする"
  },
  "処理": [
    "adjudicate_terminal_position で終局を調べる",
    "指定した色が詰まされていれば kLossValue、相手を詰ませていれば kWinValue を返す",
    "終局でなければ材料差を返す"
  ],
  "引数": {
    "child": "評価する局面",
    "mover": "評価する色",
    "mated": "指定した色が詰まされたかを受け取る出力"
  },
  "戻り値": [
    "評価値（指定した色の視点）"
  ],
  "副作用": [
    "mated に詰まされた時 true を書く"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double child_value(const shogi::Position& child, shogi::Color mover, bool& mated) {
    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(child);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        if (terminal.loser == mover) {
            mated = true;
            return kLossValue;
        }
        if (terminal.winner == mover) {
            return kWinValue;
        }
    }
    return material_diff(child, mover);
}

/*
{
  "責務": {
    "Candidate": "一つの候補手の途中経過（2手先の評価・応手ごとの評価・安全判定）を保持する"
  },
  "フィールド": {
    "move": "候補手",
    "value": "2手先の評価（相手が最も良くなる応手の評価）",
    "reply_values": "各応手の後の評価（自分の視点）",
    "worst_reply": "相手が最も良くなる応手の番号",
    "worst_after": "相手が最も良くなる応手の後の局面",
    "has_worst_after": "worst_after が有効か",
    "mated": "手後に相手の1手で詰まされるか"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct Candidate {
    shogi::Move move{};
    double value{0.0};
    std::vector<double> reply_values{};
    int worst_reply{-1};
    shogi::Position worst_after{};
    bool has_worst_after{false};
    bool mated{false};
};

/*
{
  "責務": {
    "plausible_count_low": "相手に良い応手（値が小さい側）のうち、最善から band 以内の数を数える"
  },
  "処理": [
    "最小値を best とし、best + band 以下の値を数える"
  ],
  "引数": {
    "values": "各応手の評価（自分の視点）",
    "band": "有力とみなす幅"
  },
  "戻り値": [
    "有力な応手数"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
int plausible_count_low(const std::vector<double>& values, double band) {
    if (values.empty()) {
        return 0;
    }
    const double best = *std::min_element(values.begin(), values.end());
    int count = 0;
    for (double value : values) {
        if (value <= best + band) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": {
    "plausible_count_high": "自分に良い手（値が大きい側）のうち、最善から band 以内の数を数える"
  },
  "処理": [
    "最大値を best とし、best - band 以上の値を数える"
  ],
  "引数": {
    "values": "各手の評価（自分の視点）",
    "band": "有力とみなす幅"
  },
  "戻り値": [
    "有力な手数"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
int plausible_count_high(const std::vector<double>& values, double band) {
    if (values.empty()) {
        return 0;
    }
    const double best = *std::max_element(values.begin(), values.end());
    int count = 0;
    for (double value : values) {
        if (value >= best - band) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": {
    "self_plausible_after": "相手の最善応手の後に、自分の有力手数を数える（非対称複雑性の自分側）"
  },
  "処理": [
    "終局なら 0 を返す",
    "自分の合法手ごとに材料差を求め、最善から band 以内の手を数える"
  ],
  "引数": {
    "after": "相手の最善応手の後の局面（自分の手番）",
    "mover": "自分の色",
    "band": "有力とみなす幅"
  },
  "戻り値": [
    "自分の有力手数"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
int self_plausible_after(const shogi::Position& after, shogi::Color mover, double band) {
    if (shogi::adjudicate_terminal_position(after).status != shogi::TerminalPositionStatus::Ongoing) {
        return 0;
    }
    std::vector<double> values;
    for (const shogi::Move& move : shogi::generate_legal_moves(after)) {
        values.push_back(material_diff(after.after_move(move), mover));
    }
    return plausible_count_high(values, band);
}

/*
{
  "責務": {
    "capture_first_order": "候補手を取り味の手が先になるよう安定に並べ替える（上限を掛ける時の順序）"
  },
  "処理": [
    "移動先に駒がある手を先に、元の合法手の順序を保って並べる"
  ],
  "引数": {
    "position": "手番側の局面",
    "moves": "並べ替える合法手"
  },
  "戻り値": [
    "並べ替えた合法手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<shogi::Move> capture_first_order(const shogi::Position& position, std::vector<shogi::Move> moves) {
    std::stable_partition(moves.begin(), moves.end(),
                          [&position](const shogi::Move& move) { return !position.at(move.to).empty(); });
    return moves;
}

/*
{
  "責務": {
    "memory_key": "局面と設定から、結果を保存する記憶の鍵を作る"
  },
  "処理": [
    "局面の SFEN と設定の各値を連結する（予測器の重みを含む）"
  ],
  "引数": {
    "position": "局面",
    "config": "設定"
  },
  "戻り値": [
    "記憶の鍵"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string memory_key(const shogi::Position& position, const MazeConfig& config) {
    std::string key = position.to_sfen();
    for (double value : {config.safety_loss_limit, config.winning_threshold, config.winning_floor, config.tolerance,
                         config.plausible_band}) {
        key += "|" + std::to_string(value);
    }
    key += "|" + std::to_string(config.max_candidates) + "|" + std::to_string(static_cast<int>(config.variant));
    for (double weight : config.predictor.weights) {
        key += "|" + std::to_string(weight);
    }
    return key;
}

} // namespace

ComplexityPredictor fit_predictor(const std::vector<TrainingRecord>& records, double ridge) {
    constexpr std::size_t kN = 4;
    if (records.empty() || !std::isfinite(ridge) || ridge < 0.0) {
        return ComplexityPredictor{};
    }
    // 正規方程式 A w = b を作る（A = XᵀX + ridge·I, b = Xᵀy）
    std::array<std::array<double, kN + 1>, kN> a{};
    for (const TrainingRecord& record : records) {
        for (std::size_t i = 0; i < kN; ++i) {
            for (std::size_t j = 0; j < kN; ++j) {
                a[i][j] += record.features[i] * record.features[j];
            }
            a[i][kN] += record.features[i] * record.target;
        }
    }
    for (std::size_t i = 0; i < kN; ++i) {
        a[i][i] += ridge;
    }
    // Gauss 消去法（部分ピボット）
    for (std::size_t col = 0; col < kN; ++col) {
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < kN; ++row) {
            if (std::fabs(a[row][col]) > std::fabs(a[pivot][col])) {
                pivot = row;
            }
        }
        if (std::fabs(a[pivot][col]) < 1e-12) {
            return ComplexityPredictor{};
        }
        std::swap(a[col], a[pivot]);
        for (std::size_t row = 0; row < kN; ++row) {
            if (row == col) {
                continue;
            }
            const double factor = a[row][col] / a[col][col];
            for (std::size_t k = col; k <= kN; ++k) {
                a[row][k] -= factor * a[col][k];
            }
        }
    }
    ComplexityPredictor predictor{};
    for (std::size_t i = 0; i < kN; ++i) {
        predictor.weights[i] = a[i][kN] / a[i][i];
    }
    return predictor;
}

MazeConfig config_for_time_control(TimeControl time_control) {
    MazeConfig config{};
    switch (time_control) {
    case TimeControl::UltraFast:
        config.max_candidates = 8;
        break;
    case TimeControl::Fast:
        config.max_candidates = 16;
        break;
    case TimeControl::Normal:
        config.max_candidates = 32;
        break;
    case TimeControl::Long:
        config.max_candidates = 0;
        break;
    }
    return config;
}

bool validate_maze_config(const MazeConfig& config) {
    const auto non_negative_finite = [](double value) { return std::isfinite(value) && value >= 0.0; };
    bool weights_finite = true;
    for (double weight : config.predictor.weights) {
        weights_finite = weights_finite && std::isfinite(weight);
    }
    return non_negative_finite(config.safety_loss_limit) && non_negative_finite(config.winning_threshold) &&
           non_negative_finite(config.tolerance) && non_negative_finite(config.plausible_band) &&
           std::isfinite(config.winning_floor) && weights_finite;
}

double material_diff(const shogi::Position& position, shogi::Color color) {
    double diff = 0.0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece piece = position.at(shogi::Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const double value = piece_value(piece.type);
            diff += piece.color == color ? value : -value;
        }
    }
    for (shogi::PieceType type : kHandTypes) {
        const double value = piece_value(type);
        diff += value * static_cast<double>(position.hand_count(color, type));
        diff -= value * static_cast<double>(position.hand_count(shogi::opposite(color), type));
    }
    return diff;
}

MazeResult choose_maze_move(const shogi::Position& position, const MazeConfig& config, MazeMemory* memory) {
    MazeResult result{};
    if (!validate_maze_config(config)) {
        result.stop_reason = "invalid_config";
        return result;
    }

    const std::string key = memory_key(position, config);
    if (memory != nullptr) {
        const auto found = memory->entries.find(key);
        if (found != memory->entries.end()) {
            MazeResult cached = found->second;
            cached.telemetry.cache_hit = true;
            return cached;
        }
    }

    const shogi::Color mover = position.side_to_move();
    const double root_value = material_diff(position, mover);

    std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    result.telemetry.legal_moves = legal.size();
    if (legal.empty()) {
        result.stop_reason = "no_legal_moves";
        return result;
    }
    legal = capture_first_order(position, std::move(legal));
    if (config.max_candidates > 0 && legal.size() > config.max_candidates) {
        legal.resize(config.max_candidates);
    }

    // 1. 各候補手の2手先の評価と、手後に詰まされるかの判定
    std::vector<Candidate> candidates;
    candidates.reserve(legal.size());
    for (const shogi::Move& move : legal) {
        Candidate candidate{};
        candidate.move = move;
        ++result.telemetry.candidates_examined;

        const shogi::Position after = position.after_move(move);
        bool after_mated = false;
        const double after_value = child_value(after, mover, after_mated);
        if (after_mated) {
            candidate.mated = true;
            candidate.value = kLossValue;
            ++result.telemetry.rejected_self_mate;
            candidates.push_back(std::move(candidate));
            continue;
        }
        if (after_value >= kWinValue) {
            candidate.value = kWinValue;
            candidates.push_back(std::move(candidate));
            continue;
        }

        double worst = std::numeric_limits<double>::infinity();
        const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
        for (std::size_t r = 0; r < replies.size(); ++r) {
            ++result.telemetry.replies_examined;
            const shogi::Position child = after.after_move(replies[r]);
            bool reply_mated = false;
            const double value = child_value(child, mover, reply_mated);
            candidate.reply_values.push_back(value);
            if (reply_mated) {
                candidate.mated = true;
            }
            if (value < worst) {
                worst = value;
                candidate.worst_reply = static_cast<int>(r);
                candidate.worst_after = child;
                candidate.has_worst_after = true;
            }
        }
        if (candidate.mated) {
            ++result.telemetry.rejected_self_mate;
            candidate.value = kLossValue;
            candidates.push_back(std::move(candidate));
            continue;
        }
        candidate.value = replies.empty() ? after_value : worst;
        candidates.push_back(std::move(candidate));
    }

    // 2. Safety Envelope: 自分の詰みと、安全幅を超える材料の減少を除外する
    std::vector<std::size_t> alive;
    std::vector<std::size_t> safe;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const Candidate& candidate = candidates[i];
        if (candidate.mated) {
            continue;
        }
        alive.push_back(i);
        if (candidate.value < kWinValue && root_value - candidate.value > config.safety_loss_limit) {
            ++result.telemetry.rejected_drop;
            continue;
        }
        safe.push_back(i);
    }
    if (alive.empty()) {
        result.stop_reason = "all_candidates_mated";
        if (memory != nullptr) {
            memory->entries[key] = result;
        }
        return result;
    }
    if (safe.empty()) {
        // 安全な手が無い時は、詰まされない手の中で評価の最も高い手を選ぶ
        result.survival_fallback = true;
        safe = alive;
    }

    // 3. Winning Envelope: 勝勢の時は勝勢の下限を下回る手を除外する（残す手が無ければ絞らない）
    std::vector<std::size_t> pool = safe;
    if (root_value >= config.winning_threshold) {
        std::vector<std::size_t> kept;
        for (std::size_t i : safe) {
            if (candidates[i].value >= config.winning_floor) {
                kept.push_back(i);
            }
        }
        if (!kept.empty()) {
            pool = kept;
            result.winning_envelope_applied = true;
        }
    }

    // 4. 最善評価から tolerance 以内の手で、方式に従う複雑性の予測値が最大の手を選ぶ（Variant B）
    double best = -std::numeric_limits<double>::infinity();
    for (std::size_t i : pool) {
        best = std::max(best, candidates[i].value);
    }
    result.best_value = best;

    std::optional<std::size_t> chosen_index;
    ComplexityVector chosen_cv{};
    double chosen_score = 0.0;
    for (std::size_t i : pool) {
        const Candidate& candidate = candidates[i];
        if (candidate.value < best - config.tolerance) {
            continue;
        }
        ComplexityVector cv{};
        cv.value = candidate.value;
        cv.worst_reply_index = candidate.worst_reply;
        cv.opponent_plausible = plausible_count_low(candidate.reply_values, config.plausible_band);
        cv.self_plausible =
            candidate.has_worst_after ? self_plausible_after(candidate.worst_after, mover, config.plausible_band) : 0;
        cv.asymmetric = cv.opponent_plausible - cv.self_plausible;
        const std::array<double, 4> features{static_cast<double>(cv.opponent_plausible),
                                             static_cast<double>(cv.self_plausible), candidate.value,
                                             static_cast<double>(candidate.reply_values.size())};
        double predicted = 0.0;
        for (std::size_t k = 0; k < features.size(); ++k) {
            predicted += config.predictor.weights[k] * features[k];
        }
        cv.predicted = predicted;

        const double score = config.variant == MazeVariant::Full ? predicted : cv.opponent_plausible;
        const bool better = !chosen_index.has_value() || score > chosen_score ||
                            (score == chosen_score && candidate.value > candidates[*chosen_index].value);
        if (better) {
            chosen_index = i;
            chosen_cv = cv;
            chosen_score = score;
        }
    }

    if (!chosen_index.has_value()) {
        result.stop_reason = "no_candidate_in_tolerance";
        return result;
    }

    result.move = candidates[*chosen_index].move;
    result.chosen = chosen_cv;
    result.telemetry.opponent_compute_proxy = chosen_cv.opponent_plausible;
    result.telemetry.self_compute_proxy = chosen_cv.self_plausible;
    result.telemetry.exchange_rate_proxy =
        static_cast<double>(chosen_cv.opponent_plausible) / static_cast<double>(std::max(1, chosen_cv.self_plausible));
    result.failure = classify_failure(result, config);

    if (memory != nullptr) {
        memory->entries[key] = result;
    }
    return result;
}

MazeFailure classify_failure(const MazeResult& result, const MazeConfig& config) {
    if (!result.move.has_value()) {
        return MazeFailure::None;
    }
    if (result.chosen.value < result.best_value - config.tolerance) {
        return MazeFailure::UnsoundComplexity;
    }
    if (config.variant == MazeVariant::Full && result.chosen.asymmetric <= 0) {
        return MazeFailure::ComplexityOverpay;
    }
    return MazeFailure::None;
}

} // namespace kadoka::maze
