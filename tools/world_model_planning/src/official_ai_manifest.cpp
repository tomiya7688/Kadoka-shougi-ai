#include "kadoka/world_model/official_ai_manifest.hpp"

namespace kadoka::world_model {
namespace {

/*
{
  "責務": { "is_blank": "文字列が空、または ASCII の空白だけからなるかを判定する" },
  "処理": ["先頭から各文字を見て、空白以外が 1 つでもあれば false を返す"],
  "引数": { "text": "判定する文字列" },
  "戻り値": { "blank": "空白のみまたは空なら true" }
}
*/
bool is_blank(const std::string& text) {
    for (char c : text) {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            return false;
        }
    }
    return true;
}

} // namespace

/*
{
  "責務": { "validate_manifest": "公式 AI の manifest の各項目が規則を満たすかを検査し、違反の説明を返す" },
  "処理": [
    "名前、書式の版、先読みの深さ、版の文字列、checkpoint_id の順に検査する",
    "違反ごとに日本語の説明を errors へ追加する"
  ],
  "引数": { "manifest": "検査する公式 AI の manifest" },
  "戻り値": { "errors": "違反ごとの説明の配列。空なら全項目が規則を満たす" },
  "副作用": "なし",
  "補足": ["先読みの深さの上限は実測後に決める（#301）"]
}
*/
std::vector<std::string> validate_manifest(const OfficialAiManifest& manifest) {
    std::vector<std::string> errors;

    if (manifest.name != kOfficialAiName) {
        errors.emplace_back("公式 AI の名前が一致しません");
    }
    if (manifest.manifest_version != kManifestSchemaVersion) {
        errors.emplace_back("manifest の書式の版が対応する版と一致しません");
    }
    if (manifest.planning_depth < 1) {
        // 深さ 0 は先読みを行わない設定になるため、公式 AI としては許さない
        errors.emplace_back("先読みの深さは 1 以上である必要があります");
    }
    if (is_blank(manifest.ai_version)) {
        errors.emplace_back("公式 AI の版が空です");
    }
    if (is_blank(manifest.representation_version)) {
        errors.emplace_back("representation の版が空です");
    }
    if (is_blank(manifest.dynamics_version)) {
        errors.emplace_back("dynamics の版が空です");
    }
    if (is_blank(manifest.prediction_version)) {
        errors.emplace_back("prediction の版が空です");
    }
    if (is_blank(manifest.checkpoint_id)) {
        errors.emplace_back("checkpoint の識別子が空です");
    }

    return errors;
}

} // namespace kadoka::world_model
