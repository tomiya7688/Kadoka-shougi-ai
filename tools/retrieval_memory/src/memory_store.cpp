#include "kadoka/retrieval/memory_store.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::retrieval {
namespace {

/* {
  "責務": "require_unit_interval: 値が有限かつ0以上1以下であることを確認する",
  "処理": "有限性と範囲を検査する",
  "引数": {
    "value": "検査する値",
    "name": "エラーに含める項目名"
  },
  "戻り値": "なし",
  "エラー": "範囲外または非有限なら std::invalid_argument を送出する"
} */
void require_unit_interval(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

/* {
  "責務": "require_finite_values: 埋め込みの全要素が有限であることを確認する",
  "処理": "各要素の有限性を検査する",
  "引数": {
    "values": "検査するベクトル"
  },
  "戻り値": "なし",
  "エラー": "非有限の要素があれば std::invalid_argument を送出する"
} */
void require_finite_values(const std::vector<double>& values) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("embedding must contain only finite values");
    }
}

/* {
  "責務": "uses_tag: 種類が tag の一致で引かれるかを判定する",
  "処理": "tag を使う種類（戦術・失敗・相手観測）かを返す",
  "引数": {
    "kind": "記憶の種類"
  },
  "戻り値": "tag で引くなら true"
} */
bool uses_tag(const MemoryKind kind) {
    return kind == MemoryKind::tactical_motif || kind == MemoryKind::historical_failure ||
           kind == MemoryKind::opponent_observation;
}

/* {
  "責務": "cosine_similarity: 2つのベクトルの余弦類似度を0以上1以下で返す",
  "処理": {
    "1": "次元が異なるか、どちらかがゼロベクトルなら0を返す",
    "2": "内積を両ノルムの積で割り、0以上1以下に収める"
  },
  "引数": {
    "lhs": "1つ目のベクトル",
    "rhs": "2つ目のベクトル"
  },
  "戻り値": "類似度（負の余弦は0とする）"
} */
double cosine_similarity(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    if (lhs.size() != rhs.size() || lhs.empty())
        return 0.0;
    double dot = 0.0;
    double lhs_norm = 0.0;
    double rhs_norm = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        dot += lhs[i] * rhs[i];
        lhs_norm += lhs[i] * lhs[i];
        rhs_norm += rhs[i] * rhs[i];
    }
    if (lhs_norm == 0.0 || rhs_norm == 0.0)
        return 0.0;
    const double cosine = dot / (std::sqrt(lhs_norm) * std::sqrt(rhs_norm));
    return std::clamp(cosine, 0.0, 1.0);
}

/* {
  "責務": "match_similarity: 記憶1件が問い合わせに一致するときの類似度を求める",
  "処理": {
    "1": "exact_transposition は局面キーが両方にあり一致するなら1を返す",
    "2": "approximate_state は余弦類似度を返す",
    "3": "tag を使う種類は tag が一致すれば1を返す",
    "4": "いずれにも当たらなければ0を返す"
  },
  "引数": {
    "entry": "判定する記憶",
    "query": "検索条件"
  },
  "戻り値": "一致の強さ（0なら一致しない）"
} */
double match_similarity(const MemoryEntry& entry, const RetrievalQuery& query) {
    if (entry.kind == MemoryKind::exact_transposition) {
        if (query.state_key && entry.state_key && *query.state_key == *entry.state_key)
            return 1.0;
        return 0.0;
    }
    if (entry.kind == MemoryKind::approximate_state)
        return cosine_similarity(entry.embedding, query.embedding);
    if (uses_tag(entry.kind) && !query.tag.empty() && entry.tag == query.tag)
        return 1.0;
    return 0.0;
}

} /* namespace */

