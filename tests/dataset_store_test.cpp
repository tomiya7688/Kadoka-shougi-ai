#include "kadoka/dataset/dataset_store.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace kadoka::dataset;

// {
//   責務: [require: 条件が偽なら理由を付けて失敗させる],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [偽なら std::runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [content_of: 種と対局IDから内容マニフェストを作る],
//   引数: [seed: 内容の種] [game: 対局ID],
//   戻り値: [content: 4件の shard を1個持つ内容]
// }
ContentManifest content_of(const std::string& seed, const std::string& game) {
    return {{make_shard_digest("shard-" + seed, seed, 4)}, {game}, {"series-" + seed}};
}

// {
//   責務: [node_of: 内容と一致する公開候補を作る],
//   引数: [id: ID] [role: 用途] [content: 内容] [parents: 親],
//   戻り値: [node: 候補]
// }
LineageNode node_of(const std::string& id, DatasetRole role, const ContentManifest& content,
                    std::vector<std::string> parents = {}) {
    return {id,
            std::move(parents),
            role,
            "self_play",
            compute_content_id(content),
            4,
            content.game_ids,
            content.series_ids};
}

// {
//   責務: [fresh: 作業ディレクトリ内に空の試験用保存先を用意する],
//   引数: [name: 保存先の名前],
//   戻り値: [path: 空の保存先]
// }
std::filesystem::path fresh(const std::string& name) {
    const std::filesystem::path path = std::filesystem::path("dataset_store_test_data") / name;
    std::filesystem::remove_all(path);
    return path;
}

// {
//   責務: [race: 同じ保存先へ別々の store から同時に公開し、新規公開の件数を返す],
//   引数: [directory: 保存先] [same_id: 全員が同じIDを使うか。偽なら別IDで同じ内容],
//   戻り値: [published: published になった件数]
// }
int race(const std::filesystem::path& directory, bool same_id) {
    std::atomic<int> published{0};
    std::atomic<bool> start{false};
    std::atomic<bool> failed{false};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&, i] {
            try {
                DatasetStore store(directory);
                const auto content = content_of("x", "G1");
                const auto id = same_id ? std::string("same") : "id" + std::to_string(i);
                while (!start) {
                    std::this_thread::yield();
                }
                if (store.publish(node_of(id, DatasetRole::training, content), content).decision ==
                    PublishDecision::published) {
                    ++published;
                }
            } catch (const std::exception&) {
                failed = true;
            }
        });
    }
    start = true;
    for (auto& thread : threads) {
        thread.join();
    }
    require(!failed, "同時登録で例外が出ました");
    return published;
}

// {
//   責務: [test_concurrent_publish: 同じIDと同じ内容の同時登録が1件に絞られることを確かめる],
//   戻り値: []
// }
void test_concurrent_publish() {
    for (int round = 0; round < 10; ++round) {
        for (const bool same_id : {true, false}) {
            const auto directory = fresh("race");
            require(race(directory, same_id) == 1, "同時登録が1件に絞られません");
            require(DatasetStore(directory).list().size() == 1, "保存件数が1件ではありません");
        }
    }
}

// {
//   責務: [test_rejections_and_quota: 派生混入・対局重複・同一内容別ID・source 上限を保存せずに拒否することを確かめる],
//   戻り値: []
// }
void test_rejections_and_quota() {
    DatasetStore store(fresh("reject"), {{"self_play", 8}});
    const auto bench = content_of("b", "G1");
    require(store.publish(node_of("bench", DatasetRole::benchmark, bench), bench).decision ==
                PublishDecision::published,
            "公開できません");
    const auto other = content_of("o", "G2");
    require(store.publish(node_of("derived", DatasetRole::training, other, {"bench"}), other).decision ==
                PublishDecision::rejected_leakage,
            "派生混入を拒否できません");
    require(store.publish(node_of("copy", DatasetRole::benchmark, bench), bench).decision ==
                PublishDecision::rejected_duplicate_content,
            "同一内容別IDを拒否できません");
    require(store.publish(node_of("second", DatasetRole::training, other), other).decision ==
                PublishDecision::published,
            "上限ちょうどを拒否しました");
    const auto third = content_of("t", "G3");
    require(store.publish(node_of("third", DatasetRole::training, third), third).decision ==
                PublishDecision::rejected_quota,
            "上限超過を拒否できません");
    require(store.publish(node_of("second", DatasetRole::training, other), other).decision ==
                PublishDecision::already_published,
            "再公開が already_published になりません");
    require(store.list().size() == 2, "拒否した候補が保存されました");
    auto lying = node_of("lie", DatasetRole::training, third);
    lying.record_count = 0;
    bool thrown = false;
    try {
        static_cast<void>(store.publish(lying, third));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "shard の合計と違う件数を受け付けました");
}

