#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_game.hpp"
#include "kadoka/katai/katai_tuning.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveEvaluator;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::bad_move::SafetySelectionConfig;
using kadoka::katai::KataiGameEndReason;
using kadoka::katai::KataiGameOptions;
using kadoka::katai::KataiGameRecord;
using kadoka::katai::KataiGameResult;
using kadoka::katai::KataiTuningPolicy;
using kadoka::katai::LeagueTuningSummary;
using kadoka::katai::play_katai_game;
using kadoka::katai::update_katai_thresholds;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの小数が許容誤差内で一致するかを返す],
//   処理: [1: 差の絶対値を 1e-9 と比べる],
//   引数: [lhs: 比較する値] [rhs: 比較する値],
//   戻り値: [equal: 一致すれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

// {
//   責務: [ConstantEvaluator: 全合法手に同じ badness と confidence を返す試験用の評価器],
//   処理: [1: 入力の合法手ごとに同じ値の評価を作る],
//   フィールド: [badness_: 全手の badness] [confidence_: 全手の confidence]
// }
class ConstantEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [ConstantEvaluator: 固定の badness と confidence を受け取って作る],
    //   引数: [badness: 全手の badness（[0, 1]）] [confidence: 全手の confidence（[0, 1]）],
    //   戻り値: [evaluator: 作った評価器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    ConstantEvaluator(double badness, double confidence) : badness_(badness), confidence_(confidence) {}

    // {
    //   責務: [name: 試験用の評価器名を返す],
    //   戻り値: [name: "constant_test"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "constant_test";
    }

    // {
    //   責務: [evaluate: 入力の合法手ごとに同じ値の評価を返す],
    //   処理: [1: 合法手を入力順に並べ、badness と confidence を入れる],
    //   引数: [position: 未使用] [legal_moves: 評価対象の合法手],
    //   戻り値: [evaluation: 合法手ごとの評価],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& /*position*/,
                                             std::span<const Move> legal_moves) const override {
        BadMoveEvaluation evaluation{};
        for (const Move& move : legal_moves) {
            BadMoveScore score{};
            score.move = move;
            score.badness = badness_;
            score.confidence = confidence_;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

  private:
    double badness_;
    double confidence_;
};

// {
//   責務: [replay_is_legal: 記録の手順が開始局面から全て合法で、終局局面に一致することを確かめる],
//   処理: [1: 各手を合法手の列と照合して適用する] [2: 最後の局面の SFEN を記録と比べる],
//   引数: [record: 検査する対局の記録],
//   戻り値: [ok: 全て一致すれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool replay_is_legal(const KataiGameRecord& record) {
    Position position = Position::from_sfen(record.start_sfen);
    for (const Move& move : record.moves) {
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        bool found = false;
        for (const Move& candidate : legal) {
            if (kadoka::bad_move::same_move(candidate, move)) {
                found = true;
                break;
            }
        }
        if (!found)
            return false;
        position = position.after_move(move);
    }
    return position.to_sfen() == record.final_sfen;
}

// {
//   責務: [test_mate_start_ends_immediately: 手番側が詰んでいる局面は手を指さずに終わり、勝者が正しい],
//   処理: [1: 詰みの局面から対局する] [2: 手数0・終局理由 Terminal・後手勝ちを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_mate_start_ends_immediately() {
    const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    const RuleBasedBadMoveEvaluator evaluator{};
    const KataiGameRecord record = play_katai_game(mate, evaluator, KataiGameOptions{});
    require(record.moves.empty(), "a checkmated side must not move");
    require(record.end_reason == KataiGameEndReason::Terminal, "mate must end the game as terminal");
    require(record.result == KataiGameResult::WhiteWin, "the side to move is mated, so White wins");
    require(record.decisions == 0, "no decision is made in a terminal position");
}

