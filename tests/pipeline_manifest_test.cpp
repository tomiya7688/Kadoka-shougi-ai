#include "kadoka/pipeline/pipeline_manifest.hpp"
#include "kadoka/pipeline/pipeline_runner.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

namespace pipeline = ::kadoka::pipeline;

/*
{
  "責務": "expect: 失敗した契約検証を理由付きでテスト失敗へ変換する",
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  },
  "処理": [
    "1: 条件が偽なら理由付きの例外を送出する"
  ],
  "戻り値": "なし",
  "副作用": "なし"
}
*/
void expect(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/*
{
  "責務": "expect_invalid: 処理が std::invalid_argument を送出することを検証する",
  "処理": [
    "1: 処理を呼び、invalid_argument が出れば成功とする",
    "2: 出なければ失敗とする"
  ],
  "引数": {
    "action": "検証する処理",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "エラー": "invalid_argument が出なければ std::runtime_error",
  "副作用": "action の副作用をそのまま起こす"
}
*/
template <typename Action> void expect_invalid(Action action, std::string_view message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string(message));
}

/*
{
  "責務": "sample_manifest: 5段階すべてを持つ検証用manifestを作る",
  "処理": [
    "1: 段階ごとに部品・設定を与えて make_pipeline_step で作る",
    "2: 入力データセットの参照を1件加える"
  ],
  "引数": {
    "seed": "manifestの乱数初期値",
    "trainer_epochs": "trainerの設定値"
  },
  "戻り値": "検証用manifest",
  "副作用": "なし"
}
*/
pipeline::PipelineManifest sample_manifest(std::uint64_t seed, const std::string& trainer_epochs) {
    pipeline::PipelineManifest manifest;
    manifest.pipeline_id = "sample-pipeline";
    manifest.seed = seed;
    manifest.steps.push_back(pipeline::make_pipeline_step("parser", "training_parser", "1", {{"format", "kif"}}));
    manifest.steps.push_back(pipeline::make_pipeline_step("preprocess", "feature_builder", "1", {{"planes", "16"}}));
    manifest.steps.push_back(pipeline::make_pipeline_step(
        "split", "dataset_splitter", "1", {{"training", "0.8"}, {"validation", "0.1"}, {"test", "0.1"}}));
    manifest.steps.push_back(pipeline::make_pipeline_step(
        "trainer", "reference_trainer", "1", {{"epochs", trainer_epochs}, {"note", "quote \" and\nline"}}));
    manifest.steps.push_back(pipeline::make_pipeline_step("selector", "move_selector", "1", {{"top_k", "3"}}));
    manifest.datasets.push_back(pipeline::DatasetRef{"games-2026", "datasets/games-2026.kif"});
    return manifest;
}

/*
{
  "責務": "deterministic_implementations: 上流の出力と seed から決まる出力を返す段階実装を作る",
  "処理": [
    "1: 段階名・seed・先行段階の出力数から出力文字列を作る",
    "2: 各段階が先行段階の出力を受け取れることを出力へ含める"
  ],
  "引数": {
    "suffix": "trainer段階の出力に混ぜる文字列"
  },
  "戻り値": "段階名から実装への対応",
  "副作用": "なし"
}
*/
std::map<std::string, pipeline::StepFunction> deterministic_implementations(const std::string& suffix) {
    std::map<std::string, pipeline::StepFunction> implementations;
    for (const std::string_view step : pipeline::kStepOrder) {
        implementations.emplace(std::string(step), [suffix](const pipeline::StepInput& input) {
            std::string output =
                input.step + ":" + std::to_string(input.seed) + ":" + std::to_string(input.upstream.size());
            if (input.step == "trainer") {
                output += ":" + suffix;
            }
            return output;
        });
    }
    return implementations;
}

