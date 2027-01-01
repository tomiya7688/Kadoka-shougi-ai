#include "kadoka/replay/forgetting_replay.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::replay::AuditRecord;
using kadoka::replay::compute_forgetting_metrics;
using kadoka::replay::ForgettingReplayPolicy;
using kadoka::replay::ForgettingReplayRequest;
using kadoka::replay::ForgettingState;
using kadoka::replay::SampleAuditHistory;
using kadoka::replay::select_forgetting_replay;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"audit": "監査1件を既定の損失値とともに作る"},
  "処理": ["1: epoch・source・marginを設定する", "2: 損失などは正常範囲の既定値にする"],
  "引数": {
    "epoch": "監査epoch",
    "source": "source_id",
    "margin": "教師手と次善手の評価差"
  },
  "戻り値": {"record": "監査結果"},
  "エラー": {}
} */
AuditRecord audit(const std::uint64_t epoch, const std::string& source, const double margin) {
    AuditRecord record;
    record.audit_epoch = epoch;
    record.source_id = source;
    record.loss = 0.1;
    record.value_error = 0.1;
    record.policy_loss = 0.1;
    record.confidence = 0.5;
    record.margin = margin;
    return record;
}

/* {
  "責務": {"history": "sample_idと監査marginの列から監査履歴を作る"},
  "処理": ["1: 各marginを epoch 1 から順に監査として並べる"],
  "引数": {
    "id": "sample_id",
    "margins": "監査marginの列"
  },
  "戻り値": {"history": "監査履歴"},
  "エラー": {}
} */
SampleAuditHistory history(const std::string& id, const std::vector<double>& margins) {
    SampleAuditHistory result;
    result.sample_id = id;
    std::uint64_t epoch = 1;
    for (const double margin : margins)
        result.records.push_back(audit(epoch++, "source-a", margin));
    return result;
}

/* {
  "責務": {"expect_invalid": "監査履歴の計算が invalid_argument で拒否されることを確かめる"},
  "処理": ["1: 関数を実行し、invalid_argument が送出されなければ例外を送出する"],
  "引数": {
    "action": "実行する検査",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": {"runtime_error": "invalid_argument が送出されなかった場合"}
} */
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"ids": "選択結果のsample_idを順に取り出す"},
  "処理": ["1: 選択結果の入力位置から対象のsample_idを取り出す"],
  "引数": {
    "histories": "入力の監査履歴",
    "choices": "選択結果"
  },
  "戻り値": {"ids": "選択順のsample_id"},
  "エラー": {}
} */
std::vector<std::string> ids(const std::vector<SampleAuditHistory>& histories,
                             const std::vector<kadoka::replay::ForgettingReplayChoice>& choices) {
    std::vector<std::string> result;
    for (const auto& choice : choices)
        result.push_back(histories[choice.history_index].sample_id);
    return result;
}

} /* namespace */

