#include "kadoka/rinne_library/research_scheduler.hpp"
#include "kadoka/rinne_library/rinne_library.hpp"
#include "kadoka/rinne_library/self_confirmation.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::rinne_library::CandidateEvidence;
using kadoka::rinne_library::JudgeFactors;
using kadoka::rinne_library::LibraryEntry;
using kadoka::rinne_library::LibraryStore;
using kadoka::rinne_library::QualityFactors;
using kadoka::rinne_library::QualityJudge;
using kadoka::rinne_library::QualityPolicy;
using kadoka::rinne_library::Shelf;

/* {"責務": "require: 条件が偽なら回帰失敗として例外にする（Releaseでも評価する）", "処理": ["1: 条件が偽なら runtime_error を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "near: 2つの実数が許容誤差内で等しいかを判定する", "引数": {"a": "値1", "b": "値2"}, "戻り値": {"same": "許容誤差内なら true"}, "副作用": "なし", "エラー": "なし"} */
bool nearly_equal(const double a, const double b) {
    return std::fabs(a - b) < 1e-12;
}

/* {"責務": "expect_invalid: 処理が invalid_argument を送出することを確かめる", "処理": ["1: 処理を実行する", "2: invalid_argument なら成功とする", "3: 送出しなければ失敗とする"], "引数": {"action": "確かめる処理", "message": "失敗理由"}, "戻り値": {}, "副作用": "処理を実行する", "エラー": "送出しない、または別の例外なら runtime_error"} */
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {"責務": "make_entry: 最善手と評価値を指定した、検査を通る資料を作る（2番目の候補は評価値の0.2低い固定の手）", "引数": {"key": "局面キー", "best": "最善手", "value": "最善手の評価値", "depth": "探索深さ", "confidence": "信頼度"}, "戻り値": {"entry": "資料"}, "副作用": "なし", "エラー": "なし"} */
LibraryEntry make_entry(const std::string& key, const std::string& best, const double value, const int depth,
                        const double confidence) {
    LibraryEntry entry;
    entry.position_key = key;
    entry.feature_schema = "feature_v1";
    entry.ruleset = "ruleset_v1";
    entry.evaluator = "evaluator_a";
    entry.search_config_hash = "config_1";
    entry.depth = depth;
    entry.nodes = 1000;
    entry.confidence = confidence;
    entry.created_at = 1700000000;
    entry.best_move = best;
    entry.value = value;

    CandidateEvidence best_candidate;
    best_candidate.move = best;
    best_candidate.rank = 1;
    best_candidate.score = value;
    best_candidate.depth = depth;
    best_candidate.nodes = 1000;
    best_candidate.confidence = confidence;
    best_candidate.pv = {best, "8c8d"};
    best_candidate.lower_bound = value - 0.1;
    best_candidate.upper_bound = value + 0.1;
    entry.candidates.push_back(best_candidate);

    CandidateEvidence second;
    second.move = "9i9h";
    second.rank = 2;
    second.score = value - 0.2;
    second.depth = depth;
    second.nodes = 500;
    second.confidence = confidence * 0.5;
    entry.candidates.push_back(second);
    return entry;
}

