#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"
#include "kadoka/obake_nana/obake_nana_registration.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_nana;
namespace best = kadoka::best;

namespace {

int failures = 0;

/*
{
  "責務": { "expect": "条件が偽なら失敗を数え、どの検査が落ちたかを標準エラーへ出す" },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時に出す検査名"
  },
  "副作用": { "failures": "失敗数を 1 増やす" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    }
}

/*
{
  "責務": { "test_registration_adds_classical_participant": "登録で個体が1件増え、種別・family・model_id が夜のおばけ なな の値になることを検証する" },
  "処理": [
    "空の Registry に既定設定の個体を登録する",
    "登録された個体の種別・family・model_id・ID を確認する"
  ]
}
*/
void test_registration_adds_classical_participant() {
    best::ParticipantRegistry registry;
    const best::Participant added = register_obake_nana_participant(registry);
    expect(registry.participants().size() == 1, "registration adds exactly one participant");
    const best::Participant* found = registry.find(added.id);
    expect(found != nullptr, "registered participant is findable by its id");
    if (found != nullptr) {
        expect(found->kind == best::ParticipantKind::classical, "obake nana is a classical participant");
        expect(found->family == std::string(kObakeNanaFamily), "family is the obake nana family token");
        expect(found->model_id == std::string(kObakeNanaRegistryId), "model_id is the registry id");
        expect(found->id.value.rfind("sha256:", 0) == 0, "participant id has the sha256 prefix");
    }
    const std::string text = best::serialize_registry(registry);
    expect(text.find(added.id.value) != std::string::npos, "serialized registry contains the participant id");
}

/*
{
  "責務": { "test_id_follows_period_and_phase": "周期・初期位相・seed の変更で個体 ID が変わり、同じ設定では変わらないことを検証する" },
  "処理": [
    "同じ設定の 2 個体の ID が一致することを確認する",
    "周期・初期位相・seed をそれぞれ変えた個体の ID が元と異なることを確認する"
  ]
}
*/
void test_id_follows_period_and_phase() {
    const ObakeNanaConfig base{};
    const std::string base_id = make_obake_nana_participant(base).id.value;
    expect(make_obake_nana_participant(base).id.value == base_id, "same config gives the same id");

    ObakeNanaConfig period = base;
    period.period = 7; // 周期 7 は検証用の値（#498 の暫定 preset とは別の比較値）
    expect(make_obake_nana_participant(period).id.value != base_id, "period change changes the id");

    ObakeNanaConfig phase = base;
    phase.initial_phase = Phase::Day;
    expect(make_obake_nana_participant(phase).id.value != base_id, "initial phase change changes the id");

    ObakeNanaConfig seeded = base;
    seeded.seed = 2;
    expect(make_obake_nana_participant(seeded).id.value != base_id, "seed change changes the id");
}

/*
{
  "責務": { "test_duplicate_and_invalid_are_rejected": "同じ設定の二重登録と周期 0 の設定を拒否することを検証する" },
  "処理": [
    "同じ設定を 2 回登録すると 2 回目が std::invalid_argument になる",
    "周期 0 の設定は登録も個体作成も std::invalid_argument になる"
  ]
}
*/
void test_duplicate_and_invalid_are_rejected() {
    best::ParticipantRegistry registry;
    register_obake_nana_participant(registry);
    bool duplicate_rejected = false;
    try {
        register_obake_nana_participant(registry);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "duplicate registration is rejected");
    expect(registry.participants().size() == 1, "rejected duplicate does not change the registry");

    ObakeNanaConfig zero{};
    zero.period = 0;
    bool zero_rejected = false;
    try {
        (void)make_obake_nana_participant(zero);
    } catch (const std::invalid_argument&) {
        zero_rejected = true;
    }
    expect(zero_rejected, "period 0 is rejected when making a participant");
}

/*
{
  "責務": { "test_league_metadata_keeps_period_and_phase": "棋譜 metadata 用の周期と初期位相が設定どおりの文字列になることを検証する" },
  "処理": [
    "既定設定の周期と初期位相を取り出す",
    "初期位相を昼にした設定でも day になることを確認する"
  ]
}
*/
void test_league_metadata_keeps_period_and_phase() {
    const auto night = obake_nana_league_metadata(ObakeNanaConfig{});
    expect(night.at("period") == "5", "metadata keeps the default period");
    expect(night.at("initial_phase") == "night", "metadata keeps the default night phase");

    ObakeNanaConfig day{};
    day.period = 3;
    day.initial_phase = Phase::Day;
    const auto day_meta = obake_nana_league_metadata(day);
    expect(day_meta.at("period") == "3", "metadata keeps a changed period");
    expect(day_meta.at("initial_phase") == "day", "metadata keeps the day phase");
}

} // namespace

int main() {
    test_registration_adds_classical_participant();
    test_id_follows_period_and_phase();
    test_duplicate_and_invalid_are_rejected();
    test_league_metadata_keeps_period_and_phase();
    if (failures != 0) {
        std::fprintf(stderr, "%d obake nana registration check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::puts("obake nana registration tests passed");
    return EXIT_SUCCESS;
}
