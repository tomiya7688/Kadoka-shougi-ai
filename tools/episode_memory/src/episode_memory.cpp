#include "kadoka/memory/episode_memory.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

/* {
  "責務": { "require_unit_interval": "閾値や率が有限かつ0から1の範囲にあることを検証する" },
  "処理": ["1: 有限性と範囲を検証する"],
  "引数": { "value": "検査する値", "name": "エラーに含める項目名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が有限でない、または0から1の範囲外" }
} */
void require_unit_interval(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be within [0, 1]");
}

/* {
  "責務": { "require_outcome": "結果が有限かつ-1から1の範囲にあることを検証する" },
  "処理": ["1: 有限性と範囲を検証する"],
  "引数": { "value": "検査する結果" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "結果が有限でない、または-1から1の範囲外" }
} */
void require_outcome(const double value) {
    if (!std::isfinite(value) || value < -1.0 || value > 1.0)
        throw std::invalid_argument("outcome must be within [-1, 1]");
}

/* {
  "責務": { "require_finite_key": "検索キーが空でなく、全要素が有限であることを検証する" },
  "処理": ["1: 空でないことを確かめる", "2: 各要素の有限性を確かめる"],
  "引数": { "key": "検査する検索キー" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "キーが空、または非有限の要素を含む" }
} */
void require_finite_key(const std::vector<double>& key) {
    if (key.empty())
        throw std::invalid_argument("key must not be empty");
    for (const double value : key) {
        if (!std::isfinite(value))
            throw std::invalid_argument("key must be finite");
    }
}

/* {
  "責務": { "remove_lowest": "指定した層のうち、捨てるべき記憶を1件削除する" },
  "処理": [
    "1: 無効化済みを優先的に候補とする",
    "2: 有用度が最も低い記憶を選ぶ（同点は識別子の小さい方）",
    "3: 候補があれば削除する"
  ],
  "引数": { "entries": "記憶の一覧", "tier": "削除対象の層" },
  "戻り値": {},
  "副作用": { "entries": "候補の記憶を1件削除する" }
} */
void remove_lowest(std::map<std::uint64_t, kadoka::memory::MemoryEntry>& entries,
                   const kadoka::memory::MemoryTier tier) {
    auto victim = entries.end();
    /* 候補の比較: 無効化済みを先に、次に有用度の低い順、同点は識別子の小さい順。 */
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (it->second.tier != tier)
            continue;
        if (victim == entries.end()) {
            victim = it;
            continue;
        }
        const auto& current = it->second;
        const auto& best = victim->second;
        if (current.invalidated != best.invalidated) {
            if (current.invalidated)
                victim = it;
            continue;
        }
        if (current.usefulness < best.usefulness)
            victim = it;
    }
    if (victim != entries.end())
        entries.erase(victim);
}

} /* namespace */