/* {"責務": "test_quality_score: QualityScore の重み付き和、罰則、棚の区分と閾値境界を検証する", "処理": ["1: 正の要素が全て1なら1.0になることを確かめる", "2: 罰則が引かれることを確かめる", "3: 棚の区分と閾値の境界を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_quality_score() {
    QualityJudge judge;
    QualityFactors all_one;
    all_one.confidence = 1.0;
    all_one.search_strength = 1.0;
    all_one.novelty = 1.0;
    all_one.decision_importance = 1.0;
    all_one.reuse_potential = 1.0;
    require(nearly_equal(judge.score(all_one), 1.0), "正の要素が全て1の時 QualityScore は1.0のはず");

    QualityFactors penalized = all_one;
    penalized.contradiction_risk = 1.0;
    penalized.storage_cost = 1.0;
    require(nearly_equal(judge.score(penalized), 0.7), "罰則 0.2 + 0.1 が引かれるはず");

    require(judge.shelf(0.9, true) == Shelf::kVerified, "証明済みで閾値以上なら Verified のはず");
    require(judge.shelf(0.9, false) == Shelf::kStrong, "strong_threshold 以上なら Strong のはず");
    require(judge.shelf(0.6, false) == Shelf::kWorkingNotes, "閾値以上で strong 未満なら WorkingNotes のはず");
    require(judge.shelf(0.5, false) == Shelf::kWorkingNotes, "accept_threshold ちょうどは収蔵するはず");
    require(!judge.shelf(0.49, true).has_value(), "閾値未満は証明済みでも収蔵しないはず");
}

/* {"責務": "test_judge_validation: 不正な要素と不正な方針を invalid_argument で拒否することを検証する", "処理": ["1: 要素が範囲外なら拒否する", "2: accept_threshold が strong_threshold を超えるなら拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "拒否されなければ runtime_error"} */
void test_judge_validation() {
    QualityJudge judge;
    QualityFactors bad;
    bad.confidence = 1.5;
    expect_invalid([&] { static_cast<void>(judge.score(bad)); }, "範囲外の要素が拒否されなかった");

    QualityPolicy policy;
    policy.accept_threshold = 0.9;
    policy.strong_threshold = 0.5;
    expect_invalid([&] { QualityJudge invalid(policy); }, "accept_threshold > strong_threshold が拒否されなかった");
}

