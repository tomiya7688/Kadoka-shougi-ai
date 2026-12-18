#include "kadoka/episodic/episodic_memory.hpp"
#include "kadoka/episodic/memory_io.hpp"
#include "kadoka/episodic/similarity.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

using kadoka::episodic::AcceptedMemory;
using kadoka::episodic::BaseEvaluation;
using kadoka::episodic::deserialize_memory;
using kadoka::episodic::EpisodicMemoryStore;
using kadoka::episodic::FusionConfig;
using kadoka::episodic::ImportanceInputs;
using kadoka::episodic::MemoryEntry;
using kadoka::episodic::RetrievalBudget;
using kadoka::episodic::RetrievalFilter;
using kadoka::episodic::serialize_memory;
using kadoka::episodic::ValidatorConfig;
using kadoka::episodic::Visibility;

// {
//   責務: [check: 条件が偽ならテストを失敗させる],
//   処理: [1: 偽なら例外で失敗理由を通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throw: 指定の例外型が投げられることを検証する],
//   処理: [1: 関数を実行する] [2: 指定型の例外なら成功、それ以外は失敗にする],
//   引数: [body: 検証対象の処理] [message: 失敗理由],
//   戻り値: []
// }
template <typename Exception> void expect_throw(const std::function<void()>& body, const char* message) {
    try {
        body();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの実数が許容差以内かを返す],
//   処理: [1: 差の絶対値を許容差と比べる],
//   引数: [a: 値] [b: 値] [tolerance: 許容差],
//   戻り値: [許容差以内なら true],
//   補足: [副作用なし]
// }
bool near(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance;
}

// {
//   責務: [make_entry: テスト用の経験を、既定値を埋めて作る],
//   処理: [1: 局面・着手・埋め込みを設定する] [2: 合法手に着手を含める],
//   引数: [state: 局面ハッシュ] [action: 着手] [embedding: 埋め込み] [parent: 親棋譜番号],
//   戻り値: [経験],
//   副作用: [なし]
// }
MemoryEntry make_entry(std::uint64_t state, std::uint32_t action, std::vector<float> embedding,
                       std::uint64_t parent = 1) {
    MemoryEntry e;
    e.game = "shogi";
    e.state_key = state;
    e.parent_game_id = parent;
    e.embedding = std::move(embedding);
    e.legal_actions = {action, action + 1, action + 2};
    e.played_action = action;
    e.result = 0.5;
    e.importance = 0.5;
    e.model_version = 10;
    return e;
}

// {
//   責務: [test_simd_matches_scalar: AVX2 と逐次実装の内積が、様々な長さで一致することを検証する],
//   処理: [1: 乱数ベクトルを作る] [2: 次元1から70まで両実装の差を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_simd_matches_scalar() {
    std::mt19937 rng(20261218);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (std::size_t n = 1; n <= 70; ++n) {
        std::vector<float> a(n);
        std::vector<float> b(n);
        for (std::size_t i = 0; i < n; ++i) {
            a[i] = dist(rng);
            b[i] = dist(rng);
        }
        const float scalar = kadoka::episodic::dot_scalar(a.data(), b.data(), n);
        const float avx = kadoka::episodic::dot_avx2(a.data(), b.data(), n);
        const float dispatched = kadoka::episodic::dot_product(a.data(), b.data(), n);
        check(near(scalar, avx, 1e-4), "AVX2 と逐次実装の内積が一致しません");
        check(near(scalar, dispatched, 1e-4), "振り分けた内積が逐次実装と一致しません");
    }
}

