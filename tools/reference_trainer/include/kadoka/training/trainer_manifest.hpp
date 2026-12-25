#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/training/trainer_contract.hpp"

#include <map>
#include <optional>
#include <string>

namespace kadoka::training {

/*
{
  "責務": { "to_manifest_config": "共通設定を Kadoka Best Manifest の config（文字列の対）へ写す。Raw / Integrated のどちらの層でも同じ写し方を使う" },
  "処理": ["validate_contract_spec で検査する",
           "trainer_family・feature_count・learning_rate・seed・trainer_config_hash・dataset_version の6keyを作る",
           "learning_rate は 17 桁の有効数字で書き、再読込で同じ double に戻るようにする"],
  "引数": { "spec": "写す共通設定" },
  "戻り値": { "config": "manifest の config。keyは英小文字と下線" },
  "エラー": { "invalid_argument": "validate_contract_spec と同じ条件" },
  "副作用": {},
  "補足": ["key 名は v1 の仮決め（Issue #211 の本文に指定がないため。変更時は TRAINER_CONTRACT_V1.md を更新する）#211"]
}
*/
std::map<std::string, std::string> to_manifest_config(const TrainerContractSpec& spec);

/*
{
  "責務": { "make_trainer_manifest": "学習器の共通設定と参照先から、Raw または Integrated の Kadoka Best Manifest を作る" },
  "処理": ["layer が full なら拒否する", "model・checkpoint・package_version と to_manifest_config の結果を入れる",
           "refresh_config_hash で config_hash を計算する", "validate_manifest の結果が空でなければ例外を投げる"],
  "引数": {
    "layer": "raw または integrated",
    "model": "学習で作ったモデルの参照（id と version。空不可）",
    "checkpoint": "保存した checkpoint の参照。指定するなら model も必要",
    "package_version": "構成 package の版（空不可）",
    "spec": "学習器の共通設定"
  },
  "戻り値": { "manifest": "検証を通過した manifest" },
  "エラー": { "invalid_argument": "layer が full、spec が不正、または validate_manifest の検査に通らない場合（検査結果を文字列に含める）" },
  "副作用": {},
  "補足": ["id と version の付け方は呼び出し側の責務。命名規則は未定（仕様不足）のため、この関数は値を検査するだけで決めない"]
}
*/
kadoka::best::KadokaBestManifest make_trainer_manifest(kadoka::best::LayerType layer,
                                                       kadoka::best::ArtifactReference model,
                                                       std::optional<kadoka::best::ArtifactReference> checkpoint,
                                                       const std::string& package_version,
                                                       const TrainerContractSpec& spec);

} /* namespace kadoka::training */
