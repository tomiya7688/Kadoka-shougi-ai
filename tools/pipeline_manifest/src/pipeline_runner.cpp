#include "kadoka/pipeline/pipeline_runner.hpp"

#include "kadoka/best/manifest.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::pipeline {
namespace {

/*
{
  "責務": "check_implementations: 実装の段階名がkStepOrderと過不足なく一致するか検査する",
  "処理": [
    "1: kStepOrderの各段階に実装があるか確認する",
    "2: kStepOrderに無い名前の実装が無いか確認する"
  ],
  "引数": {
    "implementations": "段階名から実装への対応"
  },
  "戻り値": "なし（不整合があれば例外）",
  "エラー": "未実装または余分な実装があれば std::invalid_argument",
  "副作用": "なし"
}
*/
void check_implementations(const std::map<std::string, StepFunction>& implementations) {
    for (const std::string_view step : kStepOrder) {
        const auto found = implementations.find(std::string(step));
        if (found == implementations.end() || !found->second) {
            throw std::invalid_argument("未実装の段階があります: " + std::string(step));
        }
    }
    for (const auto& [name, function] : implementations) {
        const bool known =
            std::any_of(kStepOrder.begin(), kStepOrder.end(), [&name](std::string_view step) { return step == name; });
        if (!known) {
            throw std::invalid_argument("kStepOrderに無い段階の実装です: " + name);
        }
    }
}

} /* anonymous namespace */

RunRecord run_pipeline(const PipelineManifest& manifest, const std::map<std::string, StepFunction>& implementations) {
    validate_manifest(manifest);
    check_implementations(implementations);

    RunRecord record;
    record.pipeline_id = manifest.pipeline_id;
    record.seed = manifest.seed;

    std::map<std::string, std::string> upstream;
    std::map<std::string, std::string> digest_source;
    for (const PipelineStep& step : manifest.steps) {
        StepInput input;
        input.step = step.step;
        input.seed = manifest.seed;
        input.upstream = upstream;
        input.component_id = step.component_id;
        input.version = step.version;
        input.config = step.config;
        input.datasets = manifest.datasets;

        const std::string output = implementations.at(step.step)(input);
        if (output.empty()) {
            throw std::invalid_argument("段階の出力が空です: " + step.step);
        }

        StepRecord entry;
        entry.step = step.step;
        entry.component_id = step.component_id;
        entry.config_hash = step.config_hash;
        entry.output = output;
        record.steps.push_back(entry);

        digest_source[step.step + ":" + step.config_hash] = output;
        upstream[step.step] = output;
    }
    record.run_digest = best::compute_config_hash(digest_source);
    return record;
}

} /* namespace kadoka::pipeline */
