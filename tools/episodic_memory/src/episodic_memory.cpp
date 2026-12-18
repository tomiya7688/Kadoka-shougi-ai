#include "kadoka/episodic/episodic_memory.hpp"

#include "kadoka/episodic/similarity.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::episodic {

namespace {

// {
//   責務: [require: 条件が偽なら形式違反として例外を投げる],
//   処理: [1: 条件を確認する] [2: 偽なら std::invalid_argument を投げる],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: [なし],
//   エラー: [条件が偽なら std::invalid_argument]
// }
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

// {
//   責務: [in_unit_range: 値が有限で [lo, hi] にあるかを返す],
//   処理: [1: 有限性を確認する] [2: 範囲を確認する],
//   引数: [value: 検査する値] [lo: 下限] [hi: 上限],
//   戻り値: [範囲内なら true],
//   補足: [副作用なし]
// }
bool in_unit_range(double value, double lo, double hi) {
    return std::isfinite(value) && value >= lo && value <= hi;
}

// {
//   責務: [normalized_embedding: 埋め込みを有限性と非零を検査したうえで単位長へ正規化する],
//   処理: [1: 各要素の有限性を確認する] [2: 長さを求める] [3: 長さで割る],
//   引数: [embedding: 元の埋め込み] [dim: 期待する次元],
//   戻り値: [単位長の埋め込み],
//   副作用: [なし],
//   エラー: [次元違い・非有限・零ベクトルは std::invalid_argument]
// }
std::vector<float> normalized_embedding(const std::vector<float>& embedding, std::size_t dim) {
    require(embedding.size() == dim, "埋め込みの次元が記憶の次元と一致しません");
    double sum_sq = 0.0;
    for (const float v : embedding) {
        require(std::isfinite(v), "埋め込みに有限でない値があります");
        sum_sq += static_cast<double>(v) * static_cast<double>(v);
    }
    require(sum_sq > 0.0, "零ベクトルの埋め込みは使えません");
    const double norm = std::sqrt(sum_sq);
    std::vector<float> out(embedding.size());
    for (std::size_t i = 0; i < embedding.size(); ++i) {
        out[i] = static_cast<float>(embedding[i] / norm);
    }
    return out;
}

// {
//   責務: [validate_entry: 経験の形式（ゲーム・合法手・着手・結果・信頼度・重要度）を検査する],
//   処理: [
//     1: ゲーム名が空でないことを確認する,
//     2: 合法手が空でなく昇順・重複なしであることを確認する,
//     3: 着手が合法手に含まれることを確認する,
//     4: 結果・信頼度・重要度の範囲を確認する
//   ],
//   引数: [entry: 検査する経験],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [形式違反は std::invalid_argument]
// }
void validate_entry(const MemoryEntry& entry) {
    require(!entry.game.empty(), "ゲーム名が空です");
    require(!entry.legal_actions.empty(), "合法手が空です");
    for (std::size_t i = 1; i < entry.legal_actions.size(); ++i) {
        require(entry.legal_actions[i - 1] < entry.legal_actions[i], "合法手は昇順で重複がないこと");
    }
    require(std::binary_search(entry.legal_actions.begin(), entry.legal_actions.end(), entry.played_action),
            "着手が合法手に含まれていません");
    require(in_unit_range(entry.result, -1.0, 1.0), "結果は [-1, 1] の有限値");
    require(in_unit_range(entry.confidence, 0.0, 1.0), "信頼度は [0, 1] の有限値");
    require(in_unit_range(entry.importance, 0.0, 1.0), "重要度は [0, 1] の有限値");
    require(entry.schema_version >= 1, "形式版は1以上");
}

} // namespace

// {
//   責務: [EpisodicMemoryStore: 埋め込み次元を固定して空の記憶を作る],
//   処理: [1: 次元が正であることを確認する] [2: 次元を保存する],
//   引数: [embedding_dim: 埋め込みの次元],
//   戻り値: [なし],
//   エラー: [0 は std::invalid_argument]
// }
EpisodicMemoryStore::EpisodicMemoryStore(std::size_t embedding_dim) : dim_(embedding_dim) {
    require(embedding_dim > 0, "埋め込み次元は1以上");
}

