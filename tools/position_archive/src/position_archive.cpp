#include "kadoka/archive/position_archive.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::archive {

namespace {

/* {
  "責務": "is_unit_interval: 値が有限かつ[0,1]の範囲かを判定する",
  "処理": ["1: NaNと無限大を除外する", "2: 0以上1以下かを判定する"],
  "引数": ["value: 判定する値"],
  "戻り値": ["ok: 有効ならtrue"],
  "エラー": [],
  "副作用": []
} */
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "is_non_negative_weight: 重みが有限かつ0以上かを判定する",
  "処理": ["1: NaNと無限大を除外する", "2: 0以上かを判定する"],
  "引数": ["value: 判定する重み"],
  "戻り値": ["ok: 有効ならtrue"],
  "エラー": [],
  "副作用": []
} */
bool is_non_negative_weight(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

/* {
  "責務": "is_valid_sfen: SFENの4欄形式（盤面・手番・持駒・手数）の構文だけを検査する",
  "処理": [
    "1: 空白1個区切りで4欄あることを確認する",
    "2: 各欄が空でないことを確認する",
    "3: 局面の合法性は検査しない（依存: 局面検証API）"
  ],
  "引数": ["sfen: 検査する局面文字列"],
  "戻り値": ["ok: 構文が正しければtrue"],
  "エラー": [],
  "副作用": []
} */
bool is_valid_sfen(const std::string& sfen) {
    std::size_t fields = 0;
    std::size_t start = 0;
    while (start <= sfen.size()) {
        const std::size_t end = sfen.find(' ', start);
        const std::size_t length = (end == std::string::npos ? sfen.size() : end) - start;
        if (length == 0)
            return false;
        ++fields;
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return fields == 4;
}

/* {
  "責務": "validate_policy: archiveの方針が有効な範囲にあるかを検証する",
  "処理": [
    "1: 珍しさの上限は1以上、件数上限は1以上を確認する",
    "2: 閾値は[0,1]、重みは0以上の有限値を確認する"
  ],
  "引数": ["policy: 検証する方針"],
  "戻り値": [],
  "エラー": ["範囲外の値はstd::invalid_argument"],
  "副作用": []
} */
void validate_policy(const ArchivePolicy& policy) {
    if (policy.rare_max_occurrences < 1)
        throw std::invalid_argument("rare_max_occurrences は1以上が必要です");
    if (policy.max_entries < 1)
        throw std::invalid_argument("max_entries は1以上が必要です");
    if (!is_unit_interval(policy.disagreement_threshold) || !is_unit_interval(policy.weakness_threshold))
        throw std::invalid_argument("閾値は[0,1]の有限値が必要です");
    if (!is_non_negative_weight(policy.rarity_weight) || !is_non_negative_weight(policy.disagreement_weight) ||
        !is_non_negative_weight(policy.weakness_weight))
        throw std::invalid_argument("重みは0以上の有限値が必要です");
}

/* {
  "責務": "validate_observation: 観測の局面・出典・値域が有効かを検証する",
  "処理": [
    "1: 局面のSFEN構文を確認する",
    "2: 出典IDが空でないことを確認する",
    "3: 出現回数は1以上、不一致と損失は[0,1]を確認する"
  ],
  "引数": ["observation: 検証する観測"],
  "戻り値": [],
  "エラー": ["無効な値はstd::invalid_argument"],
  "副作用": []
} */
void validate_observation(const ArchiveObservation& observation) {
    if (!is_valid_sfen(observation.position_sfen))
        throw std::invalid_argument("局面はSFENの4欄形式が必要です");
    if (observation.dataset_id.empty() || observation.dataset_revision.empty() || observation.sample_id.empty())
        throw std::invalid_argument("出典のdataset_id、dataset_revision、sample_idは空にできません");
    if (observation.occurrence_count < 1)
        throw std::invalid_argument("occurrence_count は1以上が必要です");
    if (!is_unit_interval(observation.engine_disagreement) || !is_unit_interval(observation.loss_severity))
        throw std::invalid_argument("engine_disagreement と loss_severity は[0,1]の有限値が必要です");
}

/* {
  "責務": "classify: 局面の値から、属するarchiveのフラグを更新する",
  "処理": [
    "1: 出現回数が珍しさの上限以下なら珍しい局面とする",
    "2: 最大不一致が閾値以上なら不一致局面とする",
    "3: 最大損失深刻度が閾値以上なら弱点局面とする"
  ],
  "引数": ["entry: 更新する局面", "policy: 閾値"],
  "戻り値": [],
  "エラー": [],
  "副作用": ["entryの所属フラグを更新する"]
} */
void classify(ArchiveEntry& entry, const ArchivePolicy& policy) {
    entry.rare = entry.occurrence_count <= policy.rare_max_occurrences;
    entry.disagreement = entry.max_engine_disagreement >= policy.disagreement_threshold;
    entry.weakness = entry.max_loss_severity >= policy.weakness_threshold;
}

} // namespace

/* {
  "責務": "PositionArchive: 方針を検証して空のarchiveを作る",
  "処理": ["1: policyを検証する", "2: 空の保存領域を作る"],
  "引数": ["policy: 登録閾値・重み・件数上限"],
  "戻り値": [],
  "エラー": ["閾値・重みが範囲外、または件数上限が0の場合はstd::invalid_argument"],
  "副作用": []
} */
PositionArchive::PositionArchive(ArchivePolicy policy) : policy_(policy) {
    validate_policy(policy_);
}

/* {
  "責務": "add_observation: 1件の観測を検証して保存、または既存局面へ統合する",
  "処理": [
    "1: 観測の局面・出典・値域を検証する",
    "2: 既存の局面なら出現回数を加算し、不一致・損失は最大値を残す",
    "3: 閾値から所属archiveを決め、所属が無ければ保存しない（既存なら削除する）",
    "4: 件数上限を超えたら優先度の最も低い局面を退避する"
  ],
  "引数": ["observation: 出典付きの観測"],
  "戻り値": [],
  "エラー": [
    "局面がSFENの4欄形式でない、出典IDが空、出現回数が0、値が[0,1]外はstd::invalid_argument",
    "出現回数の合計がuint64_tを超える場合はstd::overflow_error"
  ],
  "副作用": ["archiveの内容を変更する"]
} */
void PositionArchive::add_observation(const ArchiveObservation& observation) {
    validate_observation(observation);

    ArchiveEntry merged;
    const auto found = entries_.find(observation.position_sfen);
    if (found != entries_.end()) {
        merged = found->second;
    } else {
        merged.position_sfen = observation.position_sfen;
        merged.dataset_id = observation.dataset_id;
        merged.dataset_revision = observation.dataset_revision;
        merged.sample_id = observation.sample_id;
    }

    const std::uint64_t limit = std::numeric_limits<std::uint64_t>::max();
    if (observation.occurrence_count > limit - merged.occurrence_count)
        throw std::overflow_error("出現回数の合計がuint64_tを超えます");
    merged.occurrence_count += observation.occurrence_count;
    merged.max_engine_disagreement = std::max(merged.max_engine_disagreement, observation.engine_disagreement);
    merged.max_loss_severity = std::max(merged.max_loss_severity, observation.loss_severity);
    classify(merged, policy_);

    if (!merged.rare && !merged.disagreement && !merged.weakness) {
        if (found != entries_.end())
            entries_.erase(found);
        return;
    }
    const std::string key = merged.position_sfen;
    entries_.insert_or_assign(key, std::move(merged));
    enforce_capacity();
}

/* {
  "責務": "record_rollout: 起点局面からbranch rolloutを1回行ったことを記録し、新規性を下げる",
  "処理": ["1: 局面を探す", "2: 見つかれば rollout_count を1増やす"],
  "引数": ["position_sfen: rollout元の局面"],
  "戻り値": ["recorded: 記録できたらtrue。局面が無い（未登録または退避済み）ならfalse"],
  "エラー": [],
  "副作用": ["該当局面のrollout_countを変更する"]
} */
bool PositionArchive::record_rollout(const std::string& position_sfen) {
    const auto found = entries_.find(position_sfen);
    if (found == entries_.end())
        return false;
    ++found->second.rollout_count;
    return true;
}

/* {
  "責務": "priority: 保存済み局面の優先度（新規性×各根拠の重み付き和）を返す",
  "処理": [
    "1: 新規性を 1 / sqrt(1 + rollout_count) で求める",
    "2: 珍しさを 1 / sqrt(occurrence_count) で求める",
    "3: 珍しさ・不一致・弱点の重み付き和に新規性を掛ける"
  ],
  "引数": ["entry: 評価する保存済み局面"],
  "戻り値": ["priority: 0以上の優先度。重みが全て0なら0"],
  "エラー": [],
  "副作用": []
} */
double PositionArchive::priority(const ArchiveEntry& entry) const {
    const double novelty = 1.0 / std::sqrt(1.0 + static_cast<double>(entry.rollout_count));
    const double rarity = 1.0 / std::sqrt(static_cast<double>(entry.occurrence_count));
    const double weighted = policy_.rarity_weight * rarity +
                            policy_.disagreement_weight * entry.max_engine_disagreement +
                            policy_.weakness_weight * entry.max_loss_severity;
    return novelty * weighted;
}

/* {
  "責務": "find: 局面SFENから保存済みの局面を探す",
  "処理": ["1: 辞書から局面を探す"],
  "引数": ["position_sfen: 探す局面"],
  "戻り値": ["entry: 見つかった局面へのポインタ。無ければnullptr"],
  "エラー": [],
  "副作用": []
} */
const ArchiveEntry* PositionArchive::find(const std::string& position_sfen) const {
    const auto found = entries_.find(position_sfen);
    return found == entries_.end() ? nullptr : &found->second;
}

/* {
  "責務": "entries_in: 指定したarchiveに属する局面を辞書順で返す",
  "処理": ["1: 保存済み局面を辞書順に走査する", "2: 指定archiveの所属フラグが立つ局面を集める"],
  "引数": ["kind: 取り出すarchiveの種類"],
  "戻り値": ["entries: 指定archiveに属する局面の写し"],
  "エラー": [],
  "副作用": []
} */
std::vector<ArchiveEntry> PositionArchive::entries_in(const ArchiveKind kind) const {
    std::vector<ArchiveEntry> result;
    for (const auto& item : entries_) {
        const ArchiveEntry& entry = item.second;
        bool member = false;
        switch (kind) {
        case ArchiveKind::rare_position:
            member = entry.rare;
            break;
        case ArchiveKind::disagreement_position:
            member = entry.disagreement;
            break;
        case ArchiveKind::historical_weakness:
            member = entry.weakness;
            break;
        }
        if (member)
            result.push_back(entry);
    }
    return result;
}

/* {
  "責務": "select_branch_roots: 優先度の高い局面を、branch rolloutの起点として上位から選ぶ",
  "処理": [
    "1: 全保存済み局面の優先度を求める",
    "2: 優先度の降順、同点は辞書順で並べる",
    "3: 先頭からcount件を返す"
  ],
  "引数": ["count: 選ぶ起点の最大数。0なら空"],
  "戻り値": ["roots: 起点の一覧。保存数が足りなければ全件"],
  "エラー": [],
  "副作用": ["保存内容は変更しない"]
} */
std::vector<BranchRoot> PositionArchive::select_branch_roots(const std::size_t count) const {
    std::vector<BranchRoot> roots;
    roots.reserve(entries_.size());
    for (const auto& item : entries_) {
        const ArchiveEntry& entry = item.second;
        roots.push_back(BranchRoot{entry.position_sfen, priority(entry), entry.rollout_count});
    }
    /* 辞書順の走査結果を安定ソートするため、同点は辞書順で並ぶ。 */
    std::stable_sort(roots.begin(), roots.end(),
                     [](const BranchRoot& lhs, const BranchRoot& rhs) { return lhs.priority > rhs.priority; });
    if (roots.size() > count)
        roots.resize(count);
    return roots;
}

/* {
  "責務": "size: 保存済み局面の件数を返す",
  "処理": ["1: 保存領域の件数を返す"],
  "引数": [],
  "戻り値": ["size: 保存済み局面数"],
  "エラー": [],
  "副作用": []
} */
std::size_t PositionArchive::size() const {
    return entries_.size();
}

/* {
  "責務": "enforce_capacity: 件数上限を超えた分だけ、優先度の低い局面を退避する",
  "処理": ["1: 件数が上限以下なら何もしない", "2: 優先度が最も低い局面を1件ずつ削除する。同点は辞書順で先頭の局面"],
  "引数": [],
  "戻り値": [],
  "エラー": [],
  "副作用": ["保存領域から局面を削除する"]
} */
void PositionArchive::enforce_capacity() {
    while (entries_.size() > policy_.max_entries) {
        auto lowest = entries_.begin();
        double lowest_priority = priority(lowest->second);
        for (auto it = std::next(entries_.begin()); it != entries_.end(); ++it) {
            const double current = priority(it->second);
            if (current < lowest_priority) {
                lowest = it;
                lowest_priority = current;
            }
        }
        entries_.erase(lowest);
    }
}

/* {
  "責務": "plan_branch_rollouts: 起点ごとにbranch rollout依頼を作る",
  "処理": [
    "1: depthとbranch_countが1以上か検証する",
    "2: 起点ごとに依頼を1件作る"
  ],
  "引数": [
    "roots: 起点局面の一覧",
    "depth: 起点からの最大手数（1以上）",
    "branch_count: 起点から派生させる対局数（1以上）"
  ],
  "戻り値": ["requests: 起点の順序を保った依頼一覧"],
  "エラー": ["depthまたはbranch_countが0の場合はstd::invalid_argument"],
  "副作用": []
} */
std::vector<BranchRolloutRequest> plan_branch_rollouts(std::span<const BranchRoot> roots, const std::size_t depth,
                                                       const std::size_t branch_count) {
    if (depth < 1)
        throw std::invalid_argument("depth は1以上が必要です");
    if (branch_count < 1)
        throw std::invalid_argument("branch_count は1以上が必要です");
    std::vector<BranchRolloutRequest> requests;
    requests.reserve(roots.size());
    for (const auto& root : roots)
        requests.push_back(BranchRolloutRequest{root.position_sfen, depth, branch_count});
    return requests;
}

} /* namespace kadoka::archive */