// {
//   責務: [test_store_exact_and_dedupe: 完全一致検索と重複の扱い（重要度の高い方を残す）を検証する],
//   処理: [1: 同一局面の2着手を登録する] [2: 同一局面・同一着手を低重要度と高重要度で登録する],
//   引数: [],
//   戻り値: []
// }
void test_store_exact_and_dedupe() {
    EpisodicMemoryStore store(4);
    const auto a = store.add(make_entry(100, 10, {1, 0, 0, 0}));
    const auto b = store.add(make_entry(100, 20, {1, 0, 0, 0}));
    check(store.exact_lookup(100).size() == 2, "同一局面の2件が完全一致で返るべき");
    check(store.exact_lookup(999).empty(), "未知の局面は空");

    MemoryEntry low = make_entry(100, 10, {0, 1, 0, 0});
    low.importance = 0.1;
    check(store.add(low) == a, "重複は既存の番号を返すべき");
    check(store.size() == 2, "重複で件数が増えてはならない");
    check(store.find(a)->importance == 0.5, "低重要度の重複で内容を置き換えてはならない");

    MemoryEntry high = make_entry(100, 10, {0, 1, 0, 0});
    high.importance = 0.9;
    check(store.add(high) == a, "重複は既存の番号を返すべき");
    check(near(store.find(a)->importance, 0.9, 1e-12), "高重要度の重複で内容を置き換えるべき");
    check(near(store.find(a)->embedding[1], 1.0, 1e-6), "置き換え後の埋め込みを使うべき");
    check(store.find(b) != nullptr, "別着手の経験は残るべき");
    check(store.find(12345) == nullptr, "未知の番号は nullptr");
}

// {
//   責務: [test_invalid_entries_rejected: 形式違反の経験が拒否されることを検証する],
//   処理: [1: 次元違い・零ベクトル・非有限値・着手の不一致・結果範囲外・合法手の順序違反を登録する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_entries_rejected() {
    EpisodicMemoryStore store(3);
    expect_throw<std::invalid_argument>([&] { store.add(make_entry(1, 1, {1, 0})); }, "次元違いを拒否すべき");
    expect_throw<std::invalid_argument>([&] { store.add(make_entry(1, 1, {0, 0, 0})); }, "零ベクトルを拒否すべき");
    expect_throw<std::invalid_argument>([&] { store.add(make_entry(1, 1, {std::nanf(""), 0, 1})); },
                                        "非有限値を拒否すべき");

    MemoryEntry bad_action = make_entry(1, 1, {1, 0, 0});
    bad_action.played_action = 99;
    expect_throw<std::invalid_argument>([&] { store.add(bad_action); }, "合法手外の着手を拒否すべき");

    MemoryEntry bad_result = make_entry(1, 1, {1, 0, 0});
    bad_result.result = 1.5;
    expect_throw<std::invalid_argument>([&] { store.add(bad_result); }, "結果の範囲外を拒否すべき");

    MemoryEntry unsorted = make_entry(1, 1, {1, 0, 0});
    unsorted.legal_actions = {3, 1, 2};
    expect_throw<std::invalid_argument>([&] { store.add(unsorted); }, "合法手の順序違反を拒否すべき");
    check(store.size() == 0, "拒否した経験は保存されないべき");
}

// {
//   責務: [test_semantic_search: 近似検索の順位・件数・下限・同点の順序を検証する],
//   処理: [1: 近い・中間・遠い経験を登録する] [2: 上位件数と下限を変えて検索する] [3: 空indexを検査する],
//   引数: [],
//   戻り値: []
// }
void test_semantic_search() {
    EpisodicMemoryStore empty(2);
    check(empty.semantic_search({1, 0}, 3, RetrievalFilter{}).empty(), "空indexは空を返すべき");

    EpisodicMemoryStore store(2);
    const auto near_id = store.add(make_entry(1, 1, {1.0f, 0.0f}));
    const auto mid_id = store.add(make_entry(2, 1, {1.0f, 1.0f}));
    store.add(make_entry(3, 1, {0.0f, 1.0f}));

    const auto hits = store.semantic_search({1.0f, 0.1f}, 2, RetrievalFilter{});
    check(hits.size() == 2, "k件まで返すべき");
    check(hits[0].id == near_id, "最も近い経験が先頭のはず");
    check(hits[1].id == mid_id, "次に近い経験が2件目のはず");
    check(hits[0].similarity >= hits[1].similarity, "類似度の降順のはず");

    RetrievalFilter strict;
    strict.min_similarity = 0.9;
    const auto strict_hits = store.semantic_search({1.0f, 0.0f}, 5, strict);
    check(strict_hits.size() == 1 && strict_hits[0].id == near_id, "下限未満を除くべき");

    EpisodicMemoryStore ties(2);
    const auto first = ties.add(make_entry(7, 1, {1.0f, 0.0f}));
    const auto second = ties.add(make_entry(8, 1, {1.0f, 0.0f}));
    const auto tied = ties.semantic_search({1.0f, 0.0f}, 2, RetrievalFilter{});
    check(tied.size() == 2 && tied[0].id == first && tied[1].id == second, "同点は番号の小さい順のはず");

    expect_throw<std::invalid_argument>([&] { (void)store.semantic_search({1.0f, 0.0f, 0.0f}, 1, RetrievalFilter{}); },
                                        "次元違いの問い合わせを拒否すべき");
}

