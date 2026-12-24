#include "kadoka/datagen/game_restore.hpp"
#include "kadoka/datagen/generation_quality.hpp"
#include "kadoka/datagen/league_config.hpp"
#include "kadoka/datagen/league_schedule.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/* {
  "責務": "expect: 失敗した契約検証を位置と共にテスト失敗へ変換する",
  "引数": "condition: 成立を期待する条件 / message: 失敗理由",
  "処理": "条件が偽なら例外を送出する",
  "戻り値": "なし"
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_throws_invalid: 例外 std::invalid_argument が送出されることを確かめる",
  "引数": "action: 実行する処理 / message: 失敗理由",
  "処理": "処理を実行し、invalid_argument が出なければ失敗にする",
  "戻り値": "なし"
} */
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    try {
        static_cast<void>(action());
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "expected_target_index: family 名から強める特徴の添字を返す（テスト用の固定表）",
  "引数": "family: family 名",
  "戻り値": "対象特徴の添字。balanced と特殊規則は -1",
  "処理": "12 family の表を線形に探す。表は tools の既定表と同じ順で書く（#500）"
} */
int expected_target_index(const std::string& family) {
    const std::vector<std::pair<std::string, int>> table{
        {"dg_material", 0},  {"dg_king_safety", 1}, {"dg_mobility", 2}, {"dg_control", 3},
        {"dg_tactical", 4},  {"dg_balanced", -1},   {"dg_attack", 5},   {"dg_defense", 1},
        {"dg_promotion", 6}, {"dg_development", 7}, {"dg_drop", 8},     {"dg_endgame", 9},
    };
    for (const auto& [name, index] : table) {
        if (name == family)
            return index;
    }
    throw std::runtime_error("unknown family in test table");
}

} // namespace

