#pragma once

#include "kadoka/world_model/world_model_planning.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::world_model {

/*
{
  "責務": { "kOfficialAiName": "公式 AI「まだない世界」の名前を定める。汎用 World Model preset の名前とは区別する固定値" },
  "補足": ["名前の変更は公式 AI の同一性の変更にあたるため、本定数だけを正本とする"]
}
*/
inline constexpr std::string_view kOfficialAiName = "まだない世界";

/*
{
  "責務": { "kManifestSchemaVersion": "公式 AI の manifest の書式の版を定める" },
  "補足": ["書式を変えるときは値を増やし、読み込み側で版を照合する（#301 の manifest/versioning）"]
}
*/
inline constexpr std::uint32_t kManifestSchemaVersion = 1;

/*
{
  "責務": { "OfficialAiManifest": "公式 AI の定義と版の情報を 1 個体ぶん保持する" },
  "フィールド": {
    "name": "公式 AI の名前。kOfficialAiName と一致しなければならない",
    "manifest_version": "manifest の書式の版。kManifestSchemaVersion と一致しなければならない",
    "ai_version": "公式 AI 個体の版。空であってはならない",
    "representation_version": "状態 encoder（representation）の版。空であってはならない（#498 #500 の別 version 化）",
    "dynamics_version": "潜在遷移（dynamics）の版。空であってはならない（#498 #500 の別 version 化）",
    "prediction_version": "policy・value・reward の予測部（prediction）の版。空であってはならない（#498 #500 の別 version 化）",
    "checkpoint_id": "採用する checkpoint の識別子。空であってはならない",
    "planning_depth": "先読みの深さ。1 以上。既定値は kDefaultPlanningDepth（#301）"
  },
  "補足": [
    "学習済みの重みや学習設定は本構造体に含めない（学習基盤の未実装。依存: 学習基盤）",
    "Standard 構成の具体的な値は仕様不足のため未定義（#301 の Standard baseline は別途決める）"
  ]
}
*/
struct OfficialAiManifest {
    std::string name{std::string(kOfficialAiName)};
    std::uint32_t manifest_version{kManifestSchemaVersion};
    std::string ai_version;
    std::string representation_version;
    std::string dynamics_version;
    std::string prediction_version;
    std::string checkpoint_id;
    std::int32_t planning_depth{kDefaultPlanningDepth};
};

/*
{
  "責務": { "validate_manifest": "公式 AI の manifest の各項目が規則を満たすかを検査し、違反の説明を返す" },
  "処理": [
    "名前が kOfficialAiName と一致するかを調べる",
    "manifest_version が kManifestSchemaVersion と一致するかを調べる",
    "版と checkpoint_id が空白のみでなく、空でないかを調べる",
    "planning_depth が 1 以上かを調べる。上限は実測後に決める（#301）"
  ],
  "引数": { "manifest": "検査する公式 AI の manifest" },
  "戻り値": { "errors": "違反ごとの説明の配列。空なら全項目が規則を満たす" },
  "副作用": "なし。入力を変更しない",
  "補足": ["本関数は書式と規則の検査だけを行い、checkpoint の実在や重みの読み込みは行わない（依存: 学習基盤）"]
}
*/
[[nodiscard]] std::vector<std::string> validate_manifest(const OfficialAiManifest& manifest);

} // namespace kadoka::world_model
