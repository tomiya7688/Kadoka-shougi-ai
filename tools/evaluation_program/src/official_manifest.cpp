#include "kadoka/evaluation_program/official_manifest.hpp"

namespace kadoka::evaluation_program {

namespace {

// 基準の式の正準表記。材料数の差と合法手数の重みだけを持つ最小の式。
// 係数（1、-1、0.25）は仮の値 #319 で、実測後に手順で差し替える。
constexpr std::string_view kBaselineText =
    "dsl_v1 (add (mul (const 1) (feature 0)) (add (mul (const -1) (feature 1)) (mul (const 0.25) (feature 4))))";

// 基準の式のハッシュ。式を変えたら同じ作業でこの値も直す。
constexpr std::string_view kBaselineHash = "d405e8a2e31e59ad";

} // namespace

// { 責務: [official_baseline_manifest: 手で書いた最小の基準の公式 manifest を返す], 処理: ["材料数の差と合法手数の重みを固定する", "式のハッシュを固定する"], 引数: {}, 戻り値: {"manifest": "公式 manifest"}, 補足: ["数値はすべて仮の値 #319 で、実測後に手順で差し替える"] }
OfficialManifest official_baseline_manifest() {
    OfficialManifest manifest;
    manifest.name = "不気味な種";
    manifest.dsl_version = std::string(kDslVersion);
    manifest.feature_library_version = std::string(kFeatureLibraryVersion);
    manifest.program_text = std::string(kBaselineText);
    manifest.program_hash = std::string(kBaselineHash);
    manifest.generation = 0;
    manifest.optimizer = "hand_baseline";
    return manifest;
}

// { 責務: [verify_manifest: manifest の式が記録どおりか検査する], 処理: ["版を照合する", "式の正準表記を読み、文法と上限を検査する", "読んだ式のハッシュを記録と比べる"], 引数: {"manifest": "検査する manifest", "error": "失敗理由の出力先（省略可）"}, 戻り値: {"valid": "記録どおりならtrue"}, エラー: {"mismatch": "版・文法・ハッシュのいずれかが一致しない"} }
bool verify_manifest(const OfficialManifest& manifest, std::string* error) {
    if (manifest.dsl_version != kDslVersion || manifest.feature_library_version != kFeatureLibraryVersion) {
        if (error != nullptr) {
            *error = "DSL または Feature Library の版が一致しません";
        }
        return false;
    }
    const std::optional<EvaluationProgram> program = parse_program(manifest.program_text, error);
    if (!program) {
        return false;
    }
    if (program_hash(*program) != manifest.program_hash) {
        if (error != nullptr) {
            *error = "式のハッシュが記録と一致しません";
        }
        return false;
    }
    return true;
}

} // namespace kadoka::evaluation_program