// {
//   責務: [test_leakage_isolation: 隠し情報と同一親棋譜の経験が対局時の検索から漏れないことを検証する],
//   処理: [1: 公開経験・隠し経験・同一親の経験を登録する] [2: 対局用と学習用の検索結果を比べる],
//   引数: [],
//   戻り値: []
// }
void test_leakage_isolation() {
    EpisodicMemoryStore store(2);
    MemoryEntry hidden = make_entry(1, 1, {1.0f, 0.0f}, 5);
    hidden.visibility = Visibility::PrivateOnly;
    const auto hidden_id = store.add(hidden);
    const auto public_id = store.add(make_entry(2, 1, {1.0f, 0.0f}, 6));
    const auto same_parent_id = store.add(make_entry(3, 1, {1.0f, 0.0f}, 7));

    RetrievalFilter deploy;
    const auto deploy_hits = store.semantic_search({1.0f, 0.0f}, 10, deploy);
    for (const auto& hit : deploy_hits) {
        check(hit.id != hidden_id, "対局時の検索に隠し情報の経験を含めてはならない");
    }
    check(deploy_hits.size() == 2, "公開経験は2件のはず");

    RetrievalFilter train;
    train.include_private = true;
    train.has_exclude = true;
    train.exclude_parent_game_id = 7;
    const auto train_hits = store.semantic_search({1.0f, 0.0f}, 10, train);
    for (const auto& hit : train_hits) {
        check(hit.id != same_parent_id, "同一親棋譜の経験は学習時の検索から除外するべき");
    }
    bool has_hidden = false;
    for (const auto& hit : train_hits) {
        has_hidden = has_hidden || hit.id == hidden_id;
    }
    check(has_hidden, "学習時は隠し情報の経験を使えるべき");
    check(train_hits.size() == 2 && public_id != 0, "学習時の件数が想定と違う");

    RetrievalFilter other_game;
    other_game.game = "chess";
    check(store.semantic_search({1.0f, 0.0f}, 10, other_game).empty(), "ゲームが違う経験は除外するべき");
}

// {
//   責務: [test_validator: 類似度・合法性・古さ・信頼度による検証の値と判定を検証する],
//   処理: [1: golden値を確認する] [2: 合法性違反・古さ・低類似度の判定を確認する] [3: 閾値の範囲違反を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_validator() {
    const MemoryEntry entry = make_entry(1, 10, {1.0f, 0.0f});
    const std::vector<std::uint32_t> legal = {10, 11, 12};
    ValidatorConfig config;
    config.min_similarity = 0.8;
    config.min_applicability = 0.2;
    config.staleness_half_life_versions = 20.0;

    const auto ok = kadoka::episodic::validate_retrieval(entry, 0.9, legal, 10, config);
    check(near(ok.similarity_confidence, 0.5, 1e-12), "類似度 0.9 は閾値 0.8 から根拠 0.5 のはず");
    check(ok.legal_compatible && near(ok.staleness, 1.0, 1e-12), "同版で合法なら古さは1のはず");
    check(near(ok.applicability, 0.5, 1e-12) && ok.accepted, "適用可能性 0.5 は採用のはず");

    const auto illegal = kadoka::episodic::validate_retrieval(entry, 0.99, {11, 12}, 10, config);
    check(!illegal.legal_compatible && illegal.applicability == 0.0 && !illegal.accepted,
          "現局面で不合法な着手は適用不可のはず");

    const auto stale = kadoka::episodic::validate_retrieval(entry, 0.9, legal, 30, config);
    check(near(stale.staleness, 0.5, 1e-12), "版の差20で古さ 0.5 のはず（半減期20）");

    const auto low_sim = kadoka::episodic::validate_retrieval(entry, 0.7, legal, 10, config);
    check(!low_sim.accepted, "閾値未満の類似度は採用しないはず");

    ValidatorConfig strict = config;
    strict.min_applicability = 0.6;
    check(!kadoka::episodic::validate_retrieval(entry, 0.9, legal, 10, strict).accepted,
          "適用可能性が閾値未満なら採用しないはず");

    expect_throw<std::invalid_argument>(
        [&] {
            ValidatorConfig bad = config;
            bad.min_similarity = 1.0;
            (void)kadoka::episodic::validate_retrieval(entry, 0.9, legal, 10, bad);
        },
        "類似度閾値 1 は拒否すべき");
}

