#include "kadoka/archive/position_archive.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::archive {

namespace {

/* {
  "責務": {"require_bucket": "区分値が0以上であることを検査する"},
  "処理": ["1: 負の値なら不正入力として拒否する"],
  "引数": {"name": "区分の名前", "value": "検査する区分値"},
  "戻り値": {},
  "エラー": {"invalid_argument": "valueが負の場合"}
} */
void require_bucket(const char* name, const int value) {
    // 区分は非負の整数として扱い、負の値は要約キーの意味を壊すため拒否する
    if (value < 0)
        throw std::invalid_argument(std::string(name) + " must be non-negative");
}

/* {
  "責務": {"require_origin": "出所の識別子が両方とも空でないことを検査する"},
  "処理": ["1: dataset_id と sample_id の空を拒否する"],
  "引数": {"origin": "検査する出所"},
  "戻り値": {},
  "エラー": {"invalid_argument": "いずれかの識別子が空の場合"}
} */
void require_origin(const SampleOrigin& origin) {
    if (origin.dataset_id.empty() || origin.sample_id.empty())
        throw std::invalid_argument("origin identifiers must be non-empty");
}

/* {
  "責務": {"require_difficulty": "難しさが0以上1以下の有限値であることを検査する"},
  "処理": ["1: 非有限値と範囲外を拒否する"],
  "引数": {"difficulty": "検査する難しさ"},
  "戻り値": {},
  "エラー": {"invalid_argument": "非有限、または0から1の範囲外の場合"}
} */
void require_difficulty(const double difficulty) {
    if (!std::isfinite(difficulty) || difficulty < 0.0 || difficulty > 1.0)
        throw std::invalid_argument("difficulty must be a finite value in [0, 1]");
}

/* {
  "責務": {"priority_of": "集計値から探索優先度を計算する"},
  "処理": ["1: 珍しさ 1 / sqrt(到達回数) を求める", "2: 難しさと珍しさの積を探索回数で割り引く"],
  "引数": {"entry": "集計値（到達回数は1以上）"},
  "戻り値": {"score": "探索優先度"}
} */
double priority_of(const ArchiveEntry& entry) {
    // 珍しさは到達回数が1以上の項目だけに存在するため、0除算にはならない
    const double novelty = 1.0 / std::sqrt(static_cast<double>(entry.reach_count));
    return entry.difficulty * novelty / (1.0 + static_cast<double>(entry.explored_count));
}

/* {
  "責務": {"rank_descending": "項目の一覧を探索優先度の降順に安定整列し、先頭 limit 件のキーを返す"},
  "処理": ["1: 優先度の降順に安定整列する（同点は入力順のまま）", "2: 先頭 limit 件のキーを取り出す"],
  "引数": {"ranked": "整列する項目の一覧（キー順で渡すこと）", "limit": "返す最大件数"},
  "戻り値": {"keys": "選ばれた要約キーの一覧（優先度の高い順）"}
} */
std::vector<std::string> rank_descending(std::vector<const ArchiveEntry*>& ranked, const std::size_t limit) {
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const ArchiveEntry* a, const ArchiveEntry* b) { return priority_of(*a) > priority_of(*b); });

    std::vector<std::string> keys;
    for (std::size_t i = 0; i < ranked.size() && keys.size() < limit; ++i)
        keys.push_back(ranked[i]->key);
    return keys;
}

} // namespace

/* {
  "責務": {"make_summary_key": "局面要約を安定した要約キー文字列へ変換する"},
  "処理": ["1: 各区分が0以上か検査する", "2: 固定の書式 p{ply}-m{material}-k{king}-h{hand} で連結する"],
  "引数": {"summary": "局面の要約"},
  "戻り値": {"key": "要約キー（同じ要約からは常に同じ文字列）"},
  "エラー": {"invalid_argument": "いずれかの区分が負の場合"}
} */
std::string make_summary_key(const PositionSummary& summary) {
    require_bucket("ply_bucket", summary.ply_bucket);
    require_bucket("material_bucket", summary.material_bucket);
    require_bucket("king_danger_bucket", summary.king_danger_bucket);
    require_bucket("hand_bucket", summary.hand_bucket);
    return "p" + std::to_string(summary.ply_bucket) + "-m" + std::to_string(summary.material_bucket) + "-k" +
           std::to_string(summary.king_danger_bucket) + "-h" + std::to_string(summary.hand_bucket);
}

/* {
  "責務": {"observe": "1回の到達観測を要約キー単位で集計する"},
  "処理": [
    "1: 出所と難しさと区分を検査する",
    "2: 要約キーを作る",
    "3: 到達回数を1増やし、難しさは最大値を残す",
    "4: 初めて到達したキーには観測の出所を記録する"
  ],
  "引数": {"observation": "到達観測"},
  "戻り値": {},
  "副作用": {"entries_": "要約キーの集計値を追加または更新する"},
  "エラー": {"invalid_argument": "出所が空、難しさが非有限または範囲外、区分が負の場合"}
} */
void PositionArchive::observe(const PositionObservation& observation) {
    require_origin(observation.origin);
    require_difficulty(observation.difficulty);
    const std::string key = make_summary_key(observation.summary);

    // キーごとに1件の項目を持ち、初めて到達した時に出所を記録する
    auto found = entries_.find(key);
    if (found == entries_.end()) {
        ArchiveEntry created;
        created.key = key;
        created.origin = observation.origin;
        found = entries_.emplace(key, std::move(created)).first;
    }
    ArchiveEntry& entry = found->second;
    entry.reach_count += 1;
    entry.difficulty = std::max(entry.difficulty, observation.difficulty);
}