namespace kadoka::memory {

/* {
  "責務": { "EpisodeMemory": "設定を受け取り、空の記憶を作る" },
  "処理": ["1: 閾値と容量を検証する", "2: 空の記憶を作る"],
  "引数": { "config": "記憶の既定値と閾値" },
  "エラー": { "std::invalid_argument": "閾値が0から1の範囲外、または容量が0" }
} */
EpisodeMemory::EpisodeMemory(MemoryConfig config) : config_(config) {
    if (config_.short_term_capacity == 0 || config_.long_term_capacity == 0 || config_.top_k == 0)
        throw std::invalid_argument("capacities and top_k must be positive");
    require_unit_interval(config_.min_similarity, "min_similarity");
    require_unit_interval(config_.min_gate, "min_gate");
    require_unit_interval(config_.unknown_opponent_factor, "unknown_opponent_factor");
    require_unit_interval(config_.usefulness_rate, "usefulness_rate");
    require_unit_interval(config_.promote_threshold, "promote_threshold");
    require_unit_interval(config_.prune_threshold, "prune_threshold");
}

/* {
  "責務": { "record": "1局面の選択と結果を短期記憶へ登録する" },
  "処理": [
    "1: エピソードの値域と空欄を検証する",
    "2: 短期記憶が上限なら有用度の最も低い短期記憶を捨てる",
    "3: 有用度を中立値 0.5 にして短期記憶へ追加する"
  ],
  "引数": { "episode": "登録するエピソード" },
  "戻り値": { "id": "登録された記憶の識別子" },
  "副作用": { "entries_": "記憶を追加し、容量超過時は1件削除する" },
  "エラー": { "std::invalid_argument": "キーが空・非有限、ルールが空、結果が[-1,1]の範囲外" }
} */
std::uint64_t EpisodeMemory::record(const Episode& episode) {
    require_finite_key(episode.key);
    if (episode.ruleset.empty())
        throw std::invalid_argument("ruleset must not be empty");
    require_outcome(episode.outcome);

    /* 短期記憶が上限に達していれば、新しい記憶を入れる前に1件捨てる。 */
    std::size_t short_count = 0;
    for (const auto& [id, entry] : entries_) {
        if (entry.tier == MemoryTier::short_term)
            ++short_count;
    }
    if (short_count >= config_.short_term_capacity)
        remove_lowest(entries_, MemoryTier::short_term);

    const std::uint64_t id = next_id_++;
    MemoryEntry entry;
    entry.id = id;
    entry.episode = episode;
    entry.tier = MemoryTier::short_term;
    entry.usefulness = 0.5;
    entries_.emplace(id, std::move(entry));
    return id;
}

/* {
  "責務": { "retrieve": "現在局面に適用できる記憶を、寄与の重みつきで上位k件返す" },
  "処理": [
    "1: 検索キーの有限性を検証する",
    "2: 無効化済み・ルール不一致・相手不一致・次元不一致を除外する",
    "3: 類似度を 1/(1+距離) で求め、min_similarity 未満を除外する",
    "4: 有用度を掛け、未知相手なら相手非依存の記憶に係数を掛ける。min_gate 未満を除外する",
    "5: 重みの大きい順（同点は識別子順）に top_k 件返す"
  ],
  "引数": { "query": "現在局面の検索条件" },
  "戻り値": { "results": "寄与の重みの大きい順の検索結果" },
  "エラー": { "std::invalid_argument": "検索キーが空または非有限" }
} */
std::vector<Retrieval> EpisodeMemory::retrieve(const Query& query) const {
    require_finite_key(query.key);

    std::vector<Retrieval> results;
    for (const auto& [id, entry] : entries_) {
        const Episode& episode = entry.episode;
        if (entry.invalidated)
            continue;
        if (episode.ruleset != query.ruleset)
            continue;
        /* 相手系統を指定した記憶は、同じ系統の相手にだけ適用する。 */
        if (!episode.opponent_family.empty() && episode.opponent_family != query.opponent_family)
            continue;
        if (episode.key.size() != query.key.size())
            continue;

        double squared = 0.0;
        for (std::size_t i = 0; i < query.key.size(); ++i) {
            const double diff = episode.key[i] - query.key[i];
            squared += diff * diff;
        }
        const double similarity = 1.0 / (1.0 + std::sqrt(squared));
        if (similarity < config_.min_similarity)
            continue;

        /* 有用度を掛けて、経験から信頼されていない記憶の重みを下げる。 */
        double gate = similarity * entry.usefulness;
        /* 未知相手では、相手非依存の記憶だけが残るので係数で寄与を下げる。 */
        if (query.opponent_family.empty())
            gate *= config_.unknown_opponent_factor;
        if (gate <= 0.0 || gate < config_.min_gate)
            continue;

        Retrieval result;
        result.entry_id = id;
        result.similarity = similarity;
        result.gate = gate;
        result.action = episode.action;
        result.outcome = entry.reevaluation.value_or(episode.outcome);
        results.push_back(result);
    }

    std::sort(results.begin(), results.end(), [](const Retrieval& lhs, const Retrieval& rhs) {
        if (lhs.gate != rhs.gate)
            return lhs.gate > rhs.gate;
        return lhs.entry_id < rhs.entry_id;
    });
    if (results.size() > config_.top_k)
        results.resize(config_.top_k);
    return results;
}

/* {
  "責務": { "contributions": "検索結果を着手ごとに集約し、記憶からの寄与を返す" },
  "処理": [
    "1: retrieve で適用可能な記憶を求める",
    "2: 着手ごとに重みの和と重みつき平均結果を求める",
    "3: 重みの大きい順（同点は着手番号順）に並べる"
  ],
  "引数": { "query": "現在局面の検索条件" },
  "戻り値": { "contributions": "着手ごとの寄与。寄与がなければ空" },
  "エラー": { "std::invalid_argument": "検索キーが空または非有限" }
} */
std::vector<MemoryContribution> EpisodeMemory::contributions(const Query& query) const {
    struct Accumulator {
        double weight = 0.0;
        double weighted_outcome = 0.0;
    };
    std::map<std::uint32_t, Accumulator> by_action;
    for (const Retrieval& result : retrieve(query)) {
        /* gate は retrieve で 0 より大きい値に限られるので、重みの和は正になる。 */
        Accumulator& acc = by_action[result.action];
        acc.weight += result.gate;
        acc.weighted_outcome += result.gate * result.outcome;
    }

    std::vector<MemoryContribution> contributions;
    for (const auto& [action, acc] : by_action) {
        MemoryContribution contribution;
        contribution.action = action;
        contribution.weight = acc.weight;
        contribution.mean_outcome = acc.weighted_outcome / acc.weight;
        contributions.push_back(contribution);
    }
    std::sort(contributions.begin(), contributions.end(),
              [](const MemoryContribution& lhs, const MemoryContribution& rhs) {
                  if (lhs.weight != rhs.weight)
                      return lhs.weight > rhs.weight;
                  return lhs.action < rhs.action;
              });
    return contributions;
}

/* {
  "責務": { "report_outcome": "記憶を使った後の実際の結果で有用度を更新する" },
  "処理": [
    "1: 結果を[-1,1]の範囲で検証する",
    "2: 結果を0から1へ写し、有用度へ指数移動平均で反映する",
    "3: 使用回数を1増やす"
  ],
  "引数": { "id": "使用した記憶の識別子", "outcome": "実際の結果" },
  "戻り値": { "updated": "記憶が見つかって更新したか" },
  "副作用": { "entries_": "有用度・使用回数を更新する" },
  "エラー": { "std::invalid_argument": "結果が[-1,1]の範囲外または非有限" }
} */
bool EpisodeMemory::report_outcome(const std::uint64_t id, const double outcome) {
    require_outcome(outcome);
    const auto it = entries_.find(id);
    if (it == entries_.end())
        return false;

    /* 結果 -1..1 を 0..1 に写してから、有用度を指数移動平均で更新する。 */
    const double reward = (outcome + 1.0) / 2.0;
    const double rate = config_.usefulness_rate;
    it->second.usefulness = (1.0 - rate) * it->second.usefulness + rate * reward;
    ++it->second.uses;
    return true;
}

/* {
  "責務": { "reevaluate": "記憶の結果を再評価の値で置き換える" },
  "処理": ["1: 値を[-1,1]で検証する", "2: 再評価値を記憶へ保存する（以後の検索はこれを使う）"],
  "引数": { "id": "再評価する記憶の識別子", "value": "再評価による結果" },
  "戻り値": { "updated": "記憶が見つかって更新したか" },
  "副作用": { "entries_": "再評価値を設定する" },
  "エラー": { "std::invalid_argument": "値が[-1,1]の範囲外または非有限" }
} */
bool EpisodeMemory::reevaluate(const std::uint64_t id, const double value) {
    require_outcome(value);
    const auto it = entries_.find(id);
    if (it == entries_.end())
        return false;
    it->second.reevaluation = value;
    return true;
}

/* {
  "責務": { "invalidate_by_counterexample": "反例が見つかった記憶を無効化し、以後の検索から外す" },
  "処理": ["1: 記憶を探す", "2: 無効化フラグを立てる（削除はしない）"],
  "引数": { "id": "反例に当たった記憶の識別子" },
  "戻り値": { "invalidated": "記憶が見つかって無効化したか" },
  "副作用": { "entries_": "invalidated を true にする" }
} */
bool EpisodeMemory::invalidate_by_counterexample(const std::uint64_t id) {
    const auto it = entries_.find(id);
    if (it == entries_.end())
        return false;
    it->second.invalidated = true;
    return true;
}

/* {
  "責務": { "end_session": "対局・大会の終了時に記憶を整理する" },
  "処理": [
    "1: 無効化済みと有用度が prune_threshold 未満の長期記憶を削除する",
    "2: 有用度が promote_threshold 以上の短期記憶を長期へ昇格し、長期の上限を超える分を有用度の低い順に削除する",
    "3: 残りの短期記憶を消去する"
  ],
  "引数": {},
  "戻り値": { "promoted": "長期へ昇格した件数" },
  "副作用": { "entries_": "記憶の削除・昇格を行う" }
} */
std::size_t EpisodeMemory::end_session() {
    /* 1: 長期記憶のうち、反例を受けたものと有用度が低いものを削除する。 */
    for (auto it = entries_.begin(); it != entries_.end();) {
        const MemoryEntry& entry = it->second;
        const bool stale = entry.invalidated || entry.usefulness < config_.prune_threshold;
        if (entry.tier == MemoryTier::long_term && stale)
            it = entries_.erase(it);
        else
            ++it;
    }

    /* 2: 有用な短期記憶を長期へ昇格する。 */
    std::size_t promoted = 0;
    for (auto& [id, entry] : entries_) {
        if (entry.tier != MemoryTier::short_term || entry.invalidated)
            continue;
        if (entry.usefulness >= config_.promote_threshold) {
            entry.tier = MemoryTier::long_term;
            ++promoted;
        }
    }
    std::size_t long_count = 0;
    for (const auto& [id, entry] : entries_) {
        if (entry.tier == MemoryTier::long_term)
            ++long_count;
    }
    while (long_count > config_.long_term_capacity) {
        remove_lowest(entries_, MemoryTier::long_term);
        --long_count;
    }

    /* 3: 対局・大会をまたがない短期記憶は消去する。 */
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.tier == MemoryTier::short_term)
            it = entries_.erase(it);
        else
            ++it;
    }
    return promoted;
}

/* {
  "責務": { "find": "識別子から保持中の記憶を返す" },
  "処理": ["1: id で記憶を探す"],
  "引数": { "id": "記憶の識別子" },
  "戻り値": { "entry": "見つかった記憶。無ければ無し" }
} */
std::optional<MemoryEntry> EpisodeMemory::find(const std::uint64_t id) const {
    const auto it = entries_.find(id);
    if (it == entries_.end())
        return std::nullopt;
    return it->second;
}

/* {
  "責務": { "size": "保持中の記憶の件数を返す" },
  "処理": ["1: 全件数を返す（無効化済みを含む）"],
  "引数": {},
  "戻り値": { "count": "保持中の件数" }
} */
std::size_t EpisodeMemory::size() const {
    return entries_.size();
}

} /* namespace kadoka::memory */
