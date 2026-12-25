#include "kadoka/dataset/dataset_publish.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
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
//   責務: [Candidate: 公開しようとする Dataset と、その内容マニフェストの組を表す],
//   フィールド: [node: 系譜のノード（内容IDを含む）] [content: 内容IDを再計算する材料]
// }
struct Candidate {
    LineageNode node;
    ContentManifest content;
};

// {
//   責務: [make_candidate: テスト用の公開候補を作る。内容は種の文字列・対局IDから決まる],
//   処理: [1: 種からshardの内容を作る] [2: 種から系列IDを作る（dataset_id に依存させず、同じ種は同じ内容にする）] [3: 内容マニフェストから内容IDを計算してノードに入れる] [4: 対局IDと系列IDを内容と揃える],
//   引数: [id: dataset_id] [parents: 親] [role: 用途] [seed: 内容の種] [games: 対局ID] [records: 件数],
//   戻り値: [candidate: 作った候補],
//   副作用: [なし]
// }
Candidate make_candidate(const std::string& id, std::vector<std::string> parents, DatasetRole role,
                         const std::string& seed, std::vector<std::string> games, std::uint64_t records) {
    Candidate candidate;
    candidate.content.shards = {make_shard_digest("shard-" + seed, seed, records)};
    candidate.content.game_ids = std::move(games);
    candidate.content.series_ids = {"series-" + seed};
    LineageNode& node = candidate.node;
    node.dataset_id = id;
    node.parent_ids = std::move(parents);
    node.role = role;
    node.source_type = "self_play";
    node.content_id = compute_content_id(candidate.content);
    node.record_count = records;
    node.game_ids = candidate.content.game_ids;
    node.series_ids = candidate.content.series_ids;
    return candidate;
}

