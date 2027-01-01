#include "kadoka/world_model/official_ai_manifest.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

using kadoka::world_model::kDefaultPlanningDepth;
using kadoka::world_model::kManifestSchemaVersion;
using kadoka::world_model::kOfficialAiName;
using kadoka::world_model::OfficialAiManifest;
using kadoka::world_model::validate_manifest;

// 失敗した検査の回数。0 なら全部成功
int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として記録し、メッセージを標準エラーへ出す" },
  "引数": {
    "condition": "確かめる条件",
    "message": "失敗時に出す説明"
  },
  "副作用": { "failures": "失敗のときに加算する" }
}
*/
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

/*
{
  "責務": { "make_valid_manifest": "全項目が規則を満たす公式 AI の manifest を作る" },
  "戻り値": { "manifest": "検査を通る manifest" }
}
*/
OfficialAiManifest make_valid_manifest() {
    OfficialAiManifest manifest;
    manifest.ai_version = "0.1.0";
    manifest.representation_version = "rep-1";
    manifest.dynamics_version = "dyn-1";
    manifest.prediction_version = "pred-1";
    manifest.checkpoint_id = "ckpt-0001";
    return manifest;
}

/*
{
  "責務": { "test_valid_manifest_has_no_errors": "全項目が規則を満たす manifest は違反なしと判定されることを確かめる" }
}
*/
void test_valid_manifest_has_no_errors() {
    const OfficialAiManifest manifest = make_valid_manifest();
    check(validate_manifest(manifest).empty(), "valid manifest should have no errors");
    check(manifest.planning_depth == kDefaultPlanningDepth, "default planning depth should be kDefaultPlanningDepth");
    check(manifest.name == kOfficialAiName, "default name should be the official AI name");
}

/*
{
  "責務": { "test_wrong_identity_is_rejected": "公式 AI の名前と書式の版の不一致を拒否することを確かめる" }
}
*/
void test_wrong_identity_is_rejected() {
    OfficialAiManifest renamed = make_valid_manifest();
    renamed.name = "汎用 World Model preset";
    check(validate_manifest(renamed).size() == 1, "a renamed manifest should be rejected once");

    OfficialAiManifest other_schema = make_valid_manifest();
    other_schema.manifest_version = kManifestSchemaVersion + 1;
    check(validate_manifest(other_schema).size() == 1, "an unknown manifest version should be rejected once");
}

/*
{
  "責務": { "test_depth_must_be_positive": "先読みの深さが 0 以下の manifest を拒否することを確かめる" }
}
*/
void test_depth_must_be_positive() {
    OfficialAiManifest zero = make_valid_manifest();
    zero.planning_depth = 0;
    check(validate_manifest(zero).size() == 1, "depth 0 should be rejected");

    OfficialAiManifest negative = make_valid_manifest();
    negative.planning_depth = -3;
    check(validate_manifest(negative).size() == 1, "negative depth should be rejected");

    OfficialAiManifest one = make_valid_manifest();
    one.planning_depth = 1;
    check(validate_manifest(one).empty(), "depth 1 should be accepted");
}

/*
{
  "責務": { "test_blank_fields_are_rejected": "空または空白のみの版と checkpoint の識別子を拒否することを確かめる" }
}
*/
void test_blank_fields_are_rejected() {
    const std::vector<std::string OfficialAiManifest::*> fields = {
        &OfficialAiManifest::ai_version,       &OfficialAiManifest::representation_version,
        &OfficialAiManifest::dynamics_version, &OfficialAiManifest::prediction_version,
        &OfficialAiManifest::checkpoint_id,
    };
    for (auto field : fields) {
        OfficialAiManifest empty = make_valid_manifest();
        empty.*field = "";
        check(validate_manifest(empty).size() == 1, "an empty field should be rejected once");

        OfficialAiManifest spaces = make_valid_manifest();
        spaces.*field = " \t ";
        check(validate_manifest(spaces).size() == 1, "a whitespace-only field should be rejected once");
    }
}

/*
{
  "責務": { "test_all_violations_are_reported": "全項目が不正な manifest では違反をすべて報告することを確かめる" }
}
*/
void test_all_violations_are_reported() {
    OfficialAiManifest broken;
    broken.name = "";
    broken.manifest_version = 0;
    broken.planning_depth = 0;
    // 名前・書式の版・深さの 3 件に、空の版 4 件と空の checkpoint 1 件を加えた計 8 件になる
    check(validate_manifest(broken).size() == 8, "a fully broken manifest should report 8 violations");
}

} // namespace

int main() {
    test_valid_manifest_has_no_errors();
    test_wrong_identity_is_rejected();
    test_depth_must_be_positive();
    test_blank_fields_are_rejected();
    test_all_violations_are_reported();

    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "official_ai_manifest_test passed\n";
    return EXIT_SUCCESS;
}
