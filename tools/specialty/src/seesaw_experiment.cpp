#include "kadoka/specialty/seesaw_experiment.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/specialty/seesaw_balance.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "classify_exploit_tactic": "合法手1手を ExploitTactic に分類する"
  },
  "処理": [
    "手後の局面で相手の玉が王手されているかを調べる",
    "成り・取る・打つ・片翼への手の順に当たるものを選ぶ"
  ],
  "引数": {
    "position": "手番側の局面（手前）",
    "move": "分類する合法手"
  },
  "戻り値": {
    "tactic": "分類結果"
  },
  "副作用": [],
  "エラー": []
}
*/
ExploitTactic classify_exploit_tactic(const shogi::Position& position, const shogi::Move& move) {
    // 手後の局面で相手（手を受ける側）が王手されているか
    const shogi::Position after = position.after_move(move);
    if (shogi::is_in_check(after, shogi::opposite(position.side_to_move())))
        return ExploitTactic::Check;
    if (move.promote)
        return ExploitTactic::Promotion;
    // 取る手は着手先に駒がある手（打つ手では着手先は空）
    if (!move.is_drop() && !position.at(move.to).empty())
        return ExploitTactic::Capture;
    if (move.is_drop())
        return ExploitTactic::Drop;
    // 1・2・3筋または7・8・9筋（中央の5筋以外の片翼）への手
    // 5筋は中央（左右で同じ筋なので片翼に含めない）
    constexpr int kCenterFileNumber = 5;
    if (move.to.file != kCenterFileNumber)
        return ExploitTactic::OneWing;
    return ExploitTactic::Quiet;
}

/*
{
  "責務": {
    "exploit_tactic_name": "ExploitTactic を軌跡へ書く英小文字の名前へ変換する"
  },
  "処理": ["enum 値を固定名へ対応付ける"],
  "引数": {
    "tactic": "変換する分類"
  },
  "戻り値": {
    "name": "分類名"
  },
  "副作用": [],
  "エラー": []
}
*/
std::string_view exploit_tactic_name(ExploitTactic tactic) noexcept {
    switch (tactic) {
    case ExploitTactic::Quiet:
        return "quiet";
    case ExploitTactic::OneWing:
        return "one_wing";
    case ExploitTactic::Check:
        return "check";
    case ExploitTactic::Promotion:
        return "promotion";
    case ExploitTactic::Capture:
        return "capture";
    case ExploitTactic::Drop:
        return "drop";
    }
    return "quiet";
}

