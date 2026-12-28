#include "kadoka/memo/memo_archive.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::memo {

namespace {

// FNV-1a 64bit の初期値と素数（ハッシュの値を全環境で同じにするため固定する）
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

/* {
  "責務": { "feed_bytes": "値の下位から順に、指定バイト数だけハッシュへ取り込む（リトルエンディアン）" },
  "処理": ["値の下位バイトから順に XOR して素数を掛ける"],
  "引数": {
    "hash": "更新するハッシュ",
    "value": "取り込む値",
    "bytes": "取り込むバイト数"
  },
  "戻り値": {},
  "副作用": { "hash": "取り込んだ結果で書き換える" }
} */
void feed_bytes(std::uint64_t& hash, std::uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) {
        // 下位バイトから順に取り込む
        hash ^= (value >> (8 * i)) & 0xFFU;
        hash *= kFnvPrime;
    }
}

/* {
  "責務": { "compute_hash": "抽象化の版と特徴列から FNV-1a 64bit のハッシュを計算する" },
  "処理": ["版を4バイトで取り込む", "特徴数を8バイトで取り込む", "各特徴を4バイトで順に取り込む"],
  "引数": {
    "abstraction_version": "抽象化の版",
    "features": "固定順の特徴列"
  },
  "戻り値": { "hash": "計算したハッシュ" }
} */
std::uint64_t compute_hash(const std::uint32_t abstraction_version, const std::vector<std::uint32_t>& features) {
    std::uint64_t hash = kFnvOffsetBasis;
    feed_bytes(hash, abstraction_version, 4);
    // 特徴数も取り込み、長さの違う列が同じハッシュになるのを避ける
    feed_bytes(hash, static_cast<std::uint64_t>(features.size()), 8);
    for (const std::uint32_t feature : features) {
        feed_bytes(hash, feature, 4);
    }
    return hash;
}

/* {
  "責務": { "validate_record": "archive へ入れる記録が内部契約を満たすかを検証する" },
  "処理": [
    "粗い鍵の特徴列が空でないかを確かめる",
    "粗い鍵のハッシュが版と特徴列から計算したものと一致するかを確かめる",
    "exact_history_key が空でないかを確かめる",
    "novelty が有限かつ0以上かを確かめる",
    "return_successes が return_attempts 以下かを確かめる"
  ],
  "引数": { "record": "検証する記録" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "いずれかの条件を満たさないとき" }
} */
void validate_record(const CellRecord& record) {
    if (record.coarse_key.features.empty()) {
        throw std::invalid_argument("粗い鍵の特徴列が空です");
    }
    if (record.coarse_key.hash != compute_hash(record.coarse_key.abstraction_version, record.coarse_key.features)) {
        throw std::invalid_argument("粗い鍵のハッシュが特徴列と一致しません");
    }
    if (record.exact_history_key.empty()) {
        throw std::invalid_argument("完全な局面と履歴の鍵が空です");
    }
    if (!std::isfinite(record.novelty) || record.novelty < 0.0) {
        throw std::invalid_argument("novelty は0以上の有限値である必要があります");
    }
    if (record.return_successes > record.return_attempts) {
        throw std::invalid_argument("戻りの成功数が試行数を超えています");
    }
}

/* {
  "責務": { "outcome_rank": "経路の結果を成果の順位に変換する。大きいほど成果が良い" },
  "処理": ["enum の順（Loss < Unknown < Draw < Win）をそのまま順位にする"],
  "引数": { "outcome": "経路の結果" },
  "戻り値": { "rank": "成果の順位" }
} */
int outcome_rank(const Outcome outcome) {
    return static_cast<int>(outcome);
}

/* {
  "責務": { "dominates": "better が worse を Pareto 基準で支配するかを判定する" },
  "処理": [
    "到達費用が小さい・成果が大きい・新規性が大きい、の3軸で比べる",
    "全軸で劣らず、かつ少なくとも1軸で優れるときだけ支配とみなす"
  ],
  "引数": {
    "better": "支配する側の代表",
    "worse": "支配される側の代表"
  },
  "戻り値": { "dominated": "better が worse を支配するなら true" },
  "補足": ["軸の順序と比較の向きは #441 の Pareto 基準に従う"]
} */
bool dominates(const CellRecord& better, const CellRecord& worse) {
    const bool no_worse_on_all = better.cost <= worse.cost &&
                                 outcome_rank(better.outcome) >= outcome_rank(worse.outcome) &&
                                 better.novelty >= worse.novelty;
    const bool better_on_some = better.cost < worse.cost ||
                                outcome_rank(better.outcome) > outcome_rank(worse.outcome) ||
                                better.novelty > worse.novelty;
    return no_worse_on_all && better_on_some;
}

