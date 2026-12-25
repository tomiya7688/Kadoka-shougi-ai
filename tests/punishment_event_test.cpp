#include "kadoka/punishment/punishment_event.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::punishment::calibrate_severity;
using kadoka::punishment::filter_by_kind;
using kadoka::punishment::is_temporal_overlap;
using kadoka::punishment::PunishmentEvent;
using kadoka::punishment::PunishmentKind;
using kadoka::punishment::validate_event;
using kadoka::punishment::validate_events;

/*
{
  "責務": {"expect": "条件が偽なら失敗として終了する"},
  "処理": ["条件を確認する", "偽なら標準エラーへ出して終了する"],
  "引数": {"condition": "確認する条件", "message": "失敗時の説明"},
  "戻り値": {},
  "副作用": {"標準エラー": "失敗時に説明を出力する"},
  "エラー": {},
  "補足": []
}
*/
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": {"expect_invalid": "関数が invalid_argument を投げることを確認する"},
  "処理": ["関数を呼ぶ", "invalid_argument なら成功とし、他の結果は失敗として扱う"],
  "引数": {"action": "呼び出す処理", "message": "失敗時の説明"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    expect(false, message);
}

/*
{
  "責務": {"make_provenance": "検査用の由来情報を作る"},
  "処理": ["全項目が空でない固定の文字列を詰める"],
  "引数": {},
  "戻り値": {"provenance": "作った由来情報"},
  "副作用": {},
  "エラー": {},
  "補足": ["値はテスト用の固定文字列にする"]
}
*/
kadoka::punishment::Provenance make_provenance() {
    kadoka::punishment::Provenance provenance;
    provenance.dataset_id = "dataset-1";
    provenance.game_id = "game-1";
    provenance.sample_id = "sample-1";
    provenance.detector_id = "detector-eval-drop";
    provenance.detector_version = "1";
    provenance.evaluator_source = "eval-a";
    provenance.config_hash = "hash-1";
    return provenance;
}

/*
{
  "責務": {"make_event": "検査用の出来事を作る"},
  "処理": ["与えられた値を PunishmentEvent に詰める"],
  "引数": {"kind": "種類", "ply": "発生手数", "position_id": "局面の識別子", "severity": "重大度"},
  "戻り値": {"event": "作った出来事"},
  "副作用": {},
  "エラー": {},
  "補足": ["根拠はテスト用の固定文字列にする"]
}
*/
PunishmentEvent make_event(const PunishmentKind kind, const std::size_t ply, const std::string& position_id,
                           const double severity) {
    PunishmentEvent event;
    event.kind = kind;
    event.observed_ply = ply;
    event.position_id = position_id;
    event.severity = severity;
    event.confidence = 0.75;
    event.evidence = "test";
    event.provenance = make_provenance();
    return event;
}

