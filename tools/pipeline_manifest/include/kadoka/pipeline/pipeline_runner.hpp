#pragma once

#include "kadoka/pipeline/pipeline_manifest.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace kadoka::pipeline {

/*
{
  "責務": "StepInput: 段階の実装へ渡す実行文脈を保持する",
  "フィールド": {
    "step": "実行する段階名",
    "seed": "manifestの乱数初期値",
    "upstream": "これまでの段階名と出力の対応（先行段階のみ）",
    "component_id": "manifestがこの段階に指定した部品の識別子",
    "version": "manifestがこの段階に指定した部品の版",
    "config": "manifestのこの段階の設定",
    "datasets": "manifestのデータ参照（全段階へ同じ一覧を渡す）"
  }
}
*/
struct StepInput {
    std::string step;
    std::uint64_t seed = 0;
    std::map<std::string, std::string> upstream;
    std::string component_id;
    std::string version;
    std::map<std::string, std::string> config;
    std::vector<DatasetRef> datasets;
};

/*
{
  "責務": "StepFunction: 1段階の処理を表す。戻り値はその段階の出力を表す文字列",
  "補足": "Parser・Trainerなどの具体的な実装は未実装でも、この型へ差し込めば部品として使える"
}
*/
using StepFunction = std::function<std::string(const StepInput&)>;

/*
{
  "責務": "StepRecord: 1段階の実行結果を再現確認用に保持する",
  "フィールド": {
    "step": "段階名",
    "component_id": "実行した部品の識別子",
    "config_hash": "実行した設定のhash",
    "output": "段階の出力（空不可）"
  }
}
*/
struct StepRecord {
    std::string step;
    std::string component_id;
    std::string config_hash;
    std::string output;
};

/*
{
  "責務": "RunRecord: パイプライン全体の実行結果と全体digestを保持する",
  "フィールド": {
    "pipeline_id": "実行したパイプラインの識別子",
    "seed": "実行に使った乱数初期値",
    "steps": "kStepOrder順の段階実行結果",
    "run_digest": "段階のhashと出力から計算した全体digest（sha256接頭辞付き）"
  }
}
*/
struct RunRecord {
    std::string pipeline_id;
    std::uint64_t seed = 0;
    std::vector<StepRecord> steps;
    std::string run_digest;
};

/*
{
  "責務": "run_pipeline: manifestの段階を順に1つずつ実行し、再現確認用の記録を返す",
  "処理": [
    "1: validate_manifest で manifest を検査する",
    "2: 実装の段階名がkStepOrderと過不足なく一致するか検査する",
    "3: kStepOrder順に各段階の実装を呼び、部品・版・設定・データ参照・seed と先行段階の出力を渡す",
    "4: 空の出力は不正として拒否する",
    "5: 段階の config_hash と出力から run_digest を計算して返す"
  ],
  "引数": {
    "manifest": "実行するmanifest",
    "implementations": "段階名から実装への対応"
  },
  "戻り値": "段階ごとの記録と全体digest",
  "エラー": "manifest・実装の不整合、空の出力は std::invalid_argument。段階内の例外はそのまま送出する",
  "副作用": "段階の実装を呼ぶ（実装が持つ副作用はそのまま起こる）"
}
*/
[[nodiscard]] RunRecord run_pipeline(const PipelineManifest& manifest,
                                     const std::map<std::string, StepFunction>& implementations);

} /* namespace kadoka::pipeline */