// {
//   責務: [decide: 公開候補を内容マニフェストと合わせて判定する],
//   処理: [1: 候補の内容を添えて decide_publish を呼ぶ],
//   引数: [published: 公開済みの Dataset] [candidate: 公開候補],
//   戻り値: [result: 判定と理由],
//   エラー: [decide_publish と同じ],
//   副作用: [なし]
// }
kadoka::dataset::PublishResult decide(const std::vector<LineageNode>& published, const Candidate& candidate) {
    return decide_publish(published, candidate.node, candidate.content);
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
    auto node = make_candidate("child", {"parent-b", "parent-a"}, DatasetRole::training, "c", {"G2", "G1"}, 9).node;
    const std::string text = serialize_record(node);
    const auto parsed = parse_record(text);
    require(parsed.has_value(), "正しいレコードを読めません");
    require(serialize_record(*parsed) == text, "往復後の内容が一致しません");

    require(!parse_record(text.substr(0, text.size() - 4)).has_value(), "末尾が欠けたレコードを受理しました");
    require(!parse_record(text + "extra\n").has_value(), "余分な行のあるレコードを受理しました");
    require(!parse_record("kadoka.dataset_record.v1\n" + text.substr(text.find('\n') + 1)).has_value(),
            "見出しの違うレコードを受理しました");
    require(!parse_record("").has_value(), "空のレコードを受理しました");

    // 親の dataset_id は、保存時と同じく小文字の規則で検査する（大文字の親を読み戻さない）。
    const std::string upper = "parent PARENT-A\n";
    std::string upper_text = text;
    const auto at = upper_text.find("parent parent-a\n");
    require(at != std::string::npos, "試験用の親の行が見つかりません");
    upper_text.replace(at, std::string("parent parent-a\n").size(), upper);
    require(!parse_record(upper_text).has_value(), "大文字の親IDを読み戻しました");
    bool serialize_rejected = false;
    auto upper_node = node;
    upper_node.parent_ids = {"PARENT-A"};
    try {
        static_cast<void>(serialize_record(upper_node));
    } catch (const std::invalid_argument&) {
        serialize_rejected = true;
    }
    require(serialize_rejected, "大文字の親IDを保存しました");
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
    const auto bench = make_candidate("bench", {}, DatasetRole::benchmark, "bench", {"G1"}, 5);
    const std::vector<LineageNode> published{bench.node};

    require(decide(published, bench).decision == PublishDecision::already_published,
            "同一内容の再登録が already_published になりません");

    auto changed = bench;
    changed.node.record_count = 6;
    const auto conflict = decide(published, changed);
    require(conflict.decision == PublishDecision::rejected_id_conflict && conflict.detail == "bench",
            "同じIDで内容が違う登録を拒否できません");

    auto copy = bench;
    copy.node.dataset_id = "bench-copy";
    const auto duplicate = decide(published, copy);
    require(duplicate.decision == PublishDecision::rejected_duplicate_content && duplicate.detail == "bench",
            "同じ内容の別IDを拒否できません");

    // 評価の対局を学習が含むと拒否する（対局IDの重複）。
    const auto overlapping = make_candidate("train-overlap", {}, DatasetRole::training, "x", {"G1", "G9"}, 3);
    require(decide(published, overlapping).decision == PublishDecision::rejected_leakage,
            "評価と対局が重なる学習を拒否できません");

    // 評価 Dataset から派生した学習を拒否する（派生混入）。
    const auto derived = make_candidate("train-derived", {"bench"}, DatasetRole::training, "y", {"G7"}, 3);
    const auto derived_result = decide(published, derived);
    require(derived_result.decision == PublishDecision::rejected_leakage, "評価からの派生を拒否できません");

    const auto fresh = make_candidate("train-fresh", {}, DatasetRole::training, "z", {"G8"}, 3);
    require(decide(published, fresh).decision == PublishDecision::published, "問題のない候補を拒否しました");

    bool rejected = false;
    try {
        static_cast<void>(decide(published, make_candidate("orphan", {"missing"}, DatasetRole::training, "o", {}, 1)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "親が公開済みにない候補を例外にしていません");
}

// {
//   責務: [test_forged_content_id_is_rejected: 呼び出し側が渡した内容IDを信用せず、内容から再計算した値と照合して拒否することを確かめる],
//   処理: [1: 内容と違う内容IDを付けた候補を拒否する] [2: 形式は正しいが別内容の内容IDを拒否する] [3: 対局IDの集合が内容と違う候補を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_forged_content_id_is_rejected() {
    const auto genuine = make_candidate("forge", {}, DatasetRole::training, "real", {"G1"}, 2);
    const auto other = make_candidate("other", {}, DatasetRole::training, "fake", {"G1"}, 2);
    const std::vector<LineageNode> published;

    auto forged_id = genuine;
    forged_id.node.content_id = other.node.content_id;
    bool rejected = false;
    try {
        static_cast<void>(decide(published, forged_id));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "別内容の内容IDを付けた候補を拒否していません");

    auto forged_games = genuine;
    forged_games.node.game_ids = {"G2"};
    rejected = false;
    try {
        static_cast<void>(decide(published, forged_games));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "内容と違う対局IDの候補を拒否していません");

    require(decide(published, genuine).decision == PublishDecision::published, "正しい候補を拒否しました");
}

// {
//   責務: [test_sequential_publish_decision_results: 同じIDや同じ内容の候補を、先後を入れ替えて逐次判定した結果を確かめる],
//   処理: [1: 同じIDの2候補を両順序で判定する] [2: 同じ内容の別ID2候補を両順序で判定する] [3: 先に公開された方だけが公開され、後は拒否されることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
//   補足: [並行や排他は検査しない。排他（ロック）が入るまでの同時公開の保証は未実装（#547）]
// }
void test_sequential_publish_decision_results() {
    const auto first = make_candidate("same-id", {}, DatasetRole::training, "v1", {"G1"}, 1);
    const auto second = make_candidate("same-id", {}, DatasetRole::training, "v2", {"G2"}, 2);
    for (int order = 0; order < 2; ++order) {
        const auto& head = order == 0 ? first : second;
        const auto& tail = order == 0 ? second : first;
        std::vector<LineageNode> published;
        const auto a = decide(published, head);
        require(a.decision == PublishDecision::published, "先の登録が成功しません");
        published.push_back(head.node);
        const auto b = decide(published, tail);
        require(b.decision == PublishDecision::rejected_id_conflict, "後の同ID登録を拒否できません");
    }

    const auto x = make_candidate("x", {}, DatasetRole::training, "same", {"G1"}, 1);
    const auto y = make_candidate("y", {}, DatasetRole::training, "same", {"G1"}, 1);
    for (int order = 0; order < 2; ++order) {
        const auto& head = order == 0 ? x : y;
        const auto& tail = order == 0 ? y : x;
        std::vector<LineageNode> published{head.node};
        require(decide(published, tail).decision == PublishDecision::rejected_duplicate_content,
                "同じ内容の別IDを2件とも公開しました");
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
    const auto candidate = make_candidate("crash-safe", {}, DatasetRole::training, "cs", {"G1"}, 4);
    const auto& node = candidate.node;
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
    require(decide(recovered.visible, candidate).decision == PublishDecision::published,
            "電源断の後に同じ候補を公開できません");
}

// {
//   責務: [test_rename_never_overwrites: 既存の最終名への名前変更を上書きせず失敗させることを確かめる],
//   処理: [1: 同じ最終名の公開手順を2回続けて実行する] [2: 2回目の名前変更が例外になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_rename_never_overwrites() {
    const auto node = make_candidate("twice", {}, DatasetRole::training, "tw", {"G1"}, 4).node;
    const auto steps = build_publish_steps(node, true);
    std::vector<PublishStep> twice(steps.begin(), steps.end());
    twice.insert(twice.end(), steps.begin(), steps.end());
    bool thrown = false;
    try {
        static_cast<void>(simulate_crash_after(twice, twice.size()));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    require(thrown, "既存の最終名を黙って上書きしました");
}

// {
//   責務: [test_broken_protocol_is_detected: 名前変更を永続化より先にする誤った手順が検出されることを確かめる],
//   処理: [1: 名前変更の後で永続化する手順を作る] [2: どこかの時点で壊れたレコードが見えることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_broken_protocol_is_detected() {
    const auto node = make_candidate("broken", {}, DatasetRole::training, "bk", {"G1"}, 4).node;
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
    const auto bench = make_candidate("bench", {}, DatasetRole::benchmark, "b", {"G1", "G2"}, 4);
    require(decide(published, bench).decision == PublishDecision::published, "評価の公開に失敗しました");
    published.push_back(bench.node);

    const auto overlap = make_candidate("train-a", {}, DatasetRole::training, "a", {"G2"}, 1);
    const auto derived = make_candidate("train-b", {"bench"}, DatasetRole::training, "b2", {"G5"}, 1);
    const auto clean = make_candidate("train-c", {}, DatasetRole::training, "c", {"G6"}, 1);
    require(decide(published, overlap).decision == PublishDecision::rejected_leakage, "対局の重複を拒否できません");
    require(decide(published, derived).decision == PublishDecision::rejected_leakage, "評価からの派生を拒否できません");
    require(decide(published, clean).decision == PublishDecision::published, "問題のない学習を拒否しました");
    published.push_back(clean.node);
    require(decide(published, overlap).decision == PublishDecision::rejected_leakage,
            "2件目の公開後も対局の重複を拒否できません");
}

// {
//   責務: [test_source_quota_gate: decide_publish_with_quota が source別件数上限を候補の種類にだけ適用することを確かめる],
//   処理: [1: 上限なしは従来の判定と同じく公開する] [2: 合計が上限を超える候補を rejected_quota で拒否する] [3: 上限内は公開する] [4: 候補と別の種類の上限は候補に影響しない],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_source_quota_gate() {
    std::vector<LineageNode> published;
    const auto first = make_candidate("self-a", {}, DatasetRole::training, "qa", {"Q1"}, 5);
    published.push_back(first.node);
    const auto second = make_candidate("self-b", {}, DatasetRole::training, "qb", {"Q2"}, 4);
    const auto decide_with = [&](const std::map<std::string, std::uint64_t>& limits) {
        return kadoka::dataset::decide_publish_with_quota(published, second.node, second.content, limits);
    };
    require(decide_with({}).decision == PublishDecision::published, "上限なしで公開できません");
    const auto over = decide_with({{"self_play", 8}});
    require(over.decision == PublishDecision::rejected_quota && over.detail == "self_play",
            "上限超過を rejected_quota で拒否できません");
    require(decide_with({{"self_play", 9}}).decision == PublishDecision::published, "上限内の候補を拒否しました");
    require(decide_with({{"other_source", 0}}).decision == PublishDecision::published,
            "候補と別の種類の上限が候補に影響しました");
}

} // namespace

int main() {
    try {
        test_sha256_vector();
        test_content_id_is_order_free();
        test_record_round_trip();
        test_publish_decisions();
        test_forged_content_id_is_rejected();
        test_sequential_publish_decision_results();
        test_crash_safe_protocol();
        test_broken_protocol_is_detected();
        test_rename_never_overwrites();
        test_evaluation_never_mixes_into_training();
        test_source_quota_gate();
    } catch (const std::exception& error) {
        std::cerr << "dataset_publish_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "dataset_publish_test passed\n";
    return 0;
}