/* {
  "責務": { "evicts_before": "容量が一杯のとき、a が b より先に外される（不利である）かを判定する" },
  "処理": [
    "到達費用が大きい方を先に外す",
    "同じなら新規性が小さい方を先に外す",
    "同じなら成果が小さい方を先に外す",
    "同じなら exact_history_key が大きい方を先に外す（順序を決めて結果を再現可能にする）"
  ],
  "引数": {
    "a": "判定する代表",
    "b": "比べる代表"
  },
  "戻り値": { "evicted_first": "a が先に外されるなら true" },
  "補足": ["この優先順は初期規則で、pilot の測定後に見直す（#441）"]
} */
bool evicts_before(const CellRecord& a, const CellRecord& b) {
    if (a.cost != b.cost) {
        return a.cost > b.cost;
    }
    if (a.novelty != b.novelty) {
        return a.novelty < b.novelty;
    }
    if (outcome_rank(a.outcome) != outcome_rank(b.outcome)) {
        return outcome_rank(a.outcome) < outcome_rank(b.outcome);
    }
    return a.exact_history_key > b.exact_history_key;
}

/* {
  "責務": { "merge_into": "同じ exact_history_key の代表へ、訪問と戻りの回数を合算する" },
  "処理": [
    "訪問と戻りの試行・成功の回数を合算する",
    "新しい記録が既存の代表を支配するなら、代表の中身を新しい記録へ置き換える",
    "合算した回数は置き換えた後も保つ"
  ],
  "引数": {
    "rep": "既存の代表（書き換える）",
    "record": "合算する新しい記録"
  },
  "戻り値": {},
  "副作用": { "rep": "回数の合算と、必要なら中身の置き換えを行う" }
} */
void merge_into(CellRecord& rep, const CellRecord& record) {
    const std::uint64_t visits = rep.visits + record.visits;
    const std::uint64_t attempts = rep.return_attempts + record.return_attempts;
    const std::uint64_t successes = rep.return_successes + record.return_successes;
    if (dominates(record, rep)) {
        rep = record;
    }
    rep.visits = visits;
    rep.return_attempts = attempts;
    rep.return_successes = successes;
}

} // namespace

/* {
  "責務": { "make_cell_key": "抽象化の版と特徴列から CellKey を作り、ハッシュを計算する" },
  "処理": ["特徴列が空でないかを検証する", "版と特徴列から FNV-1a 64bit のハッシュを計算する", "CellKey を返す"],
  "引数": {
    "abstraction_version": "抽象化の版",
    "features": "固定順の粗い特徴列（空は不可）"
  },
  "戻り値": { "key": "ハッシュを含む CellKey" },
  "エラー": { "std::invalid_argument": "features が空のとき" }
} */
CellKey make_cell_key(const std::uint32_t abstraction_version, std::vector<std::uint32_t> features) {
    if (features.empty()) {
        throw std::invalid_argument("粗い鍵の特徴列が空です");
    }
    const std::uint64_t hash = compute_hash(abstraction_version, features);
    return CellKey{abstraction_version, std::move(features), hash};
}

/* {
  "責務": { "operator==": "2つの CellKey が同じ版と同じ特徴列かを判定する。ハッシュは比較しない" },
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "equal": "版と特徴列が両方一致するなら true" }
} */
bool operator==(const CellKey& lhs, const CellKey& rhs) {
    return lhs.abstraction_version == rhs.abstraction_version && lhs.features == rhs.features;
}

/* {
  "責務": { "operator<": "CellKey を版、特徴列の順に並べる。archive の写像の順序に使う" },
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "less": "lhs が rhs より前に並ぶなら true" }
} */
bool operator<(const CellKey& lhs, const CellKey& rhs) {
    if (lhs.abstraction_version != rhs.abstraction_version) {
        return lhs.abstraction_version < rhs.abstraction_version;
    }
    return lhs.features < rhs.features;
}