// {
//   責務: [test_fixed_seed_plays_to_the_end: 平手から固定 seed で最大手数まで進み、全手が合法で同じ入力は同じ手順になる],
//   処理: [1: 平手から最大40手で対局する] [2: 最大手数で引き分けと記録されることを確かめる]
//         [3: 手順を再生して全手が合法で終局局面が一致することを確かめる] [4: 同じ入力で2回対局して手順が一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_fixed_seed_plays_to_the_end() {
    const Position start = Position::startpos();
    const RuleBasedBadMoveEvaluator evaluator{};
    KataiGameOptions options{};
    options.max_plies = 40;
    options.tie_break_seed = 7;

    const KataiGameRecord first = play_katai_game(start, evaluator, options);
    require(first.end_reason == KataiGameEndReason::MaxPlies, "40 plies must end the game at the cap");
    require(first.result == KataiGameResult::Draw, "the ply cap must be a draw");
    require(first.moves.size() == 40, "every ply up to the cap must be played");
    require(first.decisions == 40, "one decision per played move is expected");
    require(first.tie_break_seed.has_value() && *first.tie_break_seed == 7, "the seed must be recorded");
    require(replay_is_legal(first), "every recorded move must be legal and reach the final position");

    const KataiGameRecord second = play_katai_game(start, evaluator, options);
    require(second.final_sfen == first.final_sfen, "the same seed must reach the same final position");
    require(second.moves.size() == first.moves.size(), "the same seed must play the same number of moves");
    for (std::size_t index = 0; index < first.moves.size(); ++index) {
        require(kadoka::bad_move::same_move(first.moves[index], second.moves[index]),
                "the same seed must play the same moves");
    }
}

// {
//   責務: [test_seed_changes_tie_breaks: seed を変えると同点の手の選ばれ方が変わり、seed を外すと生成順になる],
//   処理: [1: 初期局面の先頭手を seed 1〜8 で集める] [2: 2種類以上の先頭手が出ることを確かめる]
//         [3: seed 無しの先頭手が生成順の先頭と一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_seed_changes_tie_breaks() {
    const Position start = Position::startpos();
    const RuleBasedBadMoveEvaluator evaluator{};
    std::set<std::string> first_moves;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        KataiGameOptions options{};
        options.max_plies = 1;
        options.tie_break_seed = seed;
        const KataiGameRecord record = play_katai_game(start, evaluator, options);
        require(record.moves.size() == 1, "one ply must be played");
        first_moves.insert(kadoka::shogi::move_to_usi(record.moves.front()));
    }
    require(first_moves.size() > 1, "different seeds must change the tie-break order");

    KataiGameOptions unseeded{};
    unseeded.max_plies = 1;
    const KataiGameRecord record = play_katai_game(start, evaluator, unseeded);
    require(!record.tie_break_seed.has_value(), "no seed must be recorded as no seed");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    require(kadoka::bad_move::same_move(record.moves.front(), legal.front()),
            "without a seed the first generated move must be chosen among ties");
}

// {
//   責務: [test_all_unsafe_counts_least_bad: 全候補が危険な局面では least-bad を指し続け、判断数と least-bad 数が一致する],
//   処理: [1: 全手の badness を閾値以上にして6手指す] [2: 手数・判断数・least-bad 数が一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_all_unsafe_counts_least_bad() {
    const ConstantEvaluator evaluator(0.9, 1.0);
    KataiGameOptions options{};
    options.max_plies = 6;
    options.tie_break_seed = 3;
    const KataiGameRecord record = play_katai_game(Position::startpos(), evaluator, options);
    require(record.moves.size() == 6, "the engine must keep playing when all moves are unsafe");
    require(record.decisions == 6, "one decision per move");
    require(record.least_bad_decisions == 6, "every decision must be least-bad");
    require(record.result == KataiGameResult::Draw && record.end_reason == KataiGameEndReason::MaxPlies,
            "the ply cap must end the game");
    require(replay_is_legal(record), "least-bad moves must be legal");
}

