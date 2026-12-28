#include "kadoka/human_policy/fetch_ledger.hpp"
#include "kadoka/human_policy/gentle_fetch.hpp"
#include "kadoka/human_policy/human_game.hpp"
#include "kadoka/human_policy/human_policy.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::dataset::SplitName;
using kadoka::human_policy::assign_mover_level;
using kadoka::human_policy::assign_strength_level;
using kadoka::human_policy::classify_training_use;
using kadoka::human_policy::compute_level_cross_evaluation;
using kadoka::human_policy::compute_policy_metrics;
using kadoka::human_policy::decide_next_fetch;
using kadoka::human_policy::FetchAction;
using kadoka::human_policy::FetchPolicy;
using kadoka::human_policy::find_human_move_index;
using kadoka::human_policy::GameOrigin;
using kadoka::human_policy::GameResult;
using kadoka::human_policy::HumanGame;
using kadoka::human_policy::is_human_vs_human;
using kadoka::human_policy::kLevelCount;
using kadoka::human_policy::PlayerSplitEntry;
using kadoka::human_policy::PolicyObservation;
using kadoka::human_policy::TemperatureSelector;
using kadoka::human_policy::TrainingUse;
using kadoka::human_policy::validate_player_isolation;
using kadoka::move_selector::ScoredMove;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throw: 指定した例外型が送出されることを確認する],
//   処理: [1: 関数を実行する] [2: 例外型が一致すれば成功とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [例外が送出されない、または型が違う場合はruntime_error]
// }
template <typename Exception, typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_move: 行先のマスだけで区別できる指し手を作る],
//   処理: [1: 行先の筋と段を設定する],
//   引数: [file: 行先の筋] [rank: 行先の段],
//   戻り値: [move: 作った指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move make_move(const std::uint8_t file, const std::uint8_t rank) {
    Move move{};
    move.from = Square{7, 7};
    move.to = Square{file, rank};
    return move;
}

// {
//   責務: [test_strength_level: 棋力帯の境界・欠損・不正な境界を検証する],
//   処理: [1: 境界の上下と境界値そのものを検証する] [2: 非有限のRatingは除外されることを確かめる] [3: 不正な境界を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_strength_level() {
    // 境界値はテストの入力として与える。実装側は数値を持たない。
    const std::vector<double> boundaries{1000.0, 1500.0, 2000.0};
    require(assign_strength_level(999.0, boundaries) == 0u, "below first boundary is level 0");
    require(assign_strength_level(1000.0, boundaries) == 1u, "boundary value goes to the upper level");
    require(assign_strength_level(1499.9, boundaries) == 1u, "inside second level");
    require(assign_strength_level(2000.0, boundaries) == 3u, "last boundary goes to the top level");
    require(assign_strength_level(5000.0, boundaries) == 3u, "above last boundary is the top level");
    require(!assign_strength_level(std::numeric_limits<double>::quiet_NaN(), boundaries).has_value(),
            "NaN rating is excluded");
    require(!assign_strength_level(std::numeric_limits<double>::infinity(), boundaries).has_value(),
            "infinite rating is excluded");

    expect_throw<std::invalid_argument>([] { assign_strength_level(1.0, std::vector<double>{1.0, 2.0}); },
                                        "wrong boundary count must throw");
    expect_throw<std::invalid_argument>([] { assign_strength_level(1.0, std::vector<double>{1.0, 1.0, 2.0}); },
                                        "equal boundaries must throw");
    expect_throw<std::invalid_argument>([] { assign_strength_level(1.0, std::vector<double>{3.0, 2.0, 4.0}); },
                                        "descending boundaries must throw");
    expect_throw<std::invalid_argument>(
        [] { assign_strength_level(1.0, std::vector<double>{1.0, std::numeric_limits<double>::quiet_NaN(), 2.0}); },
        "NaN boundary must throw");
}

