#include "kadoka/dataset/dataset_publish.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::dataset::build_publish_steps;
using kadoka::dataset::compute_content_id;
using kadoka::dataset::ContentManifest;
using kadoka::dataset::DatasetRole;
using kadoka::dataset::decide_publish;
using kadoka::dataset::LineageNode;
using kadoka::dataset::make_shard_digest;
using kadoka::dataset::parse_record;
using kadoka::dataset::PublishDecision;
using kadoka::dataset::PublishStep;
using kadoka::dataset::serialize_record;
using kadoka::dataset::simulate_crash_after;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [make_node: テスト用のDatasetノードを作る],
//   処理: [1: 内容IDを内容の種になる文字列から作る] [2: 指定の値を入れる],
//   引数: [id: dataset_id] [parents: 親] [role: 用途] [seed: 内容の種] [games: 対局ID] [records: 件数],
//   戻り値: [node: 作ったノード],
//   副作用: [なし]
// }
LineageNode make_node(const std::string& id, std::vector<std::string> parents, DatasetRole role,
                      const std::string& seed, std::vector<std::string> games, std::uint64_t records) {
    LineageNode node;
    node.dataset_id = id;
    node.parent_ids = std::move(parents);
    node.role = role;
    node.source_type = "self_play";
    node.content_id = "sha256:" + kadoka::dataset::sha256_hex(seed);
    node.record_count = records;
    node.game_ids = std::move(games);
    node.series_ids = {"series-" + id};
    return node;
}

// {
//   責務: [test_sha256_vector: shard のhashが標準のSHA-256と一致することを確かめる],
//   処理: [1: 既知の入力 abc のhashと比べる] [2: 件数と shard_id を保持するか確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_sha256_vector() {
    const auto digest = make_shard_digest("shard-1", "abc", 3);
    require(digest.sha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            "SHA-256 の既知の値と一致しません");
    require(digest.shard_id == "shard-1" && digest.record_count == 3, "ShardDigest の値が一致しません");
    bool rejected = false;
    try {
        static_cast<void>(make_shard_digest("bad id", "abc", 1));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "不正な shard_id を拒否していません");
}

// {
//   責務: [test_content_id_is_order_free: 同じ内容には入力の順序に関係なく同じ内容IDを与える],
//   処理: [1: shard・対局IDの順序と重複を変えても同じIDになることを確かめる] [2: 内容が変われば別IDになることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_content_id_is_order_free() {
    const auto shard_a = make_shard_digest("a", "one", 2);
    const auto shard_b = make_shard_digest("b", "two", 3);
    ContentManifest first{{shard_a, shard_b}, {"G2", "G1", "G1"}, {"S1"}};
    ContentManifest second{{shard_b, shard_a}, {"G1", "G2"}, {"S1", "S1"}};
    require(compute_content_id(first) == compute_content_id(second), "同じ内容なのに内容IDが違います");

    ContentManifest changed = first;
    changed.shards[0] = make_shard_digest("a", "other", 2);
    require(compute_content_id(changed) != compute_content_id(first), "内容が違うのに内容IDが同じです");

    ContentManifest bad_hash = first;
    bad_hash.shards[0].sha256 = "ABC";
    bool rejected = false;
    try {
        static_cast<void>(compute_content_id(bad_hash));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "不正な sha256 を拒否していません");
}

// {
//   責務: [test_record_round_trip: 保存形式を読み戻せることと、壊れた入力を拒否することを確かめる],
//   処理: [1: 親と対局IDを持つレコードを往復させる] [2: 末尾の欠落と余分な行を拒否する] [3: 見出しの違いを拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_record_round_trip() {
    auto node = make_node("child", {"parent-b", "parent-a"}, DatasetRole::training, "c", {"G2", "G1"}, 9);
    const std::string text = serialize_record(node);
    const auto parsed = parse_record(text);
    require(parsed.has_value(), "正しいレコードを読めません");
    require(serialize_record(*parsed) == text, "往復後の内容が一致しません");

    require(!parse_record(text.substr(0, text.size() - 4)).has_value(), "末尾が欠けたレコードを受理しました");
    require(!parse_record(text + "extra\n").has_value(), "余分な行のあるレコードを受理しました");
    require(!parse_record("kadoka.dataset_record.v1\n" + text.substr(text.find('\n') + 1)).has_value(),
            "見出しの違うレコードを受理しました");
    require(!parse_record("").has_value(), "空のレコードを受理しました");
}