/*
{
  "責務": "test_manifest_round_trip: manifestのJSON往復で内容と config_hash が保たれることを検証する",
  "処理": [
    "1: 検証用manifestをJSONにし、解析し直す",
    "2: 段階・設定・データ参照・seedが一致することを確認する",
    "3: 同じ内容をファイルへ保存し直して読み込めることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "一時ディレクトリにファイルを作成し、終了時に削除する"
}
*/
void test_manifest_round_trip() {
    const pipeline::PipelineManifest original = sample_manifest(42, "5");
    const std::string text = pipeline::to_manifest_json(original);
    const pipeline::PipelineManifest parsed = pipeline::parse_manifest_json(text);
    expect(parsed.pipeline_id == original.pipeline_id, "pipeline_idが往復で変わりました");
    expect(parsed.seed == 42, "seedが往復で変わりました");
    expect(parsed.steps.size() == original.steps.size(), "段階数が往復で変わりました");
    for (std::size_t index = 0; index < parsed.steps.size(); ++index) {
        expect(parsed.steps[index].step == original.steps[index].step, "段階名が往復で変わりました");
        expect(parsed.steps[index].config == original.steps[index].config, "設定が往復で変わりました");
        expect(parsed.steps[index].config_hash == original.steps[index].config_hash, "config_hashが往復で変わりました");
    }
    expect(parsed.datasets.size() == 1 && parsed.datasets[0].reference == "datasets/games-2026.kif",
           "データ参照が往復で変わりました");
    expect(pipeline::to_manifest_json(parsed) == text, "同じ内容の再保存でJSONが変わりました");

    const auto path = std::filesystem::temp_directory_path() / "kadoka_pipeline_manifest_test.json";
    pipeline::save_manifest(path, original);
    const pipeline::PipelineManifest loaded = pipeline::load_manifest(path);
    std::filesystem::remove(path);
    expect(pipeline::to_manifest_json(loaded) == text, "ファイル経由の往復で内容が変わりました");
}

/*
{
  "責務": "test_manifest_rejects_invalid: 改ざん・順序違い・空の部品などを拒否することを検証する",
  "処理": [
    "1: config_hashを書き換えたJSONを拒否する",
    "2: 段階の順序を入れ替えたmanifestを拒否する",
    "3: 部品の識別子が空のmanifestを拒否する",
    "4: 同名のデータ参照を拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし"
}
*/
void test_manifest_rejects_invalid() {
    pipeline::PipelineManifest tampered = sample_manifest(1, "5");
    tampered.steps[3].config["epochs"] = "6";
    expect_invalid([&] { pipeline::validate_manifest(tampered); }, "改ざんされたconfig_hashを拒否していません");
    expect_invalid([&] { static_cast<void>(pipeline::to_manifest_json(tampered)); },
                   "保存時に不整合を拒否していません");

    pipeline::PipelineManifest reordered = sample_manifest(1, "5");
    std::swap(reordered.steps[1], reordered.steps[2]);
    expect_invalid([&] { pipeline::validate_manifest(reordered); }, "段階の順序違いを拒否していません");

    pipeline::PipelineManifest empty_component = sample_manifest(1, "5");
    empty_component.steps[0].component_id.clear();
    expect_invalid([&] { pipeline::validate_manifest(empty_component); }, "空の部品識別子を拒否していません");

    pipeline::PipelineManifest duplicated = sample_manifest(1, "5");
    duplicated.datasets.push_back(pipeline::DatasetRef{"games-2026", "other.kif"});
    expect_invalid([&] { pipeline::validate_manifest(duplicated); }, "同名のデータ参照を拒否していません");

    expect_invalid([] { static_cast<void>(pipeline::parse_manifest_json("{\"schema_version\":1,")); },
                   "構文の壊れたJSONを拒否していません");
}

/*
{
  "責務": "test_runner_reproducible: 同じmanifestの再実行が同じ記録になり、入力の変更で digest が変わることを検証する",
  "処理": [
    "1: 同じmanifestと実装で2回実行し、記録が一致することを確認する",
    "2: 先行段階の出力が次の段階へ渡ることを確認する",
    "3: seedを変えると digest が変わることを確認する",
    "4: 設定を変えると digest が変わることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし"
}
*/
void test_runner_reproducible() {
    const pipeline::PipelineManifest manifest = sample_manifest(7, "5");
    const auto implementations = deterministic_implementations("x");
    const pipeline::RunRecord first = pipeline::run_pipeline(manifest, implementations);
    const pipeline::RunRecord second = pipeline::run_pipeline(manifest, implementations);
    expect(first.run_digest == second.run_digest, "同じ入力の再実行で digest が一致しません");
    expect(first.steps.size() == pipeline::kStepOrder.size(), "段階数が記録されていません");
    for (std::size_t index = 0; index < first.steps.size(); ++index) {
        expect(first.steps[index].output == second.steps[index].output, "同じ入力の再実行で出力が一致しません");
        expect(first.steps[index].step == pipeline::kStepOrder[index], "段階の実行順がkStepOrderと一致しません");
    }
    expect(first.steps[4].output == "selector:7:4", "先行段階の出力が次の段階へ渡っていません");

    const pipeline::RunRecord other_seed = pipeline::run_pipeline(sample_manifest(8, "5"), implementations);
    expect(other_seed.run_digest != first.run_digest, "seedの変更が digest に反映されていません");

    const pipeline::RunRecord other_config = pipeline::run_pipeline(sample_manifest(7, "6"), implementations);
    expect(other_config.run_digest != first.run_digest, "設定の変更が digest に反映されていません");
}