/* {"責務": "test_top_k_and_rank: 候補が top-K に絞られ、順位と best_move と value が先頭候補から導かれることを検証する", "処理": ["1: 7候補を入れ、top-K=3 で収蔵する", "2: 3件に絞られ評価値の降順で順位が1から振られることを確かめる", "3: best_move と value が先頭候補と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_top_k_and_rank() {
    LibraryEntry entry = make_entry("P_topk", "7g7f", 0.5, 20, 1.0);
    for (int i = 0; i < 5; ++i) {
        CandidateEvidence extra;
        extra.move = "extra" + std::to_string(i);
        extra.score = 0.1 * i - 0.3;
        extra.depth = 20;
        extra.confidence = 0.5;
        entry.candidates.push_back(extra);
    }
    LibraryStore store(QualityPolicy{}, 3);
    const auto result = store.put(entry);
    require(result.accepted, "top-K 検査の資料が収蔵されなかった");
    const auto stored = store.find_exact("P_topk", "feature_v1", "ruleset_v1");
    require(stored.has_value(), "収蔵した資料が見つからない");
    require(stored->entry.candidates.size() == 3, "候補が top-K=3 に絞られていない");
    for (std::size_t i = 0; i < 3; ++i)
        require(stored->entry.candidates[i].rank == static_cast<int>(i + 1), "順位が1始まりの連番ではない");
    require(stored->entry.candidates[0].score >= stored->entry.candidates[1].score, "候補が評価値の降順ではない");
    require(stored->entry.best_move == "7g7f" && nearly_equal(stored->entry.value, 0.5),
            "best_move と value が先頭候補と一致しない");
}

/* {"責務": "test_exact_retrieval_and_versions: 局面キーと特徴量版・ルール版が完全一致する時だけ資料が見つかることを検証する", "処理": ["1: 収蔵する", "2: 完全一致で見つかることを確かめる", "3: 特徴量版やルール版が違えば見つからないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_exact_retrieval_and_versions() {
    LibraryStore store;
    require(store.put(make_entry("P1", "7g7f", 0.4, 20, 1.0)).accepted, "P1 が収蔵されなかった");
    require(store.find_exact("P1", "feature_v1", "ruleset_v1").has_value(), "完全一致で見つからない");
    require(!store.find_exact("P1", "feature_v2", "ruleset_v1").has_value(), "特徴量版が違うのに見つかった");
    require(!store.find_exact("P1", "feature_v1", "ruleset_v2").has_value(), "ルール版が違うのに見つかった");
    require(!store.find_exact("P2", "feature_v1", "ruleset_v1").has_value(), "局面キーが違うのに見つかった");
    require(store.size() == 1, "収蔵数が1ではない");
}

/* {"責務": "test_quality_threshold: 閾値未満の資料は収蔵されず、高品質な資料は棚へ入ることを検証する", "処理": ["1: 信頼度と深さが低い資料は収蔵されないことを確かめる", "2: 深く信頼度の高い資料は Strong に入ることを確かめる", "3: 証明済みは Verified に入ることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_quality_threshold() {
    LibraryStore store;
    const auto weak = store.put(make_entry("W", "7g7f", 0.1, 1, 0.0));
    require(!weak.accepted && weak.reason == "quality_below_threshold", "閾値未満が拒否されなかった");
    require(store.size() == 0, "閾値未満の資料が収蔵された");

    const auto strong = store.put(make_entry("S", "7g7f", 0.1, 20, 1.0));
    require(strong.accepted && strong.shelf == Shelf::kStrong, "高品質な資料が Strong に入らなかった");

    LibraryEntry proven = make_entry("V", "7g7f", 0.1, 20, 1.0);
    proven.proven = true;
    const auto verified = store.put(proven);
    require(verified.accepted && verified.shelf == Shelf::kVerified, "証明済みの資料が Verified に入らなかった");
}

/* {"責務": "test_invalid_entries: 版・識別子・候補・数値の不正な資料を invalid_argument で拒否することを検証する", "処理": ["1: 版違い、区切り文字入りの手、空の候補、非有限の評価値、範囲外の信頼度を拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "拒否されなければ runtime_error"} */
void test_invalid_entries() {
    LibraryStore store;
    LibraryEntry wrong_version = make_entry("I1", "7g7f", 0.1, 20, 1.0);
    wrong_version.schema_version = 2;
    expect_invalid([&] { store.put(wrong_version); }, "版違いが拒否されなかった");

    LibraryEntry spaced = make_entry("I2", "7g 7f", 0.1, 20, 1.0);
    expect_invalid([&] { store.put(spaced); }, "空白入りの手が拒否されなかった");

    LibraryEntry empty = make_entry("I3", "7g7f", 0.1, 20, 1.0);
    empty.candidates.clear();
    expect_invalid([&] { store.put(empty); }, "空の候補が拒否されなかった");

    LibraryEntry nan_score = make_entry("I4", "7g7f", std::numeric_limits<double>::quiet_NaN(), 20, 1.0);
    expect_invalid([&] { store.put(nan_score); }, "非有限の評価値が拒否されなかった");

    LibraryEntry bad_confidence = make_entry("I5", "7g7f", 0.1, 20, 1.2);
    expect_invalid([&] { store.put(bad_confidence); }, "範囲外の信頼度が拒否されなかった");

    expect_invalid([] { LibraryStore zero(QualityPolicy{}, 0); }, "top_k=0 が拒否されなかった");
    require(store.size() == 0, "不正な資料が収蔵された");
}