// {
//   責務: [test_publish_decisions: 同一ID・同一内容・別ID同一内容・漏洩の判定を確かめる],
//   処理: [1: 既存のDatasetを公開済みにする] [2: 同じIDで同一内容と別内容を比べる] [3: 別IDの同一内容を拒否する]
//        [4: 評価データの派生と対局の重複を拒否する] [5: 親がない候補は例外にする],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_publish_decisions() {
    const auto bench = make_node("bench", {}, DatasetRole::benchmark, "bench", {"G1"}, 5);
    const std::vector<LineageNode> published{bench};

    require(decide_publish(published, bench).decision == PublishDecision::already_published,
            "同一内容の再登録が already_published になりません");

    auto changed = bench;
    changed.record_count = 6;
    const auto conflict = decide_publish(published, changed);
    require(conflict.decision == PublishDecision::rejected_id_conflict && conflict.detail == "bench",
            "同じIDで内容が違う登録を拒否できません");

    auto copy = bench;
    copy.dataset_id = "bench-copy";
    const auto duplicate = decide_publish(published, copy);
    require(duplicate.decision == PublishDecision::rejected_duplicate_content && duplicate.detail == "bench",
            "同じ内容の別IDを拒否できません");

    // 評価の対局を学習が含むと拒否する（対局IDの重複）。
    const auto overlapping = make_node("train-overlap", {}, DatasetRole::training, "x", {"G1", "G9"}, 3);
    require(decide_publish(published, overlapping).decision == PublishDecision::rejected_leakage,
            "評価と対局が重なる学習を拒否できません");

    // 評価 Dataset から派生した学習を拒否する（派生混入）。
    const auto derived = make_node("train-derived", {"bench"}, DatasetRole::training, "y", {"G7"}, 3);
    const auto derived_result = decide_publish(published, derived);
    require(derived_result.decision == PublishDecision::rejected_leakage, "評価からの派生を拒否できません");

    const auto fresh = make_node("train-fresh", {}, DatasetRole::training, "z", {"G8"}, 3);
    require(decide_publish(published, fresh).decision == PublishDecision::published, "問題のない候補を拒否しました");

    bool rejected = false;
    try {
        static_cast<void>(
            decide_publish(published, make_node("orphan", {"missing"}, DatasetRole::training, "o", {}, 1)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "親が公開済みにない候補を例外にしていません");
}

// {
//   責務: [test_concurrent_publish_is_serialized: 同時の登録を直列化した順序で1件だけが成功することを確かめる],
//   処理: [1: 同じIDの2候補を両順序で処理する] [2: 同じ内容の別ID2候補を両順序で処理する] [3: 公開されるのは各組で1件だけと確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_concurrent_publish_is_serialized() {
    const auto first = make_node("same-id", {}, DatasetRole::training, "v1", {"G1"}, 1);
    const auto second = make_node("same-id", {}, DatasetRole::training, "v2", {"G2"}, 2);
    for (int order = 0; order < 2; ++order) {
        const auto& head = order == 0 ? first : second;
        const auto& tail = order == 0 ? second : first;
        std::vector<LineageNode> published;
        const auto a = decide_publish(published, head);
        require(a.decision == PublishDecision::published, "先の登録が成功しません");
        published.push_back(head);
        const auto b = decide_publish(published, tail);
        require(b.decision == PublishDecision::rejected_id_conflict, "後の同ID登録を拒否できません");
    }

    const auto x = make_node("x", {}, DatasetRole::training, "same", {"G1"}, 1);
    const auto y = make_node("y", {}, DatasetRole::training, "same", {"G2"}, 1);
    for (int order = 0; order < 2; ++order) {
        const auto& head = order == 0 ? x : y;
        const auto& tail = order == 0 ? y : x;
        std::vector<LineageNode> published{head};
        require(decide_publish(published, tail).decision == PublishDecision::rejected_duplicate_content,
                "同時の同一内容を2件とも公開しました");
    }
}

