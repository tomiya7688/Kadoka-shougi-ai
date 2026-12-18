#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/training_sample/dataset_pool.hpp"
#include "kadoka/training_sample/move_score_table.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;
using namespace kadoka::training_sample;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": "check: Release buildでも検証を省略せず失敗を報告する",
  "引数": "condition: 検証結果",
  "エラー": "falseならstd::runtime_error"
}
*/
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("training-sample-pool check failed");
    }
}

/*
{
  "責務": "assert_invalid: 不正入力が invalid_argument で拒否されることを確認する",
  "引数": "callback: 不正入力を実行する関数",
  "エラー": "拒否されなければ std::runtime_error"
}
*/
template <class Callback> void assert_invalid(Callback&& callback) {
    bool rejected = false;
    try {
        callback();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
}

/*
{
  "責務": "make_samples: 経路つきの2件のsampleを作る",
  "処理": "1: 1手進めた経路で白の手番のsampleを作る 2: 初期局面で黒の手番のsampleを作る",
  "戻り値": "2件のsample"
}
*/
std::vector<TrainingSample> make_samples() {
    FullMovePathHistory after_7g7f(kStartSfen);
    after_7g7f.record("7g7f", kAfter7g7f);
    FullMovePathHistory start(kStartSfen);
    return {
        from_path_history(after_7g7f, kStartSfen, "w", {Candidate{"3c3d", 0.5}, Candidate{"2c2d", 0.1}}, "3c3d", 1,
                          "test-model", "1.0.0"),
        from_path_history(start, kStartSfen, "b", {Candidate{"7g7f", 0.5}, Candidate{"2g2f", 0.1}}, "7g7f", -1,
                          "test-model", "1.0.0"),
    };
}

/*
{
  "責務": "make_metadata: Dataset Pool へ登録する出自を作る",
  "引数": "id: Dataset ID, parent: 派生元ID（空なら親なし）",
  "戻り値": "登録用のmetadata"
}
*/
kadoka::dataset::DatasetMetadata make_metadata(std::string id, std::string source_type = "self_play") {
    kadoka::dataset::DatasetMetadata metadata;
    metadata.dataset_id = std::move(id);
    metadata.source_type = std::move(source_type);
    metadata.generator_model_id = "alpha";
    metadata.generator_model_version = "1.0";
    metadata.created_at = "2026-10-21T00:00:00Z";
    metadata.license = "MIT";
    metadata.role = kadoka::dataset::DatasetRole::training;
    return metadata;
}

/*
{
  "責務": "test_build_move_score_table: 出現回数と選ばれた時の結果の平均で評価表を作ることを確認する",
  "処理": "1: 2件のsampleから表を作る 2: 各着手の評価値を確かめる 3: 空入力が拒否されることを確かめる",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_build_move_score_table() {
    const MoveScoreTable table = build_move_score_table(make_samples());
    check(table.size() == 4);
    check(table.at("3c3d") == 1.0);
    check(table.at("2c2d") == 0.0);
    check(table.at("7g7f") == -1.0);
    check(table.at("2g2f") == 0.0);
    assert_invalid([] { build_move_score_table({}); });
}

/*
{
  "責務": "test_move_score_table_round_trip: 評価表の書き出しと復元が値を保つことを確認する",
  "処理": "1: 表を書き出す 2: 読み直して同じ値になることを確かめる 3: 版違いと重複を拒否する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_move_score_table_round_trip() {
    const MoveScoreTable table{{"7g7f", 0.1 + 0.2}, {"2g2f", -0.75}};
    std::stringstream buffer;
    write_move_score_table(buffer, table);
    const MoveScoreTable restored = read_move_score_table(buffer);
    check(restored.size() == 2);
    check(restored.at("7g7f") == 0.1 + 0.2);
    check(restored.at("2g2f") == -0.75);

    std::istringstream wrong_header("other.v1\n7g7f\t0.5\n");
    assert_invalid([&] { read_move_score_table(wrong_header); });
    std::istringstream duplicated("kadoka.move_score_table.v1\n7g7f\t0.5\n7g7f\t0.6\n");
    assert_invalid([&] { read_move_score_table(duplicated); });
}

/*
{
  "責務": "test_dataset_pool_round_trip: Dataset Pool への保存と読み直しで経路つきsampleが保たれることを確認する",
  "処理": "1: 一時ディレクトリへ保存する 2: 読み直して経路と内容を確かめる 3: 重複登録と未登録IDを拒否する 4: 不正な出自では sample ファイルを残さないことを確かめる",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_dataset_pool_round_trip() {
    const std::filesystem::path pool =
        std::filesystem::temp_directory_path() / ("kadoka_pool_test_" + std::to_string(std::rand()));
    std::filesystem::remove_all(pool);
    const std::vector<TrainingSample> samples = make_samples();

    const DatasetPoolEntry entry = save_samples_to_dataset_pool(pool, make_metadata("yunomi-pool-1"), samples);
    check(entry.sample_count == 2);
    check(std::filesystem::exists(entry.sample_path));

    const std::vector<TrainingSample> loaded = load_samples_from_dataset_pool(pool, "yunomi-pool-1");
    check(loaded.size() == 2);
    check(loaded[0].moves_usi == std::vector<std::string>{"7g7f"});
    check(to_json_line(loaded[0]) == to_json_line(samples[0]));
    check(to_json_line(loaded[1]) == to_json_line(samples[1]));

    kadoka::dataset::DatasetRegistry registry(pool / "registry");
    check(registry.list().size() == 1);

    assert_invalid([&] { save_samples_to_dataset_pool(pool, make_metadata("yunomi-pool-1"), samples); });
    assert_invalid([&] { load_samples_from_dataset_pool(pool, "unknown-id"); });

    // 親が無い派生 Dataset は Registry が拒否し、書き出した sample ファイルも残さない
    assert_invalid([&] { save_samples_to_dataset_pool(pool, make_metadata("yunomi-pool-2", "derived"), samples); });
    check(!std::filesystem::exists(pool / "samples" / "yunomi-pool-2.jsonl"));

    std::filesystem::remove_all(pool);
}

} // namespace

int main() {
    test_build_move_score_table();
    test_move_score_table_round_trip();
    test_dataset_pool_round_trip();
    return 0;
}
