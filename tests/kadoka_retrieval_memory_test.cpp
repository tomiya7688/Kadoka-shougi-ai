#include "kadoka/retrieval/memory_store.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::retrieval::MemoryEntry;
using kadoka::retrieval::MemoryKind;
using kadoka::retrieval::MemorySource;
using kadoka::retrieval::MemoryStore;
using kadoka::retrieval::RetrievalQuery;
using kadoka::retrieval::RetrievedMemory;
using kadoka::retrieval::VerificationState;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "条件が偽なら例外を送出する",
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "エラー": "期待条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid: 処理が不正入力として拒否されることを確認する",
  "処理": "処理を実行し、std::invalid_argument が送出されることを確認する",
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "エラー": "拒否されなければ std::runtime_error"
} */
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "exact_entry: 局面キーを持つ exact_transposition の記憶を作る",
  "処理": "由来・作成時点・信頼度を設定した記憶を返す",
  "引数": {
    "key": "局面キー",
    "created_at": "作成時点の世代番号"
  },
  "戻り値": "作成前の記憶1件"
} */
MemoryEntry exact_entry(const std::uint64_t key, const std::uint64_t created_at) {
    MemoryEntry entry;
    entry.kind = MemoryKind::exact_transposition;
    entry.source = MemorySource::search_result;
    entry.created_at = created_at;
    entry.state_key = key;
    entry.confidence = 0.5;
    return entry;
}

/* {
  "責務": "embedding_entry: 埋め込みを持つ approximate_state の記憶を作る",
  "処理": "埋め込みと由来を設定した記憶を返す",
  "引数": {
    "embedding": "状態の埋め込み",
    "created_at": "作成時点の世代番号"
  },
  "戻り値": "作成前の記憶1件"
} */
MemoryEntry embedding_entry(const std::vector<double>& embedding, const std::uint64_t created_at) {
    MemoryEntry entry;
    entry.kind = MemoryKind::approximate_state;
    entry.source = MemorySource::game_record;
    entry.created_at = created_at;
    entry.embedding = embedding;
    entry.confidence = 0.5;
    return entry;
}

/* {
  "責務": "tagged_entry: tag で引く種類の記憶を作る",
  "処理": "種類・tag・由来を設定した記憶を返す",
  "引数": {
    "kind": "記憶の種類",
    "tag": "戦術名・失敗の分類・相手の識別子",
    "created_at": "作成時点の世代番号"
  },
  "戻り値": "作成前の記憶1件"
} */
MemoryEntry tagged_entry(const MemoryKind kind, const std::string& tag, const std::uint64_t created_at) {
    MemoryEntry entry;
    entry.kind = kind;
    entry.source = MemorySource::training_sample;
    entry.created_at = created_at;
    entry.tag = tag;
    entry.confidence = 0.5;
    return entry;
}

