#include "kadoka/pipeline/pipeline_manifest.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::pipeline::ComponentRef;
using kadoka::pipeline::DatasetRef;
using kadoka::pipeline::PipelineManifest;
using kadoka::pipeline::RunRecord;
using kadoka::pipeline::StepContext;
using kadoka::pipeline::StepHandler;
using kadoka::pipeline::StepResult;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [require_throws_invalid: 関数がinvalid_argumentを送出することを確認する],
//   処理: [1: 関数を呼ぶ] [2: invalid_argumentなら成功とする],
//   引数: [action: 呼び出す処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [例外が出なければ、または別の型の例外ならruntime_error]
// }
void require_throws_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [sample_manifest: 検証に使う、5工程のマニフェストを作る],
//   処理: [1: 工程の部品と設定ハッシュを並べる] [2: データセット参照を1件入れる],
//   引数: [seed: 乱数の初期値],
//   戻り値: [manifest: 検査を通るマニフェスト],
//   副作用: [なし]
// }
PipelineManifest sample_manifest(const std::uint64_t seed) {
    PipelineManifest manifest;
    manifest.seed = seed;
    const std::vector<std::string> names = {"parser", "preprocess", "split", "trainer", "selector"};
    for (const auto& name : names) {
        ComponentRef step;
        step.step = name;
        step.component_id = name + "-component";
        step.version = "1";
        step.config_hash = kadoka::pipeline::config_hash_of(name + "-config");
        manifest.steps.push_back(step);
    }
    manifest.dataset_refs.push_back(DatasetRef{"selfplay-2026-01", "sha256:aaaa"});
    return manifest;
}

// {
//   責務: [test_roundtrip: 保存と読み込みで内容が変わらないことを検証する],
//   処理: [1: JSONへ直列化する] [2: 読み直して内容を比べる] [3: 再直列化が同じ文字列になるか比べる],
//   引数: [],
//   戻り値: [],
//   エラー: [不一致ならruntime_error]
// }
void test_roundtrip() {
    const PipelineManifest manifest = sample_manifest(42);
    const std::string json = kadoka::pipeline::to_json(manifest);
    const PipelineManifest parsed = kadoka::pipeline::parse_manifest(json);
    require(parsed.seed == 42, "seed must survive the roundtrip");
    require(parsed.steps.size() == 5, "all steps must survive the roundtrip");
    require(parsed.steps[2].step == "split", "step order must survive the roundtrip");
    require(parsed.dataset_refs.at(0).dataset_revision == "sha256:aaaa", "dataset revision must survive");
    require(kadoka::pipeline::to_json(parsed) == json, "re-serialization must be byte-identical");
}

// {
//   責務: [test_file_roundtrip: ファイルへの保存と読み込みを検証する],
//   処理: [1: 一時ファイルへ保存する] [2: 読み込んで直列化結果を比べる] [3: 一時ファイルを削除する],
//   引数: [],
//   戻り値: [],
//   副作用: [一時ディレクトリにファイルを作って削除する],
//   エラー: [不一致ならruntime_error]
// }
void test_file_roundtrip() {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "kadoka_pipeline_manifest_test.json";
    const PipelineManifest manifest = sample_manifest(7);
    kadoka::pipeline::save_manifest(path.string(), manifest);
    const PipelineManifest loaded = kadoka::pipeline::load_manifest(path.string());
    std::filesystem::remove(path);
    require(kadoka::pipeline::to_json(loaded) == kadoka::pipeline::to_json(manifest), "loaded manifest must match");
}

// {
//   責務: [test_invalid_manifests: 不正なマニフェストが拒否されることを検証する],
//   処理: [1: 版違い・工程の欠落・順序違い・不正な設定ハッシュ・空のデータ参照を作る] [2: 各々がinvalid_argumentになるか確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [拒否されない不正があればruntime_error]
// }
void test_invalid_manifests() {
    PipelineManifest wrong_version = sample_manifest(1);
    wrong_version.schema_version = 2;
    require_throws_invalid([&] { kadoka::pipeline::to_json(wrong_version); }, "unsupported version must be rejected");

    PipelineManifest missing_step = sample_manifest(1);
    missing_step.steps.pop_back();
    require_throws_invalid([&] { kadoka::pipeline::to_json(missing_step); }, "missing step must be rejected");

    PipelineManifest reordered = sample_manifest(1);
    std::swap(reordered.steps[1], reordered.steps[2]);
    require_throws_invalid([&] { kadoka::pipeline::to_json(reordered); }, "reordered steps must be rejected");

    PipelineManifest bad_hash = sample_manifest(1);
    bad_hash.steps[0].config_hash = "fnv1a64:XYZ";
    require_throws_invalid([&] { kadoka::pipeline::to_json(bad_hash); }, "bad config_hash must be rejected");

    PipelineManifest no_dataset = sample_manifest(1);
    no_dataset.dataset_refs.clear();
    require_throws_invalid([&] { kadoka::pipeline::to_json(no_dataset); }, "empty dataset_refs must be rejected");

    const std::string unknown_key = "{\"schema_version\":1,\"seed\":1,\"extra\":true,\"steps\":[],\"dataset_refs\":[]}";
    require_throws_invalid([&] { kadoka::pipeline::parse_manifest(unknown_key); }, "unknown key must be rejected");

    const std::string negative_seed = "{\"schema_version\":1,\"seed\":-1,\"steps\":[],\"dataset_refs\":[]}";
    require_throws_invalid([&] { kadoka::pipeline::parse_manifest(negative_seed); }, "negative seed must be rejected");
}