/* {"責務": "test_contradiction_and_revision: 同じ局面の矛盾を、深い資料だけが置き換え、旧資料は履歴に残ることを検証する", "処理": ["1: 浅い資料を収蔵する", "2: 矛盾する深い資料で置き換え、旧資料が履歴に残ることを確かめる", "3: 矛盾する浅い資料は記録のみで収蔵しないことを確かめる", "4: 同じ手で評価差が小さい資料は重複として扱うことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_contradiction_and_revision() {
    LibraryStore store;
    require(store.put(make_entry("C", "7g7f", 1.0, 10, 0.9)).accepted, "初期資料が収蔵されなかった");

    const auto deeper = store.put(make_entry("C", "2g2f", 0.2, 20, 0.9));
    require(deeper.accepted && deeper.revision_recorded && deeper.reason == "replaced_by_deeper",
            "深い矛盾資料が置き換えなかった");
    require(store.revisions().size() == 1, "置き換えの履歴が1件ではない");
    require(store.revisions()[0].old_entry.best_move == "7g7f", "旧資料が履歴に残っていない");
    require(nearly_equal(store.revisions()[0].disagreement, 0.8), "評価差の記録が一致しない");
    require(store.find_exact("C", "feature_v1", "ruleset_v1")->entry.best_move == "2g2f",
            "active が新資料になっていない");

    const auto shallower = store.put(make_entry("C", "3c3d", -0.5, 5, 0.9));
    require(!shallower.accepted && shallower.revision_recorded && shallower.reason == "kept_existing_deeper",
            "浅い矛盾資料が記録のみにならなかった");
    require(store.revisions().size() == 2, "浅い矛盾資料の履歴が残っていない");
    require(store.find_exact("C", "feature_v1", "ruleset_v1")->entry.best_move == "2g2f",
            "浅い矛盾資料で active が変わった");

    const auto duplicate = store.put(make_entry("C", "2g2f", 0.22, 20, 0.5));
    require(!duplicate.accepted && duplicate.reason == "duplicate_kept",
            "同じ手で評価差が小さい資料が重複として扱われなかった");
    require(store.revisions().size() == 2, "重複が履歴に記録された");
}

/* {"責務": "test_duplicate_quality: 同じ手の重複は品質が高い方だけを残すことを検証する", "処理": ["1: 低い要素で収蔵する", "2: 高い要素の重複で置き換わることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_duplicate_quality() {
    LibraryStore store;
    JudgeFactors low;
    low.decision_importance = 0.0;
    low.reuse_potential = 0.0;
    require(store.put(make_entry("D", "7g7f", 0.3, 20, 0.6), low).accepted, "低い要素の資料が収蔵されなかった");
    JudgeFactors high;
    high.decision_importance = 1.0;
    high.reuse_potential = 1.0;
    const auto replaced = store.put(make_entry("D", "7g7f", 0.3, 20, 0.6), high);
    require(replaced.accepted && replaced.reason == "replaced_by_higher_quality", "高品質な重複で置き換わらなかった");
    require(store.size() == 1 && store.revisions().empty(), "重複の置き換えで件数か履歴が変わった");
}

/* {"責務": "test_snapshot_and_persistence: snapshot identity が内容で決まり、保存と読込で保たれることを検証する", "処理": ["1: 同じ内容の蔵書は同じ snapshot id になることを確かめる", "2: 内容を変えると id が変わることを確かめる", "3: 保存して読み込み、資料・履歴・id が一致することを確かめる", "4: 壊れたファイルは runtime_error になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "一時ディレクトリへファイルを書いて削除する", "エラー": "期待と違えば runtime_error"} */
void test_snapshot_and_persistence() {
    LibraryStore first;
    LibraryStore second;
    for (LibraryStore* store : {&first, &second}) {
        store->put(make_entry("A", "7g7f", 0.25, 20, 1.0));
        store->put(make_entry("B", "2g2f", -0.1, 12, 0.8));
        store->put(make_entry("A", "3c3d", 0.9, 20, 1.0));
    }
    require(first.snapshot_id() == second.snapshot_id(), "同じ内容の snapshot id が一致しない");
    const std::string before = first.snapshot_id();
    first.put(make_entry("C", "6i7h", 0.0, 16, 0.9));
    require(first.snapshot_id() != before, "内容を変えても snapshot id が変わらない");

    const auto path = std::filesystem::temp_directory_path() / "kadoka_rinne_library_test.txt";
    first.save(path.string());
    const LibraryStore loaded = LibraryStore::load(path.string());
    require(loaded.size() == first.size(), "読込後の資料数が一致しない");
    require(loaded.revisions().size() == first.revisions().size(), "読込後の履歴数が一致しない");
    require(loaded.snapshot_id() == first.snapshot_id(), "読込後の snapshot id が一致しない");
    const auto original = first.find_exact("A", "feature_v1", "ruleset_v1");
    const auto restored = loaded.find_exact("A", "feature_v1", "ruleset_v1");
    require(original.has_value() && restored.has_value(), "読込後に資料が見つからない");
    require(restored->entry.value == original->entry.value, "評価値が往復で変わった");
    require(restored->entry.candidates[0].lower_bound == original->entry.candidates[0].lower_bound,
            "境界値が往復で変わった");
    require(restored->entry.candidates[0].pv == original->entry.candidates[0].pv, "PVが往復で変わった");
    require(restored->shelf == original->shelf, "読込後の棚が一致しない");

    {
        std::ofstream broken(path, std::ios::binary | std::ios::trunc);
        broken << "wrong_header\n";
    }
    bool rejected = false;
    try {
        LibraryStore::load(path.string());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "ヘッダが不正なファイルが拒否されなかった");
    std::filesystem::remove(path);
}

