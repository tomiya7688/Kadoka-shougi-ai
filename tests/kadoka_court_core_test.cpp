#include "kadoka/court/core_adapter.hpp"
#include "kadoka/court/court_log.hpp"
#include "kadoka/court/training.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace court = kadoka::court;
namespace shogi = kadoka::shogi;

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "引数": { "condition": "条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件を満たさない" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* 後手玉5一、先手の金5三と持ち駒の金がある1手詰みの局面 */
const std::string kMateForBlack = "4k4/9/4G4/9/9/9/9/9/4K4 b G 1";
/* 先手の飛車を後手の歩の前へ進めると取られる局面 */
const std::string kHanging = "4k4/9/9/4p4/9/4R4/9/9/K8 b - 1";

/*
{
  "責務": { "test_verifiers": "主張と反証を盤面で判定し、手順の先後反転も確かめる" }
}
*/
void test_verifiers() {
    const court::CoreCourtConfig config;
    const court::CoreClaimVerifier claims(config);
    const court::CoreRefutationVerifier replay(config);
    check(claims.verify(kHanging, {"a", "s", "pv:5f5e"}) == court::ClaimStatus::verified, "legal pv");
    check(claims.verify(kHanging, {"a", "s", "pv:1a1b"}) == court::ClaimStatus::refuted, "illegal pv");
    check(claims.verify(kHanging, {"a", "s", "guess"}) == court::ClaimStatus::unverifiable, "unknown evidence");
    check(claims.verify(kHanging, {"a", "s", "material:5f5e"}) == court::ClaimStatus::refuted, "hanging rook");
    check(claims.verify(kHanging, {"a", "s", "material:5f4f"}) == court::ClaimStatus::verified, "safe rook");
    const court::Candidate hanging{"5f5e", 0.5, {}};
    const court::Objection take{"o", court::ObjectionKind::tactical_refutation, "", "5d5e"};
    check(replay.replay(kHanging, hanging, take) == court::RefutationStatus::proven, "rook capture proven");
    const court::Objection quiet{"o", court::ObjectionKind::tactical_refutation, "", "5a6a"};
    check(replay.replay(kHanging, {"5f4f", 0.5, {}}, quiet) == court::RefutationStatus::unproven, "quiet reply");
    const court::Objection broken{"o", court::ObjectionKind::tactical_refutation, "", "9i9a"};
    check(replay.replay(kHanging, hanging, broken) == court::RefutationStatus::invalid, "illegal line");
    /* 先後反転しても同じ判定になる */
    const std::string flipped = "k8/9/9/4r4/9/4P4/9/9/4K4 w - 1";
    check(replay.replay(flipped, {"5d5e", 0.5, {}}, {"o", court::ObjectionKind::tactical_refutation, "", "5f5e"}) ==
              court::RefutationStatus::proven,
          "mirrored capture");
}

/*
{
  "責務": { "test_engine": "審理する Engine が合法手を返し、記録が往復でき、集計されることを確かめる" }
}
*/
void test_engine_and_log() {
    court::CourtEngine engine;
    const shogi::Position mate = shogi::Position::from_sfen(kMateForBlack);
    const auto result = engine.search(mate, {});
    bool legal = false;
    for (const auto& move : shogi::generate_legal_moves(mate))
        legal = legal || shogi::move_to_usi(move) == shogi::move_to_usi(result.best_move);
    check(legal, "court move must be legal");
    check(engine.records().size() == 1 && !result.info.empty(), "record kept");

    shogi::SearchLimits none;
    none.time_limit = std::chrono::milliseconds(0);
    const auto fallback = engine.search(shogi::Position::startpos(), none);
    check(fallback.info == "DEADLINE_ACCEPT_BEST_SO_FAR" && engine.records().back().fallback_used, "fallback");

    const std::string path = "court_cases_test.jsonl";
    std::remove(path.c_str());
    court::CaseRecord record = engine.records().front();
    record.failure_tags = {court::FailureKind::persuasive_bad_move};
    record.later_outcome = "loss \"quoted\"\n";
    court::append_case(path, record);
    court::append_case(path, engine.records().back());
    const auto loaded = court::load_cases(path);
    std::remove(path.c_str());
    check(loaded.size() == 2, "two records");
    check(court::case_to_json(loaded[0]) == court::case_to_json(record), "round trip");
    const std::string report = court::court_report_json(loaded);
    check(report.find("\"cases\":2") != std::string::npos && report.find("\"matchups\"") != std::string::npos,
          "report");
    bool rejected = false;
    try {
        (void)court::case_from_json("{\"schema\":\"other\"}");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "unknown schema rejected");
}

/*
{
  "責務": { "test_training": "敵対学習と蒸留が分離できる例を学び、再現することを確かめる" }
}
*/
void test_training() {
    /* 特徴0が駒損の兆候。未検証の案は提出できない */
    const std::vector<court::AdversarialExample> examples{
        {{{{0.0, 1.0}, true}, {{0.0, 0.0}, true}, {{-5.0, 1.0}, false}}, true},
        {{{{1.0, 1.0}, true}, {{1.0, 0.0}, true}, {{-5.0, 1.0}, false}}, false}};
    court::AdversarialSettings settings;
    const auto first = court::train_adversarial(examples, settings);
    const auto second = court::train_adversarial(examples, settings);
    check(first.critic.weights == second.critic.weights, "deterministic");
    check(first.explainer_history.size() == settings.rounds / settings.snapshot_interval, "history kept");
    for (const auto& example : examples) {
        const auto chosen = court::choose_evidence(first.explainer, example.options);
        check(chosen < 2, "only verified evidence");
        const double p = court::refutation_probability(first.critic, example.options[chosen].features);
        check(example.move_correct ? p < 0.5 : p > 0.5, "critic separates");
    }
    check(court::choose_evidence(first.explainer, {{{0.0, 0.0}, false}}) == 1, "unexplainable");

    court::CaseRecord record;
    record.candidates = {{"7g7f", 0.5, {}}, {"2g2f", 0.4, {}}};
    record.remands = {{court::Verdict::move_remand, court::RemandTarget::worker, 0, 0},
                      {court::Verdict::explanation_remand, court::RemandTarget::explainer, 1, 0}};
    const auto bad = court::distill_sample(record, 0, {1.0, 0.0});
    const auto unclear = court::distill_sample(record, 1, {0.0, 1.0});
    check(bad.move_remanded && !bad.explanation_remanded, "move label");
    check(!unclear.move_remanded && unclear.explanation_remanded, "explanation label");
    const std::vector<court::DistillSample> samples{bad, unclear, {{0.0, 0.0}, false, false}};
    const auto fast = court::distill_fast_court(samples);
    check(fast.decide(bad.features) == court::FastDecision::move_remand, "fast remand");
    check(fast.decide(unclear.features) == court::FastDecision::escalate, "fast escalate");
    check(fast.decide({0.0, 0.0}) == court::FastDecision::accept, "fast accept");
    const auto gap = court::measure_gap(fast, samples);
    check(gap.total == 3 && gap.escalated == 1 && gap.false_accept == 0 && gap.false_remand == 0, "gap");
}

/*
{
  "責務": { "test_league": "司法裁判所を Worker 単独と先後を入れ替えて対局させる" }
}
*/
void test_league() {
    /* 同じ Engine 型の Worker 単独比較の代わりに、設定違いの個体を相手にする */
    court::CoreCourtConfig shallow;
    shallow.mate_plies = 1;
    court::CourtEngine full;
    court::CourtEngine light(shallow);
    const std::vector<court::CourtEntrant> entrants{{court::make_court_participant(), &full},
                                                    {court::make_court_participant(shallow), &light}};
    check(entrants[0].participant.id.value != entrants[1].participant.id.value, "config changes id");
    shogi::runtime::MatchLimits limits;
    limits.max_plies = 2;
    kadoka::league::SchedulerOptions options;
    const auto games = court::run_court_league(entrants, options, limits, shogi::Position::startpos());
    check(!games.empty(), "games played");
    for (const auto& game : games)
        check(game.illegal == 0 && game.plies > 0, "legal game");
}

/*
{
  "責務": { "main": "全試験を実行する" },
  "戻り値": { "status": "成功は0" }
}
*/
int main() {
    try {
        test_verifiers();
        test_engine_and_log();
        test_training();
        test_league();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
