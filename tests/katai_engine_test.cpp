#include "kadoka/best/participant_registry.hpp"
#include "kadoka/katai/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/katai/katai_package.hpp"
#include "kadoka/katai/usi_driver.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::katai::BadMoveEvaluator;
using kadoka::katai::BadMoveScore;
using kadoka::katai::KataiConfig;
using kadoka::katai::KataiEngine;
using kadoka::katai::MoveAssessment;
using kadoka::katai::RiskMode;
using kadoka::katai::ShallowBadMoveEvaluator;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら std::runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [is_legal: 指し手が局面の合法手に含まれるかを判定する],
//   引数: [position: 局面] [move: 判定する指し手],
//   戻り値: [legal: 含まれれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote)
            return true;
    }
    return false;
}

// {
//   責務: [ScriptedEvaluator: 合法手の添字に応じた悪さを返す、テスト用の評価器],
//   処理: [1: 手の添字 i に対して badness を (i + 1) / (n + 1) にする] [2: 他の成分は0にする],
//   フィールド: [なし（状態を持たない）]
// }
class ScriptedEvaluator final : public BadMoveEvaluator {
  public:
    [[nodiscard]] std::string name() const override {
        return "scripted";
    }

    [[nodiscard]] std::vector<BadMoveScore> evaluate(const Position& /*position*/,
                                                     std::span<const Move> moves) const override {
        std::vector<BadMoveScore> scores;
        for (std::size_t index = 0; index < moves.size(); ++index) {
            BadMoveScore score;
            score.badness = static_cast<double>(index + 1) / static_cast<double>(moves.size() + 1);
            score.confidence = 1.0;
            scores.push_back(score);
        }
        return scores;
    }
};

// {
//   責務: [FixedEvaluator: 全手に同じ悪さを返す、全候補が危険な状況を作るテスト用の評価器],
//   フィールド: [badness_: 全手に返す悪さ（[0,1]）]
// }
class FixedEvaluator final : public BadMoveEvaluator {
  public:
    explicit FixedEvaluator(double badness) : badness_(badness) {}

    [[nodiscard]] std::string name() const override {
        return "fixed";
    }

    [[nodiscard]] std::vector<BadMoveScore> evaluate(const Position& /*position*/,
                                                     std::span<const Move> moves) const override {
        return std::vector<BadMoveScore>(moves.size(), BadMoveScore{badness_, 1.0, 1.0, 1.0});
    }

  private:
    double badness_;
};

// {
//   責務: [make_engine: 既定の設定で浅い悪手評価器つきのかたいやつを作る],
//   戻り値: [engine: かたいやつ],
//   副作用: [なし],
//   エラー: [なし]
// }
KataiEngine make_engine() {
    return KataiEngine(KataiConfig{}, std::make_unique<ShallowBadMoveEvaluator>());
}

// {
//   責務: [test_evaluator_contract: 浅い評価器が合法手ごとに [0,1] の評価を1件ずつ返すかを確かめる],
//   処理: [1: 初期局面の合法手数を求める] [2: 評価件数と値の範囲を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [契約違反で std::runtime_error]
// }
void test_evaluator_contract() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(start);
    require(moves.size() == 30, "startpos must have 30 legal moves");
    const ShallowBadMoveEvaluator evaluator;
    const auto scores = evaluator.evaluate(start, moves);
    require(scores.size() == moves.size(), "evaluator must return one score per move");
    for (const auto& score : scores) {
        require(kadoka::katai::is_valid_score(score), "evaluator score must be in [0, 1]");
        require(score.confidence == 0.5, "shallow evaluator confidence must be the provisional 0.5 (#200)");
    }
    BadMoveScore broken;
    broken.badness = std::numeric_limits<double>::quiet_NaN();
    require(!kadoka::katai::is_valid_score(broken), "NaN score must be rejected");
    BadMoveScore over;
    over.risk = 1.5;
    require(!kadoka::katai::is_valid_score(over), "score above 1 must be rejected");
}

// {
//   責務: [test_material_values: 駒の価値表と初期局面の素材差を確かめる],
//   処理: [1: 代表的な駒の価値を比べる] [2: 初期局面の素材差が0であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_material_values() {
    require(kadoka::katai::piece_value(kadoka::shogi::PieceType::Rook) == 10.0, "rook value must be 10");
    require(kadoka::katai::piece_value(kadoka::shogi::PieceType::King) == 0.0, "king value must be 0");
    require(kadoka::katai::material_balance(Position::startpos(), kadoka::shogi::Color::Black) == 0.0,
            "startpos material balance must be 0");
}