/* {"責務": "test_entry_text_round_trip: 1行の保存文字列から資料が同じ値で復元されることを検証する", "処理": ["1: 資料を文字列にして戻す", "2: 境界値と PV と終局フラグが一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_entry_text_round_trip() {
    LibraryEntry entry = make_entry("R", "7g7f", 0.125, 18, 0.75);
    entry.candidates[0].terminal = true;
    entry.candidates[0].tactical = true;
    entry.quality_score = 0.6171875;
    entry.proven = true;
    const std::string text = kadoka::rinne_library::serialize_entry(entry);
    require(text.find('\n') == std::string::npos && text.find('\t') == std::string::npos,
            "保存文字列に行区切りやタブが含まれる");
    const LibraryEntry restored = kadoka::rinne_library::parse_entry(text);
    require(restored.best_move == "7g7f" && nearly_equal(restored.value, 0.125), "最善手または評価値が復元されない");
    require(restored.candidates.size() == 2 && restored.candidates[1].move == "9i9h", "候補が復元されない");
    require(restored.candidates[0].terminal && restored.candidates[0].tactical, "フラグが復元されない");
    require(!restored.candidates[1].lower_bound.has_value(), "無い境界が有りに変わった");
    require(restored.candidates[0].pv == std::vector<std::string>({"7g7f", "8c8d"}), "PVが復元されない");
    require(restored.proven && nearly_equal(restored.quality_score, 0.6171875), "証明と品質が復元されない");
}

/* {"責務": "make_factors: 調査候補の要素を作る（式の各因子を指定し、見込み計算量は1とする）", "引数": {"key": "局面キー", "uncertainty": "不確かさ", "disagreement": "不一致"}, "戻り値": {"factors": "調査候補の要素"}, "副作用": "なし", "エラー": "なし"} */
kadoka::rinne_library::ResearchFactors make_factors(const std::string& key, const double uncertainty,
                                                    const double disagreement) {
    kadoka::rinne_library::ResearchFactors factors;
    factors.position_key = key;
    factors.uncertainty = uncertainty;
    factors.importance = 0.5;
    factors.novelty = 0.5;
    factors.expected_reuse = 0.5;
    factors.disagreement = disagreement;
    factors.expected_compute = 1.0;
    return factors;
}

