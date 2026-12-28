#include "kadoka/best/promotion_evidence.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::best;

int failures = 0;

// {"責務": {"check": "条件を確かめ、失敗を数える"}, "引数": {"ok": "条件", "name": "確認名"}}
void check(bool ok, const char* name) {
    if (!ok) {
        std::cerr << "FAIL: " << name << '\n';
        ++failures;
    }
}

// {"責務": {"throws": "指定の例外が出るかを返す"}, "引数": {"f": "処理"}, "戻り値": ["出ればtrue"]}
template <typename E, typename F> bool throws(F f) {
    try {
        f();
    } catch (const E&) {
        return true;
    }
    return false;
}

// {"責務": {"tally": "200局の成績を得点率から作る"}, "引数": {"wins": "勝ち数"}, "戻り値": ["成績"]}
Tally tally(std::uint64_t wins) {
    return {wins, 200 - wins, 0};
}

// {"責務": {"good_evidence": "全条件を満たす証拠を作る"}, "引数": {"champion・candidate": "モデルID"},
// "戻り値": ["証拠"]}
PromotionEvidence good_evidence(const std::string& champion = "champ", const std::string& candidate = "cand") {
    PromotionEvidence e;
    e.gate.champion = {{champion, "1"}, 200, 100, 100, 0, 1500.0, {}};
    e.gate.candidate = {{candidate, "1"}, 200, 120, 80, 0, 1550.0, {}};
    e.matchups = {{MatchupCategory::previous_champion, {champion, "1"}, "fast", tally(112), {}},
                  {MatchupCategory::ai_pool, {"pool", "1"}, "slow", tally(112), tally(100)},
                  {MatchupCategory::held_out, {"held", "1"}, "fast", tally(112), tally(100)}};
    e.regressions = {{"mate-1", RegressionSeverity::critical, true, true}};
    e.champion_resources = {{"memory_mb", 100.0}};
    e.candidate_resources = {{"memory_mb", 105.0}};
    return e;
}

// {"責務": {"has": "理由一覧に指定の理由があるかを返す"}, "引数": {"r": "結果", "reason": "理由"},
// "戻り値": ["あればtrue"]}
bool has(const PromotionResult& r, const std::string& reason) {
    return std::find(r.reasons.begin(), r.reasons.end(), reason) != r.reasons.end();
}

} // namespace