/* {
  "責務": { "MemoArchive": "容量上限を設定して空の archive を作る" },
  "処理": ["上限が0でないか検証する", "空の cell の写像を作る"],
  "引数": {
    "max_cells": "cell の数の上限（1以上）",
    "max_representatives_per_cell": "cell ごとの代表の数の上限（1以上）"
  },
  "エラー": { "std::invalid_argument": "どちらかの上限が0のとき" }
} */
MemoArchive::MemoArchive(const std::size_t max_cells, const std::size_t max_representatives_per_cell)
    : max_cells_(max_cells), max_representatives_(max_representatives_per_cell) {
    if (max_cells_ == 0 || max_representatives_ == 0) {
        throw std::invalid_argument("archive の容量上限は1以上である必要があります");
    }
}

/* {
  "責務": { "insert": "1件の記録を archive へ入れ、結果を返す" },
  "処理": [
    "記録を検証する",
    "同じ cell が無ければ、容量内なら新しい cell を作る",
    "同じ exact_history_key の代表があれば、回数を合算する",
    "既存の代表に支配されていれば拒否する",
    "記録が支配する代表を取り除き、容量内なら加える",
    "容量が一杯なら、最も不利な代表より勝る場合だけ置き換える"
  ],
  "引数": { "record": "入れる記録" },
  "戻り値": { "status": "AddedCell, AddedRepresentative, Merged, Rejected のいずれか" },
  "副作用": { "cells_": "記録に応じて cell と代表を追加・置換・合算する" },
  "エラー": { "std::invalid_argument": "記録の検証に失敗したとき" },
  "補足": ["同じ exact_history_key は同じ粗い鍵の cell に入る前提（粗い鍵は局面から決まる）"]
} */
InsertStatus MemoArchive::insert(const CellRecord& record) {
    validate_record(record);
    const auto identity = std::make_pair(record.source, record.coarse_key);
    const auto found = cells_.find(identity);
    if (found == cells_.end()) {
        // 新しい cell は、cell の数の上限の内側でだけ作る
        if (cells_.size() >= max_cells_) {
            return InsertStatus::Rejected;
        }
        cells_.emplace(identity, std::vector<CellRecord>{record});
        return InsertStatus::AddedCell;
    }

    auto& reps = found->second;
    // 同じ完全な鍵の代表があれば、回数だけ合算する
    for (auto& rep : reps) {
        if (rep.exact_history_key == record.exact_history_key) {
            merge_into(rep, record);
            return InsertStatus::Merged;
        }
    }
    // 既存の代表に支配される記録は採用しない
    for (const auto& rep : reps) {
        if (dominates(rep, record)) {
            return InsertStatus::Rejected;
        }
    }
    // 記録が支配する代表は、Pareto の前線から外す
    reps.erase(
        std::remove_if(reps.begin(), reps.end(), [&record](const CellRecord& rep) { return dominates(record, rep); }),
        reps.end());
    if (reps.size() < max_representatives_) {
        reps.push_back(record);
        return InsertStatus::AddedRepresentative;
    }
    // 容量が一杯のとき、最も不利な代表より勝る場合だけ置き換える
    auto worst = reps.begin();
    for (auto current = reps.begin(); current != reps.end(); ++current) {
        if (evicts_before(*current, *worst)) {
            worst = current;
        }
    }
    if (evicts_before(record, *worst)) {
        return InsertStatus::Rejected;
    }
    *worst = record;
    return InsertStatus::AddedRepresentative;
}

/* {
  "責務": { "find": "source と粗い鍵に対応する cell の代表の一覧を返す" },
  "処理": ["同一性を作る", "cells_ から探す"],
  "引数": {
    "source": "自己生成か外部seedか",
    "key": "粗い鍵"
  },
  "戻り値": { "representatives": "代表の一覧へのポインタ。cell が無ければ nullptr" }
} */
const std::vector<CellRecord>* MemoArchive::find(const CellSource source, const CellKey& key) const {
    const auto found = cells_.find(std::make_pair(source, key));
    return found == cells_.end() ? nullptr : &found->second;
}

/* {
  "責務": { "stats": "cell と代表の数、および複数代表の cell の数を集計する" },
  "処理": ["cells_ を走査して cell 数、代表数、代表を2つ以上持つ cell 数を数える"],
  "戻り値": { "stats": "集計結果" }
} */
ArchiveStats MemoArchive::stats() const {
    ArchiveStats result{0, 0, 0};
    result.cells = cells_.size();
    for (const auto& entry : cells_) {
        result.representatives += entry.second.size();
        if (entry.second.size() >= 2) {
            ++result.multi_representative_cells;
        }
    }
    return result;
}

} // namespace kadoka::memo