/* {
  "責務": {"observe_all": "観測の一覧を順に集計する"},
  "処理": ["1: 観測の順に observe を呼ぶ"],
  "引数": {"observations": "到達観測の一覧"},
  "戻り値": {},
  "副作用": {"entries_": "各観測の結果を集計へ反映する"},
  "エラー": {"invalid_argument": "いずれかの観測が observe の条件を満たさない場合（それより前の観測は反映済み）"}
} */
void PositionArchive::observe_all(const std::vector<PositionObservation>& observations) {
    for (const PositionObservation& observation : observations)
        observe(observation);
}

/* {
  "責務": {"novelty": "要約キーの珍しさ（1 / sqrt(到達回数)）を返す"},
  "処理": ["1: キーを検索する", "2: 到達回数から珍しさを計算する"],
  "引数": {"key": "要約キー"},
  "戻り値": {"score": "0より大きく1以下の珍しさ"},
  "エラー": {"out_of_range": "キーが未登録の場合"}
} */
double PositionArchive::novelty(const std::string& key) const {
    const ArchiveEntry& entry = find(key);
    return 1.0 / std::sqrt(static_cast<double>(entry.reach_count));
}

/* {
  "責務": {"priority": "要約キーの探索優先度（difficulty * novelty / (1 + explored_count)）を返す"},
  "処理": ["1: キーを検索する", "2: 難しさ・珍しさ・探索回数から優先度を計算する"],
  "引数": {"key": "要約キー"},
  "戻り値": {"score": "探索優先度"},
  "エラー": {"out_of_range": "キーが未登録の場合"}
} */
double PositionArchive::priority(const std::string& key) const {
    return priority_of(find(key));
}

/* {
  "責務": {"select_frontier": "探索優先度の高い順に要約キーを最大 limit 件選ぶ"},
  "処理": ["1: 全項目をキー順に並べる", "2: 優先度の降順に安定整列する（同点はキーの昇順）", "3: 先頭 limit 件を返す"],
  "引数": {"limit": "選ぶ最大件数（0は空を返す）"},
  "戻り値": {"keys": "選ばれた要約キーの一覧（優先度の高い順）"}
} */
std::vector<std::string> PositionArchive::select_frontier(std::size_t limit) const {
    // entries_ はキー順に並ぶため、安定整列で同点はキーの昇順になる
    std::vector<const ArchiveEntry*> ranked;
    ranked.reserve(entries_.size());
    for (const auto& item : entries_)
        ranked.push_back(&item.second);
    return rank_descending(ranked, limit);
}

/* {
  "責務": {"select_unexplored": "未探索（explored_count が 0）の要約キーを優先度順に最大 limit 件選ぶ"},
  "処理": ["1: explored_count が 0 の項目だけを残す", "2: select_frontier と同じ順で整列して先頭 limit 件を返す"],
  "引数": {"limit": "選ぶ最大件数（0は空を返す）"},
  "戻り値": {"keys": "選ばれた未探索の要約キーの一覧（優先度の高い順）"}
} */
std::vector<std::string> PositionArchive::select_unexplored(std::size_t limit) const {
    std::vector<const ArchiveEntry*> ranked;
    for (const auto& item : entries_) {
        if (item.second.explored_count == 0)
            ranked.push_back(&item.second);
    }
    return rank_descending(ranked, limit);
}

/* {
  "責務": {"mark_explored": "要約キーを1回探索済みとして記録する"},
  "処理": ["1: キーを検索する", "2: 探索回数を1増やす"],
  "引数": {"key": "探索した要約キー"},
  "戻り値": {},
  "副作用": {"entries_": "該当項目の explored_count を1増やす"},
  "エラー": {"out_of_range": "キーが未登録の場合"}
} */
void PositionArchive::mark_explored(const std::string& key) {
    const auto found = entries_.find(key);
    if (found == entries_.end())
        throw std::out_of_range("summary key is not archived: " + key);
    found->second.explored_count += 1;
}

/* {
  "責務": {"find": "要約キーの集計値を読み取り専用で返す"},
  "処理": ["1: キーを検索する", "2: 見つかった項目への参照を返す"],
  "引数": {"key": "要約キー"},
  "戻り値": {"entry": "集計値への参照"},
  "エラー": {"out_of_range": "キーが未登録の場合"}
} */
const ArchiveEntry& PositionArchive::find(const std::string& key) const {
    const auto found = entries_.find(key);
    if (found == entries_.end())
        throw std::out_of_range("summary key is not archived: " + key);
    return found->second;
}

/* {
  "責務": {"size": "登録されている要約キーの数を返す"},
  "処理": ["1: 登録数を返す"],
  "引数": {},
  "戻り値": {"count": "要約キーの数"}
} */
std::size_t PositionArchive::size() const {
    return entries_.size();
}

} // namespace kadoka::archive