// {
//   責務: [add: 経験を検証して保存し、番号を返す],
//   処理: [
//     1: 形式を検証する,
//     2: 埋め込みを単位長へ正規化する,
//     3: 同じゲーム・局面・着手の経験があれば重要度の高い方を残す,
//     4: 新規なら番号を付けて末尾へ追加する
//   ],
//   引数: [entry: 追加する経験],
//   戻り値: [保存された経験の番号],
//   副作用: [内部の一覧と索引を更新する],
//   エラー: [形式違反は std::invalid_argument]
// }
std::uint64_t EpisodicMemoryStore::add(MemoryEntry entry) {
    validate_entry(entry);
    entry.embedding = normalized_embedding(entry.embedding, dim_);

    const auto key = std::make_tuple(entry.game, entry.state_key, entry.played_action);
    const auto duplicate = duplicate_index_.find(key);
    if (duplicate != duplicate_index_.end()) {
        const std::uint64_t existing_id = duplicate->second;
        const std::size_t row = id_row_.at(existing_id);
        if (entry.importance > entries_[row].importance) {
            // 利用実績は既存の経験から引き継ぎ、内容だけを重要度の高い版へ置き換える。
            entry.id = existing_id;
            entry.uses = entries_[row].uses;
            entry.helpful = entries_[row].helpful;
            entry.harmful = entries_[row].harmful;
            entries_[row] = std::move(entry);
            std::copy(entries_[row].embedding.begin(), entries_[row].embedding.end(),
                      matrix_.begin() + static_cast<std::ptrdiff_t>(row * dim_));
        }
        return existing_id;
    }

    entry.id = next_id_++;
    const std::size_t row = entries_.size();
    const std::uint64_t id = entry.id;
    const std::uint64_t state_key = entry.state_key;
    matrix_.insert(matrix_.end(), entry.embedding.begin(), entry.embedding.end());
    entries_.push_back(std::move(entry));
    state_index_[state_key].push_back(id);
    id_row_[id] = row;
    duplicate_index_[key] = id;
    return id;
}

// {
//   責務: [exact_lookup: 同じ局面の経験を完全一致で返す],
//   処理: [1: 局面ハッシュの索引から番号を集める],
//   引数: [state_key: 局面ハッシュ],
//   戻り値: [該当する経験の番号（追加順）。無ければ空],
//   副作用: [なし]
// }
std::vector<std::uint64_t> EpisodicMemoryStore::exact_lookup(std::uint64_t state_key) const {
    const auto found = state_index_.find(state_key);
    if (found == state_index_.end()) {
        return {};
    }
    return found->second;
}

// {
//   責務: [semantic_search: 問い合わせ埋め込みに近い経験を、フィルタを通して上位k件返す],
//   処理: [
//     1: 問い合わせを検証して単位長にする,
//     2: フィルタに合う経験について内積（コサイン類似度）を求める,
//     3: 下限未満を除き、類似度の高い順（同点は番号の小さい順）に上位k件を選ぶ
//   ],
//   引数: [query: 問い合わせ埋め込み] [k: 件数の上限] [filter: 検索条件],
//   戻り値: [検索結果。空indexや該当なしなら空],
//   副作用: [なし],
//   エラー: [次元違い・非有限・零ベクトルは std::invalid_argument]
// }
std::vector<SearchHit> EpisodicMemoryStore::semantic_search(const std::vector<float>& query, std::size_t k,
                                                            const RetrievalFilter& filter) const {
    const std::vector<float> q = normalized_embedding(query, dim_);
    if (k == 0 || entries_.empty()) {
        return {};
    }

    std::vector<SearchHit> hits;
    for (std::size_t row = 0; row < entries_.size(); ++row) {
        const MemoryEntry& entry = entries_[row];
        if (!filter.game.empty() && entry.game != filter.game) {
            continue;
        }
        if (entry.visibility == Visibility::PrivateOnly && !filter.include_private) {
            continue;
        }
        if (filter.has_exclude && entry.parent_game_id == filter.exclude_parent_game_id) {
            continue;
        }
        const double similarity = static_cast<double>(dot_product(q.data(), matrix_.data() + row * dim_, dim_));
        if (similarity < filter.min_similarity) {
            continue;
        }
        hits.push_back(SearchHit{entry.id, similarity});
    }

    const auto better = [](const SearchHit& a, const SearchHit& b) {
        if (a.similarity != b.similarity) {
            return a.similarity > b.similarity;
        }
        return a.id < b.id;
    };
    const std::size_t keep = std::min(k, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(keep), hits.end(), better);
    hits.resize(keep);
    return hits;
}