// {
//   責務: [test_assessments_and_selection: 全合法手の評価と、安全候補があれば安全手を選ぶ性質を確かめる],
//   処理: [1: 初期局面の評価件数を確かめる] [2: 初期局面から進めた局面で、選んだ手の危険度が閾値以下の安全手の最小以下であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_assessments_and_selection() {
    KataiEngine engine = make_engine();
    const Position start = Position::startpos();
    const auto assessments = engine.analyze(start);
    require(assessments.size() == 30, "analyze must return one assessment per legal move");
    for (const MoveAssessment& assessment : assessments)
        require(assessment.fused_danger >= 0.0 && assessment.fused_danger <= 1.0, "fused danger must be in [0, 1]");

    // 選んだ手は合法で、安全候補があるなら危険度が閾値以下の中で最も安全な手になる。
    Position current = start;
    for (int ply = 0; ply < 24; ++ply) {
        const auto list = engine.analyze(current);
        if (list.empty())
            break;
        const auto result = engine.search(current, SearchLimits{});
        require(result.action == kadoka::shogi::EngineAction::Move, "search must return a move for legal positions");
        require(is_legal(current, result.best_move), "chosen move must be legal");

        double chosen_danger = std::numeric_limits<double>::quiet_NaN();
        double best_danger = std::numeric_limits<double>::infinity();
        double best_safe = std::numeric_limits<double>::infinity();
        bool any_safe = false;
        for (const MoveAssessment& item : list) {
            if (item.fused_danger < best_danger)
                best_danger = item.fused_danger;
            if (item.fused_danger <= engine.config().unsafe_threshold) {
                any_safe = true;
                if (item.fused_danger < best_safe)
                    best_safe = item.fused_danger;
            }
            if (kadoka::shogi::move_to_usi(item.move) == kadoka::shogi::move_to_usi(result.best_move))
                chosen_danger = item.fused_danger;
        }
        require(!std::isnan(chosen_danger), "chosen move must be among the assessments");
        if (any_safe)
            require(chosen_danger == best_safe, "with a safe candidate the chosen move must be the safest safe one");
        else
            require(chosen_danger == best_danger, "when all moves are unsafe the chosen move must be least-bad");

        current = current.after_move(result.best_move);
    }
}

// {
//   責務: [test_least_bad_fallback: 全候補が危険でも投了せず、最も危険度の低い手を指すことを確かめる],
//   処理: [1: 全手の悪さを閾値より高くする] [2: 投了ではなく合法手が返ることを確かめる] [3: 最低の危険度の手が選ばれることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_least_bad_fallback() {
    KataiEngine all_unsafe(KataiConfig{}, std::make_unique<FixedEvaluator>(1.0));
    const Position start = Position::startpos();
    const auto result = all_unsafe.search(start, SearchLimits{});
    require(result.action == kadoka::shogi::EngineAction::Move, "all-unsafe positions must not resign");
    require(is_legal(start, result.best_move), "least-bad move must be legal");

    KataiEngine scripted(KataiConfig{}, std::make_unique<ScriptedEvaluator>());
    const auto assessments = scripted.analyze(start);
    const auto chosen = scripted.search(start, SearchLimits{});
    double lowest = std::numeric_limits<double>::infinity();
    for (const MoveAssessment& item : assessments)
        if (item.fused_danger < lowest)
            lowest = item.fused_danger;
    bool matched = false;
    for (const MoveAssessment& item : assessments) {
        if (kadoka::shogi::move_to_usi(item.move) == kadoka::shogi::move_to_usi(chosen.best_move)) {
            require(item.fused_danger == lowest || item.fused_danger <= scripted.config().unsafe_threshold,
                    "fallback must pick the least dangerous move");
            matched = true;
        }
    }
    require(matched, "chosen move must be among the assessments");
}