// {
//   責務: [test_mover_level: 棋力帯の割り当てが着手者本人の Rating だけで決まることを検証する],
//   処理: [1: 先手の手は先手の Rating で決まる] [2: 後手の手は後手の Rating で決まる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_mover_level() {
    const std::vector<double> boundaries{1000.0, 1500.0, 2000.0};
    // 先手は下位、後手は上位。着手者ごとに別の帯へ入ることを確かめる。
    require(assign_mover_level(true, 900.0, 2500.0, boundaries) == 0u, "sente move uses sente rating");
    require(assign_mover_level(false, 900.0, 2500.0, boundaries) == 3u, "gote move uses gote rating");
}

// {
//   責務: [test_policy_metrics: 順位・同点・確率0・不正入力の扱いを検証する],
//   処理: [1: 順位別の一致と交差エントロピーを確かめる] [2: 同点を人間に有利に数えないことを確かめる] [3: 確率0で無限大になることを確かめる] [4: 不正入力を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_policy_metrics() {
    // 人間の手は2位（確率0.3）。top1は外れ、top3とtop5は当たる。
    const std::vector<PolicyObservation> second{{{0.5, 0.3, 0.2}, 1}};
    const auto second_metrics = compute_policy_metrics(second);
    require(second_metrics.count == 1u, "count");
    require(second_metrics.top1_accuracy == 0.0, "second place is not top1");
    require(second_metrics.top3_recall == 1.0, "second place is in top3");
    require(second_metrics.top5_recall == 1.0, "second place is in top5");
    require(std::abs(second_metrics.mean_cross_entropy - (-std::log(0.3))) < 1e-12, "cross entropy of actual move");

    // 同点の手は人間の手より上位として数え、人間の手は2位にする。
    const std::vector<PolicyObservation> tie{{{0.5, 0.5}, 1}};
    require(compute_policy_metrics(tie).top1_accuracy == 0.0, "ties count against the human move");

    // 確率0の人間の手は平滑化せず、平均を無限大にする。
    const std::vector<PolicyObservation> zero{{{1.0, 0.0}, 1}, {{0.5, 0.5}, 0}};
    require(std::isinf(compute_policy_metrics(zero).mean_cross_entropy), "zero probability gives +inf");

    // 1位の一致と平均の確認。
    const std::vector<PolicyObservation> mixed{{{0.6, 0.4}, 0}, {{0.1, 0.9}, 0}};
    const auto mixed_metrics = compute_policy_metrics(mixed);
    require(mixed_metrics.top1_accuracy == 0.5, "one of two is top1");

    expect_throw<std::invalid_argument>([] { compute_policy_metrics({}); }, "empty observations must throw");
    expect_throw<std::invalid_argument>([] { compute_policy_metrics(std::vector<PolicyObservation>{{{0.5, 0.4}, 0}}); },
                                        "sum must be one");
    expect_throw<std::invalid_argument>(
        [] { compute_policy_metrics(std::vector<PolicyObservation>{{{1.5, -0.5}, 0}}); },
        "negative probability must throw");
    expect_throw<std::invalid_argument>([] { compute_policy_metrics(std::vector<PolicyObservation>{{{1.0}, 1}}); },
                                        "actual index out of range");
    expect_throw<std::invalid_argument>([] { compute_policy_metrics(std::vector<PolicyObservation>{{{}, 0}}); },
                                        "empty legal moves must throw");
}