// {
//   責務: [test_low_confidence_is_relaxed: 信頼度が下限に届く候補が無いと下限を外して指し、その回数を記録する],
//   処理: [1: 全手の confidence を 0 にし、下限を 0.5 にして3手指す] [2: 再選択の回数が手数と一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_low_confidence_is_relaxed() {
    const ConstantEvaluator evaluator(0.1, 0.0);
    KataiGameOptions options{};
    options.max_plies = 3;
    options.selection.min_confidence = 0.5;
    const KataiGameRecord record = play_katai_game(Position::startpos(), evaluator, options);
    require(record.moves.size() == 3, "the game must continue when confidence is too low");
    require(record.low_confidence_fallbacks == 3, "each relaxed decision must be counted");
    require(record.least_bad_decisions == 0, "a relaxed decision with low badness is not least-bad");
    require(!record.tie_break_seed.has_value(), "no seed was given");
}

// {
//   責務: [test_threshold_moves_toward_safety: 敗率が高いと閾値が下がり、least-bad が多いと上がり、範囲を越えない],
//   処理: [1: 敗率が高い集計で閾値が step だけ下がることを確かめる] [2: least-bad が多い集計で上がることを確かめる]
//         [3: 対局数0では動かさない] [4: 下限で止まることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_threshold_moves_toward_safety() {
    const SafetySelectionConfig current{};
    const KataiTuningPolicy policy{};

    const LeagueTuningSummary lossy{10, 6, 100, 0};
    const SafetySelectionConfig lower = update_katai_thresholds(current, lossy, policy);
    require(near(lower.unsafe_threshold, current.unsafe_threshold - policy.step),
            "high loss rate must lower the threshold");

    const LeagueTuningSummary starved{10, 1, 100, 30};
    const SafetySelectionConfig higher = update_katai_thresholds(current, starved, policy);
    require(near(higher.unsafe_threshold, current.unsafe_threshold + policy.step),
            "high least-bad rate must raise the threshold");

    const SafetySelectionConfig unchanged = update_katai_thresholds(current, LeagueTuningSummary{}, policy);
    require(near(unchanged.unsafe_threshold, current.unsafe_threshold), "no games must keep the threshold");

    SafetySelectionConfig low{};
    low.unsafe_threshold = 0.06;
    const SafetySelectionConfig floored = update_katai_thresholds(low, lossy, policy);
    require(near(floored.unsafe_threshold, policy.min_unsafe_threshold), "the threshold must stop at the minimum");
    require(near(floored.min_confidence, low.min_confidence), "the confidence floor must not change");
}

// {
//   責務: [test_threshold_rejects_bad_input: 件数の矛盾や範囲外の方針を拒否する],
//   処理: [1: 敗局が対局数を超える集計を拒否する] [2: step が 0 の方針を拒否する] [3: 閾値の範囲が逆転した方針を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_threshold_rejects_bad_input() {
    const SafetySelectionConfig current{};
    bool rejected = false;
    try {
        (void)update_katai_thresholds(current, LeagueTuningSummary{1, 2, 10, 0}, KataiTuningPolicy{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "losses above games must be rejected");

    rejected = false;
    KataiTuningPolicy zero_step{};
    zero_step.step = 0.0;
    try {
        (void)update_katai_thresholds(current, LeagueTuningSummary{10, 1, 10, 1}, zero_step);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a zero step must be rejected");

    rejected = false;
    KataiTuningPolicy reversed{};
    reversed.min_unsafe_threshold = 0.9;
    reversed.max_unsafe_threshold = 0.1;
    try {
        (void)update_katai_thresholds(current, LeagueTuningSummary{10, 1, 10, 1}, reversed);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a reversed threshold range must be rejected");
}

} // namespace

int main() {
    try {
        test_mate_start_ends_immediately();
        test_fixed_seed_plays_to_the_end();
        test_seed_changes_tie_breaks();
        test_all_unsafe_counts_least_bad();
        test_low_confidence_is_relaxed();
        test_threshold_moves_toward_safety();
        test_threshold_rejects_bad_input();
    } catch (const std::exception& error) {
        std::cerr << "katai_game_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "katai_game_test passed\n";
    return 0;
}