// {
//   責務: [make_handlers: 工程の呼び出し順を記録する検証用ハンドラを作る],
//   処理: [1: 工程ごとに呼び出し順へ名前を追加し、入力に依存する出力ダイジェストを返す],
//   引数: [calls: 呼び出された工程名を追記する配列],
//   戻り値: [handlers: 工程名からハンドラへの対応],
//   副作用: [callsへ追記する]
// }
std::map<std::string, StepHandler> make_handlers(std::vector<std::string>& calls) {
    std::map<std::string, StepHandler> handlers;
    for (const auto& name : kadoka::pipeline::canonical_step_names()) {
        handlers[name] = [&calls](const StepContext& context) {
            calls.push_back(context.step);
            // 出力は工程名・設定・入力に依存させ、連鎖を検証できるようにする
            return StepResult{kadoka::pipeline::config_hash_of(context.input_digest + "|" + context.step + "|" +
                                                               context.config_hash + "|" +
                                                               std::to_string(context.seed))};
        };
    }
    return handlers;
}

// {
//   責務: [test_sequential_order: 工程が固定順に1回ずつ実行され、出力が連鎖することを検証する],
//   処理: [1: 工程を固定順に並べたマニフェストで実行する] [2: 実行順が固定順であることを確認する] [3: 入力が直前の出力と一致するか確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [順序または連鎖が不一致ならruntime_error]
// }
void test_sequential_order() {
    const PipelineManifest manifest = sample_manifest(3);
    std::vector<std::string> calls;
    const RunRecord record = kadoka::pipeline::run_sequential(manifest, make_handlers(calls));
    const std::vector<std::string> expected = {"parser", "preprocess", "split", "trainer", "selector"};
    require(calls == expected, "steps must run once each in canonical order");
    require(record.steps.size() == 5, "record must contain every step");
    require(record.steps[0].input_digest == record.manifest_digest, "first input must be the manifest digest");
    for (std::size_t index = 1; index < record.steps.size(); ++index) {
        require(record.steps[index].input_digest == record.steps[index - 1].output_digest,
                "each input must be the previous output");
    }
    require(record.final_digest == record.steps.back().output_digest, "final digest must be the last output");
}

// {
//   責務: [test_reproducibility: 同じマニフェストの再実行で記録が一致し、seedの変更で結果が変わることを検証する],
//   処理: [1: 同じマニフェストで2回実行し記録のJSONを比べる] [2: seedだけを変えて最終ダイジェストが変わることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [再現性が成り立たなければruntime_error]
// }
void test_reproducibility() {
    const PipelineManifest manifest = sample_manifest(11);
    std::vector<std::string> first_calls;
    std::vector<std::string> second_calls;
    const std::string first =
        kadoka::pipeline::run_record_to_json(kadoka::pipeline::run_sequential(manifest, make_handlers(first_calls)));
    const std::string second =
        kadoka::pipeline::run_record_to_json(kadoka::pipeline::run_sequential(manifest, make_handlers(second_calls)));
    require(first == second, "same manifest must give the same run record");

    // 保存して読み直したマニフェストでも同じ記録になること
    const PipelineManifest reloaded = kadoka::pipeline::parse_manifest(kadoka::pipeline::to_json(manifest));
    std::vector<std::string> reloaded_calls;
    const std::string third =
        kadoka::pipeline::run_record_to_json(kadoka::pipeline::run_sequential(reloaded, make_handlers(reloaded_calls)));
    require(first == third, "reloaded manifest must give the same run record");

    const PipelineManifest other_seed = sample_manifest(12);
    std::vector<std::string> other_calls;
    const RunRecord changed = kadoka::pipeline::run_sequential(other_seed, make_handlers(other_calls));
    const RunRecord original = kadoka::pipeline::run_sequential(manifest, make_handlers(first_calls));
    require(changed.final_digest != original.final_digest, "a different seed must change the final digest");
}

// {
//   責務: [test_missing_handler: 登録されていない工程があれば実行を拒否することを検証する],
//   処理: [1: 一部の工程だけを登録する] [2: invalid_argumentになることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [拒否されなければruntime_error]
// }
void test_missing_handler() {
    const PipelineManifest manifest = sample_manifest(1);
    std::vector<std::string> calls;
    auto handlers = make_handlers(calls);
    handlers.erase("trainer");
    require_throws_invalid([&] { kadoka::pipeline::run_sequential(manifest, handlers); },
                           "a missing handler must be rejected");
}

} // namespace

int main() {
    try {
        test_roundtrip();
        test_file_roundtrip();
        test_invalid_manifests();
        test_sequential_order();
        test_reproducibility();
        test_missing_handler();
    } catch (const std::exception& error) {
        std::cerr << "pipeline_manifest_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pipeline_manifest_test passed\n";
    return 0;
}
