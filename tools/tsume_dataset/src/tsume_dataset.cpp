#include "kadoka/tsume/tsume_dataset.hpp"

#include <algorithm>
#include <array>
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

/*
{
  "責務": "require_evidence_id: 証明記録の参照が内容の sha256 の形式であることを確認する",
  "処理": [
    "1: 接頭辞 sha256: と、小文字16進64桁を確認する"
  ],
  "引数": { "evidence_id": "証明記録への参照" },
  "戻り値": {},
  "エラー": "形式が違う場合は std::invalid_argument"
}
*/
void require_evidence_id(const std::string& evidence_id) {
    constexpr std::string_view prefix = "sha256:";
    if (evidence_id.size() != prefix.size() + 64 || !evidence_id.starts_with(prefix) ||
        evidence_id.find_first_not_of("0123456789abcdef", prefix.size()) != std::string::npos)
        throw std::invalid_argument("evidence_id must be sha256:<64 lowercase hex>");
}

/*
{
  "責務": "find_root: 素集合の代表を求める（経路を短くする）",
  "処理": [
    "1: 親をたどって代表を返し、途中の親を祖父へ付け替える"
  ],
  "引数": { "parent": "対局IDから親の対局IDへの対応", "game": "対局ID" },
  "戻り値": { "root": "代表の対局ID" },
  "副作用": "parent を書き換える"
}
*/
std::string find_root(std::map<std::string, std::string>& parent, std::string game) {
    while (parent.at(game) != game) {
        parent[game] = parent.at(parent.at(game));
        game = parent.at(game);
    }
    return game;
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

TsumeLabeledSample label_sample(const TsumeSample& sample) {
    require_provenance(sample.provenance);
    require_text(sample.game_id, "game_id");
    require_text(sample.position_key, "position_key");
    require_text(sample.source_ref, "source_ref");
    require_text(sample.license, "license");
    // 正負の結論には証明記録の参照と証明器が必要。根拠のない結論は採らない。
    if (is_decisive(sample.status)) {
        require_evidence_id(sample.evidence_id);
        require_text(sample.solver_id, "solver_id");
    }
    if (sample.kind == AttackKind::escape_allowing && sample.status == ProofStatus::proved_mate)
        throw std::invalid_argument("escape_allowing move cannot be a proved win");
    if (sample.kind == AttackKind::preparation && is_decisive(sample.status))
        throw std::invalid_argument("attack preparation must not have a decisive proof status");

    TsumeLabeledSample labeled;
    labeled.provenance = sample.provenance;
    labeled.game_id = sample.game_id;
    labeled.position_key = sample.position_key;
    labeled.ply = sample.ply;
    labeled.label = label_from_status(sample.status);
    labeled.status = sample.status;
    labeled.evidence_id = sample.evidence_id;
    labeled.kind = sample.kind;
    labeled.yose = sample.yose;
    labeled.solver_id = sample.solver_id;
    labeled.source_ref = sample.source_ref;
    labeled.license = sample.license;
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

LicenseFilterResult filter_by_license(std::span<const TsumeLabeledSample> labeled,
                                      std::span<const std::string> allowed) {
    LicenseFilterResult result;
    for (const TsumeLabeledSample& item : labeled) {
        if (std::find(allowed.begin(), allowed.end(), item.license) == allowed.end())
            ++result.excluded;
        else
            result.accepted.push_back(item);
    }
    return result;
}

std::string position_key_from(const shogi::Position& position) {
    // SFEN の末尾は手数。同じ局面は手数が違っても同じ識別子にする。
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

YoseResult judge_yose_result(const GameEnd end) {
    switch (end) {
    case GameEnd::attacker_mated_defender:
    case GameEnd::defender_resigned:
        return YoseResult::succeeded;
    case GameEnd::attacker_lost:
        return YoseResult::failed;
    case GameEnd::draw:
    case GameEnd::time_or_illegal:
    case GameEnd::aborted:
        break;
    }
    return YoseResult::undetermined;
}

dataset::SplitResult split_without_position_leak(std::span<const TsumeLabeledSample> labeled, const std::uint64_t seed,
                                                 const dataset::SplitRatios& ratios) {
    std::map<std::string, std::string> parent;
    std::map<std::string, std::string> game_of_position;
    for (const TsumeLabeledSample& item : labeled) {
        require_text(item.game_id, "game_id");
        parent.emplace(item.game_id, item.game_id);
        const auto [found, inserted] = game_of_position.emplace(item.position_key, item.game_id);
        if (inserted)
            continue;
        std::string left = find_root(parent, item.game_id);
        std::string right = find_root(parent, found->second);
        // 代表を最小の game_id にして、入力順に依らない組の名前にする。
        if (right < left)
            std::swap(left, right);
        parent[right] = left;
    }

    std::vector<dataset::SplitRecord> records;
    std::map<std::string, std::string> game_of_record;
    records.reserve(labeled.size());
    for (const TsumeLabeledSample& item : labeled) {
        const std::string record_id = make_record_id(item.provenance);
        records.push_back({record_id, find_root(parent, item.game_id)});
        game_of_record[record_id] = item.game_id;
    }
    dataset::SplitResult result = dataset::split_by_game(records, seed, ratios);

    // 保存用には元の game_id が必要なため戻し、対局数を数え直す。
    std::array<std::set<std::string>, 3> games;
    for (dataset::SplitAssignment& assignment : result.assignments) {
        assignment.game_id = game_of_record.at(assignment.record_id);
        games.at(static_cast<std::size_t>(assignment.split)).insert(assignment.game_id);
    }
    for (std::size_t i = 0; i < games.size(); ++i)
        result.game_counts.at(i) = games.at(i).size();
    return result;
}

blame::BlameResult attribute_missed_wins(std::span<const blame::MoveRecord> moves,
                                         std::span<const std::size_t> missed_plies, const blame::BlameConfig& config) {
    for (std::size_t i = 1; i < moves.size(); ++i) {
        if (moves[i].ply <= moves[i - 1].ply)
            throw std::invalid_argument("move plies must be strictly increasing");
    }
    std::vector<blame::CollapseEvent> events;
    for (std::size_t i = 0; i < missed_plies.size(); ++i) {
        const std::size_t ply = missed_plies[i];
        if (i > 0 && (ply <= missed_plies[i - 1] || ply % 2 != missed_plies.front() % 2))
            throw std::invalid_argument("missed plies must increase and belong to one attacker");
        if (std::none_of(moves.begin(), moves.end(), [ply](const blame::MoveRecord& move) { return move.ply == ply; }))
            throw std::invalid_argument("missed ply is not in the move list");
        // 逃した手そのものを候補に含めるため、崩壊は次の手で観測したとする。証明済みの勝ちの喪失は深刻度1。
        events.push_back({ply + 1, 1.0});
    }
    std::vector<blame::MoveRecord> own_moves;
    for (const blame::MoveRecord& move : moves) {
        if (missed_plies.empty() || move.ply % 2 == missed_plies.front() % 2)
            own_moves.push_back(move);
    }
    return blame::assign_blame(own_moves, events, config);
}

} /* namespace kadoka::tsume */
