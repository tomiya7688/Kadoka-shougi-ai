#include "kadoka/tsume/tsume_dataset.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

namespace kadoka::tsume {
namespace {

/*
{
  "責務": "require_text: 識別子や文字列が空でないことを確認する",
  "処理": [
    "1: 値が空なら拒否する"
  ],
  "引数": { "value": "検査する値", "name": "エラーに含める項目名" },
  "戻り値": {},
  "エラー": "空の場合は std::invalid_argument"
}
*/
void require_text(const std::string& value, const std::string_view name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

/*
{
  "責務": "require_provenance: 出所の3つの識別子が空でないことを確認する",
  "処理": [
    "1: dataset_id、dataset_revision、sample_id をそれぞれ検査する"
  ],
  "引数": { "provenance": "検査する出所" },
  "戻り値": {},
  "エラー": "いずれかが空の場合は std::invalid_argument"
}
*/
void require_provenance(const mining::SampleProvenance& provenance) {
    require_text(provenance.dataset_id, "dataset_id");
    require_text(provenance.dataset_revision, "dataset_revision");
    require_text(provenance.sample_id, "sample_id");
}

/*
{
  "責務": "provenance_key: 出所を重複検査と整列に使う組にする",
  "処理": [
    "1: dataset_id、dataset_revision、sample_id の順に組にする"
  ],
  "引数": { "provenance": "出所" },
  "戻り値": { "key": "出所の組" },
  "副作用": "なし"
}
*/
std::tuple<std::string, std::string, std::string> provenance_key(const mining::SampleProvenance& provenance) {
    return {provenance.dataset_id, provenance.dataset_revision, provenance.sample_id};
}

} /* namespace */

bool is_decisive(const ProofStatus status) {
    return status == ProofStatus::proved_mate || status == ProofStatus::disproved_attack;
}

TsumeLabel label_from_status(const ProofStatus status) {
    switch (status) {
    case ProofStatus::proved_mate:
        return TsumeLabel::positive;
    case ProofStatus::disproved_attack:
        return TsumeLabel::negative;
    case ProofStatus::budget_exhausted:
    case ProofStatus::cycle_detected:
    case ProofStatus::not_examined:
        break;
    }
    // 結論が出ていない状態は負例にせず unknown とする。
    return TsumeLabel::unknown;
}

/*
{
  "責務": "label_sample: 1件の入力を検査してラベル付きの教師にする",
  "処理": [
    "1: 識別子、証明記録、出典、利用条件、区分の整合を検査する",
    "2: 証明状態からラベルを決めて値を写す"
  ],
  "引数": { "sample": "詰み教師の入力1件" },
  "戻り値": { "labeled": "ラベル付きの教師" },
  "副作用": "なし",
  "エラー": "検査に反する入力は std::invalid_argument"
}
*/
TsumeLabeledSample label_sample(const TsumeSample& sample) {
    require_provenance(sample.provenance);
    require_text(sample.game_id, "game_id");
    require_text(sample.position_key, "position_key");
    // 正負の結論には証明記録の参照が必要。参照のない結論は採らない。
    if (is_decisive(sample.status))
        require_text(sample.evidence_id, "evidence_id");
    // 出典と利用条件が不明なデータは教師にしない。
    require_text(sample.source_ref, "source_ref");
    require_text(sample.license, "license");
    if (sample.category == TsumeCategory::unspecified)
        throw std::invalid_argument("category must be specified");
    if (sample.category == TsumeCategory::escape_allowing_move) {
        require_text(sample.move_id, "move_id");
        if (sample.status == ProofStatus::proved_mate)
            throw std::invalid_argument("an escape-allowing move cannot be a proved mate");
        // 「勝ちを逃した」と言うには、着手前に勝ちがあった証明も必要。
        if (sample.status == ProofStatus::disproved_attack)
            require_text(sample.win_evidence_id, "win_evidence_id");
    }

    TsumeLabeledSample labeled;
    labeled.provenance = sample.provenance;
    labeled.game_id = sample.game_id;
    labeled.position_key = sample.position_key;
    labeled.ply = sample.ply;
    labeled.label = label_from_status(sample.status);
    labeled.status = sample.status;
    labeled.evidence_id = sample.evidence_id;
    labeled.category = sample.category;
    labeled.source_ref = sample.source_ref;
    labeled.license = sample.license;
    labeled.move_id = sample.move_id;
    labeled.win_evidence_id = sample.win_evidence_id;
    return labeled;
}

std::vector<TsumeLabeledSample> label_samples(std::span<const TsumeSample> samples) {
    std::vector<TsumeLabeledSample> labeled;
    labeled.reserve(samples.size());
    std::set<std::tuple<std::string, std::string, std::string>> seen;
    for (const TsumeSample& sample : samples) {
        TsumeLabeledSample item = label_sample(sample);
        if (!seen.insert(provenance_key(item.provenance)).second)
            throw std::invalid_argument("duplicate provenance (dataset_id, dataset_revision, sample_id)");
        labeled.push_back(std::move(item));
    }
    // 入力の順番に依存しないよう、出所の順に並べる。
    std::sort(labeled.begin(), labeled.end(), [](const TsumeLabeledSample& left, const TsumeLabeledSample& right) {
        return provenance_key(left.provenance) < provenance_key(right.provenance);
    });
    return labeled;
}

TsumeLabelCounts count_labels(std::span<const TsumeLabeledSample> labeled) {
    TsumeLabelCounts counts;
    for (const TsumeLabeledSample& item : labeled) {
        switch (item.label) {
        case TsumeLabel::positive:
            ++counts.positive;
            break;
        case TsumeLabel::negative:
            ++counts.negative;
            break;
        case TsumeLabel::unknown:
            ++counts.unknown;
            break;
        }
    }
    return counts;
}

std::string make_record_id(const mining::SampleProvenance& provenance) {
    // 各値を「長さ:値」で連結し、区切り文字を含む値でも組が曖昧にならないようにする。
    const auto append = [](std::string& out, const std::string& value) {
        out += std::to_string(value.size());
        out += ':';
        out += value;
    };
    std::string record_id;
    append(record_id, provenance.dataset_id);
    append(record_id, provenance.dataset_revision);
    append(record_id, provenance.sample_id);
    return record_id;
}

dataset::SplitResult split_labeled_samples(std::span<const TsumeLabeledSample> labeled, const std::uint64_t seed,
                                           const dataset::SplitRatios& ratios) {
    std::vector<dataset::SplitRecord> records;
    records.reserve(labeled.size());
    for (const TsumeLabeledSample& item : labeled)
        records.push_back({make_record_id(item.provenance), item.game_id});
    return dataset::split_by_game(records, seed, ratios);
}

std::vector<std::string> find_position_leaks(std::span<const TsumeLabeledSample> labeled,
                                             const dataset::SplitResult& split) {
    // レコードIDから分割への対応を作る。
    std::map<std::string, dataset::SplitName> split_of_record;
    for (const dataset::SplitAssignment& assignment : split.assignments)
        split_of_record[assignment.record_id] = assignment.split;

    // 局面ごとに、入っている分割の集合（ビット集合）を作る。
    std::map<std::string, unsigned> splits_of_position;
    for (const TsumeLabeledSample& item : labeled) {
        const auto found = split_of_record.find(make_record_id(item.provenance));
        if (found == split_of_record.end())
            throw std::invalid_argument("sample is missing from the split result");
        splits_of_position[item.position_key] |= 1U << static_cast<unsigned>(found->second);
    }

    // 2つ以上の分割に入っている局面だけを返す。mapは辞書順なので結果も辞書順になる。
    std::vector<std::string> leaks;
    for (const auto& [key, mask] : splits_of_position) {
        if ((mask & (mask - 1U)) != 0U)
            leaks.push_back(key);
    }
    return leaks;
}

TsumeFailureResult collect_tsume_failures(std::span<const TsumeOutcome> outcomes,
                                          const mining::MistakeThresholds& thresholds) {
    TsumeFailureResult result;
    std::vector<mining::JudgementCase> cases;
    cases.reserve(outcomes.size());
    for (const TsumeOutcome& outcome : outcomes) {
        // 未証明の結果は正負のどちらの判定にも使わない。
        if (outcome.label == TsumeLabel::unknown) {
            ++result.unknown_excluded;
            continue;
        }
        mining::JudgementCase judgement;
        judgement.provenance = outcome.provenance;
        // 正例は「危険（攻撃が成立する）」、負例は「安全（成立しない）」の予測とみなす。
        judgement.predicted =
            outcome.label == TsumeLabel::positive ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        // 後続で攻撃が成立したら「危険」の観測とする。
        judgement.observed = outcome.attack_succeeded ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        judgement.observed_confidence = outcome.observed_confidence;
        cases.push_back(judgement);
    }
    result.collection = mining::collect_mistakes(cases, thresholds);
    return result;
}

/*
{
  "責務": "make_tsume_recipe: 詰み教師の専用 Dataset Recipe を作る",
  "処理": [
    "1: source が空なら invalid_argument にする",
    "2: 各 source の dataset_id が空なら invalid_argument にする",
    "3: 用途 training と固定digest必須の方針で recipe を組み立てる"
  ],
  "引数": { "sources": "混合に使う Dataset の一覧" },
  "戻り値": { "recipe": "専用 recipe" },
  "副作用": "なし",
  "エラー": "source が空、または dataset_id が空の場合は std::invalid_argument"
}
*/
dataset::DatasetRecipe make_tsume_recipe(std::span<const TsumeRecipeSource> sources) {
    if (sources.empty()) {
        throw std::invalid_argument("tsume recipe needs at least one source");
    }
    dataset::DatasetRecipe recipe;
    recipe.split_policy.role = dataset::DatasetRole::training;
    recipe.split_policy.require_pinned_digest = true;
    recipe.sources.reserve(sources.size());
    for (const TsumeRecipeSource& source : sources) {
        require_text(source.dataset_id, "dataset_id");
        dataset::DatasetRecipeSource out;
        out.dataset_id = source.dataset_id;
        out.expected_digest = source.expected_digest;
        out.role = dataset::DatasetRole::training;
        out.weight = source.weight;
        recipe.sources.push_back(std::move(out));
    }
    return recipe;
}

/*
{
  "責務": "attribute_missed_wins: 勝ちを逃した手を起点に n-step の責任配分を行う",
  "処理": [
    "1: 対象対局の逃れを許した負例を集め、着手一覧と照合する",
    "2: 手数+1の崩壊イベントにして assign_blame へ渡す"
  ],
  "引数": { "game_id": "対象の対局", "moves": "攻撃側の着手", "labeled": "ラベル付きの教師", "config": "遡る範囲と減衰" },
  "戻り値": { "result": "手ごとの責任配分" },
  "副作用": "なし",
  "エラー": "照合できない教師や不正な入力は std::invalid_argument"
}
*/
blame::BlameResult attribute_missed_wins(const std::string& game_id, std::span<const blame::MoveRecord> moves,
                                         std::span<const TsumeLabeledSample> labeled,
                                         const blame::BlameConfig& config) {
    require_text(game_id, "game_id");
    std::vector<blame::CollapseEvent> events;
    for (const TsumeLabeledSample& item : labeled) {
        if (item.game_id != game_id || item.category != TsumeCategory::escape_allowing_move ||
            item.label != TsumeLabel::negative)
            continue;
        const bool found = std::any_of(moves.begin(), moves.end(), [&](const blame::MoveRecord& move) {
            return move.ply == item.ply && move.move_id == item.move_id;
        });
        if (!found)
            throw std::invalid_argument("missed win move is not in the move list");
        if (item.ply >= std::numeric_limits<std::size_t>::max())
            throw std::invalid_argument("ply is too large");
        // 崩壊は逃れを許した手の直後に置く。証明済みの勝ちを失うため深刻度は最大の1とする。
        events.push_back({static_cast<std::size_t>(item.ply) + 1, 1.0});
    }
    return blame::assign_blame(moves, events, config);
}

} /* namespace kadoka::tsume */