// {
//   責務: [find: 番号から経験を参照する],
//   処理: [1: 番号の索引を引く],
//   引数: [id: 経験の番号],
//   戻り値: [経験へのポインタ。無ければ nullptr],
//   副作用: [なし]
// }
const MemoryEntry* EpisodicMemoryStore::find(std::uint64_t id) const {
    const auto found = id_row_.find(id);
    if (found == id_row_.end()) {
        return nullptr;
    }
    return &entries_[found->second];
}

// {
//   責務: [record_outcome: 検索された経験が有益・有害・中立だったかを記録する],
//   処理: [1: 番号と結果を検証する] [2: uses を加算する] [3: 有益・有害の回数を加算する],
//   引数: [id: 経験の番号] [outcome: 0=中立, 1=有益, 2=有害],
//   戻り値: [なし],
//   副作用: [経験の利用実績を更新する],
//   エラー: [未知の番号は std::out_of_range、未知の結果は std::invalid_argument]
// }
void EpisodicMemoryStore::record_outcome(std::uint64_t id, int outcome) {
    require(outcome == 0 || outcome == 1 || outcome == 2, "outcome は 0, 1, 2 のいずれか");
    const auto found = id_row_.find(id);
    if (found == id_row_.end()) {
        throw std::out_of_range("未知の経験番号です");
    }
    MemoryEntry& entry = entries_[found->second];
    entry.uses += 1;
    if (outcome == 1) {
        entry.helpful += 1;
    } else if (outcome == 2) {
        entry.harmful += 1;
    }
}

// {
//   責務: [harmful_rate: 有益・有害の判定があった検索のうち、有害だった割合を返す],
//   処理: [1: 全経験の helpful と harmful を合計する] [2: harmful / (helpful + harmful) を求める],
//   引数: [],
//   戻り値: [有害率 [0, 1]。判定が無ければ 0],
//   副作用: [なし]
// }
double EpisodicMemoryStore::harmful_rate() const {
    std::uint64_t helpful = 0;
    std::uint64_t harmful = 0;
    for (const MemoryEntry& entry : entries_) {
        helpful += entry.helpful;
        harmful += entry.harmful;
    }
    const std::uint64_t judged = helpful + harmful;
    if (judged == 0) {
        return 0.0;
    }
    return static_cast<double>(harmful) / static_cast<double>(judged);
}

// {
//   責務: [prune: 上限を超えた分を、利用価値の低い順に削除する],
//   処理: [
//     1: 利用価値 = (有益+1)/(判定+2) * 重要度 を求める（ラプラス平滑化）,
//     2: 価値の低い順（同点は番号の大きい順）に超過分を選ぶ,
//     3: 選んだ経験を削除し、索引を作り直す
//   ],
//   引数: [max_entries: 残す件数の上限],
//   戻り値: [削除した件数],
//   副作用: [経験を削除する],
//   補足: [判定が無い経験は有益率 1/2 として扱う]
// }
std::size_t EpisodicMemoryStore::prune(std::size_t max_entries) {
    if (entries_.size() <= max_entries) {
        return 0;
    }
    const std::size_t remove_count = entries_.size() - max_entries;

    std::vector<std::size_t> order(entries_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    const auto value_of = [this](std::size_t row) {
        const MemoryEntry& e = entries_[row];
        const double judged = static_cast<double>(e.helpful) + static_cast<double>(e.harmful);
        const double helpful_ratio = (static_cast<double>(e.helpful) + 1.0) / (judged + 2.0);
        return helpful_ratio * e.importance;
    };
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const double va = value_of(a);
        const double vb = value_of(b);
        if (va != vb) {
            return va < vb;
        }
        return entries_[a].id > entries_[b].id;
    });

    std::vector<bool> remove(entries_.size(), false);
    for (std::size_t i = 0; i < remove_count; ++i) {
        remove[order[i]] = true;
    }
    std::vector<MemoryEntry> kept;
    kept.reserve(max_entries);
    for (std::size_t row = 0; row < entries_.size(); ++row) {
        if (!remove[row]) {
            kept.push_back(std::move(entries_[row]));
        }
    }
    entries_ = std::move(kept);
    rebuild_indexes();
    return remove_count;
}

