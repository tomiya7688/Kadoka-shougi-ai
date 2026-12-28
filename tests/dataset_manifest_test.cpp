#include "kadoka/dataset/dataset_manifest.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using kadoka::dataset::DatasetManifest;
using kadoka::dataset::DatasetRegistry;
using kadoka::dataset::DatasetRole;
using kadoka::dataset::ManifestRegistry;
using kadoka::dataset::PublishStage;
using kadoka::dataset::SourceQuota;

// {
//   責務: [check: 条件を満たさなければ試験を失敗させる],
//   引数: [condition: 条件] [message: 失敗内容],
//   戻り値: []
// }
void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [rejects: 操作がinvalid_argumentで拒否されるか判定する],
//   引数: [action: 操作],
//   戻り値: [rejected: 拒否されたらtrue]
// }
template <typename Action> bool rejects(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [Fixture: 試験ごとに空のregistryとdata directoryを用意し、終了時に削除する],
//   フィールド: [root: 一時directory] [registry: 保存先] [data: shard置き場]
// }
struct Fixture {
    std::filesystem::path root;
    std::filesystem::path registry;
    std::filesystem::path data;

    // {
    //   責務: [Fixture: 作業directory直下に一意な一時directoryを作る],
    //   戻り値: [fixture: 空の試験環境]
    // }
    Fixture() {
        static std::atomic<int> sequence{0};
        root = std::filesystem::current_path() /
               ("manifest-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(sequence++));
        registry = root / "registry";
        data = root / "data";
        std::filesystem::create_directories(registry);
        std::filesystem::create_directories(data);
    }

    // {
    //   責務: [~Fixture: 一時directoryを削除する],
    //   戻り値: []
    // }
    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    // {
    //   責務: [make: shardを書き、1対局を持つ自己対局のmanifestを作る],
    //   引数: [id: Dataset ID] [role: 用途] [game: 対局を区別する値],
    //   戻り値: [manifest: 公開可能な内容]
    // }
    DatasetManifest make(const std::string& id, DatasetRole role, const std::string& game) const {
        const std::string name = id + ".games.jsonl";
        const std::string body = "game " + game + "\n";
        {
            std::ofstream output(data / name, std::ios::binary);
            output << body;
        }
        DatasetManifest manifest;
        manifest.metadata.dataset_id = id;
        manifest.metadata.source_type = "self_play";
        manifest.metadata.created_at = "2026-12-28T00:00:00Z";
        manifest.metadata.license = "test";
        manifest.metadata.role = role;
        manifest.shards = {{name, kadoka::dataset::sha256_hex(body), body.size()}};
        manifest.games = {
            {"g-" + game, "s-" + game, kadoka::dataset::game_content_sha256("startpos", {"7g7f", game}), "self_play"}};
        return manifest;
    }
};

// {
//   責務: [derive: manifestを指定の親を持つ派生に変える],
//   引数: [manifest: 元] [parents: 親ID] [generation: 世代],
//   戻り値: [derived: 派生manifest]
// }
DatasetManifest derive(DatasetManifest manifest, std::vector<std::string> parents, std::uint32_t generation) {
    manifest.metadata.source_type = "derived";
    manifest.metadata.generation = generation;
    manifest.parent_ids = std::move(parents);
    return manifest;
}

// {
//   責務: [test_content_and_leak: 同一内容別ID・派生混入・分離検査・shard改変を確認する],
//   戻り値: []
// }
void test_content_and_leak() {
    const Fixture fixture;
    ManifestRegistry registry(fixture.registry);
    const auto publish = [&](const DatasetManifest& manifest) { return registry.publish(manifest, fixture.data); };
    const auto train = fixture.make("train", DatasetRole::training, "a");
    check(publish(train), "root publish");
    check(!publish(train), "same id must not be republished");
    check(registry.get("train")->content_sha256.size() == 64, "content hash must be recorded");

    auto copy = train;
    copy.metadata.dataset_id = "copy";
    copy.games[0].game_id = "renamed";
    check(rejects([&] { static_cast<void>(publish(copy)); }), "same content with another id");

    for (const char* field : {"game", "series", "content", "shard"}) {
        auto leaked = fixture.make("bench", DatasetRole::benchmark, "b");
        if (std::string(field) == "game") {
            leaked.games[0].game_id = train.games[0].game_id;
        } else if (std::string(field) == "series") {
            leaked.games[0].series_id = train.games[0].series_id;
        } else if (std::string(field) == "content") {
            leaked.games[0].content_sha256 = train.games[0].content_sha256;
        } else {
            leaked.shards = train.shards;
            leaked.shards[0].name = train.shards[0].name;
        }
        check(rejects([&] { static_cast<void>(publish(leaked)); }), field);
    }

    const auto bench = fixture.make("bench", DatasetRole::benchmark, "b");
    check(publish(bench), "disjoint benchmark");
    check(rejects([&] {
              static_cast<void>(publish(derive(fixture.make("bad", DatasetRole::training, "c"), {"bench"}, 1)));
          }),
          "training derived from benchmark");
    check(publish(fixture.make("train2", DatasetRole::training, "d")), "second root");
    check(rejects([&] {
              static_cast<void>(
                  publish(derive(fixture.make("merged", DatasetRole::training, "e"), {"train", "bench"}, 1)));
          }),
          "one benchmark parent among many");
    check(rejects([&] {
              static_cast<void>(publish(derive(fixture.make("merged", DatasetRole::training, "e"), {"train"}, 2)));
          }),
          "wrong generation");
    check(rejects([&] {
              static_cast<void>(publish(derive(fixture.make("merged", DatasetRole::training, "e"), {"none"}, 1)));
          }),
          "missing parent");
    check(publish(derive(fixture.make("merged", DatasetRole::training, "e"), {"train", "train2"}, 1)), "two parents");
    check(publish(derive(fixture.make("grand", DatasetRole::training, "f"), {"merged", "train"}, 2)), "diamond DAG");
    check(registry.get("grand")->parent_ids.size() == 2, "parents must survive reload");

    registry.verify_separation({"train", "grand"}, {"bench"});
    check(rejects([&] { registry.verify_separation({"train"}, {"train2"}); }), "training used as evaluation");
    check(rejects([&] { registry.verify_separation({"bench"}, {"bench"}); }), "benchmark used as training");
    check(rejects([&] { registry.verify_separation({"train"}, {"unknown"}); }), "unverifiable id");

    registry.verify_shards("train", fixture.data);
    {
        std::ofstream output(fixture.data / "train.games.jsonl", std::ios::binary | std::ios::app);
        output << "x";
    }
    check(rejects([&] { registry.verify_shards("train", fixture.data); }), "modified shard");
    auto wrong = fixture.make("wrong", DatasetRole::training, "w");
    wrong.shards[0].sha256 = std::string(64, '0');
    check(rejects([&] { static_cast<void>(publish(wrong)); }), "declared hash mismatch");
    wrong = fixture.make("wrong", DatasetRole::training, "w");
    wrong.shards[0].name = "../wrong";
    check(rejects([&] { static_cast<void>(publish(wrong)); }), "shard path traversal");
}

// {
//   責務: [test_source_and_quota: 出所の付け替え拒否と出所quotaを確認する],
//   戻り値: []
// }
void test_source_and_quota() {
    const Fixture fixture;
    ManifestRegistry registry(fixture.registry);
    auto external = fixture.make("ext", DatasetRole::training, "x");
    external.metadata.source_type = "external";
    external.games[0].source = "external";
    check(registry.publish(external, fixture.data), "external root");

    auto relabeled = derive(fixture.make("relabel", DatasetRole::training, "y"), {"ext"}, 1);
    relabeled.games[0].source = "self_play";
    check(rejects([&] { static_cast<void>(registry.publish(relabeled, fixture.data)); }), "source not in ancestors");
    relabeled = fixture.make("relabel", DatasetRole::training, "x");
    check(rejects([&] { static_cast<void>(registry.publish(relabeled, fixture.data)); }), "relabeled same game");

    check(registry.publish(fixture.make("self", DatasetRole::training, "z"), fixture.data), "self play root");
    registry.verify_source_quota({"ext", "self"}, {SourceQuota{"external", 500}});
    check(rejects([&] { registry.verify_source_quota({"ext", "self"}, {SourceQuota{"external", 499}}); }),
          "quota exceeded");
    check(rejects([&] { registry.verify_source_quota({"ext"}, {SourceQuota{"external", 1001}}); }), "bad quota");
}

// {
//   責務: [test_v1_migration: v1 recordへの内容追加と参照保護を確認する],
//   戻り値: []
// }
void test_v1_migration() {
    const Fixture fixture;
    DatasetRegistry legacy(fixture.registry);
    ManifestRegistry registry(fixture.registry);
    const auto old = fixture.make("old", DatasetRole::training, "a");
    check(legacy.add(old.metadata), "v1 add");
    check(rejects([&] { registry.verify_separation({"old"}, {"old"}); }), "v1 only cannot be verified");

    auto changed = old;
    changed.metadata.license = "other";
    check(rejects([&] { static_cast<void>(registry.publish(changed, fixture.data)); }), "v1 metadata change");
    check(registry.publish(old, fixture.data), "attach manifest to v1 id");
    check(rejects([&] { static_cast<void>(legacy.remove("old")); }), "v1 record with manifest must stay");
    check(legacy.get("old").has_value(), "v1 reader keeps working");

    auto parent = fixture.make("parent", DatasetRole::training, "p").metadata;
    check(legacy.add(parent), "v1 parent");
    check(registry.publish(derive(fixture.make("child", DatasetRole::training, "c"), {"parent"}, 1), fixture.data),
          "v2 child of v1");
    check(rejects([&] { static_cast<void>(legacy.remove("parent")); }), "v1 parent of manifest must stay");
    check(!legacy.add(fixture.make("child", DatasetRole::training, "q").metadata), "v1 add must not reuse v2 id");
}

// {
//   責務: [test_concurrency: 同じIDと学習・評価の競合を同時公開して1件だけ成功することを確認する],
//   戻り値: []
// }
void test_concurrency() {
    for (int round = 0; round < 10; ++round) {
        const Fixture fixture;
        std::vector<DatasetManifest> same_id(4, fixture.make("same", DatasetRole::training, "a"));
        std::atomic<int> winners{0};
        std::atomic<int> errors{0};
        std::vector<std::thread> threads;
        for (const auto& manifest : same_id) {
            threads.emplace_back([&fixture, &manifest, &winners, &errors] {
                try {
                    if (ManifestRegistry(fixture.registry).publish(manifest, fixture.data)) {
                        ++winners;
                    }
                } catch (...) {
                    ++errors;
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
        check(winners == 1 && errors == 0, "exactly one publisher of the same id");

        const std::vector<DatasetManifest> rivals{fixture.make("t", DatasetRole::training, "r"),
                                                  fixture.make("v", DatasetRole::validation, "r"),
                                                  fixture.make("b", DatasetRole::benchmark, "r")};
        winners = 0;
        threads.clear();
        for (const auto& manifest : rivals) {
            threads.emplace_back([&fixture, &manifest, &winners, &errors] {
                try {
                    if (ManifestRegistry(fixture.registry).publish(manifest, fixture.data)) {
                        ++winners;
                    }
                } catch (const std::invalid_argument&) {
                } catch (...) {
                    ++errors;
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
        check(winners == 1 && errors == 0, "only one role may own a game");
        check(ManifestRegistry(fixture.registry).list().size() == 2, "published count");
    }
}

#ifndef _WIN32
// {
//   責務: [crash_at: 子processを公開の指定段階で後始末なしに終了させる],
//   引数: [fixture: 環境] [manifest: 公開内容] [stage: 終了する段階],
//   戻り値: []
// }
void crash_at(const Fixture& fixture, const DatasetManifest& manifest, PublishStage stage) {
    const pid_t child = ::fork();
    check(child >= 0, "fork");
    if (child == 0) {
        ManifestRegistry registry(fixture.registry, [stage](PublishStage reached) {
            if (reached == stage) {
                ::_exit(7);
            }
        });
        static_cast<void>(registry.publish(manifest, fixture.data));
        ::_exit(0);
    }
    int status = 0;
    check(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 7, "child crash");
}
#endif

// {
//   責務: [test_recovery: 公開中の中断と書きかけ・破損recordからの復旧を確認する],
//   戻り値: []
// }
void test_recovery() {
#ifndef _WIN32
    for (const auto stage : {PublishStage::temp_written, PublishStage::temp_synced, PublishStage::renamed}) {
        const Fixture fixture;
        const auto manifest = fixture.make("crash", DatasetRole::training, "a");
        crash_at(fixture, manifest, stage);
        ManifestRegistry registry(fixture.registry);
        const bool committed = stage == PublishStage::renamed;
        check(registry.get("crash").has_value() == committed, "rename is the only commit point");
        check(registry.publish(manifest, fixture.data) != committed, "retry after crash");
        check(registry.get("crash").has_value(), "recovered manifest");
        check(!std::filesystem::exists(fixture.registry / "crash.manifest.tmp"), "temporary removed");
    }
#endif
    const Fixture fixture;
    ManifestRegistry registry(fixture.registry);
    {
        // 電源断で同期前の一時ファイルが途中まで残った状態
        std::ofstream torn(fixture.registry / "torn.manifest.tmp", std::ios::binary);
        torn << "kadoka.dataset_man";
    }
    check(registry.list().empty(), "temporary must be invisible");
    check(registry.publish(fixture.make("torn", DatasetRole::training, "a"), fixture.data), "publish after tear");
    const auto path = fixture.registry / "torn.manifest";
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    check(rejects([&] { static_cast<void>(registry.get("torn")); }), "truncated manifest");
    check(rejects([&] {
              static_cast<void>(registry.publish(fixture.make("next", DatasetRole::benchmark, "b"), fixture.data));
          }),
          "publish must fail closed while a record is corrupt");
}

} // namespace

// {
//   責務: [main: 内容manifestの回帰検査を実行する],
//   戻り値: [exit_code: 成功時0]
// }
int main() {
    try {
        test_content_and_leak();
        test_source_and_quota();
        test_v1_migration();
        // forkする試験はthreadを作る試験より先に実行する
        test_recovery();
        test_concurrency();
        return 0;
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