// {
//   責務: [test_fusion_and_fallback: 融合の式と、基本評価へ戻す各経路を検証する],
//   処理: [1: 単一経験の融合golden値を確認する] [2: 採用なし・基本評価不正・不正な着手を検査する],
//   引数: [],
//   戻り値: []
// }
void test_fusion_and_fallback() {
    BaseEvaluation base;
    base.legal_actions = {10, 11};
    base.policy = {0.6, 0.4};
    base.value = 0.2;
    FusionConfig config;
    config.max_weight = 0.5;

    const auto fused = kadoka::episodic::fuse_memory(base, {AcceptedMemory{10, 1.0, 1.0}}, config);
    check(fused.used_memory && fused.fallback_reason.empty(), "採用経験があれば融合するべき");
    check(near(fused.policy[0], 0.5 * 0.6 + 0.5 * 1.0, 1e-12), "policy の golden 値が違う");
    check(near(fused.policy[1], 0.5 * 0.4, 1e-12), "未採用の手の policy が違う");
    check(near(fused.policy[0] + fused.policy[1], 1.0, 1e-12), "融合後の policy は合計1のはず");
    check(near(fused.value, 0.5 * 0.2 + 0.5 * 1.0, 1e-12), "value の golden 値が違う");

    const auto none = kadoka::episodic::fuse_memory(base, {}, config);
    check(!none.used_memory && none.fallback_reason == "no_valid_memory", "採用なしは基本評価へ戻すべき");
    check(none.policy == base.policy && none.value == base.value, "fallback は基本評価と完全一致するべき");

    BaseEvaluation broken = base;
    broken.policy = {0.5, 0.4};
    const auto invalid = kadoka::episodic::fuse_memory(broken, {AcceptedMemory{10, 1.0, 1.0}}, config);
    check(invalid.fallback_reason == "base_invalid" && !invalid.used_memory, "合計1でない基本評価は融合せず戻すべき");

    expect_throw<std::invalid_argument>(
        [&] { (void)kadoka::episodic::fuse_memory(base, {AcceptedMemory{99, 1.0, 1.0}}, config); },
        "合法手に無い着手の経験は拒否すべき");
}