/* {"責務": "test_research_priority: ResearchPriority の式・見込み計算量による減衰・不正値の拒否を確かめる", "処理": ["1: 式の値を確かめる", "2: 見込み計算量が2倍なら半分になることを確かめる", "3: 範囲外や非有限の要素を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_research_priority() {
    namespace rl = kadoka::rinne_library;
    const auto factors = make_factors("P", 0.8, 0.5);
    require(nearly_equal(rl::research_priority(factors), 0.8 * 0.5 * 0.5 * 0.5 * 0.5), "優先度の式が違う");

    auto expensive = factors;
    expensive.expected_compute = 2.0;
    require(nearly_equal(rl::research_priority(expensive), rl::research_priority(factors) / 2.0),
            "見込み計算量で割られていない");

    auto out_of_range = factors;
    out_of_range.uncertainty = 1.5;
    expect_invalid([&] { rl::research_priority(out_of_range); }, "範囲外の不確かさが拒否されない");
    auto not_finite = factors;
    not_finite.novelty = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { rl::research_priority(not_finite); }, "非有限の新しさが拒否されない");
    auto zero_compute = factors;
    zero_compute.expected_compute = 0.0;
    expect_invalid([&] { rl::research_priority(zero_compute); }, "見込み計算量0が拒否されない");
    auto bad_key = factors;
    bad_key.position_key = "";
    expect_invalid([&] { rl::research_priority(bad_key); }, "空の局面キーが拒否されない");
}

/* {"責務": "test_research_frontier: 調査順位が優先度の降順・同順位は局面キーの昇順で、件数上限が効くことを確かめる", "処理": ["1: 優先度の高い順に並ぶことを確かめる", "2: 同じ優先度では局面キーの昇順になることを確かめる", "3: 上限0で空、上限超過で全件を返すことを確かめる", "4: 不正な候補が1つでもあれば拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_research_frontier() {
    namespace rl = kadoka::rinne_library;
    std::vector<rl::ResearchFactors> candidates = {
        make_factors("B", 0.2, 0.5),
        make_factors("A", 0.9, 0.9),
        make_factors("C", 0.2, 0.5),
    };
    const auto frontier = rl::select_research_frontier(candidates, 3);
    require(frontier.size() == 3, "件数が違う");
    require(frontier[0].position_key == "A", "最も優先度の高い候補が先頭でない");
    require(frontier[1].position_key == "B" && frontier[2].position_key == "C", "同じ優先度が局面キーの昇順にならない");

    require(rl::select_research_frontier(candidates, 0).empty(), "上限0で空を返さない");
    require(rl::select_research_frontier(candidates, 10).size() == 3, "上限超過で全件を返さない");

    candidates.push_back(make_factors("D", 2.0, 0.5));
    expect_invalid([&] { rl::select_research_frontier(candidates, 2); }, "不正な候補が拒否されない");
}

/* {"責務": "test_unexplored_moves: 資料の候補に無い合法手だけを、与えた順に limit 件まで返し、不正な合法手を拒否することを確かめる", "処理": ["1: 候補手（7g7f, 9i9h）を除いた合法手が返ることを確かめる", "2: limit で打ち切られることと、0で空になることを確かめる", "3: 空・重複の合法手を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_unexplored_moves() {
    namespace rl = kadoka::rinne_library;
    const LibraryEntry entry = make_entry("pos_frontier", "7g7f", 0.3, 12, 0.8);
    const std::vector<std::string> legal = {"7g7f", "2g2f", "9i9h", "6i5h"};

    const auto moves = rl::unexplored_moves(entry, legal, 10);
    require((moves == std::vector<std::string>{"2g2f", "6i5h"}), "候補に無い合法手が与えた順で返らない");
    require(rl::unexplored_moves(entry, legal, 1) == std::vector<std::string>{"2g2f"}, "limit で打ち切られない");
    require(rl::unexplored_moves(entry, legal, 0).empty(), "上限0で空を返さない");
    expect_invalid([&] { rl::unexplored_moves(entry, {"7g7f", ""}, 5); }, "空の合法手が拒否されない");
    expect_invalid([&] { rl::unexplored_moves(entry, {"2g2f", "2g2f"}, 5); }, "重複した合法手が拒否されない");
}

/* {"責務": "test_mode_gains: Raw・Library・Full から LibraryGain と SearchGain を求め、非有限を拒否することを確かめる", "処理": ["1: 2つの差を確かめる", "2: 非有限の Rating を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_mode_gains() {
    namespace rl = kadoka::rinne_library;
    const auto gains = rl::compute_mode_gains({1000.0, 1100.0, 1350.0});
    require(nearly_equal(gains.library_gain, 100.0), "LibraryGain が違う");
    require(nearly_equal(gains.search_gain, 250.0), "SearchGain が違う");
    expect_invalid([] { rl::compute_mode_gains({std::numeric_limits<double>::infinity(), 1.0, 1.0}); },
                   "非有限の Rating が拒否されない");
}

/* {"責務": "make_sample: 学習候補を1件作る", "引数": {"key": "局面キー", "origin": "由来", "evaluator": "評価器", "proven": "証明済みか"}, "戻り値": {"sample": "学習候補"}, "副作用": "なし", "エラー": "なし"} */
kadoka::rinne_library::TrainingSample make_sample(const std::string& key,
                                                  const kadoka::rinne_library::EvidenceOrigin origin,
                                                  const std::string& evaluator, const bool proven) {
    kadoka::rinne_library::TrainingSample sample;
    sample.position_key = key;
    sample.origin = origin;
    sample.evaluator = evaluator;
    sample.proven = proven;
    return sample;
}