// {"責務": {"main": "昇格評価・台帳・保存の試験を実行する"}, "戻り値": ["失敗が無ければ0"]}
int main() {
    const PromotionPolicy policy;
    const PromotionResult good = evaluate_promotion(good_evidence(), policy);
    check(good.outcome == PromotionOutcome::promote && good.reasons.empty(), "promote");
    check(good.overall_delta > 0.05 && good.uncertainty > 0.0 && good.worst_matchup_delta.has_value(), "numbers");

    // 直前Championだけに大勝し、他で悪化する候補
    PromotionEvidence e = good_evidence();
    e.matchups[0].candidate = tally(180);
    e.matchups[1].candidate = tally(70);
    PromotionResult r = evaluate_promotion(e, policy);
    check(r.outcome == PromotionOutcome::reject && has(r, "failed:worst_matchup") && *r.worst_matchup == 1, "targeted");

    e = good_evidence();
    e.matchups.pop_back();
    r = evaluate_promotion(e, policy);
    check(r.outcome == PromotionOutcome::needs_more_evidence && has(r, "missing:category:held_out"), "category");

    e = good_evidence();
    e.matchups[1].champion = {50, 49, 0};
    check(evaluate_promotion(e, policy).outcome == PromotionOutcome::needs_more_evidence, "few games");

    e = good_evidence();
    e.matchups[1].time_control = "fast";
    check(has(evaluate_promotion(e, policy), "missing:time_controls"), "time controls");

    e = good_evidence();
    e.regressions = {{"mate-1", RegressionSeverity::critical, true, false}};
    r = evaluate_promotion(e, policy);
    check(r.outcome == PromotionOutcome::reject && r.regression_count == 1 &&
              r.max_severity == RegressionSeverity::critical,
          "regression");

    e = good_evidence();
    e.candidate_resources["memory_mb"] = 150.0;
    check(has(evaluate_promotion(e, policy), "failed:resource:memory_mb"), "resource");

    e = good_evidence();
    e.champion_calibration_error = 0.02;
    check(has(evaluate_promotion(e, policy), "missing:calibration"), "calibration missing");
    e.candidate_calibration_error = 0.10;
    check(has(evaluate_promotion(e, policy), "failed:calibration"), "calibration");

    e = good_evidence();
    e.matchups.push_back(e.matchups[1]);
    check(throws<std::invalid_argument>([&] { (void)evaluate_promotion(e, policy); }), "duplicate");

    // 台帳: role、支配、区別、default、履歴必須
    PromotionLedger ledger;
    ledger.register_champion("standard", {"champ", "1"}, 1500.0, {{"memory_mb", 100.0}});
    check(throws<std::invalid_argument>(
              [&] { ledger.register_champion("dominated", {"x", "1"}, 1400.0, {{"memory_mb", 200.0}}); }),
          "dominated");
    check(throws<std::invalid_argument>(
              [&] { ledger.register_champion("same", {"x", "1"}, 1600.0, {{"memory_mb", 101.0}}); }),
          "not distinct");
    ledger.register_champion("low_memory", {"small", "1"}, 1400.0, {{"memory_mb", 20.0}});
    check(!ledger.official_default().has_value(), "no default");
    ledger.set_official_default("standard");
    check(ledger.assess("standard", good_evidence(), policy).outcome == PromotionOutcome::promote, "assess");
    check(ledger.roles().at("standard").model.id == "cand" && ledger.official_default() == "standard", "holder");
    check(throws<std::invalid_argument>([&] { (void)ledger.assess("standard", good_evidence(), policy); }),
          "stale champion");

    PromotionEvidence next = good_evidence("cand", "cand2");
    next.champion_resources = {{"memory_mb", 105.0}};
    next.candidate_resources = {{"memory_mb", 105.0}};
    r = ledger.assess("standard", next, policy);
    check(r.outcome == PromotionOutcome::needs_more_evidence && has(r, "missing:past_champion_of_role"), "history");
    next.matchups.push_back({MatchupCategory::historical_champion, {"champ", "1"}, "slow", tally(112), tally(100)});
    check(ledger.assess("standard", next, policy).outcome == PromotionOutcome::promote, "history ok");
    check(ledger.dominated_roles().empty(), "front");

    // 保存と復元、改ざんの拒否
    const std::string json = serialize_promotion_ledger(ledger);
    const PromotionLedger loaded = deserialize_promotion_ledger(json);
    check(serialize_promotion_ledger(loaded) == json && loaded.roles().at("standard").model.id == "cand2" &&
              loaded.official_default() == "standard",
          "round trip");
    std::string tampered = json;
    tampered.replace(tampered.find("\"outcome\":\"promote\""), 19, "\"outcome\":\"reject\"");
    check(throws<std::runtime_error>([&] { (void)deserialize_promotion_ledger(tampered); }), "tampered");
    check(throws<std::runtime_error>([&] { (void)deserialize_promotion_ledger("{"); }), "broken");
    check(throws<std::runtime_error>([&] {
              (void)deserialize_promotion_ledger(R"({"format":"kadoka.promotion_ledger","version":2,"events":[]})");
          }),
          "version");

    // ファイル保存と読み込み。一時ファイルを残さず、失敗時は既存を変えない
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kadoka_promotion_ledger_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    const fs::path file = directory / "ledger.json";
    check(throws<std::runtime_error>([&] { (void)load_promotion_ledger(file); }), "no file");
    save_promotion_ledger(PromotionLedger{}, file);
    save_promotion_ledger(ledger, file);
    check(serialize_promotion_ledger(load_promotion_ledger(file)) == json, "file round trip");
    check(!fs::exists(directory / "ledger.json.tmp"), "no temporary");
    fs::create_directory(directory / "ledger.json.tmp");
    check(throws<std::runtime_error>([&] { save_promotion_ledger(PromotionLedger{}, file); }), "write failure");
    check(serialize_promotion_ledger(load_promotion_ledger(file)) == json, "kept after failure");
    fs::remove_all(directory);
    std::ofstream(directory) << "{";
    check(throws<std::runtime_error>([&] { (void)load_promotion_ledger(directory); }), "broken file");
    fs::remove(directory);

    // 片側下限: 下限を平均差より上にすると不合格になる
    PromotionPolicy strict = policy;
    strict.min_lower_bound = 0.05;
    check(has(evaluate_promotion(good_evidence(), strict), "failed:lower_bound"), "lower bound");

    std::cout << (failures == 0 ? "OK" : "NG") << '\n';
    return failures == 0 ? 0 : 1;
}