// {
//   責務: [test_plan_and_harmful_monitor: 検索の縮退段階と有害率の記録を検証する],
//   処理: [1: 索引無し・締切切れ・縮小・全量の順に計画を確認する] [2: 有益・有害の記録と有害率を確認する],
//   引数: [],
//   戻り値: []
// }
void test_plan_and_harmful_monitor() {
    RetrievalBudget budget;
    budget.deadline_ms = 10.0;
    budget.elapsed_ms = 0.0;
    check(kadoka::episodic::plan_retrieval(budget, 8).reason == "full", "余裕があれば全量のはず");
    check(kadoka::episodic::plan_retrieval(budget, 8).top_k == 8, "全量の件数は指定どおりのはず");

    budget.elapsed_ms = 6.0;
    const auto reduced = kadoka::episodic::plan_retrieval(budget, 8);
    check(reduced.run && reduced.top_k == 4 && reduced.reason == "reduced", "半分を超えたら件数を半減するはず");

    budget.elapsed_ms = 10.0;
    check(!kadoka::episodic::plan_retrieval(budget, 8).run, "締切に達したら検索しないはず");

    budget.elapsed_ms = 0.0;
    budget.index_available = false;
    check(kadoka::episodic::plan_retrieval(budget, 8).reason == "no_index", "索引が無ければ省略するはず");

    EpisodicMemoryStore store(2);
    const auto id = store.add(make_entry(1, 1, {1.0f, 0.0f}));
    store.record_outcome(id, 1);
    store.record_outcome(id, 2);
    store.record_outcome(id, 0);
    check(store.find(id)->uses == 3, "利用回数は3のはず");
    check(near(store.harmful_rate(), 0.5, 1e-12), "有益1・有害1なら有害率 0.5 のはず");
    expect_throw<std::out_of_range>([&] { store.record_outcome(999, 1); }, "未知の番号は拒否すべき");
    expect_throw<std::invalid_argument>([&] { store.record_outcome(id, 7); }, "未知の結果は拒否すべき");
}

// {
//   責務: [test_prune_and_migrate: 利用価値に基づく削除と、版移行の成否（失敗時は変更なし）を検証する],
//   処理: [1: 有益な経験を残して上限まで削除する] [2: 正常な移行と、次元違いの移行失敗を確認する],
//   引数: [],
//   戻り値: []
// }
void test_prune_and_migrate() {
    EpisodicMemoryStore store(2);
    MemoryEntry useful = make_entry(1, 1, {1.0f, 0.0f});
    useful.importance = 0.9;
    const auto useful_id = store.add(useful);
    MemoryEntry useless = make_entry(2, 1, {0.0f, 1.0f});
    useless.importance = 0.9;
    const auto useless_id = store.add(useless);
    MemoryEntry other = make_entry(3, 1, {1.0f, 1.0f});
    other.importance = 0.9;
    const auto other_id = store.add(other);
    for (int i = 0; i < 5; ++i) {
        store.record_outcome(useful_id, 1);
    }
    store.record_outcome(useless_id, 2);

    check(store.prune(2) == 1, "上限2まで1件削除するはず");
    check(store.size() == 2, "削除後の件数は2のはず");
    check(store.find(useless_id) == nullptr, "有害実績の経験から削除されるはず");
    check(store.find(useful_id) != nullptr && store.find(other_id) != nullptr, "残すべき経験は残るはず");
    check(!store.semantic_search({1.0f, 0.0f}, 5, RetrievalFilter{}).empty(), "削除後も検索できるはず");

    const auto migrated = store.migrate(
        3, 11, [](const MemoryEntry& e) { return std::vector<float>{e.embedding[0], e.embedding[1], 1.0f}; });
    check(migrated == 2 && store.dim() == 3, "次元3へ2件移行するはず");
    check(store.find(useful_id)->model_version == 11, "移行後の版番号に更新するはず");

    const auto before = store.dim();
    expect_throw<std::invalid_argument>(
        [&] { (void)store.migrate(4, 12, [](const MemoryEntry&) { return std::vector<float>{1.0f, 0.0f}; }); },
        "次元違いの再埋め込みを拒否すべき");
    check(store.dim() == before && store.find(useful_id)->model_version == 11,
          "失敗した移行は内部状態を変えてはならない");
}

// {
//   責務: [test_importance: 保存価値の golden 値と範囲違反の拒否を検証する],
//   処理: [1: 新奇で重大な経験が高く、冗長な経験が低いことを確認する] [2: 範囲外を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_importance() {
    ImportanceInputs novel;
    novel.novelty = 1.0;
    novel.severity = 1.0;
    novel.uncertainty = 1.0;
    novel.coverage = 0.0;
    novel.redundancy = 0.0;
    check(near(kadoka::episodic::compute_importance(novel), 1.0, 1e-12), "全要素最大は 1 のはず");

    ImportanceInputs redundant = novel;
    redundant.redundancy = 1.0;
    check(near(kadoka::episodic::compute_importance(redundant), 0.6, 1e-12), "冗長度 1 は 0.4 減点するはず");

    ImportanceInputs empty;
    check(near(kadoka::episodic::compute_importance(empty), 0.25, 1e-12), "未被覆のみの golden 値 0.25");

    expect_throw<std::invalid_argument>(
        [&] {
            ImportanceInputs bad;
            bad.novelty = 1.5;
            (void)kadoka::episodic::compute_importance(bad);
        },
        "範囲外の要素を拒否すべき");
}