// {
//   責務: [migrate: 埋め込みを新しい次元・版へ移行する],
//   処理: [
//     1: 全経験を reembed で再埋め込みし、新しい次元と有限性を検証して単位長へ正規化する（失敗時は何も変えない）,
//     2: 結果を各経験へ反映し、版番号と次元を更新する,
//     3: 連続配置と索引を作り直す
//   ],
//   引数: [new_dim: 新しい次元] [new_model_version: 移行後の版] [reembed: 経験から新しい埋め込みを作る関数],
//   戻り値: [移行した件数],
//   副作用: [埋め込み・次元・版を変更する],
//   エラー: [形式違反は std::invalid_argument。その場合は内部状態を変えない]
// }
std::size_t EpisodicMemoryStore::migrate(std::size_t new_dim, std::uint32_t new_model_version,
                                         const std::function<std::vector<float>(const MemoryEntry&)>& reembed) {
    require(new_dim > 0, "移行先の次元は1以上");
    require(static_cast<bool>(reembed), "再埋め込み関数が必要です");

    std::vector<std::vector<float>> next;
    next.reserve(entries_.size());
    for (const MemoryEntry& entry : entries_) {
        next.push_back(normalized_embedding(reembed(entry), new_dim));
    }

    for (std::size_t row = 0; row < entries_.size(); ++row) {
        entries_[row].embedding = std::move(next[row]);
        entries_[row].model_version = new_model_version;
    }
    dim_ = new_dim;
    rebuild_indexes();
    return entries_.size();
}

// {
//   責務: [size: 保存中の経験数を返す],
//   処理: [1: 一覧の長さを返す],
//   引数: [],
//   戻り値: [経験数],
//   副作用: [なし]
// }
std::size_t EpisodicMemoryStore::size() const {
    return entries_.size();
}

// {
//   責務: [dim: 埋め込み次元を返す],
//   処理: [1: 保存された次元を返す],
//   引数: [],
//   戻り値: [埋め込み次元],
//   副作用: [なし]
// }
std::size_t EpisodicMemoryStore::dim() const {
    return dim_;
}

// {
//   責務: [rebuild_indexes: 一覧から連続配置と3種の索引を作り直す],
//   処理: [1: 埋め込みを連続配置へ詰める] [2: 局面・番号・重複の索引を作る],
//   引数: [],
//   戻り値: [なし],
//   副作用: [matrix_・state_index_・id_row_・duplicate_index_ を置き換える]
// }
void EpisodicMemoryStore::rebuild_indexes() {
    matrix_.clear();
    matrix_.reserve(entries_.size() * dim_);
    state_index_.clear();
    id_row_.clear();
    duplicate_index_.clear();
    for (std::size_t row = 0; row < entries_.size(); ++row) {
        const MemoryEntry& entry = entries_[row];
        matrix_.insert(matrix_.end(), entry.embedding.begin(), entry.embedding.end());
        state_index_[entry.state_key].push_back(entry.id);
        id_row_[entry.id] = row;
        duplicate_index_[std::make_tuple(entry.game, entry.state_key, entry.played_action)] = entry.id;
    }
}