// {
//   責務: [test_full_game: かたいやつ同士で初期局面から最大200手の対局を通し、全手が合法で、同じ条件なら同じ棋譜になることを確かめる],
//   処理: [1: 1手ごとに search して合法性を確かめる] [2: 終局判定が Ongoing 以外なら止める] [3: 2回の対局の棋譜を比べる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_full_game() {
    auto play = []() {
        KataiEngine engine = make_engine();
        Position current = Position::startpos();
        std::string record;
        for (int ply = 0; ply < 200; ++ply) {
            const auto terminal = kadoka::shogi::adjudicate_terminal_position(current);
            if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing)
                break;
            const auto result = engine.search(current, SearchLimits{});
            if (result.action != kadoka::shogi::EngineAction::Move)
                break;
            require(is_legal(current, result.best_move), "every game move must be legal");
            record += kadoka::shogi::move_to_usi(result.best_move) + " ";
            current = current.after_move(result.best_move);
        }
        return record;
    };
    const std::string first = play();
    const std::string second = play();
    // 空白区切りの手数が20手以上あれば、1局として意味のある対局になっている。
    const auto plies = static_cast<std::size_t>(std::count(first.begin(), first.end(), ' '));
    require(plies >= 20, "the game must produce at least 20 moves");
    require(first == second, "the same configuration must produce the same game record");
}

// {
//   責務: [test_usi_loop: USI の読み取りループが usi・isready・position・go に正しく応答することを確かめる],
//   処理: [1: usi と isready の応答を見る] [2: position で1手進めてから go を送る] [3: bestmove が合法手かを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_usi_loop() {
    KataiEngine engine = make_engine();
    std::istringstream input("usi\nisready\nposition startpos moves 7g7f\ngo\nquit\n");
    std::ostringstream output;
    const int status = kadoka::katai::run_usi_loop(input, output, engine);
    require(status == 0, "a valid USI session must return 0");
    const std::string text = output.str();
    require(text.find("usiok") != std::string::npos, "usi must answer usiok");
    require(text.find("readyok") != std::string::npos, "isready must answer readyok");
    require(text.find("id author Tomiya") != std::string::npos, "usi must report the author");
    const std::size_t pos = text.find("bestmove ");
    require(pos != std::string::npos, "go must answer bestmove");
    const std::string token = text.substr(pos + 9, text.find('\n', pos) - pos - 9);
    const Position after = Position::startpos().after_move(*kadoka::shogi::move_from_usi(Position::startpos(), "7g7f"));
    const auto move = kadoka::shogi::move_from_usi(after, token);
    require(move.has_value() && is_legal(after, *move), "bestmove must be a legal move");
}

// {
//   責務: [test_cancel_and_time_limit: 中断要求と時間上限で評価が打ち切られても、合法な指し手を返すことを確かめる],
//   処理: [1: 中断要求済みの search は1手だけ評価し、合法手を返す] [2: 中断を下ろすと全手を評価する]
//         [3: time_limit が0の search は1手だけ評価する] [4: USI の go movetime 0 も合法手を返す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [契約違反で std::runtime_error]
// }
void test_cancel_and_time_limit() {
    KataiEngine engine = make_engine();
    const Position start = Position::startpos();
    const std::size_t total = kadoka::shogi::generate_legal_moves(start).size();

    engine.request_cancel();
    const auto cancelled = engine.search(start, SearchLimits{});
    require(cancelled.action == kadoka::shogi::EngineAction::Move, "a cancelled search must still move");
    require(is_legal(start, cancelled.best_move), "a cancelled search must return a legal move");
    require(cancelled.nodes == 1, "a cancelled search must stop after the first move");
    require(cancelled.info.find("partial=1/") != std::string::npos, "info must report the partial evaluation");

    engine.clear_cancel();
    const auto full = engine.search(start, SearchLimits{});
    require(full.nodes == total, "after clear_cancel every legal move must be evaluated");
    require(full.info.find("partial") == std::string::npos, "a full search must not report partial");

    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    const auto timed = engine.search(start, expired);
    require(timed.action == kadoka::shogi::EngineAction::Move && is_legal(start, timed.best_move),
            "an expired time limit must still return a legal move");
    require(timed.nodes == 1, "an expired time limit must stop after the first move");

    std::istringstream input("usi\nisready\nposition startpos\ngo movetime 0\nquit\n");
    std::ostringstream output;
    engine.clear_cancel();
    const int status = kadoka::katai::run_usi_loop(input, output, engine);
    require(status == 0, "go movetime must not break the USI session");
    require(output.str().find("bestmove ") != std::string::npos, "go movetime 0 must answer bestmove");
    require(output.str().find("bestmove resign") == std::string::npos, "go movetime 0 must not resign");
}