/*
{
  "責務": "test_saved_manifest_reproduces_run: 保存して読み直したmanifestの実行が、元の実行と同じ記録になることを検証する",
  "処理": [
    "1: 元のmanifestで実行し、記録を得る",
    "2: manifestをファイルへ保存し、読み直す",
    "3: 読み直したmanifestで実行し、段階ごとの出力・hash・全体digestが元の記録と一致することを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "一時ディレクトリにファイルを作成し、終了時に削除する"
}
*/
void test_saved_manifest_reproduces_run() {
    const pipeline::PipelineManifest manifest = sample_manifest(11, "4");
    const auto implementations = deterministic_implementations("saved");
    const pipeline::RunRecord original = pipeline::run_pipeline(manifest, implementations);

    const auto path = std::filesystem::temp_directory_path() / "kadoka_pipeline_manifest_reproduce_test.json";
    pipeline::save_manifest(path, manifest);
    const pipeline::PipelineManifest loaded = pipeline::load_manifest(path);
    std::filesystem::remove(path);

    const pipeline::RunRecord replayed = pipeline::run_pipeline(loaded, implementations);
    expect(replayed.pipeline_id == original.pipeline_id, "読み直した後の pipeline_id が元の記録と一致しません");
    expect(replayed.seed == original.seed, "読み直した後の seed が元の記録と一致しません");
    expect(replayed.run_digest == original.run_digest, "読み直した manifest の digest が元の記録と一致しません");
    expect(replayed.steps.size() == original.steps.size(), "読み直した後の段階数が元の記録と一致しません");
    for (std::size_t index = 0; index < original.steps.size(); ++index) {
        expect(replayed.steps[index].step == original.steps[index].step, "読み直した後の段階名が一致しません");
        expect(replayed.steps[index].component_id == original.steps[index].component_id,
               "読み直した後の部品識別子が一致しません");
        expect(replayed.steps[index].config_hash == original.steps[index].config_hash,
               "読み直した後の config_hash が一致しません");
        expect(replayed.steps[index].output == original.steps[index].output, "読み直した後の出力が一致しません");
    }
}

/*
{
  "責務": "test_runner_rejects_bad_implementations: 実装の過不足と空の出力を拒否することを検証する",
  "処理": [
    "1: 未実装の段階がある場合を拒否する",
    "2: kStepOrderに無い段階の実装がある場合を拒否する",
    "3: 空の出力を拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし"
}
*/
void test_runner_rejects_bad_implementations() {
    const pipeline::PipelineManifest manifest = sample_manifest(7, "5");

    auto missing = deterministic_implementations("x");
    missing.erase("trainer");
    expect_invalid([&] { static_cast<void>(pipeline::run_pipeline(manifest, missing)); },
                   "未実装の段階を拒否していません");

    auto extra = deterministic_implementations("x");
    extra.emplace("unknown", [](const pipeline::StepInput&) { return std::string("u"); });
    expect_invalid([&] { static_cast<void>(pipeline::run_pipeline(manifest, extra)); },
                   "余分な段階の実装を拒否していません");

    auto empty_output = deterministic_implementations("x");
    empty_output["split"] = [](const pipeline::StepInput&) { return std::string(); };
    expect_invalid([&] { static_cast<void>(pipeline::run_pipeline(manifest, empty_output)); },
                   "空の出力を拒否していません");
}

} /* anonymous namespace */

int main() {
    test_manifest_round_trip();
    test_manifest_rejects_invalid();
    test_runner_reproducible();
    test_saved_manifest_reproduces_run();
    test_runner_rejects_bad_implementations();
    return 0;
}