// {
//   責務: [plan_retrieval: 残り時間と索引の状態から、検索を全量・縮小・省略のどれにするか決める],
//   処理: [
//     1: 索引が無ければ省略する,
//     2: 残り時間が無ければ省略する,
//     3: 経過が締切の半分を超えたら件数を半分にする,
//     4: それ以外は全量で検索する
//   ],
//   引数: [budget: 予算] [full_top_k: 全量時の件数（1以上）],
//   戻り値: [検索計画],
//   副作用: [なし],
//   エラー: [締切・経過が有限でない、または負の場合は std::invalid_argument]
// }
RetrievalPlan plan_retrieval(const RetrievalBudget& budget, std::size_t full_top_k) {
    require(full_top_k > 0, "全量の件数は1以上");
    require(std::isfinite(budget.deadline_ms) && budget.deadline_ms >= 0.0, "締切は0以上の有限値");
    require(std::isfinite(budget.elapsed_ms) && budget.elapsed_ms >= 0.0, "経過は0以上の有限値");

    if (!budget.index_available) {
        return RetrievalPlan{false, 0, "no_index"};
    }
    const double remaining = budget.deadline_ms - budget.elapsed_ms;
    if (remaining <= 0.0) {
        return RetrievalPlan{false, 0, "deadline"};
    }
    if (budget.elapsed_ms > budget.deadline_ms / 2.0) {
        return RetrievalPlan{true, std::max<std::size_t>(1, full_top_k / 2), "reduced"};
    }
    return RetrievalPlan{true, full_top_k, "full"};
}

// {
//   責務: [validate_retrieval: 検索された1件が現局面へ適用できるかを検証する],
//   処理: [
//     1: 閾値の範囲を検証する,
//     2: 類似度を閾値との比で根拠へ変換する,
//     3: 着手が現局面の合法手か確認する,
//     4: 版の差から古さの係数 1/(1 + 差/半減期) を求める,
//     5: 根拠・合法性・古さ・経験の信頼度を掛けて適用可能性を得る,
//     6: 類似度が閾値以上かつ適用可能性が閾値以上なら採用する
//   ],
//   引数: [entry: 検索された経験] [similarity: コサイン類似度] [current_legal: 現局面の合法手] [current_model_version: 現在の版] [config: 閾値],
//   戻り値: [検証結果],
//   副作用: [なし],
//   エラー: [閾値・類似度が範囲外なら std::invalid_argument]
// }
ValidationResult validate_retrieval(const MemoryEntry& entry, double similarity,
                                    const std::vector<std::uint32_t>& current_legal,
                                    std::uint32_t current_model_version, const ValidatorConfig& config) {
    require(in_unit_range(similarity, -1.0, 1.0), "類似度は [-1, 1] の有限値");
    require(in_unit_range(config.min_similarity, -1.0, 1.0) && config.min_similarity < 1.0,
            "類似度の閾値は [-1, 1) の有限値");
    require(in_unit_range(config.min_applicability, 0.0, 1.0), "適用可能性の閾値は [0, 1]");
    require(std::isfinite(config.staleness_half_life_versions) && config.staleness_half_life_versions > 0.0,
            "古さの半減期は正の有限値");

    ValidationResult result;
    const double margin = (similarity - config.min_similarity) / (1.0 - config.min_similarity);
    result.similarity_confidence = std::clamp(margin, 0.0, 1.0);
    result.legal_compatible =
        std::find(current_legal.begin(), current_legal.end(), entry.played_action) != current_legal.end();
    const std::uint32_t age =
        current_model_version > entry.model_version ? current_model_version - entry.model_version : 0;
    result.staleness = 1.0 / (1.0 + static_cast<double>(age) / config.staleness_half_life_versions);
    result.applicability =
        result.similarity_confidence * (result.legal_compatible ? 1.0 : 0.0) * result.staleness * entry.confidence;
    result.accepted = similarity >= config.min_similarity && result.legal_compatible &&
                      result.applicability >= config.min_applicability;
    return result;
}