/* {
  "責務": "main: 60参加者の構成・登録・重み・選択段階・検証を確認する",
  "引数": "なし",
  "戻り値": "全検証成功時0",
  "処理": "設定数と名前、登録の再現性と重複拒否、family重みと特徴fixture、選択段階と入力検証、先後入替ジョブ・再開・台帳、履歴の合法再生、生成品質レポートを順に検証する"
} */
int main() {
    using kadoka::datagen::EvalFeature;
    using kadoka::datagen::FeatureVector;
    using kadoka::datagen::LeagueParticipantConfig;
    using kadoka::datagen::SelectorLevel;
    using kadoka::datagen::SelectorParams;

    // 1. 設定の構成: 基本48体（12 family × 4段階）と特殊12体で計60件
    const auto configs = kadoka::datagen::league_configs();
    expect(configs.size() == 60, "league must contain exactly 60 participants");
    std::set<std::string> names;
    std::size_t special_count = 0;
    for (const auto& config : configs) {
        expect(names.insert(config.name).second, "participant names must be unique");
        if (config.special)
            ++special_count;
    }
    expect(special_count == 12, "league must contain 12 special participants");
    expect(names.count("dg_material_r0") == 1 && names.count("dg_endgame_r3") == 1,
           "base names must follow dg_<family>_r<n>");
    expect(names.count("dg_weight_mix") == 1 && names.count("dg_opening_mix") == 1,
           "special names must use the dg_ prefix");

    // 2. 登録: 60件が登録でき、同じ設定からは同じID集合になり、保存と復元で失われない
    kadoka::best::ParticipantRegistry registry;
    kadoka::datagen::register_league(registry);
    expect(registry.participants().size() == 60, "registry must hold all 60 league participants");
    kadoka::best::ParticipantRegistry second;
    kadoka::datagen::register_league(second);
    expect(second.participants().size() == 60, "second registry must hold 60 participants");
    for (const auto& [id, participant] : registry.participants()) {
        (void)participant;
        expect(second.find(kadoka::best::ParticipantId{id}) != nullptr,
               "the same league settings must give the same participant IDs");
    }
    const auto restored = kadoka::best::deserialize_registry(kadoka::best::serialize_registry(registry));
    expect(restored.participants().size() == 60, "serialized league must restore all participants");

    // 3. 重複登録は拒否され、既存の登録を壊さない
    bool duplicate_rejected = false;
    try {
        kadoka::datagen::register_league(registry);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registering the league twice must be rejected");
    expect(registry.participants().size() == 60, "a rejected duplicate must keep the registry unchanged");

    // 4. family重み: balanced は全特徴1、対象特徴だけ仮値3倍（#500）
    const auto balanced = kadoka::datagen::family_weights("dg_balanced");
    for (const double weight : balanced)
        expect(weight == 1.0, "balanced weights must all be 1");
    const auto attack = kadoka::datagen::family_weights("dg_attack");
    expect(attack[static_cast<std::size_t>(EvalFeature::attack)] == 3.0,
           "attack family must strengthen the attack feature");
    expect_throws_invalid([] { return kadoka::datagen::family_weights("dg_unknown"); },
                          "unknown family must be rejected");

    // 5. 特徴fixture: 候補Aは対象特徴のみ1.0、候補Bは別の特徴のみ1.2。
    //    balanced は Bを選び、対象特徴をもつ family は3倍のAを選ぶ（12 family すべて）
    for (const auto& config : configs) {
        if (config.selector != SelectorLevel::r0)
            continue;
        const int target = expected_target_index(config.family);
        const int other = (target < 0 ? 0 : (target + 1) % 10);
        FeatureVector candidate_a{};
        FeatureVector candidate_b{};
        if (target >= 0)
            candidate_a[static_cast<std::size_t>(target)] = 1.0;
        candidate_b[static_cast<std::size_t>(other)] = 1.2;
        const auto weights = kadoka::datagen::family_weights(config.family);
        const std::vector<double> scores{kadoka::datagen::weighted_score(candidate_a, weights),
                                         kadoka::datagen::weighted_score(candidate_b, weights)};
        const std::size_t chosen =
            kadoka::datagen::select_move_index(scores, kadoka::datagen::selector_params(SelectorLevel::r0), true, 1);
        const std::size_t expected = (target < 0) ? 1 : 0;
        expect(chosen == expected, "each family's feature must change the R0 choice in the fixture");
    }

    // 6. R0: 同点は最小添字。空・NaN・無限大は拒否
    const SelectorParams r0 = kadoka::datagen::selector_params(SelectorLevel::r0);
    expect(kadoka::datagen::select_move_index({0.5, 0.5, 0.1}, r0, false, 9) == 0,
           "R0 must choose the lowest index among ties");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({}, r0, true, 1); },
                          "empty candidates rejected");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({0.1, NAN}, r0, true, 1); },
                          "NaN score must be rejected");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({INFINITY}, r0, true, 1); },
                          "infinite score must be rejected");

    // 7. R1〜R3: 未校正は拒否。帯の外の候補は選ばれない。温度0はsoftmaxで拒否
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, kadoka::datagen::selector_params(SelectorLevel::r1),
                                                      false, 1);
        },
        "R1 must require calibrated scores");
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, SelectorParams{SelectorLevel::r2, 1.5, 0.0}, true, 1);
        },
        "zero temperature must be rejected for R2");
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, SelectorParams{SelectorLevel::r1, -1.0, 0.2}, true,
                                                      1);
        },
        "negative band must be rejected");

    // R2: 帯 1.5 の外（差 2.0）は候補にならず、常に最善を選ぶ
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        expect(kadoka::datagen::select_move_index({0.0, -2.0}, kadoka::datagen::selector_params(SelectorLevel::r2),
                                                  true, seed) == 0,
               "candidates outside the band must never be chosen");
    }

    // R1: 帯内の2候補だけが選ばれ、両方が現れる。同じ seed は同じ結果
    bool first_seen = false;
    bool second_seen = false;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const std::size_t chosen = kadoka::datagen::select_move_index(
            {1.0, 0.9, 0.2}, kadoka::datagen::selector_params(SelectorLevel::r1), true, seed);
        expect(chosen == 0 || chosen == 1, "R1 must choose only candidates inside the band");
        first_seen = first_seen || chosen == 0;
        second_seen = second_seen || chosen == 1;
        const std::size_t again = kadoka::datagen::select_move_index(
            {1.0, 0.9, 0.2}, kadoka::datagen::selector_params(SelectorLevel::r1), true, seed);
        expect(again == chosen, "the same seed must reproduce the same choice");
    }
    expect(first_seen && second_seen, "R1 softmax must reach both candidates inside the band");

    // R3: 帯3.0の内側は一様に抽出され、帯の外（差6）は選ばれない
    bool r3_first = false;
    bool r3_second = false;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const std::size_t chosen = kadoka::datagen::select_move_index(
            {1.0, 0.0, -5.0}, kadoka::datagen::selector_params(SelectorLevel::r3), true, seed);
        expect(chosen == 0 || chosen == 1, "R3 must exclude candidates outside the band");
        r3_first = r3_first || chosen == 0;
        r3_second = r3_second || chosen == 1;
    }
    expect(r3_first && r3_second, "R3 must reach every candidate inside the band");

    // 8. 特殊12体は balanced を基準にし、R2 の選択段階をもつ
    std::size_t special_r2 = 0;
    for (const auto& config : configs) {
        if (config.special) {
            expect(config.family == "dg_balanced" && config.selector == SelectorLevel::r2,
                   "special participants must use balanced with R2");
            ++special_r2;
        }
    }
    expect(special_r2 == 12, "all special participants must use the balanced R2 base");

    // 9. 先後入替ジョブ: 60体は1770組×2で3540件。キーは一意で、同じ組は両方の先後を持つ
    const auto jobs = kadoka::datagen::make_round_robin_jobs(configs, "initial", 7);
    expect(jobs.size() == 3540, "60 participants must give 3540 side-swapped jobs per seed");
    std::set<std::string> job_keys;
    std::set<std::pair<std::size_t, std::size_t>> ordered_pairs;
    for (const auto& job : jobs) {
        expect(job_keys.insert(job.key).second, "job keys must be unique");
        expect(job.black_index != job.white_index, "a job must not pair a participant with itself");
        ordered_pairs.insert({job.black_index, job.white_index});
    }
    expect(ordered_pairs.size() == 3540, "every ordered pair must appear exactly once");
    expect(jobs[0].black_index == 0 && jobs[0].white_index == 1 && jobs[1].black_index == 1 && jobs[1].white_index == 0,
           "the two sides of a pair must be adjacent with the first participant black first");
    expect(kadoka::datagen::job_key(configs[0].name, configs[1].name, "initial", 7) == jobs[0].key,
           "a job key must match job_key for the same inputs");
    expect(kadoka::datagen::derive_job_seed(7, jobs[0].key) == jobs[0].seed,
           "a job seed must be derived from the root seed and the key");
    expect(kadoka::datagen::make_round_robin_jobs(configs, "initial", 8)[0].seed != jobs[0].seed,
           "a different root seed must give a different job seed");
    expect_throws_invalid([] { return kadoka::datagen::job_key("a|b", "c", "initial", 1); },
                          "a '|' in a participant name must be rejected");
    expect_throws_invalid([] { return kadoka::datagen::job_key("a", "b", "", 1); },
                          "an empty opening id must be rejected");
    expect_throws_invalid(
        [&] {
            const std::vector<LeagueParticipantConfig> duplicated{configs[0], configs[0]};
            return kadoka::datagen::make_round_robin_jobs(duplicated, "initial", 1);
        },
        "duplicate participant names must be rejected");

    // 10. 再開と重複排除: 完了キーを飛ばし、同じジョブが2回あっても1件だけ残す
    std::set<std::string> done;
    for (std::size_t index = 0; index < 100; ++index)
        done.insert(jobs[index].key);
    const auto rest = kadoka::datagen::pending_jobs(jobs, done);
    expect(rest.size() == 3440, "completed jobs must be skipped on resume");
    expect(rest.front().key == jobs[100].key, "resume must keep the original job order");
    std::vector<kadoka::datagen::GameJob> doubled = jobs;
    doubled.insert(doubled.end(), jobs.begin(), jobs.end());
    expect(kadoka::datagen::pending_jobs(doubled, {}).size() == 3540, "duplicate jobs must be kept once");

    // 11. 台帳: 2回目の登録は拒否し、保存と復元で完了集合が失われない
    kadoka::datagen::JobLedger ledger;
    expect(ledger.commit(jobs[0].key), "the first commit of a job must be accepted");
    expect(!ledger.commit(jobs[0].key), "a second commit of the same job must be rejected");
    expect(ledger.contains(jobs[0].key) && ledger.size() == 1, "the ledger must hold the committed key");
    for (std::size_t index = 1; index < 50; ++index)
        expect(ledger.commit(jobs[index].key), "distinct jobs must be committed");
    const auto restored_ledger = kadoka::datagen::JobLedger::deserialize(ledger.serialize());
    expect(restored_ledger.size() == 50 && restored_ledger.serialize() == ledger.serialize(),
           "the ledger must restore the same keys after serialize");
    expect(kadoka::datagen::pending_jobs(jobs, restored_ledger.completed_keys()).size() == 3490,
           "a restored ledger must resume the remaining jobs");
    expect(kadoka::datagen::JobLedger::deserialize("").size() == 0, "an empty ledger text must give an empty ledger");
    expect_throws_invalid([] { return kadoka::datagen::JobLedger::deserialize("k\nk\n"); },
                          "a duplicate key in the ledger text must be rejected");
    expect_throws_invalid([&] { return ledger.commit(""); }, "an empty ledger key must be rejected");
    expect_throws_invalid([&] { return ledger.commit("a\nb"); }, "a line break in a ledger key must be rejected");

    // 12. 生成品質レポート: 重複ジョブは除外し、打切りを引分にせず、cell の反復率とエントロピーを出す
    using kadoka::datagen::GameEnd;
    using kadoka::datagen::GeneratedGameSummary;
    const std::vector<GeneratedGameSummary> games{
        {"a", 0, true, GameEnd::normal, {"x", "y"}, 10},
        {"b", 1, true, GameEnd::budget_cut, {"x"}, 20},
        {"a", 2, false, GameEnd::abnormal, {"z"}, 99},
        {"c", 1, false, GameEnd::abnormal, {"x", "x"}, 30},
    };
    const auto report = kadoka::datagen::compute_generation_quality(games, 3);
    expect(report.game_count == 3 && report.duplicate_job_count == 1,
           "a repeated job key must be counted once and reported");
    expect(report.legal_game_count == 2 && report.normal_end_count == 1 && report.budget_cut_count == 1 &&
               report.abnormal_end_count == 1,
           "legality and end reasons must be counted without treating a budget cut as a draw");
    expect(report.games_per_config == std::vector<std::size_t>({1, 2, 0}),
           "games must be counted per participant index");
    expect(report.position_count == 5 && report.unique_cell_count == 2,
           "positions and unique cells must come from the non-duplicate games");
    expect(std::abs(report.repeated_cell_rate - 0.6) < 1e-12, "the repeated cell rate must be (5-2)/5");
    expect(report.total_cpu_micros == 60 && std::abs(report.cpu_micros_per_unique_cell - 30.0) < 1e-12,
           "cpu time must exclude duplicate jobs and divide by unique cells");
    const double expected_entropy = -(0.8 * std::log2(0.8) + 0.2 * std::log2(0.2));
    expect(std::abs(report.cell_entropy_bits - expected_entropy) < 1e-12, "the cell entropy must match Shannon");

    const std::vector<GeneratedGameSummary> four_cells{
        {"p", 0, true, GameEnd::normal, {"a", "b", "c", "d"}, 0},
    };
    const auto uniform = kadoka::datagen::compute_generation_quality(four_cells, 1);
    expect(std::abs(uniform.cell_entropy_bits - 2.0) < 1e-12, "four equal cells must give 2 bits");
    expect(uniform.repeated_cell_rate == 0.0, "distinct cells must give a repeated rate of 0");
    expect(uniform.cpu_micros_per_unique_cell == 0.0, "zero cpu must give zero cost per cell");

    const auto empty_report = kadoka::datagen::compute_generation_quality({}, 3);
    expect(empty_report.game_count == 0 && empty_report.games_per_config.size() == 3 &&
               empty_report.repeated_cell_rate == 0.0 && empty_report.cell_entropy_bits == 0.0,
           "an empty input must give a zero report");
    expect_throws_invalid(
        [] { return kadoka::datagen::compute_generation_quality({{"", 0, true, GameEnd::normal, {}, 0}}, 1); },
        "an empty job key must be rejected");
    expect_throws_invalid(
        [] { return kadoka::datagen::compute_generation_quality({{"q", 1, true, GameEnd::normal, {}, 0}}, 1); },
        "a config index outside config_count must be rejected");
    expect_throws_invalid(
        [] { return kadoka::datagen::compute_generation_quality({{"q", 0, true, GameEnd::normal, {""}, 0}}, 1); },
        "an empty cell key must be rejected");

    // 13. 履歴復元: 合法な指し手列は各手後の局面を再現し、途中からの再開と全体の復元が一致する。非合法手は拒否する
    const std::string start = kadoka::shogi::Position::startpos().to_sfen();
    const std::vector<std::string> moves{"7g7f", "3c3d", "2g2f"};
    const auto full = kadoka::datagen::restore_history(start, moves);
    expect(full.sfen_by_ply.size() == moves.size() + 1, "history must hold the start and one position per move");
    expect(full.sfen_by_ply.front() == start, "the first history entry must be the initial position");
    expect(full.sfen_by_ply[1] != full.sfen_by_ply[0] && full.sfen_by_ply[2] != full.sfen_by_ply[1],
           "each legal move must change the position");
    const auto prefix = kadoka::datagen::restore_history(start, {"7g7f", "3c3d"});
    const auto resumed = kadoka::datagen::restore_history(prefix.sfen_by_ply.back(), {"2g2f"});
    expect(resumed.sfen_by_ply.back() == full.sfen_by_ply.back(),
           "resuming from the restored prefix must reach the same final position");
    expect(kadoka::datagen::restore_history(start, {}).sfen_by_ply.size() == 1,
           "an empty move list must return only the initial position");
    expect_throws_invalid([&start] { return kadoka::datagen::restore_history(start, {"5e5d"}); },
                          "an illegal move must be rejected");
    expect_throws_invalid([] { return kadoka::datagen::restore_history("not a sfen", {}); },
                          "an invalid initial SFEN must be rejected");

    return 0;
}