// {
//   責務: [test_level_cross_evaluation: 同じ帯のモデルが厳密に最もよく当たる判定と、同点・件数不一致・空の拒否を検証する],
//   処理: [1: 対角が厳密に最良の場合を確かめる] [2: 同点の帯は最良と数えないことを確かめる] [3: 件数の違い・空の列を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_level_cross_evaluation() {
    // 帯 d の局面では、モデル m == d だけが人間の手（添字0）を1位に置く。
    const auto make_grid = [](const std::size_t tie_model, const std::size_t tie_data) {
        std::array<std::array<std::vector<PolicyObservation>, kLevelCount>, kLevelCount> grid{};
        for (std::size_t model = 0; model < kLevelCount; ++model) {
            for (std::size_t data = 0; data < kLevelCount; ++data) {
                const bool human_first = model == data || (model == tie_model && data == tie_data);
                const std::vector<double> probabilities =
                    human_first ? std::vector<double>{0.9, 0.1} : std::vector<double>{0.1, 0.9};
                grid[model][data] = {{probabilities, 0}, {probabilities, 0}};
            }
        }
        return grid;
    };

    const auto strict = compute_level_cross_evaluation(make_grid(kLevelCount, kLevelCount));
    for (std::size_t data = 0; data < kLevelCount; ++data) {
        require(strict.diagonal_strictly_best[data], "own level is strictly best");
        require(strict.metrics[data][data].top1_accuracy == 1.0, "own level top1 is 1.0");
        require(strict.metrics[(data + 1) % kLevelCount][data].top1_accuracy == 0.0, "other level top1 is 0.0");
    }

    // 帯 2 の局面で、モデル 0 が自帯と同じ Top-1 になる場合は厳密な最良と数えない。
    const auto tied = compute_level_cross_evaluation(make_grid(0, 2));
    require(!tied.diagonal_strictly_best[2], "tie is not strictly best");
    require(tied.diagonal_strictly_best[0] && tied.diagonal_strictly_best[1] && tied.diagonal_strictly_best[3],
            "other bands are unaffected by the tie");

    // 同じ局面の帯で件数が違うモデルは比較しない。空の列は compute_policy_metrics が拒否する。
    auto mismatched = make_grid(kLevelCount, kLevelCount);
    mismatched[1][0].pop_back();
    expect_throw<std::invalid_argument>([&mismatched] { compute_level_cross_evaluation(mismatched); },
                                        "counts must match within a data level");
    auto empty_cell = make_grid(kLevelCount, kLevelCount);
    empty_cell[3][3].clear();
    expect_throw<std::invalid_argument>([&empty_cell] { compute_level_cross_evaluation(empty_cell); },
                                        "empty observation list must throw");
}

// {
//   責務: [test_temperature_selector: 温度付き抽選の再現性・極端な温度・無効候補・不正な温度を検証する],
//   処理: [1: 空と無効候補の扱いを確かめる] [2: 同じseedで同じ列になることを確かめる] [3: 低温で最大logitの手になることを確かめる] [4: 不正な温度を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_temperature_selector() {
    const std::vector<ScoredMove> empty;
    TemperatureSelector selector(1.0, 7u);
    require(selector.name() == "temperature", "name");
    require(!selector.select(empty).has_value(), "empty candidates give nullopt");

    const std::vector<ScoredMove> invalid_only{{make_move(1, 1), std::numeric_limits<double>::quiet_NaN()},
                                               {make_move(2, 2), std::numeric_limits<double>::infinity()}};
    require(!selector.select(invalid_only).has_value(), "non-finite scores are ignored");

    const std::vector<ScoredMove> candidates{
        {make_move(1, 1), 0.0}, {make_move(2, 2), 1.0}, {make_move(3, 3), 2.0}, {make_move(4, 4), 0.5}};
    TemperatureSelector first(1.0, 42u);
    TemperatureSelector second(1.0, 42u);
    for (int i = 0; i < 50; ++i) {
        const auto lhs = first.select(candidates);
        const auto rhs = second.select(candidates);
        require(lhs.has_value() && rhs.has_value() && lhs->to == rhs->to, "same seed gives the same sequence");
    }

    // 温度を極端に下げると、最大logitの手に集中する。
    TemperatureSelector cold(1e-6, 1u);
    for (int i = 0; i < 20; ++i) {
        const auto chosen = cold.select(candidates);
        require(chosen.has_value() && chosen->to == make_move(3, 3).to, "low temperature picks the argmax");
    }

    expect_throw<std::invalid_argument>([] { static_cast<void>(TemperatureSelector(0.0, 1u)); },
                                        "zero temperature must throw");
    expect_throw<std::invalid_argument>(
        [] { static_cast<void>(TemperatureSelector(std::numeric_limits<double>::infinity(), 1u)); },
        "infinite temperature must throw");
}