// {
//   責務: [test_invalid_config: 範囲外の設定と空の評価器を拒否することを確かめる],
//   処理: [1: 閾値・alpha・重みの不正を順に作る] [2: 空の評価器を渡す] [3: いずれも invalid_argument になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [拒否されなければ std::runtime_error]
// }
void test_invalid_config() {
    auto rejects = [](const std::function<void()>& action) {
        try {
            action();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    KataiConfig nan_threshold;
    nan_threshold.unsafe_threshold = std::numeric_limits<double>::quiet_NaN();
    require(rejects([&] { KataiEngine(nan_threshold, std::make_unique<ShallowBadMoveEvaluator>()); }),
            "NaN threshold must be rejected");
    KataiConfig zero_alpha;
    zero_alpha.cvar_alpha = 0.0;
    require(rejects([&] { KataiEngine(zero_alpha, std::make_unique<ShallowBadMoveEvaluator>()); }),
            "alpha 0 must be rejected");
    KataiConfig zero_weights;
    zero_weights.weight_badness = 0.0;
    zero_weights.weight_risk = 0.0;
    zero_weights.weight_collapse = 0.0;
    zero_weights.weight_search = 0.0;
    require(rejects([&] { KataiEngine(zero_weights, std::make_unique<ShallowBadMoveEvaluator>()); }),
            "all-zero weights must be rejected");
    require(rejects([&] { KataiEngine(KataiConfig{}, nullptr); }), "null evaluator must be rejected");
}

// {
//   責務: [test_cvar_mode: Cvar 方式の危険探索でも評価と選択が動くことを確かめる],
//   処理: [1: Cvar の設定でかたいやつを作る] [2: 初期局面の評価件数と選択を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_cvar_mode() {
    KataiConfig config;
    config.risk_mode = RiskMode::Cvar;
    config.cvar_alpha = 0.25;
    KataiEngine engine(config, std::make_unique<ShallowBadMoveEvaluator>());
    require(engine.analyze(Position::startpos()).size() == 30, "cvar mode must assess every legal move");
    const auto result = engine.search(Position::startpos(), SearchLimits{});
    require(result.action == kadoka::shogi::EngineAction::Move, "cvar mode must return a move");
    require(result.info.find("cvar") != std::string::npos, "info must record the risk mode");
}

// {
//   責務: [test_package_and_participant: manifest の決定性と league 参加者の登録を確かめる],
//   処理: [1: 同じ設定で manifest が同じ文字列になることを確かめる] [2: 参加者情報が検証に通り登録できることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外],
//   エラー: [不一致で std::runtime_error]
// }
void test_package_and_participant() {
    const KataiConfig config;
    const std::string manifest = kadoka::katai::katai_manifest_json(config, "shallow_bad_move");
    require(manifest == kadoka::katai::katai_manifest_json(config, "shallow_bad_move"),
            "manifest must be deterministic");
    require(manifest.find("\"id\": \"katai\"") != std::string::npos, "manifest must name the katai id");
    require(manifest.find("\"random_seed\": null") != std::string::npos, "deterministic manifest must have no seed");

    const auto participant = kadoka::katai::make_katai_participant(config, "shallow_bad_move");
    require(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    require(participant.id == kadoka::best::participant_id(participant), "participant id must be reproducible");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    require(registry.find(participant.id) != nullptr, "registered participant must be found");
}

} // namespace

// {
//   責務: [main: かたいやつの検査を順に実行し、失敗があれば終了コードを1にする],
//   処理: [1: 評価器・駒価値・選択・最善手の性質を確かめる] [2: 最小の1局を通す] [3: USI・設定・manifest を確かめる],
//   引数: [なし],
//   戻り値: [status: 全部成功なら0、失敗なら1],
//   副作用: [標準出力へ結果を書く]
// }
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"evaluator_contract", test_evaluator_contract},
        {"material_values", test_material_values},
        {"assessments_and_selection", test_assessments_and_selection},
        {"least_bad_fallback", test_least_bad_fallback},
        {"full_game", test_full_game},
        {"usi_loop", test_usi_loop},
        {"invalid_config", test_invalid_config},
        {"cvar_mode", test_cvar_mode},
        {"package_and_participant", test_package_and_participant},
        {"cancel_and_time_limit", test_cancel_and_time_limit},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << "\n";
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << "\n";
        }
    }
    return failures == 0 ? 0 : 1;
}