int main() {
    try {
        const auto forgotten = history("forgotten", {1.0, 0.5, -0.2});
        const auto never = history("never", {-1.0, -0.5});
        const auto stable = history("stable", {0.5, 0.6});
        const auto regressed = history("regressed", {2.0, 0.5});
        const std::vector<SampleAuditHistory> all = {forgotten, never, stable, regressed};

        const auto f = compute_forgetting_metrics(forgotten);
        require(f.forgetting_event_count == 1, "forgotten sample should record one forgetting event");
        require(f.state == ForgettingState::forgotten && f.replay_eligible, "forgotten sample must be eligible");
        require(std::abs(f.historical_best_margin - 1.0) < 1e-12, "best margin must exclude the current audit only");
        require(std::abs(f.current_regression - 1.2) < 1e-12, "regression must be best minus current");
        require(f.source_diversity == 1, "single source must count as diversity 1");

        const auto n = compute_forgetting_metrics(never);
        require(n.state == ForgettingState::never_correct && !n.replay_eligible,
                "never-correct sample is a plain hard example and must not be eligible");
        require(n.forgetting_event_count == 0, "never-correct sample must have no forgetting events");

        const auto s = compute_forgetting_metrics(stable);
        require(s.state == ForgettingState::stable && !s.replay_eligible, "improving sample must be stable");
        require(s.current_regression == 0.0, "improving sample must have zero regression");

        const auto r = compute_forgetting_metrics(regressed);
        require(r.state == ForgettingState::regressed && r.replay_eligible, "dropped but correct sample is regressed");
        require(std::abs(r.current_regression - 1.5) < 1e-12, "regressed sample regression must be 1.5");

        const auto selected = select_forgetting_replay(all, {.count = 10});
        require(ids(all, selected) == std::vector<std::string>({"forgotten", "regressed"}),
                "only forgotten and regressed samples must be selected, forgotten first");

        require(ids(all, select_forgetting_replay(all, {.count = 1})) == std::vector<std::string>({"forgotten"}),
                "count must cap the selection at the highest priority");
        require(select_forgetting_replay(all, {.count = 0}).empty(), "count zero must return nothing");

        const std::vector<SampleAuditHistory> reversed = {regressed, stable, never, forgotten};
        require(ids(reversed, select_forgetting_replay(reversed, {.count = 10})) ==
                    std::vector<std::string>({"forgotten", "regressed"}),
                "input order must not change the selection");

        /* 監査の並びが時刻順でなくても、epochで並べ直して同じ指標になることを確かめる。 */
        SampleAuditHistory shuffled;
        shuffled.sample_id = "forgotten";
        shuffled.records = {audit(3, "source-a", -0.2), audit(1, "source-a", 1.0), audit(2, "source-a", 0.5)};
        require(compute_forgetting_metrics(shuffled).forgetting_event_count == 1,
                "records must be ordered by audit_epoch before counting");

        /* 正解の境界は correct_margin 以上であることを確かめる。 */
        const auto boundary = compute_forgetting_metrics(history("boundary", {0.0, -0.1}));
        require(boundary.state == ForgettingState::forgotten, "margin equal to correct_margin counts as correct");

        /* min_regression を超えない低下は regressed にしない。 */
        const ForgettingReplayPolicy loose{.correct_margin = 0.0, .min_regression = 2.0};
        require(compute_forgetting_metrics(regressed, loose).state == ForgettingState::stable,
                "a drop within min_regression must stay stable");

        /* 同じ状態なら、低下量が大きい方を先に選ぶ。 */
        const std::vector<SampleAuditHistory> two_regressed = {history("small", {1.0, 0.8}),
                                                               history("large", {3.0, 0.5})};
        require(ids(two_regressed, select_forgetting_replay(two_regressed, {.count = 2})) ==
                    std::vector<std::string>({"large", "small"}),
                "larger regression must come first within the same state");

        /* source が2つあるsampleは多様性として2を数える。 */
        SampleAuditHistory multi;
        multi.sample_id = "multi";
        multi.records = {audit(1, "source-a", 1.0), audit(2, "source-b", -0.5)};
        require(compute_forgetting_metrics(multi).source_diversity == 2, "two sources must count as diversity 2");

        /* 不正な入力は計算前に invalid_argument で拒否する。 */
        expect_invalid([] { static_cast<void>(compute_forgetting_metrics(SampleAuditHistory{"", {}})); },
                       "empty sample_id accepted");
        expect_invalid(
            [] {
                SampleAuditHistory bad = history("bad", {1.0});
                bad.records[0].source_id.clear();
                static_cast<void>(compute_forgetting_metrics(bad));
            },
            "empty source_id accepted");
        expect_invalid(
            [] {
                SampleAuditHistory bad = history("bad", {1.0});
                bad.records[0].loss = -0.1;
                static_cast<void>(compute_forgetting_metrics(bad));
            },
            "negative loss accepted");
        expect_invalid(
            [] {
                SampleAuditHistory bad = history("bad", {1.0});
                bad.records[0].confidence = 1.5;
                static_cast<void>(compute_forgetting_metrics(bad));
            },
            "confidence above 1 accepted");
        expect_invalid(
            [] {
                SampleAuditHistory bad = history("bad", {1.0});
                bad.records[0].margin = std::numeric_limits<double>::quiet_NaN();
                static_cast<void>(compute_forgetting_metrics(bad));
            },
            "NaN margin accepted");
        expect_invalid(
            [] {
                SampleAuditHistory bad = history("bad", {1.0, 0.5});
                bad.records[1].audit_epoch = bad.records[0].audit_epoch;
                static_cast<void>(compute_forgetting_metrics(bad));
            },
            "duplicate audit_epoch accepted");
        expect_invalid(
            [&] {
                static_cast<void>(
                    compute_forgetting_metrics(forgotten, {.correct_margin = 0.0, .min_regression = -1.0}));
            },
            "negative min_regression accepted");
        const std::vector<SampleAuditHistory> duplicate_ids = {forgotten, forgotten};
        expect_invalid([&] { static_cast<void>(select_forgetting_replay(duplicate_ids, {.count = 1})); },
                       "duplicate sample_id accepted by selection");
        /* 監査間隔は開始位置からの倍数で判定し、0間隔は拒否する。 */
        require(kadoka::replay::is_audit_epoch(0) && kadoka::replay::is_audit_epoch(5) &&
                    !kadoka::replay::is_audit_epoch(4),
                "default schedule must audit epochs 0, 5 and skip 4");
        require(!kadoka::replay::is_audit_epoch(2, {.first_epoch = 3, .interval_epochs = 2}) &&
                    kadoka::replay::is_audit_epoch(3, {.first_epoch = 3, .interval_epochs = 2}) &&
                    kadoka::replay::is_audit_epoch(7, {.first_epoch = 3, .interval_epochs = 2}),
                "schedule must start at first_epoch and step by interval");
        expect_invalid([] { static_cast<void>(kadoka::replay::is_audit_epoch(1, {.interval_epochs = 0})); },
                       "zero audit interval accepted");

        /* 割当件数は切り捨てで求め、範囲外の比率は拒否する。 */
        require(kadoka::replay::compute_replay_quota(256) == 25, "default ratio must give 25 of 256");
        require(kadoka::replay::compute_replay_quota(30, 0.1) == 3, "30 at ratio 0.1 must give 3");
        require(kadoka::replay::compute_replay_quota(7, 0.5) == 3, "quota must floor, not round up");
        require(kadoka::replay::compute_replay_quota(9, 1.0) == 9 && kadoka::replay::compute_replay_quota(0, 0.5) == 0,
                "ratio 1 must fill the batch and empty batch must give 0");
        expect_invalid([] { static_cast<void>(kadoka::replay::compute_replay_quota(8, 1.5)); },
                       "ratio above 1 accepted");
        expect_invalid([] { static_cast<void>(kadoka::replay::compute_replay_quota(8, -0.1)); },
                       "negative ratio accepted");
        expect_invalid(
            [] {
                static_cast<void>(kadoka::replay::compute_replay_quota(8, std::numeric_limits<double>::quiet_NaN()));
            },
            "NaN ratio accepted");
    } catch (const std::exception& error) {
        std::cerr << "kadoka_forgetting_replay_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