// {
//   責務: [test_player_isolation: 同じプレイヤーが複数の分割へ入る漏洩を検出する],
//   処理: [1: 同じ分割だけに入る場合は通ることを確かめる] [2: 別の分割に入る場合は拒否することを確かめる] [3: 空のキーを拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_player_isolation() {
    const std::vector<PlayerSplitEntry> clean{
        {"hash-a", SplitName::training}, {"hash-a", SplitName::training}, {"hash-b", SplitName::test}};
    validate_player_isolation(clean);

    const std::vector<PlayerSplitEntry> leaked{{"hash-a", SplitName::training}, {"hash-a", SplitName::validation}};
    expect_throw<std::runtime_error>([&leaked] { validate_player_isolation(leaked); },
                                     "player in two splits must be detected");

    const std::vector<PlayerSplitEntry> empty_key{{"", SplitName::training}};
    expect_throw<std::invalid_argument>([&empty_key] { validate_player_isolation(empty_key); },
                                        "empty player key must throw");
}

// {
//   責務: [test_human_game_filter: 人間同士の棋譜だけを教師に使えるかの判定を検証する],
//   処理: [1: 人間同士・確認済み・指し手ありの棋譜が通ることを確かめる] [2: 由来・確認・指し手の欠けた棋譜が落ちることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [条件が違えばruntime_error]
// }
void test_human_game_filter() {
    HumanGame game;
    game.origin = GameOrigin::human_vs_human;
    game.human_verified = true;
    game.moves = {"7g7f", "3c3d"};
    game.result = GameResult::sente_win;
    require(is_human_vs_human(game), "verified human game with moves must be usable");

    HumanGame self_play = game;
    self_play.origin = GameOrigin::self_play;
    require(!is_human_vs_human(self_play), "self-play record must not be a teacher");

    HumanGame engine = game;
    engine.origin = GameOrigin::engine_game;
    require(!is_human_vs_human(engine), "engine game must not be a teacher");

    HumanGame ai_record = game;
    ai_record.origin = GameOrigin::ai_record;
    require(!is_human_vs_human(ai_record), "AI record must not be a teacher");

    HumanGame unknown = game;
    unknown.origin = GameOrigin::unknown;
    require(!is_human_vs_human(unknown), "unknown origin must not be a teacher");

    HumanGame unverified = game;
    unverified.human_verified = false;
    require(!is_human_vs_human(unverified), "unverified game must not be a teacher");

    HumanGame empty_moves = game;
    empty_moves.moves.clear();
    require(!is_human_vs_human(empty_moves), "game without moves must not be a teacher");
}