/* {
  "責務": "test_exact_match_only_returns_same_key: 局面キーが一致する記憶だけを類似度1で返す",
  "処理": "同じキーと違うキーを保存し、一致だけが返ることを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_exact_match_only_returns_same_key() {
    MemoryStore store;
    const auto same = store.add(exact_entry(42, 1));
    store.add(exact_entry(43, 1));

    RetrievalQuery query;
    query.now = 2;
    query.state_key = 42;
    const auto results = kadoka::retrieval::retrieve(store, query);
    require(results.size() == 1, "exact match must return only the same key");
    require(results[0].id == same, "exact match must return the stored id");
    require(results[0].similarity == 1.0, "exact match similarity must be 1");
    require(results[0].age == 1, "age must be now minus created_at");
}

/* {
  "責務": "test_approximate_orders_by_cosine: 余弦類似度の降順に返し、次元違いとゼロベクトルは一致させない",
  "処理": "近い・遠い・次元違い・ゼロの記憶を保存し、一致と順序を確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_approximate_orders_by_cosine() {
    MemoryStore store;
    const auto near = store.add(embedding_entry({1.0, 0.0}, 1));
    const auto far = store.add(embedding_entry({1.0, 1.0}, 1));
    store.add(embedding_entry({1.0, 0.0, 0.0}, 1));
    store.add(embedding_entry({0.0, 0.0}, 1));
    store.add(embedding_entry({-1.0, 0.0}, 1));

    RetrievalQuery query;
    query.now = 1;
    query.embedding = {1.0, 0.0};
    const auto results = kadoka::retrieval::retrieve(store, query);
    require(results.size() == 2, "only same-dimension, positively similar entries must match");
    require(results[0].id == near && std::abs(results[0].similarity - 1.0) < 1e-12,
            "nearest embedding must come first with similarity 1");
    require(results[1].id == far && std::abs(results[1].similarity - std::sqrt(0.5)) < 1e-12,
            "45 degree embedding must come second");
}

/* {
  "責務": "test_tag_kinds_match_by_tag: tag を使う種類は tag の一致で引き、種類の絞り込みを効かせる",
  "処理": "戦術・相手の記憶を保存し、tag と種類の絞り込みを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_tag_kinds_match_by_tag() {
    MemoryStore store;
    const auto motif = store.add(tagged_entry(MemoryKind::tactical_motif, "fork", 1));
    store.add(tagged_entry(MemoryKind::opponent_observation, "fork", 1));
    store.add(tagged_entry(MemoryKind::tactical_motif, "pin", 1));

    RetrievalQuery query;
    query.now = 1;
    query.tag = "fork";
    const auto all = kadoka::retrieval::retrieve(store, query);
    require(all.size() == 2, "tag match must return every kind with the same tag");

    query.kind = MemoryKind::tactical_motif;
    const auto only_motif = kadoka::retrieval::retrieve(store, query);
    require(only_motif.size() == 1 && only_motif[0].id == motif,
            "kind filter must keep only tactical motifs with the tag");
}

/* {
  "責務": "test_age_and_confidence_filters: 最大年齢と信頼度の下限で絞る",
  "処理": "古い記憶と信頼度の低い記憶を保存し、絞り込みを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_age_and_confidence_filters() {
    MemoryStore store;
    store.add(exact_entry(7, 1));
    store.add(exact_entry(7, 9));
    auto weak = exact_entry(7, 9);
    weak.confidence = 0.1;
    store.add(weak);

    RetrievalQuery query;
    query.now = 10;
    query.state_key = 7;
    query.max_age = 2;
    const auto recent = kadoka::retrieval::retrieve(store, query);
    require(recent.size() == 2, "max_age must drop entries older than the limit");

    query.max_age.reset();
    query.min_confidence = 0.4;
    const auto confident = kadoka::retrieval::retrieve(store, query);
    require(confident.size() == 2, "min_confidence must drop entries below the limit");
}

/* {
  "責務": "test_retrieval_is_not_ground_truth: 返された記憶は検証されず、検証状態は検索で変わらない",
  "処理": "検索結果が unverified のままであること、検証の記録が結果に反映されることを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_retrieval_is_not_ground_truth() {
    MemoryStore store;
    const auto id = store.add(exact_entry(5, 1));

    RetrievalQuery query;
    query.now = 1;
    query.state_key = 5;
    auto results = kadoka::retrieval::retrieve(store, query);
    require(results.size() == 1 && results[0].verification == VerificationState::unverified,
            "a new memory must be returned as unverified");

    store.set_verification(id, VerificationState::rejected);
    results = kadoka::retrieval::retrieve(store, query);
    require(results.size() == 1 && results[0].verification == VerificationState::rejected,
            "a recorded verification must be carried into the retrieval result");
}

/* {
  "責務": "test_experience_moves_confidence: 結果の経験で信頼度が初期値から結果の割合へ近づく",
  "処理": "初期値0.5の記憶に成功を4回記録し、重み付きの値（5/6）になることを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_experience_moves_confidence() {
    MemoryStore store;
    const auto id = store.add(exact_entry(9, 1));
    for (int i = 0; i < 4; ++i)
        store.record_outcome(id, true);
    const auto entry = store.entries()[id - 1];
    require(entry.trials == 4 && entry.successes == 4, "outcomes must be counted");
    require(std::abs(entry.confidence - 5.0 / 6.0) < 1e-12, "confidence must be (0.5*2 + 4) / (2 + 4)");
    require(entry.prior_confidence == 0.5, "prior confidence must be kept");

    store.record_outcome(id, false);
    require(std::abs(store.entries()[id - 1].confidence - 5.0 / 7.0) < 1e-12,
            "a failed outcome must lower the confidence");
}

/* {
  "責務": "test_deterministic_order_and_limit: 同点は id の昇順、件数は上限で切る",
  "処理": "同じ類似度の記憶を保存し、整列と上限を確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_deterministic_order_and_limit() {
    MemoryStore store;
    for (int i = 0; i < 4; ++i)
        store.add(exact_entry(3, 1));

    RetrievalQuery query;
    query.now = 1;
    query.state_key = 3;
    query.max_results = 2;
    const auto results = kadoka::retrieval::retrieve(store, query);
    require(results.size() == 2, "results must be cut to max_results");
    require(results[0].id == 1 && results[1].id == 2, "ties must be ordered by id");
}

/* {
  "責務": "test_invalid_input_is_rejected: 不正な入力を保存・検索の両方で拒否する",
  "処理": "項目の欠落・値域外・未来の作成時点・未知の id を拒否することを確認する",
  "引数": {},
  "戻り値": "なし"
} */
void test_invalid_input_is_rejected() {
    MemoryStore store;
    expect_invalid([&] { store.add(MemoryEntry{}); }, "exact memory without state_key must be rejected");

    auto out_of_range = exact_entry(1, 1);
    out_of_range.confidence = 1.5;
    expect_invalid([&] { store.add(out_of_range); }, "confidence above 1 must be rejected");

    auto negative_rating = exact_entry(1, 1);
    negative_rating.rating = -1.0;
    expect_invalid([&] { store.add(negative_rating); }, "negative rating must be rejected");

    MemoryEntry empty_embedding;
    empty_embedding.kind = MemoryKind::approximate_state;
    expect_invalid([&] { store.add(empty_embedding); }, "approximate memory without embedding must be rejected");

    auto counted = exact_entry(1, 1);
    counted.trials = 3;
    expect_invalid([&] { store.add(counted); }, "counts at creation must be rejected");

    expect_invalid([&] { store.add(tagged_entry(MemoryKind::tactical_motif, "", 1)); },
                   "tag-based memory without tag must be rejected");

    store.add(exact_entry(1, 5));
    RetrievalQuery future;
    future.now = 4;
    future.state_key = 1;
    expect_invalid([&] { kadoka::retrieval::retrieve(store, future); },
                   "memory created after now must be rejected at retrieval");

    expect_invalid([&] { store.record_outcome(99, true); }, "unknown id must be rejected");
    expect_invalid([&] { store.set_verification(0, VerificationState::verified); }, "id 0 must be rejected");
}

} /* namespace */

int main() {
    try {
        test_exact_match_only_returns_same_key();
        test_approximate_orders_by_cosine();
        test_tag_kinds_match_by_tag();
        test_age_and_confidence_filters();
        test_retrieval_is_not_ground_truth();
        test_experience_moves_confidence();
        test_deterministic_order_and_limit();
        test_invalid_input_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_retrieval_memory_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "kadoka_retrieval_memory_test passed\n";
    return 0;
}