// {
//   責務: [test_ann_recall: 近似索引の recall@k と、全分割を探した時の全件走査との一致を検証する],
//   処理: [
//     1: 6個の中心の周りに、決定的な乱数で単位長の経験を作る,
//     2: 索引を作り、問い合わせごとに近似検索と全件走査を比べる,
//     3: 全分割を探した時は完全一致し、一部の分割では recall@10 が閾値以上であることを確認する,
//     4: 経験を追加すると索引が無効になり、全件走査へ縮退することを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_ann_recall() {
    const std::size_t dim = 8;
    const std::size_t count = 600;
    std::mt19937 rng(7);
    std::normal_distribution<float> gauss(0.0f, 1.0f);
    std::vector<std::vector<float>> centers(6, std::vector<float>(dim));
    for (auto& c : centers) {
        for (auto& v : c) {
            v = gauss(rng);
        }
    }
    const auto noisy = [&](const std::vector<float>& center, float scale) {
        std::vector<float> v(dim);
        for (std::size_t d = 0; d < dim; ++d) {
            v[d] = center[d] + scale * gauss(rng);
        }
        return v;
    };

    EpisodicMemoryStore store(dim);
    for (std::size_t i = 0; i < count; ++i) {
        store.add(make_entry(1000 + i, 1, noisy(centers[i % centers.size()], 0.15f)));
    }
    check(!store.ann_ready(), "構築前の索引は無効のはず");
    store.build_ann_index(12, 42, 8);
    check(store.ann_ready(), "構築後の索引は有効のはず");

    double recall_sum = 0.0;
    const std::size_t queries = 60;
    for (std::size_t q = 0; q < queries; ++q) {
        const auto query = noisy(centers[q % centers.size()], 0.15f);
        const auto exact = store.semantic_search(query, 10, RetrievalFilter{});
        const auto approx = store.semantic_search_ann(query, 10, RetrievalFilter{}, 3);
        std::size_t hit = 0;
        for (const auto& a : approx) {
            for (const auto& e : exact) {
                if (a.id == e.id) {
                    ++hit;
                }
            }
        }
        recall_sum += static_cast<double>(hit) / 10.0;

        const auto all = store.semantic_search_ann(query, 10, RetrievalFilter{}, 12);
        check(all.size() == exact.size(), "全分割の探索は件数が全件走査と同じのはず");
        for (std::size_t i = 0; i < all.size(); ++i) {
            check(all[i].id == exact[i].id, "全分割の探索は全件走査と同じ順位のはず");
        }
    }
    const double recall = recall_sum / static_cast<double>(queries);
    std::cout << "ann recall@10 (12 lists, nprobe 3) = " << recall << '\n';
    check(recall >= 0.85, "分割3個で recall@10 が 0.85 以上のはず");

    store.add(make_entry(9999, 1, noisy(centers[0], 0.15f)));
    check(!store.ann_ready(), "経験の追加で索引は無効になるはず");
    const auto fallback = store.semantic_search_ann({1, 0, 0, 0, 0, 0, 0, 0}, 3, RetrievalFilter{}, 2);
    check(fallback.size() == 3, "索引が無効な時は全件走査へ縮退するはず");
    expect_throw<std::invalid_argument>(
        [&] { (void)store.semantic_search_ann({1, 0, 0, 0, 0, 0, 0, 0}, 3, RetrievalFilter{}, 0); },
        "nprobe 0 は拒否すべき");
}