std::uint64_t MemoryStore::add(MemoryEntry entry) {
    /* 1: 種類ごとに必要な項目を検査する */
    if (entry.kind == MemoryKind::exact_transposition && !entry.state_key)
        throw std::invalid_argument("exact_transposition requires state_key");
    if (entry.kind == MemoryKind::approximate_state) {
        if (entry.embedding.empty())
            throw std::invalid_argument("approximate_state requires a non-empty embedding");
        require_finite_values(entry.embedding);
    }
    if (uses_tag(entry.kind) && entry.tag.empty())
        throw std::invalid_argument("tag-based memory requires a non-empty tag");

    /* 2: 信頼度と評価値の値域を検査する */
    require_unit_interval(entry.confidence, "confidence");
    if (entry.rating && (!std::isfinite(*entry.rating) || *entry.rating < 0.0))
        throw std::invalid_argument("rating must be finite and not negative");

    /* 3: 経験の件数と検証状態は作成時の値でなければならない */
    if (entry.successes != 0 || entry.trials != 0)
        throw std::invalid_argument("successes and trials must be 0 at creation");
    if (entry.verification != VerificationState::unverified)
        throw std::invalid_argument("verification must be unverified at creation");

    /* 4: id を振り、初期値を prior_confidence にも保存する */
    entry.id = static_cast<std::uint64_t>(entries_.size()) + 1;
    entry.prior_confidence = entry.confidence;
    entries_.push_back(std::move(entry));
    return entries_.back().id;
}

void MemoryStore::record_outcome(const std::uint64_t id, const bool helpful) {
    /* 1: id の存在を確認する */
    if (id == 0 || id > entries_.size())
        throw std::invalid_argument("unknown memory id: " + std::to_string(id));
    MemoryEntry& entry = entries_[id - 1];

    /* 2: 件数を増やす */
    entry.trials += 1;
    if (helpful)
        entry.successes += 1;

    /* 3: 初期値を重み付きの経験として、信頼度を再計算する */
    const double weight = kConfidencePriorWeight;
    entry.confidence = (entry.prior_confidence * weight + static_cast<double>(entry.successes)) /
                       (weight + static_cast<double>(entry.trials));
}

void MemoryStore::set_verification(const std::uint64_t id, const VerificationState state) {
    if (id == 0 || id > entries_.size())
        throw std::invalid_argument("unknown memory id: " + std::to_string(id));
    entries_[id - 1].verification = state;
}

std::span<const MemoryEntry> MemoryStore::entries() const {
    return entries_;
}

std::vector<RetrievedMemory> retrieve(const MemoryStore& store, const RetrievalQuery& query) {
    /* 1: 条件の値域を検査する */
    require_unit_interval(query.min_confidence, "min_confidence");
    require_unit_interval(query.min_similarity, "min_similarity");
    if (query.max_results == 0)
        throw std::invalid_argument("max_results must be at least 1");
    require_finite_values(query.embedding);

    /* 2: 各記憶を種類・年齢・信頼度・類似度で絞る */
    std::vector<RetrievedMemory> matched;
    for (const MemoryEntry& entry : store.entries()) {
        if (entry.created_at > query.now)
            throw std::invalid_argument("memory created_at must not be later than now");
        if (query.kind && entry.kind != *query.kind)
            continue;
        const std::uint64_t age = query.now - entry.created_at;
        if (query.max_age && age > *query.max_age)
            continue;
        if (entry.confidence < query.min_confidence)
            continue;
        const double similarity = match_similarity(entry, query);
        /* 一致とは類似度が0より大きいことで、下限はそれに加えて守る */
        if (similarity <= 0.0 || similarity < query.min_similarity)
            continue;
        matched.push_back(RetrievedMemory{entry.id, entry.kind, entry.source, similarity, age, entry.rating,
                                          entry.confidence, entry.verification});
    }

    /* 3: 類似度・信頼度の降順、id の昇順で整列し、上限件数まで返す */
    std::sort(matched.begin(), matched.end(), [](const RetrievedMemory& a, const RetrievedMemory& b) {
        if (a.similarity != b.similarity)
            return a.similarity > b.similarity;
        if (a.confidence != b.confidence)
            return a.confidence > b.confidence;
        return a.id < b.id;
    });
    if (matched.size() > query.max_results)
        matched.resize(query.max_results);
    return matched;
}

} /* namespace kadoka::retrieval */