/* {"責務": "test_self_confirmation: 同じ評価器の未証明な自己資料を除外し、証明済み・別評価器・外部資料は学習に使うことを確かめる", "処理": ["1: held-out を 0% にして規則だけを見る", "2: 各由来の判定を確かめる", "3: 不正な要素と割合を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_self_confirmation() {
    namespace rl = kadoka::rinne_library;
    const auto self = rl::EvidenceOrigin::kSelfSearch;
    const auto external = rl::EvidenceOrigin::kExternal;
    const auto league = rl::EvidenceOrigin::kLeague;

    const auto same = rl::decide_training_sample(make_sample("p1", self, "trainer", false), "trainer", 0);
    require(!same.train && !same.validation && same.reason == "self_confirmation",
            "同じ評価器の未証明な自己資料が除外されない");

    const auto proven = rl::decide_training_sample(make_sample("p2", self, "trainer", true), "trainer", 0);
    require(proven.train && proven.reason == "proven", "証明済み資料が学習に使われない");

    const auto other = rl::decide_training_sample(make_sample("p3", self, "old_model", false), "trainer", 0);
    require(other.train && other.reason == "other_evaluator", "別評価器の自己資料が学習に使われない");

    const auto ext = rl::decide_training_sample(make_sample("p4", external, "x", false), "trainer", 0);
    require(ext.train && ext.reason == "external_or_league", "外部資料が学習に使われない");
    const auto lg = rl::decide_training_sample(make_sample("p5", league, "trainer", false), "trainer", 0);
    require(lg.train && lg.reason == "external_or_league", "リーグ資料が学習に使われない");

    const auto all_held = rl::decide_training_sample(make_sample("p6", league, "x", false), "trainer", 100);
    require(all_held.validation && !all_held.train && all_held.reason == "held_out", "100% で held-out に回らない");

    expect_invalid(
        [] {
            rl::decide_training_sample(
                make_sample("bad key", kadoka::rinne_library::EvidenceOrigin::kLeague, "x", false), "trainer", 0);
        },
        "空白を含む局面キーが拒否されない");
    expect_invalid(
        [] {
            rl::decide_training_sample(make_sample("p7", kadoka::rinne_library::EvidenceOrigin::kLeague, "x", false),
                                       "trainer", 101);
        },
        "held_out_percent の 101 が拒否されない");
    expect_invalid(
        [] {
            rl::decide_training_sample(make_sample("p8", kadoka::rinne_library::EvidenceOrigin::kLeague, "x", false),
                                       "", 0);
        },
        "空の学習評価器が拒否されない");
}

/* {"責務": "test_held_out_plan: held-out の区分が決定的であり、分割の件数と添字が全件を重複なく覆うことを確かめる", "処理": ["1: 区分が0以上99以下で同じ局面に同じ値を返すことを確かめる", "2: 分割の添字が全件を一度ずつ覆うことを確かめる", "3: 由来ごとの学習件数を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_held_out_plan() {
    namespace rl = kadoka::rinne_library;
    require(rl::held_out_bucket("position_a") == rl::held_out_bucket("position_a"), "区分が決定的でない");
    require(rl::held_out_bucket("position_a") < 100, "区分が100以上");

    const auto league = rl::EvidenceOrigin::kLeague;
    const auto self = rl::EvidenceOrigin::kSelfSearch;
    std::vector<rl::TrainingSample> samples;
    for (int i = 0; i < 40; ++i)
        samples.push_back(make_sample("pos_" + std::to_string(i), i % 2 == 0 ? league : self, "trainer", i % 5 == 0));

    const auto plan = rl::plan_training_samples(samples, "trainer", 30);
    std::vector<int> seen(samples.size(), 0);
    for (const auto index : plan.train_indices)
        ++seen[index];
    for (const auto index : plan.validation_indices)
        ++seen[index];
    for (const auto index : plan.excluded_indices)
        ++seen[index];
    for (const int count : seen)
        require(count == 1, "分割が全件を一度ずつ覆わない");

    std::size_t self_train = 0;
    std::size_t external_train = 0;
    for (const auto index : plan.train_indices) {
        if (samples[index].origin == self)
            ++self_train;
        else
            ++external_train;
    }
    require(plan.self_search_train_count == self_train, "自己探索資料の学習件数が違う");
    require(plan.external_train_count == external_train, "外部・リーグ資料の学習件数が違う");

    expect_invalid([&] { rl::plan_training_samples(samples, "trainer", 200); }, "割合の範囲外が拒否されない");
}

/* {"責務": "test_dashboard: Dashboard の集計（棚別件数・revision の内訳・保存サイズ・snapshot id）が蔵書と一致することを検証する", "処理": ["1: 空の蔵書の集計が全て0になることを確かめる", "2: 矛盾の置換と記録のみを含む蔵書を作る", "3: 棚別件数を find_exact の棚と数え合わせる", "4: revision の内訳、保存サイズ、snapshot id を蔵書と照合する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば runtime_error"} */
void test_dashboard() {
    const auto empty = LibraryStore().dashboard();
    require(empty.total_entries == 0 && empty.revision_count == 0 && empty.archive_count == 0 &&
                empty.kept_existing_count == 0 && empty.verified == 0 && empty.strong == 0 && empty.working_notes == 0,
            "空の蔵書の集計が0ではない");

    LibraryStore store;
    store.put(make_entry("C", "7g7f", 1.0, 10, 0.9));
    store.put(make_entry("C", "2g2f", 0.2, 20, 0.9));
    store.put(make_entry("C", "3c3d", -0.5, 5, 0.9));
    store.put(make_entry("D", "7g7f", 0.1, 16, 0.95));
    store.put(make_entry("E", "2g2f", -0.3, 12, 0.3));

    std::size_t verified = 0;
    std::size_t strong = 0;
    std::size_t working = 0;
    for (const std::string key : {"C", "D", "E"}) {
        const auto stored = store.find_exact(key, "feature_v1", "ruleset_v1");
        if (!stored)
            continue;
        if (stored->shelf == Shelf::kVerified)
            ++verified;
        else if (stored->shelf == Shelf::kStrong)
            ++strong;
        else
            ++working;
    }
    const auto board = store.dashboard();
    require(board.total_entries == store.size(), "総件数が蔵書の資料数と一致しない");
    require(board.verified == verified && board.strong == strong && board.working_notes == working,
            "棚別件数が蔵書の棚と一致しない");
    require(board.verified + board.strong + board.working_notes == board.total_entries,
            "棚別件数の和が総件数と一致しない");
    require(board.revision_count == store.revisions().size(), "revision 件数が一致しない");
    require(board.archive_count == 1, "置換された旧資料の件数が1件ではない");
    require(board.kept_existing_count == 1, "記録のみの矛盾資料の件数が1件ではない");
    require(board.storage_bytes == store.serialize().size(), "保存サイズが serialize の長さと一致しない");
    require(board.snapshot_id == store.snapshot_id(), "snapshot id が蔵書と一致しない");
}

} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"quality_score", test_quality_score},
        {"judge_validation", test_judge_validation},
        {"top_k_and_rank", test_top_k_and_rank},
        {"exact_retrieval_and_versions", test_exact_retrieval_and_versions},
        {"quality_threshold", test_quality_threshold},
        {"invalid_entries", test_invalid_entries},
        {"contradiction_and_revision", test_contradiction_and_revision},
        {"duplicate_quality", test_duplicate_quality},
        {"snapshot_and_persistence", test_snapshot_and_persistence},
        {"entry_text_round_trip", test_entry_text_round_trip},
        {"research_priority", test_research_priority},
        {"research_frontier", test_research_frontier},
        {"unexplored_moves", test_unexplored_moves},
        {"mode_gains", test_mode_gains},
        {"self_confirmation", test_self_confirmation},
        {"held_out_plan", test_held_out_plan},
        {"dashboard", test_dashboard},
    };
    try {
        for (const auto& [name, test] : tests) {
            test();
            std::cout << "ok: " << name << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