// {
//   責務: [test_merge_redundant: 同じゲーム・同じ着手で埋め込みがほぼ同じ経験だけが統合されることを検証する],
//   処理: [1: 近い2件・遠い1件・別着手の近い1件を登録する] [2: 統合し、件数と利用実績の合算を確認する],
//   引数: [],
//   戻り値: []
// }
void test_merge_redundant() {
    EpisodicMemoryStore store(2);
    MemoryEntry a = make_entry(1, 10, {1.0f, 0.0f});
    a.importance = 0.4;
    a.uses = 2;
    a.helpful = 1;
    const auto a_id = store.add(a);
    MemoryEntry b = make_entry(2, 10, {1.0f, 0.001f});
    b.importance = 0.8;
    b.uses = 3;
    b.harmful = 1;
    const auto b_id = store.add(b);
    store.add(make_entry(3, 10, {0.0f, 1.0f}));
    store.add(make_entry(4, 11, {1.0f, 0.0f}));

    expect_throw<std::invalid_argument>([&] { (void)store.merge_redundant(1.5); }, "統合の閾値 1.5 は拒否すべき");
    check(store.merge_redundant(0.99) == 1, "近い同着手の1件だけ統合するはず");
    check(store.size() == 3, "統合後は3件のはず");
    check(store.find(a_id) == nullptr, "重要度の低い a は統合で消えるはず");
    const MemoryEntry* kept = store.find(b_id);
    check(kept != nullptr && kept->uses == 5, "利用回数は合算されるはず");
    check(kept->helpful == 1 && kept->harmful == 1, "有益・有害の実績は合算されるはず");
    check(store.semantic_search({1.0f, 0.0f}, 5, RetrievalFilter{}).size() == 3, "統合後も残りの3件が検索できるはず");
}

// {
//   責務: [test_checkpoint_roundtrip: 記憶の書き出しと読み戻しで、経験・検索結果・形式違反の拒否が保たれることを検証する],
//   処理: [
//     1: 利用実績と隠し情報を含む経験を登録して書き出す,
//     2: 読み戻した記憶で経験の全項目と検索結果が一致することを確認する,
//     3: 壊れた入力（版違い・件数違い・余分な項目）を拒否することを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_checkpoint_roundtrip() {
    EpisodicMemoryStore store(3);
    MemoryEntry a = make_entry(11, 10, {0.3f, -0.4f, 0.8f});
    a.importance = 0.7;
    a.visibility = Visibility::PrivateOnly;
    a.result = -0.25;
    a.confidence = 0.6;
    store.add(a);
    const auto b_id = store.add(make_entry(12, 11, {1.0f, 2.0f, -1.0f}, 9));
    store.record_outcome(b_id, 1);
    store.record_outcome(b_id, 2);

    const std::string text = serialize_memory(store);
    const EpisodicMemoryStore restored = deserialize_memory(text);
    check(restored.size() == store.size() && restored.dim() == store.dim(), "件数と次元が一致しません");
    check(!restored.ann_ready(), "読み込み直後の近似索引は無効のはず");
    for (const MemoryEntry& original : store.entries()) {
        const MemoryEntry* copy = restored.find(original.id);
        check(copy != nullptr, "番号が復元されていません");
        check(copy->state_key == original.state_key && copy->parent_game_id == original.parent_game_id,
              "局面と親棋譜が一致しません");
        check(copy->played_action == original.played_action && copy->legal_actions == original.legal_actions,
              "着手と合法手が一致しません");
        check(copy->result == original.result && copy->confidence == original.confidence &&
                  copy->importance == original.importance,
              "実数の値が往復で変わりました");
        check(copy->visibility == original.visibility && copy->uses == original.uses &&
                  copy->helpful == original.helpful && copy->harmful == original.harmful,
              "可視性と利用実績が一致しません");
        for (std::size_t d = 0; d < original.embedding.size(); ++d) {
            check(copy->embedding[d] == original.embedding[d], "埋め込みが往復で変わりました");
        }
    }
    const auto before = store.semantic_search({1.0f, 0.0f, 0.0f}, 5, RetrievalFilter{});
    const auto after = restored.semantic_search({1.0f, 0.0f, 0.0f}, 5, RetrievalFilter{});
    check(before.size() == after.size(), "検索結果の件数が一致しません");
    for (std::size_t i = 0; i < before.size(); ++i) {
        check(before[i].id == after[i].id && before[i].similarity == after[i].similarity, "検索結果が一致しません");
    }

    expect_throw<std::invalid_argument>([&] { (void)deserialize_memory("wrong-format 1\n"); },
                                        "形式名の違いを拒否すべき");
    // 見出しの次の行（経験の1行目）の終端を求める。0 行目は形式名、1 行目は次元、2 行目は件数。
    const auto nth_line_end = [&](std::size_t line_index) {
        std::size_t pos = 0;
        for (std::size_t i = 0; i <= line_index; ++i) {
            pos = text.find('\n', pos);
            check(pos != std::string::npos, "想定の行がありません");
            ++pos;
        }
        return pos - 1;
    };
    const std::string short_count = text.substr(0, nth_line_end(2) + 1);
    expect_throw<std::invalid_argument>([&] { (void)deserialize_memory(short_count); },
                                        "件数より行が少ないのを拒否すべき");
    expect_throw<std::invalid_argument>([&] { (void)deserialize_memory(text + "extra 1 2 3\n"); },
                                        "件数より多い行を拒否すべき");
    std::string bad = text;
    bad.insert(nth_line_end(3), " 9");
    expect_throw<std::invalid_argument>([&] { (void)deserialize_memory(bad); }, "経験の行の余分な項目を拒否すべき");
}