// {
//   責務: [test_gentle_fetch: Gentle Fetcher の待機と再試行の判定を検証する],
//   処理: [1: 成功・バックオフ・Retry-After・上限・停止の判定を確かめる] [2: 不正な入力が拒否されることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [条件が違えばruntime_errorまたは例外型の不一致]
// }
void test_gentle_fetch() {
    const FetchPolicy policy{1.0, 2.0, 60.0, 0.5, 3};

    const auto ok = decide_next_fetch(policy, 200, std::nullopt, 0, 0.0, false);
    require(ok.action == FetchAction::proceed && ok.wait_seconds == 1.0, "2xx must proceed after base interval");
    const auto jittered = decide_next_fetch(policy, 200, std::nullopt, 0, 0.5, false);
    require(jittered.wait_seconds == 1.25, "jitter must add ratio times unit to the interval");

    const auto first_429 = decide_next_fetch(policy, 429, std::nullopt, 0, 0.0, false);
    require(first_429.action == FetchAction::retry && first_429.wait_seconds == 2.0, "first backoff must be base");
    const auto second_503 = decide_next_fetch(policy, 503, std::nullopt, 1, 0.0, false);
    require(second_503.action == FetchAction::retry && second_503.wait_seconds == 4.0, "backoff must double");
    const auto exhausted = decide_next_fetch(policy, 503, std::nullopt, 2, 0.0, false);
    require(exhausted.action == FetchAction::stop, "attempts at the limit must stop");

    const auto honored = decide_next_fetch(policy, 429, 10.0, 1, 0.0, false);
    require(honored.wait_seconds == 10.0, "Retry-After longer than backoff must be honored");
    const auto short_hint = decide_next_fetch(policy, 429, 1.0, 1, 0.0, false);
    require(short_hint.wait_seconds == 4.0, "short Retry-After must not shorten the backoff");

    const FetchPolicy long_run{1.0, 2.0, 60.0, 0.0, 100};
    const auto capped = decide_next_fetch(long_run, 500, std::nullopt, 10, 0.0, false);
    require(capped.action == FetchAction::retry && capped.wait_seconds == 60.0, "backoff must respect the maximum");

    const auto killed = decide_next_fetch(policy, 200, std::nullopt, 0, 0.0, true);
    require(killed.action == FetchAction::stop, "kill switch must stop even on success");
    const auto forbidden = decide_next_fetch(policy, 403, std::nullopt, 0, 0.0, false);
    require(forbidden.action == FetchAction::stop, "policy-change statuses must stop");
    const auto not_found = decide_next_fetch(policy, 404, std::nullopt, 0, 0.0, false);
    require(not_found.action == FetchAction::stop, "404 must stop");

    expect_throw<std::invalid_argument>([&policy] { decide_next_fetch(policy, 200, std::nullopt, 0, 1.0, false); },
                                        "jitter_unit at 1 must be rejected");
    expect_throw<std::invalid_argument>([&policy] { decide_next_fetch(policy, 429, -1.0, 0, 0.0, false); },
                                        "negative Retry-After must be rejected");
    const FetchPolicy bad_jitter{1.0, 2.0, 60.0, 2.0, 3};
    expect_throw<std::invalid_argument>(
        [&bad_jitter] { decide_next_fetch(bad_jitter, 200, std::nullopt, 0, 0.0, false); },
        "jitter_ratio above 1 must be rejected");
    const FetchPolicy bad_max{1.0, 2.0, 1.0, 0.0, 3};
    expect_throw<std::invalid_argument>([&bad_max] { decide_next_fetch(bad_max, 200, std::nullopt, 0, 0.0, false); },
                                        "backoff maximum below base must be rejected");
}

// {
//   責務: [test_training_use_boundary: 教師と自己評価の境界、および合法手上の人間の手の添字対応を検証する],
//   処理: [1: 人間同士の棋譜だけが教師になることを確かめる] [2: 自己対局は自己評価に回り教師にならないことを確かめる] [3: 添字の一致・不一致・空・重複を確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [条件が違えばruntime_error]
// }
void test_training_use_boundary() {
    HumanGame human;
    human.origin = GameOrigin::human_vs_human;
    human.human_verified = true;
    human.moves = {"7g7f"};
    require(classify_training_use(human) == TrainingUse::policy_teacher, "verified human game must be a teacher");

    HumanGame self_play = human;
    self_play.origin = GameOrigin::self_play;
    require(classify_training_use(self_play) == TrainingUse::self_evaluation_only,
            "self-play game must be used only for self-evaluation");

    HumanGame self_play_empty = self_play;
    self_play_empty.moves.clear();
    require(classify_training_use(self_play_empty) == TrainingUse::excluded,
            "self-play game without moves must be excluded");

    HumanGame engine = human;
    engine.origin = GameOrigin::engine_game;
    require(classify_training_use(engine) == TrainingUse::excluded, "engine game must be excluded");

    HumanGame unverified = human;
    unverified.human_verified = false;
    require(classify_training_use(unverified) == TrainingUse::excluded, "unverified human game must not be a teacher");

    const std::vector<std::string> legal = {"7g7f", "2g2f", "1g1f"};
    require(find_human_move_index(legal, "2g2f") == std::optional<std::size_t>{1},
            "matching legal move must return its index");
    require(!find_human_move_index(legal, "9a9b").has_value(), "illegal human move must not match");
    require(!find_human_move_index(legal, "").has_value(), "empty human move must not match");
    require(!find_human_move_index({}, "7g7f").has_value(), "empty legal list must not match");
    expect_throw<std::invalid_argument>([] { find_human_move_index({"7g7f", "7g7f"}, "7g7f"); },
                                        "duplicate legal moves must be rejected");
}

