#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pipeline {

/*
{
  "責務": "パイプラインの段階名の固定順。Parser→Preprocess→Split→Trainer→Selectorを表す",
  "補足": "manifestとrunnerはこの順序と完全に一致する段階だけを受け付ける"
}
*/
inline constexpr std::array<std::string_view, 5> kStepOrder{"parser", "preprocess", "split", "trainer", "selector"};

/*
{
  "責務": "manifest JSONの現在の版。読み込み時に一致しない版は拒否する",
  "補足": "版を上げる時は parse_manifest_json の受理範囲も同時に更新する"
}
*/
inline constexpr std::uint32_t kPipelineManifestSchemaVersion = 1;

/*
{
  "責務": "PipelineStep: 1段階で使う部品・設定・設定hashを保持する",
  "フィールド": {
    "step": "段階名（kStepOrderのいずれか）",
    "component_id": "部品の識別子（空不可）",
    "version": "部品の版（空不可）",
    "config": "段階の設定（キーと値の文字列map）",
    "config_hash": "compute_config_hash(config) の結果（sha256接頭辞付き）"
  }
}
*/
struct PipelineStep {
    std::string step;
    std::string component_id;
    std::string version;
    std::map<std::string, std::string> config;
    std::string config_hash;
};

/*
{
  "責務": "DatasetRef: パイプラインが入力に使うデータセットの参照を保持する",
  "フィールド": {
    "name": "データセットの名前（空不可、manifest内で一意）",
    "reference": "参照先のパスや識別子（空不可）"
  }
}
*/
struct DatasetRef {
    std::string name;
    std::string reference;
};

/*
{
  "責務": "PipelineManifest: パイプラインの構成・設定hash・データ参照・seedを保存し再実行に使う",
  "フィールド": {
    "schema_version": "manifest JSONの版",
    "pipeline_id": "パイプラインの識別子（空不可）",
    "seed": "全段階へ渡す乱数初期値",
    "steps": "kStepOrder順に全段階を1つずつ並べたもの",
    "datasets": "入力データセットの参照（名前の重複は不可）"
  },
  "補足": "config_hashは保存時に再計算され、読み込み時に一致を検査する"
}
*/
struct PipelineManifest {
    std::uint32_t schema_version = kPipelineManifestSchemaVersion;
    std::string pipeline_id;
    std::uint64_t seed = 0;
    std::vector<PipelineStep> steps;
    std::vector<DatasetRef> datasets;
};

/*
{
  "責務": "make_pipeline_step: 設定から config_hash を計算して段階を作る",
  "処理": [
    "1: 設定から compute_config_hash で hash を計算する",
    "2: 段階の識別子・部品・版・設定・hash を1つの PipelineStep にまとめる"
  ],
  "引数": {
    "step": "段階名（kStepOrderのいずれか）",
    "component_id": "部品の識別子",
    "version": "部品の版",
    "config": "段階の設定"
  },
  "戻り値": "config_hash を埋めた段階",
  "エラー": "設定が不正（不正UTF-8など）なら std::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] PipelineStep make_pipeline_step(std::string step, std::string component_id, std::string version,
                                              std::map<std::string, std::string> config);

/*
{
  "責務": "validate_manifest: manifestの版・段階順・部品・config_hash・データ参照を検査する",
  "処理": [
    "1: 版が現在の版と一致するか検査する",
    "2: pipeline_idが空でないか検査する",
    "3: 段階がkStepOrderと同じ順・同じ数で並ぶか検査する",
    "4: 各段階の部品識別子・版が空でないか検査する",
    "5: 各段階の config_hash が設定から再計算した値と一致するか検査する",
    "6: データ参照の名前・参照先が空でなく名前が重複しないか検査する"
  ],
  "引数": {
    "manifest": "検査するmanifest"
  },
  "戻り値": "なし（不整合があれば例外）",
  "エラー": "不整合があれば std::invalid_argument",
  "副作用": "なし"
}
*/
void validate_manifest(const PipelineManifest& manifest);

/*
{
  "責務": "to_manifest_json: manifestを再現用のJSON文字列にする",
  "処理": [
    "1: validate_manifest で検査する",
    "2: 版・pipeline_id・seed・段階・データ参照の順に JSON を組み立てる",
    "3: 文字列は JSON として安全にエスケープする"
  ],
  "引数": {
    "manifest": "保存するmanifest"
  },
  "戻り値": "改行を含まないJSON文字列",
  "エラー": "不整合があれば std::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] std::string to_manifest_json(const PipelineManifest& manifest);

/*
{
  "責務": "parse_manifest_json: manifest JSON文字列を読み、検査済みのmanifestを返す",
  "処理": [
    "1: 共通JSONコアで構文・UTF-8・重複キーを検査して解析する",
    "2: 必須の欄と型を照合し PipelineManifest に変換する",
    "3: validate_manifest で検査する"
  ],
  "引数": {
    "json": "manifest JSON文字列"
  },
  "戻り値": "検査済みのmanifest",
  "エラー": "構文・型・欄・整合性の不正は std::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] PipelineManifest parse_manifest_json(std::string_view json);

/*
{
  "責務": "save_manifest: manifestを指定パスへJSONとして保存する",
  "処理": [
    "1: to_manifest_json で文字列にする",
    "2: 指定パスへ上書きで書き込む"
  ],
  "引数": {
    "path": "保存先のパス",
    "manifest": "保存するmanifest"
  },
  "戻り値": "なし",
  "エラー": "検査失敗は std::invalid_argument、書き込み失敗は std::runtime_error",
  "副作用": "ファイルを作成または上書きする"
}
*/
void save_manifest(const std::filesystem::path& path, const PipelineManifest& manifest);

/*
{
  "責務": "load_manifest: 指定パスのmanifest JSONを読み、検査済みのmanifestを返す",
  "処理": [
    "1: ファイル全体をバイト列として読む",
    "2: parse_manifest_json で検査して返す"
  ],
  "引数": {
    "path": "読み込むパス"
  },
  "戻り値": "検査済みのmanifest",
  "エラー": "読み込み失敗は std::runtime_error、内容の不正は std::invalid_argument",
  "副作用": "ファイルを読む"
}
*/
[[nodiscard]] PipelineManifest load_manifest(const std::filesystem::path& path);

} /* namespace kadoka::pipeline */