// {
//   責務: [test_harm_flagging: エントリごとの有害率の検出（閾値・判定数の下限・境界）を検証する],
//   処理: [1: 有害・有益の判定数が異なる4件を作る] [2: 閾値と下限を変えて検出結果を確認する] [3: 範囲外の引数を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_harm_flagging() {
    EpisodicMemoryStore store(2);
    const auto all_harm = store.add(make_entry(21, 1, {1.0f, 0.0f}));
    const auto all_help = store.add(make_entry(22, 1, {0.0f, 1.0f}));
    const auto one_harm = store.add(make_entry(23, 1, {1.0f, 1.0f}));
    const auto half = store.add(make_entry(24, 1, {1.0f, -1.0f}));
    for (int i = 0; i < 3; ++i) {
        store.record_outcome(all_harm, 2);
        store.record_outcome(all_help, 1);
    }
    store.record_outcome(one_harm, 2);
    store.record_outcome(half, 1);
    store.record_outcome(half, 1);
    store.record_outcome(half, 2);
    store.record_outcome(half, 2);

    const auto strict = store.flagged_entries(0.5, 2);
    check(strict.size() == 1 && strict[0] == all_harm, "判定3以上で有害率0.5超は all_harm だけのはず");
    const auto loose = store.flagged_entries(0.5, 1);
    check(loose.size() == 2 && loose[0] == all_harm && loose[1] == one_harm,
          "判定1以上では one_harm も検出するはず（昇順）");
    check(store.flagged_entries(0.5, 4).empty(), "判定数の下限を超えると検出しないはず");
    check(store.flagged_entries(1.0, 1).empty(), "閾値 1 は超えないので検出しないはず");
    expect_throw<std::invalid_argument>([&] { (void)store.flagged_entries(1.5, 1); }, "閾値 1.5 は拒否すべき");
    expect_throw<std::invalid_argument>([&] { (void)store.flagged_entries(0.5, 0); }, "判定数の下限 0 は拒否すべき");
    (void)half;
}

// {
//   責務: [main: 埋め込み内積・保存・検索・検証・融合・保存価値の検査を順に実行する],
//   処理: [1: 各検査を実行する] [2: 失敗があれば終了コード1を返す],
//   引数: [],
//   戻り値: [成功なら0、失敗なら1]
// }
int main() {
    try {
        test_simd_matches_scalar();
        test_store_exact_and_dedupe();
        test_invalid_entries_rejected();
        test_semantic_search();
        test_leakage_isolation();
        test_validator();
        test_fusion_and_fallback();
        test_plan_and_harmful_monitor();
        test_prune_and_migrate();
        test_importance();
        test_ann_recall();
        test_merge_redundant();
        test_checkpoint_roundtrip();
        test_harm_flagging();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_episodic_memory_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_episodic_memory_test passed\n";
    return 0;
}