// {
//   責務: [test_recovery_and_corruption: 中断の残りを除いて再公開でき、破損は拒否することを確かめる],
//   戻り値: []
// }
void test_recovery_and_corruption() {
    const auto directory = fresh("recover");
    DatasetStore store(directory);
    const auto content = content_of("r", "G1");
    const auto node = node_of("data", DatasetRole::training, content);
    // レコード確定前に中断した状態（途中の一時ファイルと、レコードのないマニフェスト）を作る。
    std::ofstream(directory / "data.dataset.tmp") << "partial";
    std::ofstream(directory / "data.manifest.tmp") << "partial";
    std::ofstream(directory / "data.manifest") << "partial";
    require(store.list().empty(), "確定前の残りが見えました");
    require(!std::filesystem::exists(directory / "data.manifest"), "残りを除いていません");
    require(store.publish(node, content).decision == PublishDecision::published, "中断後に公開できません");

    std::ofstream(directory / "data.manifest", std::ios::app) << "game G9\n";
    bool thrown = false;
    try {
        static_cast<void>(store.list());
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    require(thrown, "改変されたマニフェストを受け付けました");
}

// {
//   責務: [test_dead_process_releases_lock: ロックを持つプロセスが後始末なしで終了しても公開できることを確かめる],
//   戻り値: []
// }
void test_dead_process_releases_lock() {
#ifndef _WIN32
    const auto directory = fresh("dead");
    DatasetStore store(directory);
    const auto first = content_of("d1", "G1");
    const pid_t child = ::fork();
    require(child >= 0, "fork に失敗しました");
    if (child == 0) {
        // publish の途中で止める口は無いため、同じロックファイルを直接取り、解放せずに終了する。
        const int descriptor = ::open((directory / ".lock").c_str(), O_RDWR | O_CREAT, 0644);
        ::_exit(descriptor >= 0 && ::flock(descriptor, LOCK_EX) == 0 ? 0 : 1);
    }
    int status = 0;
    require(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "子プロセスがロックを取れません");
    require(store.publish(node_of("after", DatasetRole::training, first), first).decision == PublishDecision::published,
            "終了したプロセスのロックが残りました");
#endif
}

// {
//   責務: [test_import_v1: v1 を変更せず親から順に移し、再実行と内容なしを扱えることを確かめる],
//   戻り値: []
// }
void test_import_v1() {
    DatasetRegistry v1(fresh("v1"));
    DatasetMetadata root{"z-root", "imported",           "", "", "", "", "", 0, "", "", "2026-01-01T00:00:00Z",
                         "test",   DatasetRole::training};
    DatasetMetadata child = root;
    child.dataset_id = "a-child";
    child.source_type = "derived";
    child.parent_dataset_id = "z-root";
    child.generation = 1;
    DatasetMetadata missing = root;
    missing.dataset_id = "no-content";
    require(v1.add(root) && v1.add(child) && v1.add(missing), "v1 の登録に失敗しました");
    const ManifestProvider provider = [](const DatasetMetadata& metadata) -> std::optional<ContentManifest> {
        if (metadata.dataset_id == "no-content") {
            return std::nullopt;
        }
        return content_of(metadata.dataset_id, "G-" + metadata.dataset_id);
    };
    DatasetStore store(fresh("v2"));
    for (const auto expected : {PublishDecision::published, PublishDecision::already_published}) {
        for (const auto& outcome : store.import_v1(v1, provider)) {
            if (outcome.dataset_id == "no-content") {
                require(!outcome.result, "内容のない Dataset を移しました");
            } else {
                require(outcome.result && outcome.result->decision == expected, "移行の判定が違います");
            }
        }
    }
    require(store.list().size() == 2 && v1.list().size() == 3, "移行後の件数が違います");
}

} // namespace

// {
//   責務: [main: 全試験を実行し終了コードで成否を返す],
//   戻り値: [code: 成功0、失敗1]
// }
int main() {
    try {
        test_concurrent_publish();
        test_rejections_and_quota();
        test_recovery_and_corruption();
        test_dead_process_releases_lock();
        test_import_v1();
        std::filesystem::remove_all("dataset_store_test_data");
    } catch (const std::exception& error) {
        std::cerr << "dataset_store_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "dataset_store_test passed\n";
    return 0;
}