/*
{
  "責務": {"test_boundary_values_are_accepted": "重大度の0と1、発生手数の0が有効であることを検証する"},
  "処理": ["境界値の出来事を検査する", "拒否されないことを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_boundary_values_are_accepted() {
    validate_event(make_event(PunishmentKind::EvalDrop, 0, "pos-a", 0.0));
    validate_event(make_event(PunishmentKind::MateThreat, 0, "pos-a", 1.0));
}

/*
{
  "責務": {"test_out_of_range_severity_is_rejected": "重大度が非有限または [0,1] の外なら拒否することを検証する"},
  "処理": ["範囲外と非有限の値を順に検査する", "いずれも invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_out_of_range_severity_is_rejected() {
    const double values[] = {-0.1, 1.5, std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()};
    for (const double value : values) {
        expect_invalid([&] { validate_event(make_event(PunishmentKind::EvalDrop, 1, "pos-a", value)); },
                       "severity outside [0, 1] or non-finite must be rejected");
    }
}

/*
{
  "責務": {"test_empty_position_id_is_rejected": "空の局面の識別子を拒否することを検証する"},
  "処理": ["空の識別子の出来事を検査する", "invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_empty_position_id_is_rejected() {
    expect_invalid([] { validate_event(make_event(PunishmentKind::EvalDrop, 1, "", 0.5)); },
                   "empty position_id must be rejected");
}

/*
{
  "責務": {"test_out_of_range_kind_is_rejected": "列挙の範囲外の種類を拒否することを検証する"},
  "処理": ["Other より大きい値の種類を作る", "invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_out_of_range_kind_is_rejected() {
    const auto invalid_kind = static_cast<PunishmentKind>(static_cast<unsigned>(PunishmentKind::Other) + 1);
    expect_invalid([&] { validate_event(make_event(invalid_kind, 1, "pos-a", 0.5)); },
                   "kind outside the enumeration must be rejected");
}

/*
{
  "責務": {"test_duplicate_identity_is_rejected": "同じ（局面、手数、種類）の組の重複を拒否し、組の一部が違えば受理することを検証する"},
  "処理": ["組が同じ二つの出来事の重複を拒否することを確認する", "種類・手数・局面のどれかが違う組は受理されることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_duplicate_identity_is_rejected() {
    const std::vector<PunishmentEvent> duplicated = {
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.2),
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.9),
    };
    expect_invalid([&] { validate_events(duplicated); }, "same (position_id, ply, kind) must be rejected");

    const std::vector<PunishmentEvent> different_kind = {
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.2),
        make_event(PunishmentKind::MaterialLoss, 3, "pos-a", 0.2),
    };
    validate_events(different_kind);

    const std::vector<PunishmentEvent> different_ply = {
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.2),
        make_event(PunishmentKind::EvalDrop, 4, "pos-a", 0.2),
    };
    validate_events(different_ply);

    const std::vector<PunishmentEvent> different_position = {
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.2),
        make_event(PunishmentKind::EvalDrop, 3, "pos-b", 0.2),
    };
    validate_events(different_position);
}

/*
{
  "責務": {"test_invalid_element_rejects_whole_list": "一覧に一つでも無効な出来事があれば一覧全体を拒否することを検証する"},
  "処理": ["有効な出来事と無効な出来事を並べて検査する", "invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_invalid_element_rejects_whole_list() {
    const std::vector<PunishmentEvent> events = {
        make_event(PunishmentKind::EvalDrop, 1, "pos-a", 0.5),
        make_event(PunishmentKind::EvalDrop, 2, "pos-b", 1.5),
    };
    expect_invalid([&] { validate_events(events); }, "a list with an invalid element must be rejected");
}

/*
{
  "責務": {"test_filter_keeps_kind_and_order": "種類ごとの絞り込みが該当する出来事だけを入力の順番で返すことを検証する"},
  "処理": ["崩壊と罰が混ざった一覧を作る", "種類ごとに絞り込む", "件数と手数の順番を確認する", "該当がない種類は空になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_filter_keeps_kind_and_order() {
    const std::vector<PunishmentEvent> events = {
        make_event(PunishmentKind::KingSafetyCollapse, 2, "pos-a", 0.6),
        make_event(PunishmentKind::TacticalRefutation, 4, "pos-b", 0.3),
        make_event(PunishmentKind::KingSafetyCollapse, 6, "pos-c", 0.8),
    };

    const std::vector<PunishmentEvent> collapses = filter_by_kind(events, PunishmentKind::KingSafetyCollapse);
    expect(collapses.size() == 2, "filter should keep both KingSafetyCollapse events");
    expect(collapses[0].observed_ply == 2 && collapses[1].observed_ply == 6, "filter should keep input order");

    const std::vector<PunishmentEvent> refutations = filter_by_kind(events, PunishmentKind::TacticalRefutation);
    expect(refutations.size() == 1 && refutations[0].position_id == "pos-b",
           "filter should keep only the matching kind");

    expect(filter_by_kind(events, PunishmentKind::MateThreat).empty(), "absent kind should give an empty list");
}

/*
{
  "責務": {"test_filter_rejects_invalid_list": "絞り込みの入力が無効なら拒否することを検証する"},
  "処理": ["重複を含む一覧を絞り込む", "invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_filter_rejects_invalid_list() {
    const std::vector<PunishmentEvent> events = {
        make_event(PunishmentKind::MateThreat, 5, "pos-a", 0.4),
        make_event(PunishmentKind::MateThreat, 5, "pos-a", 0.4),
    };
    expect_invalid([&] { filter_by_kind(events, PunishmentKind::MateThreat); },
                   "filter must reject a list with duplicates");
}

/*
{
  "責務": {"test_confidence_and_provenance_are_validated": "信頼度の値域と由来の空項目の拒否を検証する"},
  "処理": [
    "信頼度の境界値 0 と 1 が受理されることを確認する",
    "範囲外と非有限の信頼度が拒否されることを確認する",
    "由来の各項目を空にすると拒否されることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_confidence_and_provenance_are_validated() {
    auto with_confidence = [](const double confidence) {
        auto event = make_event(PunishmentKind::EvalDrop, 1, "pos-a", 0.5);
        event.confidence = confidence;
        return event;
    };
    validate_event(with_confidence(0.0));
    validate_event(with_confidence(1.0));

    const double bad_confidences[] = {-0.01, 1.01, std::numeric_limits<double>::quiet_NaN(),
                                      std::numeric_limits<double>::infinity()};
    for (const double value : bad_confidences) {
        expect_invalid([&] { validate_event(with_confidence(value)); },
                       "confidence outside [0, 1] or non-finite must be rejected");
    }

    using kadoka::punishment::Provenance;
    std::string Provenance::*fields[] = {
        &Provenance::dataset_id,  &Provenance::game_id,          &Provenance::sample_id,
        &Provenance::detector_id, &Provenance::detector_version, &Provenance::evaluator_source,
        &Provenance::config_hash,
    };
    for (const auto field : fields) {
        auto event = make_event(PunishmentKind::EvalDrop, 1, "pos-a", 0.5);
        event.provenance.*field = "";
        expect_invalid([&] { validate_event(event); }, "an empty provenance field must be rejected");
    }
}

/*
{
  "責務": {"test_serialize_is_exact_and_order_independent": "直列化の文字列が固定の形式であり、入力の順番に依存しないことを検証する"},
  "処理": [
    "一件の出来事の直列化結果を期待する文字列と比べる",
    "同じ二件を逆順に渡しても同じ文字列になることを確認する",
    "局面の識別子の順に並ぶことを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_serialize_is_exact_and_order_independent() {
    const auto single = make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.5);
    const std::vector<PunishmentEvent> one = {single};
    const std::string expected_single =
        R"([{"kind":"EvalDrop","observed_ply":3,"position_id":"pos-a","severity":0.5,"confidence":0.75,)"
        R"("evidence":"test","provenance":{"dataset_id":"dataset-1","game_id":"game-1","sample_id":"sample-1",)"
        R"("detector_id":"detector-eval-drop","detector_version":"1","evaluator_source":"eval-a",)"
        R"("config_hash":"hash-1"},"refutation_start_ply":null,"forced_loss_distance":null}])";
    expect(kadoka::punishment::serialize_events(one) == expected_single, "single event serialization must be exact");

    const auto other = make_event(PunishmentKind::MateThreat, 2, "pos-b", 1.0);
    const std::vector<PunishmentEvent> forward = {single, other};
    const std::vector<PunishmentEvent> backward = {other, single};
    const std::string text = kadoka::punishment::serialize_events(forward);
    expect(text == kadoka::punishment::serialize_events(backward), "input order must not change the output");
    expect(text.rfind(R"([{"kind":"EvalDrop","observed_ply":3,"position_id":"pos-a")", 0) == 0,
           "events must be ordered by position_id first");

    expect(kadoka::punishment::serialize_events({}) == "[]", "an empty list must serialize as []");
}

/*
{
  "責務": {"test_serialize_escapes_strings": "根拠の文字列が JSON の規則でエスケープされることを検証する"},
  "処理": ["引用符・円記号・改行を含む根拠を直列化する", "期待するエスケープ後の文字列を含むことを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_serialize_escapes_strings() {
    auto event = make_event(PunishmentKind::Other, 0, "pos-a", 0.0);
    event.evidence = "a\"b\\c\n";
    const std::vector<PunishmentEvent> one = {event};
    const std::string text = kadoka::punishment::serialize_events(one);
    expect(text.find(R"("evidence":"a\"b\\c\u000a")") != std::string::npos,
           "quotes, backslashes and control characters must be escaped");
}

/*
{
  "責務": {"test_serialize_rejects_invalid_list": "無効な一覧や重複を含む一覧の直列化を拒否することを検証する"},
  "処理": ["重複を含む一覧を直列化し、invalid_argument になることを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_serialize_rejects_invalid_list() {
    const std::vector<PunishmentEvent> duplicated = {
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.2),
        make_event(PunishmentKind::EvalDrop, 3, "pos-a", 0.9),
    };
    expect_invalid([&] { kadoka::punishment::serialize_events(duplicated); },
                   "serialize must reject a list with duplicates");
}

} // namespace

/*
{
  "責務": {"test_optional_fields_are_validated": "反撃の開始手数が発生手数より前なら拒否し、等しいか後なら受理し、任意項目の省略を許すことを検証する"},
  "処理": ["省略した場合を受理する", "発生手数と同じ値・後の値を受理する", "前の値を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_optional_fields_are_validated() {
    const auto omitted = make_event(PunishmentKind::EvalDrop, 5, "pos-a", 0.5);
    validate_event(omitted);

    auto same = omitted;
    same.refutation_start_ply = 5;
    same.forced_loss_distance = 0;
    validate_event(same);

    auto later = omitted;
    later.refutation_start_ply = 7;
    validate_event(later);

    auto before = omitted;
    before.refutation_start_ply = 4;
    expect_invalid([&] { validate_event(before); }, "refutation before observed_ply must be rejected");
}

/*
{
  "責務": {"test_serialize_writes_optional_fields": "任意項目が無ければ null、あれば数値で直列化されることを検証する"},
  "処理": ["省略時の文字列に null が出ることを確認する", "値を指定した時の数値の文字列を確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_serialize_writes_optional_fields() {
    auto event = make_event(PunishmentKind::ForcedLossEntry, 5, "pos-a", 0.5);
    event.refutation_start_ply = 6;
    event.forced_loss_distance = 3;
    const std::vector<PunishmentEvent> one = {event};
    const std::string text = kadoka::punishment::serialize_events(one);
    expect(text.find(R"("config_hash":"hash-1"},"refutation_start_ply":6,"forced_loss_distance":3}])") !=
               std::string::npos,
           "set optional fields must be written as numbers");

    const std::vector<PunishmentEvent> omitted = {make_event(PunishmentKind::EvalDrop, 5, "pos-a", 0.5)};
    expect(kadoka::punishment::serialize_events(omitted).find(
               R"("refutation_start_ply":null,"forced_loss_distance":null}])") != std::string::npos,
           "omitted optional fields must be written as null");
}

/*
{
  "責務": {"test_calibrate_severity_is_monotone_and_bounded": "重大度の写像が境界値で正しく、単調で、[0, 1) に収まり、不正な入力を拒否することを検証する"},
  "処理": ["0 と半値点の値を確認する", "悪化量が増えると値が増えることを確認する", "不正な入力を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_calibrate_severity_is_monotone_and_bounded() {
    expect(calibrate_severity(0.0, 2.0) == 0.0, "zero deterioration must give severity 0");
    expect(calibrate_severity(2.0, 2.0) == 0.5, "deterioration equal to half_point must give 0.5");
    double previous = -1.0;
    for (const double d : {0.0, 0.5, 1.0, 10.0, 100.0, 1e9}) {
        const double severity = calibrate_severity(d, 2.0);
        expect(severity >= 0.0 && severity <= 1.0, "severity must stay within [0, 1]");
        expect(severity > previous || (d == 0.0 && severity == 0.0), "severity must increase with deterioration");
        previous = severity;
    }
    expect_invalid([&] { calibrate_severity(-0.1, 2.0); }, "negative deterioration must be rejected");
    expect_invalid([&] { calibrate_severity(std::numeric_limits<double>::quiet_NaN(), 2.0); },
                   "NaN deterioration must be rejected");
    expect_invalid([&] { calibrate_severity(1.0, 0.0); }, "zero half_point must be rejected");
    expect_invalid([&] { calibrate_severity(1.0, -1.0); }, "negative half_point must be rejected");
    expect_invalid([&] { calibrate_severity(1.0, std::numeric_limits<double>::infinity()); },
                   "infinite half_point must be rejected");
}

/*
{
  "責務": {"test_temporal_overlap_uses_game_and_window": "重なりの判定が対局と手数の窓で決まり、順番に依存しないことを検証する"},
  "処理": ["同じ対局で窓以内なら重なるとみなす", "窓を超える、または別の対局なら重ならないとみなす", "引数の順番を入れ替えても結果が同じことを確認する"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
void test_temporal_overlap_uses_game_and_window() {
    const auto a = make_event(PunishmentKind::EvalDrop, 10, "pos-a", 0.5);
    const auto near = make_event(PunishmentKind::MaterialLoss, 12, "pos-b", 0.5);
    const auto far = make_event(PunishmentKind::MaterialLoss, 20, "pos-c", 0.5);
    auto other_game = near;
    other_game.provenance.game_id = "game-2";

    expect(is_temporal_overlap(a, near, 2), "a gap equal to the window must overlap");
    expect(is_temporal_overlap(near, a, 2), "overlap must be symmetric");
    expect(!is_temporal_overlap(a, far, 2), "a gap larger than the window must not overlap");
    expect(!is_temporal_overlap(a, other_game, 2), "different games must not overlap");
    expect(is_temporal_overlap(a, a, 0), "the same ply must overlap even with window 0");
}

int main() {
    test_boundary_values_are_accepted();
    test_out_of_range_severity_is_rejected();
    test_empty_position_id_is_rejected();
    test_out_of_range_kind_is_rejected();
    test_duplicate_identity_is_rejected();
    test_invalid_element_rejects_whole_list();
    test_filter_keeps_kind_and_order();
    test_filter_rejects_invalid_list();
    test_confidence_and_provenance_are_validated();
    test_serialize_is_exact_and_order_independent();
    test_serialize_escapes_strings();
    test_serialize_rejects_invalid_list();
    test_optional_fields_are_validated();
    test_serialize_writes_optional_fields();
    test_calibrate_severity_is_monotone_and_bounded();
    test_temporal_overlap_uses_game_and_window();
    std::cout << "punishment_event_test passed\n";
    return 0;
}