// {
//   責務: [test_fetch_ledger: 取得台帳の重複防止・カーソル・保存と復元の往復・不正な形式の拒否を検証する],
//   処理: [1: 初回と2回目の記録を区別する] [2: カーソルの区切り文字を拒否する] [3: 保存と復元が往復することを確かめる] [4: 不正な保存形式を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗した場合runtime_error]
// }
void test_fetch_ledger() {
    using kadoka::human_policy::FetchLedger;
    FetchLedger ledger;
    require(ledger.cursor().empty(), "new ledger must start from the head");
    require(ledger.record_if_new("hash-a"), "first record of a game must be new");
    require(!ledger.record_if_new("hash-a"), "second record of the same game must be a duplicate");
    require(ledger.contains("hash-a") && !ledger.contains("hash-b"), "contains must reflect recorded games");
    require(ledger.game_count() == 1, "duplicate record must not increase the count");
    expect_throw<std::invalid_argument>([&] { ledger.record_if_new(""); }, "empty game id must be rejected");
    expect_throw<std::invalid_argument>([&] { ledger.record_if_new("a\tb"); }, "tab in game id must be rejected");
    expect_throw<std::invalid_argument>([&] { ledger.set_cursor("p2\n"); }, "line break in cursor must be rejected");

    ledger.set_cursor("page-3");
    ledger.record_if_new("hash-b");
    const std::string text = ledger.serialize();
    require(text == "cursor\tpage-3\ngame\thash-a\ngame\thash-b\n",
            "serialized ledger must list the cursor first and games in ascending order");
    const FetchLedger restored = FetchLedger::deserialize(text);
    require(restored.cursor() == "page-3", "restored cursor must match");
    require(restored.game_count() == 2 && restored.contains("hash-b"), "restored games must match");
    require(restored.serialize() == text, "serialize and deserialize must round-trip");

    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize("game\thash-a\n"); },
                                        "game line before cursor line must be rejected");
    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize("cursor\t\ncursor\t\n"); },
                                        "second cursor line must be rejected");
    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize("cursor\t\ngame\tx\ngame\tx\n"); },
                                        "duplicate game line must be rejected");
    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize("cursor\t\nfoo\tbar\n"); },
                                        "unknown prefix must be rejected");
    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize("cursor\t\ngame\tx"); },
                                        "last line without line break must be rejected");
    expect_throw<std::invalid_argument>([] { FetchLedger::deserialize(""); },
                                        "empty text without cursor line must be rejected");
}

} // namespace

int main() {
    try {
        test_strength_level();
        test_mover_level();
        test_policy_metrics();
        test_level_cross_evaluation();
        test_temperature_selector();
        test_player_isolation();
        test_human_game_filter();
        test_training_use_boundary();
        test_gentle_fetch();
        test_fetch_ledger();
    } catch (const std::exception& error) {
        std::cerr << "human_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "human_policy_test passed\n";
    return 0;
}