namespace {

// 中央の筋（5筋）
constexpr int kCenterFile = 5;

/*
{
  "責務": {
    "TurnChoice": "1手番分の着手選択結果を表す"
  },
  "フィールド": {
    "move": "指す手（無ければ nullopt）",
    "exploiter": "相手（崩す側）の手か",
    "center": "シーソーの手で5筋へ動かしたか",
    "stop_reason": "手が無い理由"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct TurnChoice {
    std::optional<shogi::Move> move{};
    bool exploiter{false};
    bool seesaw{false};
    std::string stop_reason{};
};

/*
{
  "責務": {
    "run_match": "手番ごとの選択関数に従って対局を進め、軌跡を作る共通処理"
  },
  "処理": [
    "1: 開始局面の合成値を記録する",
    "2: 終局判定・合法手の有無で止める",
    "3: 選ばれた手を指し、合成値と RepairGain を記録する",
    "4: max_plies に達したら止める",
    "5: 最終局面の終局判定か投了から勝者を記録する"
  ],
  "引数": {
    "start": "開始局面",
    "max_plies": "最大手数",
    "weights": "記録に使う成分の重み",
    "choose": "手番ごとの選択関数"
  },
  "戻り値": [
    "対局の軌跡"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "max_plies が負なら invalid_argument"
  ]
}
*/
MatchTrace run_match(const shogi::Position& start, int max_plies, const SymmetryWeights& weights,
                     const std::function<TurnChoice(const shogi::Position&)>& choose) {
    if (max_plies < 0)
        throw std::invalid_argument("seesaw: max_plies must be non-negative");

    MatchTrace trace;
    trace.start_total = measure_symmetry(start, weights).total;
    double previous = trace.start_total;
    shogi::Position position = start;
    trace.stop_reason = "max_plies";
    for (int ply = 0; ply < max_plies; ++ply) {
        if (shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing) {
            trace.stop_reason = "terminal";
            break;
        }
        const TurnChoice turn = choose(position);
        if (!turn.move.has_value()) {
            trace.stop_reason = turn.stop_reason.empty() ? "no_legal_moves" : turn.stop_reason;
            break;
        }
        const shogi::Move move = *turn.move;
        if (turn.seesaw) {
            ++trace.seesaw_moves;
            if (move.to.file == kCenterFile)
                ++trace.center_file_moves;
        }
        // 軌跡へ手の分類を書く（シーソーの手は seesaw、相手の手は崩し方の分類）
        if (turn.seesaw)
            trace.exploit_tactics.emplace_back("seesaw");
        else
            trace.exploit_tactics.emplace_back(exploit_tactic_name(classify_exploit_tactic(position, move)));
        position = position.after_move(move);
        const double total = measure_symmetry(position, weights).total;
        trace.totals.push_back(total);
        trace.repair_gains.push_back(total - previous);
        trace.imbalances.push_back(measure_balance(position).imbalance);
        // 合成値の重みで可動手数を無効にしていても測れるよう、可動手数だけの重みで求める
        trace.activities.push_back(measure_symmetry(position, SymmetryWeights{0.0, 0.0, 0.0, 0.0, 1.0}).mobility);
        trace.exploiter_plies.push_back(turn.exploiter);
        trace.usi_moves.push_back(shogi::move_to_usi(move));
        previous = total;
    }
    // 手数上限の最後の手で詰んだ場合も含め、最終局面から勝者を決める
    const shogi::TerminalPositionResult result = shogi::adjudicate_terminal_position(position);
    if (result.status != shogi::TerminalPositionStatus::Ongoing) {
        trace.stop_reason = "terminal";
        trace.winner = result.winner;
    } else if (trace.stop_reason == "opponent_resigned") {
        trace.winner = shogi::opposite(position.side_to_move());
    }
    return trace;
}

/*
{
  "責務": {
    "piece_label": "駒を盤面表示用の短い文字列にする（先手は大文字、後手は小文字、成駒は +）"
  },
  "引数": {
    "piece": "駒"
  },
  "戻り値": [
    "表示文字列（空マスは \".\"）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string piece_label(const shogi::Piece& piece) {
    if (piece.empty())
        return ".";
    std::string letter;
    switch (piece.type) {
    case shogi::PieceType::Pawn:
        letter = "P";
        break;
    case shogi::PieceType::Lance:
        letter = "L";
        break;
    case shogi::PieceType::Knight:
        letter = "N";
        break;
    case shogi::PieceType::Silver:
        letter = "S";
        break;
    case shogi::PieceType::Gold:
        letter = "G";
        break;
    case shogi::PieceType::Bishop:
        letter = "B";
        break;
    case shogi::PieceType::Rook:
        letter = "R";
        break;
    case shogi::PieceType::King:
        letter = "K";
        break;
    case shogi::PieceType::ProPawn:
        letter = "+P";
        break;
    case shogi::PieceType::ProLance:
        letter = "+L";
        break;
    case shogi::PieceType::ProKnight:
        letter = "+N";
        break;
    case shogi::PieceType::ProSilver:
        letter = "+S";
        break;
    case shogi::PieceType::Horse:
        letter = "+B";
        break;
    case shogi::PieceType::Dragon:
        letter = "+R";
        break;
    default:
        letter = "?";
        break;
    }
    if (piece.color == shogi::Color::White) {
        for (char& ch : letter) {
            if (std::isalpha(static_cast<unsigned char>(ch)))
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
    }
    return letter;
}

/*
{
  "責務": {
    "json_number": "有限の実数を JSON の数値文字列にする"
  },
  "引数": {
    "value": "数値"
  },
  "戻り値": [
    "数値の文字列（有限でなければ 0）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string json_number(double value) {
    if (!std::isfinite(value))
        value = 0.0;
    std::ostringstream out;
    out.precision(9);
    out << value;
    return out.str();
}

/*
{
  "責務": {
    "json_move": "指し手を USI 文字列の JSON 値にする（無ければ null）"
  },
  "引数": {
    "move": "指し手"
  },
  "戻り値": [
    "JSON 値"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::string json_move(const std::optional<shogi::Move>& move) {
    return move.has_value() ? "\"" + shogi::move_to_usi(*move) + "\"" : "null";
}

} // namespace

/*
{
  "責務": {
    "play_seesaw_match": "両側を同じ（または別の）シーソー設定で指す対局（mirror-match）を行う"
  },
  "処理": [
    "1: 手番側の設定で着手を選ぶ",
    "2: 終局・合法手なしなら止める",
    "3: 軌跡に合成値と RepairGain を記録する",
    "4: max_plies まで繰り返す"
  ],
  "引数": {
    "start": "開始局面",
    "max_plies": "最大手数",
    "black": "先手の設定",
    "white": "後手の設定"
  },
  "戻り値": [
    "対局の軌跡"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定が不正なら invalid_argument"
  ]
}
*/
MatchTrace play_seesaw_match(const shogi::Position& start, int max_plies, const SeesawPolicyConfig& black,
                             const SeesawPolicyConfig& white) {
    validate_seesaw_config(black);
    validate_seesaw_config(white);
    // 記録は先手と後手の共通の重みで行う（両側が同じ重みなら対称度の比較になる）
    return run_match(start, max_plies, black.weights, [&](const shogi::Position& position) {
        const SeesawPolicyConfig& config = position.side_to_move() == shogi::Color::Black ? black : white;
        const SeesawChoice choice = select_seesaw_move(position, config);
        TurnChoice turn;
        turn.move = choice.move;
        turn.seesaw = true;
        turn.stop_reason = choice.stop_reason;
        return turn;
    });
}

/*
{
  "責務": {
    "play_exploiter_match": "シーソーと anti-symmetry exploiter（相手が対称性を崩す手を選ぶ）の対局を行う"
  },
  "処理": [
    "1: seesaw_color の手番では seesaw の設定で選ぶ",
    "2: 相手の手番では select_anti_symmetry_move で崩す手を選ぶ",
    "3: 軌跡に記録し、終局・合法手なしで止める"
  ],
  "引数": {
    "start": "開始局面",
    "max_plies": "最大手数",
    "seesaw": "シーソーの設定",
    "seesaw_color": "シーソーの色",
    "exploiter_weights": "相手が崩す際に測る重み"
  },
  "戻り値": [
    "対局の軌跡"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定や重みが不正なら invalid_argument"
  ]
}
*/
MatchTrace play_exploiter_match(const shogi::Position& start, int max_plies, const SeesawPolicyConfig& seesaw,
                                shogi::Color seesaw_color, const SymmetryWeights& exploiter_weights,
                                const ExploiterConfig& exploiter) {
    validate_seesaw_config(seesaw);
    validate_symmetry_weights(exploiter_weights);
    validate_exploiter_config(exploiter);
    return run_match(start, max_plies, seesaw.weights, [&](const shogi::Position& position) {
        TurnChoice turn;
        if (position.side_to_move() == seesaw_color) {
            const SeesawChoice choice = select_seesaw_move(position, seesaw);
            turn.move = choice.move;
            turn.seesaw = true;
            turn.stop_reason = choice.stop_reason;
        } else {
            turn.move = select_exploit_move(position, exploiter_weights, exploiter).move;
            turn.exploiter = true;
        }
        return turn;
    });
}

/*
{
  "責務": { "engine_opponent": "Engine の探索結果を特別対局の手へ変換する" },
  "引数": { "engine": "相手のEngine", "limits": "探索制限" },
  "戻り値": ["相手の接続口"]
}
*/
OpponentSelector engine_opponent(shogi::Engine& engine, shogi::SearchLimits limits) {
    return [&engine, limits](const shogi::Position& position) -> std::optional<shogi::Move> {
        const shogi::SearchResult result = engine.search(position, limits);
        if (result.action == shogi::EngineAction::Resign)
            return std::nullopt;
        if (result.action != shogi::EngineAction::Move)
            throw std::runtime_error("seesaw: unsupported engine action in special match");
        return result.best_move;
    };
}

/*
{
  "責務": { "exploiter_opponent": "設定を検査して exploiter を相手の接続口にする" },
  "引数": { "weights": "対称度の重み", "config": "戦術の設定" },
  "戻り値": ["相手の接続口"]
}
*/
OpponentSelector exploiter_opponent(const SymmetryWeights& weights, const ExploiterConfig& config) {
    validate_symmetry_weights(weights);
    validate_exploiter_config(config);
    return [weights, config](const shogi::Position& position) {
        return select_exploit_move(position, weights, config).move;
    };
}

/*
{
  "責務": { "run_special_series": "先後を入れ替えた特別対局を指し、勝敗と rating 差を集計する" },
  "引数": { "starts": "開始局面", "max_plies": "手数上限", "seesaw": "シーソーの設定", "opponent": "相手の接続口" },
  "戻り値": ["系列の成績"]
}
*/
SpecialSeries run_special_series(const std::vector<shogi::Position>& starts, int max_plies,
                                 const SeesawPolicyConfig& seesaw, const OpponentSelector& opponent) {
    validate_seesaw_config(seesaw);
    if (!opponent)
        throw std::invalid_argument("seesaw: opponent must not be empty");

    SpecialSeries series;
    double total_sum = 0.0;
    std::size_t total_plies = 0;
    for (const shogi::Position& start : starts) {
        for (const shogi::Color seesaw_color : {shogi::Color::Black, shogi::Color::White}) {
            MatchTrace trace = run_match(start, max_plies, seesaw.weights, [&](const shogi::Position& position) {
                TurnChoice turn;
                if (position.side_to_move() == seesaw_color) {
                    const SeesawChoice choice = select_seesaw_move(position, seesaw);
                    turn.move = choice.move;
                    turn.seesaw = true;
                    turn.stop_reason = choice.stop_reason;
                    return turn;
                }
                turn.exploiter = true;
                turn.move = opponent(position);
                if (!turn.move.has_value()) {
                    turn.stop_reason = "opponent_resigned";
                    return turn;
                }
                // 相手は外部実装なので、適用前に合法手であることを確かめる
                const auto legal = shogi::generate_legal_moves(position);
                const std::string usi = shogi::move_to_usi(*turn.move);
                if (std::none_of(legal.begin(), legal.end(),
                                 [&](const shogi::Move& move) { return shogi::move_to_usi(move) == usi; }))
                    throw std::invalid_argument("seesaw: opponent returned an illegal move: " + usi);
                return turn;
            });
            if (!trace.winner.has_value())
                ++series.unfinished;
            else if (*trace.winner == seesaw_color)
                ++series.wins;
            else
                ++series.losses;
            for (const double total : trace.totals)
                total_sum += total;
            total_plies += trace.totals.size();
            series.games.push_back(std::move(trace));
        }
    }
    if (total_plies > 0)
        series.average_symmetry = total_sum / static_cast<double>(total_plies);
    // 全勝・全敗・決着なしは有限の差が定まらないため、値を作らない
    if (series.wins > 0 && series.losses > 0)
        series.rating_difference = 400.0 * std::log10(static_cast<double>(series.wins) / series.losses);
    return series;
}

/*
{
  "責務": {
    "run_seesaw_benchmark": "複数局面でシーソー対 exploiter の対局を行い、ベンチマーク指標を集計する"
  },
  "処理": [
    "1: 各局面で play_exploiter_match（シーソーは先手）を行う",
    "2: 軌跡から各指標を集計する",
    "3: 手数で平均する"
  ],
  "引数": {
    "starts": "開始局面の列",
    "plies": "1局の最大手数",
    "seesaw": "シーソーの設定",
    "exploiter_weights": "相手の崩す重み"
  },
  "戻り値": [
    "集計結果（局面が無ければ samples は 0）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定や重みが不正なら invalid_argument"
  ]
}
*/
SeesawBenchmark run_seesaw_benchmark(const std::vector<shogi::Position>& starts, int plies,
                                     const SeesawPolicyConfig& seesaw, const SymmetryWeights& exploiter_weights,
                                     const ExploiterConfig& exploiter) {
    SeesawBenchmark bench;
    bench.samples = static_cast<int>(starts.size());

    double total_sum = 0.0;
    double residual_sum = 0.0;
    double imbalance_sum = 0.0;
    double activity_sum = 0.0;
    int total_plies = 0;
    double after_exploiter_gain_sum = 0.0;
    int after_exploiter_count = 0;
    double recovery_sum = 0.0;
    int recovery_count = 0;
    int center_moves = 0;
    int seesaw_moves = 0;
    // 相手の手のうち王手・成り・取る手の数と、全手の多様性（異なる USI の数）
    int exploiter_moves = 0;
    int forcing_moves = 0;
    int total_moves = 0;
    std::set<std::string> distinct_moves;

    for (const shogi::Position& start : starts) {
        const MatchTrace trace =
            play_exploiter_match(start, plies, seesaw, shogi::Color::Black, exploiter_weights, exploiter);
        const std::size_t n = trace.totals.size();
        for (std::size_t k = 0; k < n; ++k) {
            total_sum += trace.totals[k];
            residual_sum += 1.0 - trace.totals[k];
            imbalance_sum += trace.imbalances[k];
            activity_sum += trace.activities[k];
            ++total_plies;
            // 手の多様性（全局の USI の種類）と相手の手の強制性（王手・成り・取る）
            distinct_moves.insert(trace.usi_moves[k]);
            ++total_moves;
            if (trace.exploiter_plies[k]) {
                ++exploiter_moves;
                const std::string& tactic = trace.exploit_tactics[k];
                if (tactic == "check" || tactic == "promotion" || tactic == "capture")
                    ++forcing_moves;
            }
            // 相手の崩し直後のシーソーの手の RepairGain
            if (k > 0 && trace.exploiter_plies[k - 1] && !trace.exploiter_plies[k]) {
                after_exploiter_gain_sum += trace.repair_gains[k];
                ++after_exploiter_count;
            }
            // 相手が実際に合成値を下げた手について、崩し前の水準へ戻るまでの手数
            if (trace.exploiter_plies[k] && trace.repair_gains[k] < 0.0) {
                const double before = trace.totals[k] - trace.repair_gains[k];
                std::size_t recovered = n;
                for (std::size_t j = k + 1; j < n; ++j) {
                    if (trace.totals[j] >= before - 1e-12) {
                        recovered = j;
                        break;
                    }
                }
                recovery_sum += static_cast<double>(recovered - k);
                ++recovery_count;
            }
        }
        center_moves += trace.center_file_moves;
        seesaw_moves += trace.seesaw_moves;
    }

    if (total_plies > 0) {
        bench.average_symmetry = total_sum / total_plies;
        bench.average_residual_asymmetry = residual_sum / total_plies;
        bench.average_left_right_imbalance = imbalance_sum / total_plies;
        bench.average_activity_balance = activity_sum / total_plies;
    }
    if (after_exploiter_count > 0)
        bench.average_repair_gain_after_exploiter = after_exploiter_gain_sum / after_exploiter_count;
    if (seesaw_moves > 0)
        bench.center_file_move_rate = static_cast<double>(center_moves) / seesaw_moves;
    if (recovery_count > 0)
        bench.mean_recovery_plies = recovery_sum / recovery_count;
    if (exploiter_moves > 0)
        bench.exploiter_forcing_rate = static_cast<double>(forcing_moves) / exploiter_moves;
    if (total_moves > 0)
        bench.trajectory_diversity = static_cast<double>(distinct_moves.size()) / total_moves;
    return bench;
}

/*
{
  "責務": {
    "build_symmetry_overlay_json": "#323 League GUI の盤面 overlay 用に、左右のマス対応と各種指標を JSON 文字列にする"
  },
  "処理": [
    "1: 81マスの左右対応（駒・一致フラグ）を並べる",
    "2: 成分・RepairGain・残存非対称度を書く",
    "3: 選んだ手・一般最善手・最も非対称にする手（手番側視点）を書く",
    "4: 3候補の手後の値（合法でなければ null）と升ごとの利きの左右を書く"
  ],
  "引数": {
    "position": "手番側の局面",
    "choice": "シーソーの選択結果",
    "general_best": "一般AIの最善手（無ければ nullopt）",
    "weights": "成分の重み"
  },
  "戻り値": [
    "JSON 文字列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
std::string build_symmetry_overlay_json(const shogi::Position& position, const SeesawChoice& choice,
                                        const std::optional<shogi::Move>& general_best,
                                        const SymmetryWeights& weights) {
    const SymmetryComponents components = measure_symmetry(position, weights);
    const std::optional<shogi::Move> most_asymmetric = select_anti_symmetry_move(position, weights);

    std::ostringstream out;
    out << "{\"sfen\":\"" << position.to_sfen() << "\",";
    out << "\"symmetry\":{\"piece\":" << json_number(components.piece)
        << ",\"ownership\":" << json_number(components.ownership) << ",\"shape\":" << json_number(components.shape)
        << ",\"control\":" << json_number(components.control) << ",\"mobility\":" << json_number(components.mobility)
        << ",\"total\":" << json_number(components.total) << "},";
    const BalanceReading balance = measure_balance(position);
    out << "\"balance\":{\"black\":" << json_number(balance.black_imbalance)
        << ",\"white\":" << json_number(balance.white_imbalance)
        << ",\"left_right_imbalance\":" << json_number(balance.imbalance) << ",\"axis\":" << json_number(balance.axis)
        << "},";
    out << "\"current_asymmetry\":" << json_number(residual_asymmetry(components)) << ",";
    out << "\"repair_gain\":" << json_number(choice.repair_gain) << ",";
    out << "\"residual_asymmetry\":" << json_number(choice.residual_asymmetry) << ",";
    out << "\"selected_move\":" << json_move(choice.move) << ",";
    out << "\"general_best_move\":" << json_move(general_best) << ",";
    out << "\"most_asymmetric_move\":" << json_move(most_asymmetric) << ",";
    // 候補比較（対称・一般AI最善・非対称）。手後の合成値を出し、合法手でない手は null
    const auto legal = shogi::generate_legal_moves(position);
    const auto candidate = [&](const std::optional<shogi::Move>& move) -> std::string {
        if (!move.has_value())
            return "null";
        const std::string usi = shogi::move_to_usi(*move);
        if (std::none_of(legal.begin(), legal.end(),
                         [&](const shogi::Move& other) { return shogi::move_to_usi(other) == usi; }))
            return "null";
        const SymmetryComponents after = measure_symmetry(position.after_move(*move), weights);
        return "{\"move\":\"" + usi + "\",\"total\":" + json_number(after.total) +
               ",\"repair_gain\":" + json_number(after.total - components.total) +
               ",\"control\":" + json_number(after.control) + "}";
    };
    out << "\"candidates\":{\"most_symmetric\":" << candidate(choice.move)
        << ",\"general_best\":" << candidate(general_best) << ",\"most_asymmetric\":" << candidate(most_asymmetric)
        << "},";
    // 利きの左右差を [左の升, 右の升] の有無で表す
    const auto control = [&](const shogi::Square left, const shogi::Square right, const shogi::Color color) {
        return std::string("[") + (shogi::is_square_attacked(position, left, color) ? "true" : "false") + "," +
               (shogi::is_square_attacked(position, right, color) ? "true" : "false") + "]";
    };
    out << "\"pairs\":[";
    bool first = true;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const shogi::Square left{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const shogi::Square right = mirror_square(left);
            const shogi::Piece& left_piece = position.at(left);
            const shogi::Piece& right_piece = position.at(right);
            const bool match = left_piece.type == right_piece.type && left_piece.color == right_piece.color;
            if (!first)
                out << ',';
            first = false;
            out << "{\"file\":" << file << ",\"rank\":" << rank << ",\"mirror_file\":" << right.file << ",\"left\":\""
                << piece_label(left_piece) << "\",\"right\":\"" << piece_label(right_piece)
                << "\",\"match\":" << (match ? "true" : "false")
                << ",\"black_control\":" << control(left, right, shogi::Color::Black)
                << ",\"white_control\":" << control(left, right, shogi::Color::White) << "}";
        }
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::specialty::seesaw