// {
//   責務: [test_crash_safe_protocol: 正しい手順は電源断のどの時点でも壊れた公開を見せないことを確かめる],
//   処理: [1: 手順の全操作数の各時点で電源断を模擬する] [2: 壊れたレコードが見えないことを確かめる]
//        [3: 完了前は未公開、完了後は1件だけ見えることを確かめる] [4: 途中で止まっても同じ候補を再公開できることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_crash_safe_protocol() {
    const auto node = make_node("crash-safe", {}, DatasetRole::training, "cs", {"G1"}, 4);
    const auto steps = build_publish_steps(node, true);
    require(steps.size() == 3, "正しい手順の操作数が3ではありません");

    for (std::size_t crash_after = 0; crash_after <= steps.size(); ++crash_after) {
        const auto report = simulate_crash_after(steps, crash_after);
        require(report.corrupt_count == 0, "正しい手順で壊れたレコードが見えました");
        require(report.visible.size() <= 1, "1件の公開で複数見えました");
    }
    const auto before_rename = simulate_crash_after(steps, 2);
    require(before_rename.visible.empty() && before_rename.removed_temporary == 1,
            "名前変更前の電源断で一時ファイルが破棄されません");
    const auto after = simulate_crash_after(steps, 3);
    require(after.visible.size() == 1 && serialize_record(after.visible[0]) == serialize_record(node),
            "完了後の公開内容が一致しません");

    // 途中で止まった後も、一時ファイルを破棄した状態から同じ候補を公開できる。
    const auto recovered = simulate_crash_after(steps, 1);
    require(decide_publish(recovered.visible, node).decision == PublishDecision::published,
            "電源断の後に同じ候補を公開できません");
}

// {
//   責務: [test_broken_protocol_is_detected: 名前変更を永続化より先にする誤った手順が検出されることを確かめる],
//   処理: [1: 名前変更の後で永続化する手順を作る] [2: どこかの時点で壊れたレコードが見えることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_broken_protocol_is_detected() {
    const auto node = make_node("broken", {}, DatasetRole::training, "bk", {"G1"}, 4);
    const auto steps = build_publish_steps(node, false);
    bool detected = false;
    for (std::size_t crash_after = 0; crash_after <= steps.size(); ++crash_after) {
        if (simulate_crash_after(steps, crash_after).corrupt_count > 0) {
            detected = true;
        }
    }
    require(detected, "名前変更を先にする誤った手順を検出できません");
}

// {
//   責務: [test_evaluation_never_mixes_into_training: 公開を重ねても学習と評価の漏洩が残らないことを確かめる],
//   処理: [1: 評価Datasetを公開する] [2: 対局が重なる学習候補と派生の学習候補を拒否する] [3: 公開済みの集合に漏洩がないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_evaluation_never_mixes_into_training() {
    std::vector<LineageNode> published;
    const auto bench = make_node("bench", {}, DatasetRole::benchmark, "b", {"G1", "G2"}, 4);
    require(decide_publish(published, bench).decision == PublishDecision::published, "評価の公開に失敗しました");
    published.push_back(bench);

    const auto overlap = make_node("train-a", {}, DatasetRole::training, "a", {"G2"}, 1);
    const auto derived = make_node("train-b", {"bench"}, DatasetRole::training, "b2", {"G5"}, 1);
    const auto clean = make_node("train-c", {}, DatasetRole::training, "c", {"G6"}, 1);
    require(decide_publish(published, overlap).decision == PublishDecision::rejected_leakage,
            "対局の重複を拒否できません");
    require(decide_publish(published, derived).decision == PublishDecision::rejected_leakage,
            "評価からの派生を拒否できません");
    require(decide_publish(published, clean).decision == PublishDecision::published, "問題のない学習を拒否しました");
    published.push_back(clean);
    require(decide_publish(published, overlap).decision == PublishDecision::rejected_leakage,
            "2件目の公開後も対局の重複を拒否できません");
}

} // namespace

int main() {
    try {
        test_sha256_vector();
        test_content_id_is_order_free();
        test_record_round_trip();
        test_publish_decisions();
        test_concurrent_publish_is_serialized();
        test_crash_safe_protocol();
        test_broken_protocol_is_detected();
        test_evaluation_never_mixes_into_training();
    } catch (const std::exception& error) {
        std::cerr << "dataset_publish_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "dataset_publish_test passed\n";
    return 0;
}
