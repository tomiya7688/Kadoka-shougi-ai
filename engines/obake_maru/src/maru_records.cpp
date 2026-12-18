#include "kadoka/obake_maru/maru_records.hpp"

#include "kadoka/obake_maru/maru_thought_trace.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <stdexcept>

namespace kadoka::shogi::obake_maru {
namespace {

/*
{
  "責務": { "dataset_kind_name": "データ種別の安定した名前を返す" },
  "引数": { "kind": "データ種別" },
  "戻り値": { "name": "raw_maru または relabeled_derived" }
}
*/
std::string dataset_kind_name(MaruDatasetKind kind) {
    return kind == MaruDatasetKind::RawMaru ? "raw_maru" : "relabeled_derived";
}

/*
{
  "責務": { "rank_by_score": "得点の高い順に、各候補の順位（1 始まり）を返す" },
  "処理": ["添字を得点の高い順に並べる（同点は添字の小さい方を先）", "並び順を順位へ直す"],
  "引数": { "scores": "候補ごとの得点（入力の順）" },
  "戻り値": { "ranks": "入力の各添字に対応する順位" }
}
*/
std::vector<std::uint32_t> rank_by_score(const std::vector<double>& scores) {
    std::vector<std::size_t> order(scores.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t lhs, std::size_t rhs) { return scores[lhs] > scores[rhs]; });
    std::vector<std::uint32_t> ranks(scores.size(), 0);
    for (std::size_t position = 0; position < order.size(); ++position) {
        ranks[order[position]] = static_cast<std::uint32_t>(position + 1);
    }
    return ranks;
}

} // namespace

/*
{
  "責務": { "to_json_line": "拒否記録を 1 行の JSON 文字列にする" },
  "処理": ["各項目を決まった順で JSON にする", "文字列は escape する"],
  "引数": { "record": "書き出す拒否記録" },
  "戻り値": { "line": "改行を含まない 1 行の JSON 文字列" }
}
*/
std::string to_json_line(const MaruRejectedActionRecord& record) {
    std::string out = "{\"kind\":\"maru_rejected_action\"";
    out += ",\"dataset_kind\":\"" + dataset_kind_name(record.dataset_kind) + "\"";
    out += ",\"game_ref\":\"" + json_escape(record.game_ref) + "\"";
    out += ",\"ply\":" + std::to_string(record.ply);
    out += ",\"observation_sfen\":\"" + json_escape(record.observation_sfen) + "\"";
    out += ",\"proposed_usi\":\"" + json_escape(record.proposed_usi) + "\"";
    out += std::string(",\"accepted\":") + (record.accepted ? "true" : "false");
    out += ",\"rejection_category\":\"" + json_escape(record.rejection_category) + "\"";
    out += ",\"retry_index\":" + std::to_string(record.retry_index);
    out += ",\"provenance\":{\"engine_name\":\"" + json_escape(record.provenance.engine_name) + "\"";
    out += ",\"algorithm_version\":\"" + json_escape(record.provenance.algorithm_version) + "\"";
    out += ",\"config_version\":\"" + json_escape(record.provenance.config_version) + "\"";
    out += ",\"seed\":" + std::to_string(record.provenance.seed) + "}}";
    return out;
}

/*
{
  "責務": { "analyze_belief_gap": "まるの評価と強いエンジンの評価を候補ごとに突き合わせ、順位の差を求める" },
  "処理": [
    "両方の一覧に同じ候補が揃っているかを確かめる",
    "得点の高い順に順位を付ける（同点は入力の先頭を優先）",
    "まるの最上位が強いエンジンの下位半分なら誤解の候補とする"
  ],
  "引数": {
    "maru_scores": "候補ごとのまるの得点（USI と得点の組）",
    "teacher_scores": "候補ごとの強いエンジンの評価値（USI と cp の組）"
  },
  "戻り値": { "entries": "まるの一覧の順に並んだ差の記録" },
  "エラー": { "std::invalid_argument": "候補の集合が一致しない、または候補が空" }
}
*/
std::vector<MaruBeliefGapEntry> analyze_belief_gap(const std::vector<std::pair<std::string, double>>& maru_scores,
                                                   const std::vector<std::pair<std::string, double>>& teacher_scores) {
    if (maru_scores.empty()) {
        throw std::invalid_argument("belief gap needs at least one candidate");
    }
    if (maru_scores.size() != teacher_scores.size()) {
        throw std::invalid_argument("belief gap candidate sets differ in size");
    }

    // 強いエンジン側を候補名で引けるようにする
    std::map<std::string, double> teacher_by_move;
    for (const auto& [move_usi, cp] : teacher_scores) {
        teacher_by_move[move_usi] = cp;
    }
    std::vector<double> maru_values;
    std::vector<double> teacher_values;
    for (const auto& [move_usi, total] : maru_scores) {
        const auto found = teacher_by_move.find(move_usi);
        if (found == teacher_by_move.end()) {
            throw std::invalid_argument("belief gap candidate is missing from the teacher scores");
        }
        maru_values.push_back(total);
        teacher_values.push_back(found->second);
    }

    const std::vector<std::uint32_t> maru_ranks = rank_by_score(maru_values);
    const std::vector<std::uint32_t> teacher_ranks = rank_by_score(teacher_values);
    const std::size_t count = maru_scores.size();

    std::vector<MaruBeliefGapEntry> entries;
    entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        MaruBeliefGapEntry entry;
        entry.move_usi = maru_scores[i].first;
        entry.maru_rank = maru_ranks[i];
        entry.teacher_rank = teacher_ranks[i];
        entry.maru_total = maru_values[i];
        entry.teacher_score_cp = teacher_values[i];
        entry.rank_gap = static_cast<std::int64_t>(maru_ranks[i]) - static_cast<std::int64_t>(teacher_ranks[i]);
        // まるの最上位が、強いエンジンでは下位半分なら誤解とみなす
        entry.misconception = maru_ranks[i] == 1 && static_cast<std::size_t>(teacher_ranks[i]) * 2 > count;
        entries.push_back(entry);
    }
    return entries;
}

} // namespace kadoka::shogi::obake_maru