// {
//   責務: [fuse_memory: 基本評価と検証済みの経験を融合し、使えない時は基本評価へ即座に戻す],
//   処理: [
//     1: 基本評価の長さを検証する,
//     2: 基本評価の policy が有限・非負・合計1かを確認し、違えば基本評価を返す,
//     3: 採用経験が無ければ基本評価を返す,
//     4: 適用可能性を重みとして着手ごとの prior と結果の加重平均を作る,
//     5: W = max_weight * min(1, 重みの合計) を求め、policy と value を線形に混ぜる
//   ],
//   引数: [base: 基本評価] [accepted: 検証済みの経験] [config: 融合の上限],
//   戻り値: [融合結果],
//   副作用: [なし],
//   エラー: [長さ違い・範囲外・合法手に無い着手は std::invalid_argument]
// }
FusionOutcome fuse_memory(const BaseEvaluation& base, const std::vector<AcceptedMemory>& accepted,
                          const FusionConfig& config) {
    require(base.legal_actions.size() == base.policy.size(), "基本評価の長さが一致しません");
    require(in_unit_range(config.max_weight, 0.0, 1.0), "融合の上限は [0, 1]");
    require(std::isfinite(base.value) && base.value >= -1.0 && base.value <= 1.0, "基本評価の値は [-1, 1]");

    FusionOutcome out;
    out.policy = base.policy;
    out.value = base.value;

    double policy_sum = 0.0;
    bool policy_valid = !base.policy.empty();
    for (const double p : base.policy) {
        if (!std::isfinite(p) || p < 0.0) {
            policy_valid = false;
        }
        policy_sum += p;
    }
    if (!policy_valid || std::abs(policy_sum - 1.0) > 1e-6) {
        out.fallback_reason = "base_invalid";
        return out;
    }
    if (accepted.empty()) {
        out.fallback_reason = "no_valid_memory";
        return out;
    }

    std::vector<double> prior(base.policy.size(), 0.0);
    double weight_sum = 0.0;
    double weighted_result = 0.0;
    for (const AcceptedMemory& memory : accepted) {
        require(in_unit_range(memory.applicability, 0.0, 1.0), "適用可能性は [0, 1]");
        require(in_unit_range(memory.result, -1.0, 1.0), "経験の結果は [-1, 1]");
        const auto found = std::find(base.legal_actions.begin(), base.legal_actions.end(), memory.action);
        require(found != base.legal_actions.end(), "経験の着手が合法手に含まれていません");
        const auto index = static_cast<std::size_t>(found - base.legal_actions.begin());
        prior[index] += memory.applicability;
        weight_sum += memory.applicability;
        weighted_result += memory.applicability * memory.result;
    }
    if (weight_sum <= 0.0) {
        out.fallback_reason = "no_valid_memory";
        return out;
    }

    for (double& p : prior) {
        p /= weight_sum;
    }
    const double w = config.max_weight * std::min(1.0, weight_sum);
    for (std::size_t i = 0; i < out.policy.size(); ++i) {
        out.policy[i] = (1.0 - w) * base.policy[i] + w * prior[i];
    }
    out.value = (1.0 - w) * base.value + w * (weighted_result / weight_sum);
    out.used_memory = true;
    return out;
}

// {
//   責務: [compute_importance: 保存価値を新奇性・重大さ・不確実性・未被覆・冗長の重み和で求める],
//   処理: [
//     1: 各要素の範囲を検証する,
//     2: 新奇性・重大さ・不確実性・未被覆に重みをかける（重み合計 1.0）,
//     3: 冗長度に 0.4 をかけて減点する,
//     4: [0, 1] に収める
//   ],
//   引数: [inputs: 要素（すべて [0, 1]）],
//   戻り値: [保存価値 [0, 1]],
//   副作用: [なし],
//   エラー: [範囲外・非有限は std::invalid_argument]
// }
double compute_importance(const ImportanceInputs& inputs) {
    require(in_unit_range(inputs.novelty, 0.0, 1.0), "新奇性は [0, 1]");
    require(in_unit_range(inputs.severity, 0.0, 1.0), "重大さは [0, 1]");
    require(in_unit_range(inputs.uncertainty, 0.0, 1.0), "不確実性は [0, 1]");
    require(in_unit_range(inputs.coverage, 0.0, 1.0), "被覆度は [0, 1]");
    require(in_unit_range(inputs.redundancy, 0.0, 1.0), "冗長度は [0, 1]");

    // 重みは初期値の提案。実測による定義は #498 で行う。
    const double score = 0.30 * inputs.novelty + 0.25 * inputs.severity + 0.20 * inputs.uncertainty +
                         0.25 * (1.0 - inputs.coverage) - 0.40 * inputs.redundancy;
    return std::clamp(score, 0.0, 1.0);
}

} // namespace kadoka::episodic
