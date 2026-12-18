// Dataset Pool（#58）の保存・読込・改変検出・共有・衝突拒否を CTest で確かめる。

#include "kadoka/training_sample/dataset_pool.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace pool = kadoka::training_sample::dataset_pool;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

namespace {

const std::string kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const std::string kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": { "check": "検証結果を Release build でも省略せず、失敗を報告する" },
  "引数": { "condition": "検証結果", "message": "失敗時に表示する検証名" },
  "エラー": { "std::runtime_error": "condition が false の場合" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("dataset pool test failed: " + message);
    }
}

/*
{
  "責務": { "make_sample": "検査用の正しい sample を作る（7g7f 後の後手番）。result で結果を変えられる" },
  "引数": { "result": "先手視点の結果（1・-1・0）" },
  "戻り値": { "sample": "全項目が有効な sample" }
}
*/
TrainingSample make_sample(int result) {
    TrainingSample sample;
    sample.format_id = "kadoka.path_history.full";
    sample.position_sfen = kAfter7g7f;
    sample.moves_usi = {"7g7f"};
    sample.initial_position_sfen = kStartSfen;
    sample.side_to_move = "w";
    sample.candidates = {Candidate{"3c3d", 0.25}, Candidate{"8c8d", -0.5}};
    sample.chosen_move = "3c3d";
    sample.result = result;
    sample.model_id = "test-model";
    sample.model_version = "1.0.0";
    return sample;
}

/*
{
  "責務": { "make_metadata": "検査用の Dataset メタデータを作る" },
  "引数": { "dataset_id": "Dataset ID" },
  "戻り値": { "metadata": "Registry へ登録できる値" }
}
*/
kadoka::dataset::DatasetMetadata make_metadata(const std::string& dataset_id) {
    kadoka::dataset::DatasetMetadata metadata;
    metadata.dataset_id = dataset_id;
    metadata.source_type = "self_play";
    metadata.generator_model_id = "yunomi-kobato";
    metadata.generator_model_version = "1";
    metadata.created_at = "2026-12-18T00:00:00Z";
    metadata.license = "project-internal";
    metadata.role = kadoka::dataset::DatasetRole::training;
    return metadata;
}

/*
{
  "責務": { "expect_throw": "関数が例外を投げることを確かめる" },
  "引数": { "action": "実行する処理", "message": "失敗時に表示する検証名" },
  "エラー": { "std::runtime_error": "例外が投げられなかった場合" }
}
*/
template <typename Action> void expect_throw(Action action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    check(thrown, message);
}

/*
{
  "責務": { "run_case": "テスト用の一時ディレクトリを作り、処理の後で削除する" },
  "引数": { "name": "一時ディレクトリの名前", "body": "一時ディレクトリのパスを受け取る処理" }
}
*/
template <typename Body> void run_case(const std::string& name, Body body) {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("kadoka_dataset_pool_" + name);
    std::filesystem::remove_all(root);
    try {
        body(root);
    } catch (...) {
        std::filesystem::remove_all(root);
        throw;
    }
    std::filesystem::remove_all(root);
}

} // namespace

int main() {
    try {
        run_case("roundtrip", [](const std::filesystem::path& base) {
            const auto root = base / "pool";
            const std::vector<TrainingSample> samples = {make_sample(1), make_sample(-1)};
            const auto saved = pool::save(root, make_metadata("alpha-1"), samples);
            check(saved.count == 2, "保存件数");
            check(saved.sha256.size() == 64, "ハッシュの桁数");
            const auto loaded = pool::load(root, "alpha-1");
            check(loaded.samples.size() == samples.size(), "読込件数");
            for (std::size_t i = 0; i < samples.size(); ++i) {
                check(kadoka::training_sample::to_json_line(loaded.samples[i]) ==
                          kadoka::training_sample::to_json_line(samples[i]),
                      "round-trip の内容一致");
            }
            check(loaded.entry.metadata.dataset_id == "alpha-1", "メタデータの ID");
            check(loaded.entry.metadata.source_type == "self_play", "メタデータの出自");
            check(loaded.entry.sha256 == saved.sha256, "読込時のハッシュ一致");
        });

        run_case("idempotent", [](const std::filesystem::path& base) {
            const auto root = base / "pool";
            const std::vector<TrainingSample> samples = {make_sample(1)};
            static_cast<void>(pool::save(root, make_metadata("beta-1"), samples));
            const auto again = pool::save(root, make_metadata("beta-1"), samples);
            check(again.count == 1, "同じ内容の再保存は既存の件数を返す");
        });

        run_case("conflict", [](const std::filesystem::path& base) {
            const auto root = base / "pool";
            static_cast<void>(pool::save(root, make_metadata("gamma-1"), {make_sample(1)}));
            expect_throw([&] { static_cast<void>(pool::save(root, make_metadata("gamma-1"), {make_sample(-1)})); },
                         "同じ ID で内容が違う保存は拒否する");
            auto other = make_metadata("gamma-1");
            other.license = "changed";
            expect_throw([&] { static_cast<void>(pool::save(root, other, {make_sample(1)})); },
                         "同じ ID でメタデータが違う保存は拒否する");
        });

        run_case("tamper", [](const std::filesystem::path& base) {
            const auto root = base / "pool";
            static_cast<void>(pool::save(root, make_metadata("delta-1"), {make_sample(1), make_sample(-1)}));
            const auto sample_file = root / "samples" / "delta-1.jsonl";
            {
                std::ofstream out(sample_file, std::ios::app);
                out << kadoka::training_sample::to_json_line(make_sample(0)) << "\n";
            }
            expect_throw([&] { static_cast<void>(pool::load(root, "delta-1")); }, "改変された sample の読込は拒否する");
        });

        run_case("share", [](const std::filesystem::path& base) {
            const auto source = base / "source";
            const auto destination = base / "destination";
            static_cast<void>(pool::save(source, make_metadata("epsilon-1"), {make_sample(1), make_sample(0)}));
            const auto shared = pool::share(source, destination, "epsilon-1");
            check(shared.count == 2, "共有先の件数");
            const auto received = pool::load(destination, "epsilon-1");
            check(received.samples.size() == 2, "共有先で読める件数");
            check(received.entry.metadata.source_type == "self_play", "共有で出自を保つ");
            // 送り先で同じ共有を繰り返しても、結果は同じで失敗しない。
            static_cast<void>(pool::share(source, destination, "epsilon-1"));
        });

        run_case("share_conflict", [](const std::filesystem::path& base) {
            const auto source = base / "source";
            const auto destination = base / "destination";
            static_cast<void>(pool::save(source, make_metadata("zeta-1"), {make_sample(1)}));
            static_cast<void>(pool::save(destination, make_metadata("zeta-1"), {make_sample(-1)}));
            expect_throw([&] { static_cast<void>(pool::share(source, destination, "zeta-1")); },
                         "共有先で同じ ID の内容が違えば拒否する");
        });

        run_case("invalid_and_missing", [](const std::filesystem::path& base) {
            const auto root = base / "pool";
            expect_throw([&] { static_cast<void>(pool::save(root, make_metadata("../escape"), {make_sample(1)})); },
                         "パスとして危険な ID は拒否する");
            expect_throw([&] { static_cast<void>(pool::load(root, "no-such-id")); }, "無い ID の読込は拒否する");
        });

        std::cout << "dataset_pool_test: all checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
