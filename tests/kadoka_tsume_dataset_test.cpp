#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/tsume/tsume_dataset.hpp"

#include <algorithm>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::mining::MistakeKind;
using kadoka::mining::MistakePriority;
using kadoka::mining::MistakeThresholds;
using kadoka::tsume::ProofStatus;
using kadoka::tsume::TsumeLabel;
using kadoka::tsume::TsumeLabeledSample;
using kadoka::tsume::TsumeOutcome;
using kadoka::tsume::TsumeSample;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": "期待条件が偽なら runtime_error"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_sample: 出所と局面を指定して詰み教師の入力を1件作る",
  "処理": [
    "1: 出所、対局、局面、証明状態、証明記録と、区分・出典・利用条件の試験値を設定する"
  ],
  "引数": { "id": "サンプルID", "game": "対局ID", "position": "局面ID", "status": "証明状態", "evidence": "証明記録ID" },
  "戻り値": { "sample": "詰み教師の入力1件" },
  "副作用": "なし"
}
*/
TsumeSample make_sample(const std::string& id, const std::string& game, const std::string& position,
                        const ProofStatus status, const std::string& evidence) {
    TsumeSample sample;
    sample.provenance = {"dataset-a", "rev-1", id};
    sample.game_id = game;
    sample.position_key = position;
    sample.ply = 1;
    sample.status = status;
    sample.evidence_id = evidence;
    sample.category = kadoka::tsume::TsumeCategory::mate;
    sample.source_ref = "test-fixture";
    sample.license = "test-only";
    return sample;
}

/*
{
  "責務": "expect_invalid: 処理が不正入力として拒否されることを確認する",
  "処理": [
    "1: 処理を実行する",
    "2: std::invalid_argument が送出されることを確認する"
  ],
  "引数": { "action": "検査する処理", "message": "失敗理由" },
  "戻り値": {},
  "エラー": "拒否されない場合は runtime_error"
}
*/
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": "test_status_mapping: 証明状態から正負・unknownへの対応と決定性を確認する",
  "処理": [
    "1: 証明済みの状態は正・負に対応することを確認する",
    "2: 予算切れ・循環・未検査は unknown で、決定的でないことを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_status_mapping() {
    require(kadoka::tsume::label_from_status(ProofStatus::proved_mate) == TsumeLabel::positive,
            "proved_mate is positive");
    require(kadoka::tsume::label_from_status(ProofStatus::disproved_attack) == TsumeLabel::negative,
            "disproved_attack is negative");
    require(kadoka::tsume::label_from_status(ProofStatus::budget_exhausted) == TsumeLabel::unknown,
            "budget_exhausted must be unknown, not negative");
    require(kadoka::tsume::label_from_status(ProofStatus::cycle_detected) == TsumeLabel::unknown,
            "cycle_detected must be unknown");
    require(kadoka::tsume::label_from_status(ProofStatus::not_examined) == TsumeLabel::unknown,
            "not_examined must be unknown");
    require(kadoka::tsume::is_decisive(ProofStatus::proved_mate), "proved_mate is decisive");
    require(kadoka::tsume::is_decisive(ProofStatus::disproved_attack), "disproved_attack is decisive");
    require(!kadoka::tsume::is_decisive(ProofStatus::budget_exhausted), "budget_exhausted is not decisive");
}

/*
{
  "責務": "test_label_sample_requires_evidence: 決定的な結論に証明記録が必要で、未証明は記録なしでも受け付けることを確認する",
  "処理": [
    "1: 証明記録のない詰み・反証を拒否する",
    "2: 未証明は証明記録なしで unknown として受け付ける",
    "3: 識別子の空を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_label_sample_requires_evidence() {
    expect_invalid([] { kadoka::tsume::label_sample(make_sample("a", "g", "p", ProofStatus::proved_mate, "")); },
                   "proved_mate without evidence must be rejected");
    expect_invalid([] { kadoka::tsume::label_sample(make_sample("a", "g", "p", ProofStatus::disproved_attack, "")); },
                   "disproved_attack without evidence must be rejected");
    const auto unknown = kadoka::tsume::label_sample(make_sample("a", "g", "p", ProofStatus::budget_exhausted, ""));
    require(unknown.label == TsumeLabel::unknown, "budget_exhausted without evidence is unknown");
    expect_invalid([] { kadoka::tsume::label_sample(make_sample("a", "", "p", ProofStatus::not_examined, "")); },
                   "empty game_id must be rejected");
    expect_invalid([] { kadoka::tsume::label_sample(make_sample("a", "g", "", ProofStatus::not_examined, "")); },
                   "empty position_key must be rejected");
    expect_invalid([] { kadoka::tsume::label_sample(make_sample("", "g", "p", ProofStatus::not_examined, "")); },
                   "empty sample_id must be rejected");
}

/*
{
  "責務": "test_label_samples_order_and_duplicates: 入力順に依らず出所の順に並べ、出所の重複を拒否し、件数を数えることを確認する",
  "処理": [
    "1: 逆順の入力でも同じ順番の結果になることを確認する",
    "2: 出所の重複を拒否する",
    "3: ラベルごとの件数を確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_label_samples_order_and_duplicates() {
    const std::vector<TsumeSample> forward{
        make_sample("s1", "g1", "p1", ProofStatus::proved_mate, "e1"),
        make_sample("s2", "g1", "p2", ProofStatus::disproved_attack, "e2"),
        make_sample("s3", "g2", "p3", ProofStatus::cycle_detected, ""),
    };
    const std::vector<TsumeSample> backward{forward.rbegin(), forward.rend()};
    const auto a = kadoka::tsume::label_samples(forward);
    const auto b = kadoka::tsume::label_samples(backward);
    require(a.size() == b.size(), "order-independent size");
    for (std::size_t i = 0; i < a.size(); ++i) {
        require(a[i].provenance.sample_id == b[i].provenance.sample_id, "output must not depend on input order");
        require(a[i].label == b[i].label, "label must not depend on input order");
    }
    require(a.front().provenance.sample_id == "s1", "sorted by provenance");

    const auto counts = kadoka::tsume::count_labels(a);
    require(counts.positive == 1 && counts.negative == 1 && counts.unknown == 1, "label counts");

    const std::vector<TsumeSample> duplicate{make_sample("d", "g1", "p1", ProofStatus::proved_mate, "e1"),
                                             make_sample("d", "g2", "p2", ProofStatus::disproved_attack, "e2")};
    expect_invalid([&] { kadoka::tsume::label_samples(duplicate); }, "duplicate provenance must be rejected");
}

/*
{
  "責務": "test_split_is_game_level_and_reproducible: 対局単位の分割が同じ seed で再現し、同じ対局が別の分割に入らないことを確認する",
  "処理": [
    "1: 同じ入力と seed で割り当てが一致することを確認する",
    "2: 同じ対局のサンプルが1つの分割にだけ入ることを確認する",
    "3: 分割結果の検査が通ることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_split_is_game_level_and_reproducible() {
    std::vector<TsumeSample> samples;
    for (int i = 0; i < 30; ++i) {
        const std::string game = "game-" + std::to_string(i / 3);
        samples.push_back(make_sample("s" + std::to_string(i), game, "pos-" + std::to_string(i),
                                      ProofStatus::proved_mate, "e" + std::to_string(i)));
    }
    const auto labeled = kadoka::tsume::label_samples(samples);
    const kadoka::dataset::SplitRatios ratios{};
    const auto first = kadoka::tsume::split_labeled_samples(labeled, 7, ratios);
    const auto second = kadoka::tsume::split_labeled_samples(labeled, 7, ratios);
    require(first.assignments.size() == second.assignments.size(), "split size is reproducible");
    for (std::size_t i = 0; i < first.assignments.size(); ++i) {
        require(first.assignments[i].record_id == second.assignments[i].record_id, "record order is reproducible");
        require(first.assignments[i].split == second.assignments[i].split, "split is reproducible for the same seed");
    }
    kadoka::dataset::validate_split_result(first);

    // 同じ対局のサンプルは、どれも同じ分割に入っていなければならない。
    for (const TsumeLabeledSample& left : labeled) {
        for (const TsumeLabeledSample& right : labeled) {
            if (left.game_id != right.game_id)
                continue;
            const auto find = [&](const TsumeLabeledSample& item) {
                const std::string id = kadoka::tsume::make_record_id(item.provenance);
                return std::find_if(first.assignments.begin(), first.assignments.end(),
                                    [&](const auto& assignment) { return assignment.record_id == id; });
            };
            require(find(left)->split == find(right)->split, "samples of one game must share a split");
        }
    }
}

/*
{
  "責務": "test_position_leak_detection: 同じ局面が別の分割に入る場合を検出し、同じ分割だけなら漏洩なしとすることを確認する",
  "処理": [
    "1: 同じ局面が2つの分割に入る割り当てで、その局面を返すことを確認する",
    "2: 割り当てに対応しない教師を拒否する",
    "3: 同じ分割だけなら空を返すことを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_position_leak_detection() {
    const std::vector<TsumeSample> samples{
        make_sample("x1", "g1", "same-position", ProofStatus::proved_mate, "e1"),
        make_sample("x2", "g2", "same-position", ProofStatus::proved_mate, "e2"),
        make_sample("x3", "g3", "other-position", ProofStatus::disproved_attack, "e3"),
    };
    const auto labeled = kadoka::tsume::label_samples(samples);

    const auto id_of = [&](const std::string& sample_id) {
        for (const TsumeLabeledSample& item : labeled) {
            if (item.provenance.sample_id == sample_id)
                return kadoka::tsume::make_record_id(item.provenance);
        }
        throw std::runtime_error("sample not found");
    };

    kadoka::dataset::SplitResult leaking;
    leaking.assignments = {
        {id_of("x1"), "g1", kadoka::dataset::SplitName::training},
        {id_of("x2"), "g2", kadoka::dataset::SplitName::test},
        {id_of("x3"), "g3", kadoka::dataset::SplitName::training},
    };
    const auto leaks = kadoka::tsume::find_position_leaks(labeled, leaking);
    require(leaks.size() == 1 && leaks.front() == "same-position", "same position in two splits must be reported");

    kadoka::dataset::SplitResult clean;
    clean.assignments = {
        {id_of("x1"), "g1", kadoka::dataset::SplitName::training},
        {id_of("x2"), "g2", kadoka::dataset::SplitName::training},
        {id_of("x3"), "g3", kadoka::dataset::SplitName::validation},
    };
    require(kadoka::tsume::find_position_leaks(labeled, clean).empty(), "no leak when one split per position");

    kadoka::dataset::SplitResult missing;
    missing.assignments = {{id_of("x1"), "g1", kadoka::dataset::SplitName::training}};
    expect_invalid([&] { kadoka::tsume::find_position_leaks(labeled, missing); },
                   "sample missing from split must be rejected");
}

/*
{
  "責務": "test_failure_collection: 正負の教師と後続の結果から誤判定を収集し、unknown を除外することを確認する",
  "処理": [
    "1: 正例で攻撃が不成立なら false_positive（通常優先度）になることを確認する",
    "2: 負例で攻撃が成立したなら false_negative（信頼度が高ければ高優先度）になることを確認する",
    "3: 一致・信頼度不足・unknown の件数を確認する",
    "4: 信頼度の範囲外を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_failure_collection() {
    const auto outcome = [](const std::string& id, const TsumeLabel label, const bool succeeded,
                            const double confidence) {
        TsumeOutcome item;
        item.provenance = {"dataset-a", "rev-1", id};
        item.label = label;
        item.attack_succeeded = succeeded;
        item.observed_confidence = confidence;
        return item;
    };
    const std::vector<TsumeOutcome> outcomes{
        outcome("p-miss", TsumeLabel::positive, false, 0.95), // 詰みと判定したが攻撃は不成立
        outcome("n-miss", TsumeLabel::negative, true, 0.95),  // 不詰と判定したが攻撃は成立
        outcome("p-hit", TsumeLabel::positive, true, 0.95),   // 一致
        outcome("n-hit", TsumeLabel::negative, false, 0.95),  // 一致
        outcome("n-weak", TsumeLabel::negative, true, 0.1),   // 信頼度不足で収集しない
        outcome("u-1", TsumeLabel::unknown, true, 0.95),      // unknown は判定に使わない
    };
    const auto result = kadoka::tsume::collect_tsume_failures(outcomes, MistakeThresholds{});
    require(result.unknown_excluded == 1, "unknown must be excluded");
    require(result.collection.agreed == 2, "agreed count");
    require(result.collection.skipped_low_confidence == 1, "low confidence count");
    require(result.collection.mistakes.size() == 2, "two mistakes collected");

    // 出所の順（n-miss、p-miss）に並ぶ。
    const auto& first = result.collection.mistakes[0];
    require(first.provenance.sample_id == "n-miss", "mistakes sorted by provenance");
    require(first.kind == MistakeKind::false_negative, "negative label with attack success is false_negative");
    require(first.priority == MistakePriority::high, "high-confidence false_negative is high priority");

    const auto& second = result.collection.mistakes[1];
    require(second.provenance.sample_id == "p-miss", "second mistake id");
    require(second.kind == MistakeKind::false_positive, "positive label without attack success is false_positive");
    require(second.priority == MistakePriority::normal, "false_positive is normal priority");

    std::vector<TsumeOutcome> invalid{outcome("bad", TsumeLabel::positive, true, 1.5)};
    expect_invalid([&] { kadoka::tsume::collect_tsume_failures(invalid, MistakeThresholds{}); },
                   "confidence out of range must be rejected");
}

/*
{
  "責務": "test_recipe_resolution: 詰み教師の専用 recipe の形と、dataset pool への解決（digest 固定を含む）を検証する",
  "処理": [
    "1: recipe の用途 training と固定 digest 必須の方針を確認する",
    "2: 固定 digest の catalog に対して解決が成功し、件数が合計されることを確認する",
    "3: digest が無い source は固定方針により解決で拒否されることを確認する",
    "4: 空の source と空の dataset_id を拒否することを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
}
*/
void test_recipe_resolution() {
    using kadoka::dataset::DatasetCatalogEntry;
    using kadoka::dataset::DatasetRole;
    using kadoka::tsume::TsumeRecipeSource;

    const std::vector<TsumeRecipeSource> sources{
        TsumeRecipeSource{"tsume-a", "pinned-a", 1.0},
        TsumeRecipeSource{"tsume-b", "pinned-b", 1.0},
    };
    const auto recipe = kadoka::tsume::make_tsume_recipe(sources);
    require(recipe.split_policy.role == DatasetRole::training, "tsume recipe must target training");
    require(recipe.split_policy.require_pinned_digest, "tsume recipe must require pinned digests");
    require(recipe.sources.size() == 2, "tsume recipe keeps every source");

    const std::vector<DatasetCatalogEntry> catalog{
        DatasetCatalogEntry{"tsume-a", "pinned-a", DatasetRole::training, 10},
        DatasetCatalogEntry{"tsume-b", "pinned-b", DatasetRole::training, 20},
    };
    const auto resolved = kadoka::dataset::resolve_dataset_recipe(recipe, catalog);
    require(resolved.ok(), "pinned tsume recipe must resolve");
    require(resolved.plan->total_record_count == 30, "record counts are summed");

    // digest を固定していない source は専用 recipe の方針で拒否する。
    const std::vector<TsumeRecipeSource> unpinned{TsumeRecipeSource{"tsume-a", "", 1.0}};
    const auto rejected = kadoka::dataset::resolve_dataset_recipe(kadoka::tsume::make_tsume_recipe(unpinned), catalog);
    require(!rejected.ok(), "unpinned source must be rejected by the tsume recipe");

    expect_invalid([] { kadoka::tsume::make_tsume_recipe(std::span<const TsumeRecipeSource>{}); },
                   "empty source list must be rejected");
    const std::vector<TsumeRecipeSource> blank{TsumeRecipeSource{"", "pinned-a", 1.0}};
    expect_invalid([&] { kadoka::tsume::make_tsume_recipe(blank); }, "empty dataset_id must be rejected");
}

/*
{
  "責務": "test_category_and_source: 区分の未指定、出典と利用条件の欠落、逃れを許した手の矛盾を拒否し、値が引き継がれることを確認する",
  "処理": [
    "1: 未指定の区分、出典なし、利用条件なしを拒否する",
    "2: 逃れを許した手は着手と勝ちの証明記録を必須にし、詰み証明との併存を拒否する",
    "3: 寄せの失敗と未証明の区分とラベルを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_category_and_source() {
    using kadoka::tsume::label_sample;
    using kadoka::tsume::TsumeCategory;

    auto sample = make_sample("c", "g", "p", ProofStatus::disproved_attack, "e");
    sample.category = TsumeCategory::unspecified;
    expect_invalid([&] { label_sample(sample); }, "unspecified category must be rejected");
    sample.category = TsumeCategory::yose;
    const auto yose = label_sample(sample);
    require(yose.category == TsumeCategory::yose && yose.label == TsumeLabel::negative, "failed yose is negative");
    require(yose.source_ref == "test-fixture" && yose.license == "test-only", "source and license are kept");

    auto no_source = sample;
    no_source.source_ref.clear();
    expect_invalid([&] { label_sample(no_source); }, "missing source must be rejected");
    auto no_license = sample;
    no_license.license.clear();
    expect_invalid([&] { label_sample(no_license); }, "missing license must be rejected");

    sample.category = TsumeCategory::escape_allowing_move;
    sample.win_evidence_id = "w";
    expect_invalid([&] { label_sample(sample); }, "escape move needs move_id");
    sample.move_id = "m";
    require(label_sample(sample).win_evidence_id == "w", "win evidence is kept");
    sample.win_evidence_id.clear();
    expect_invalid([&] { label_sample(sample); }, "negative escape move needs win evidence");
    sample.status = ProofStatus::budget_exhausted;
    require(label_sample(sample).label == TsumeLabel::unknown, "unproved escape stays unknown");
    sample.status = ProofStatus::proved_mate;
    expect_invalid([&] { label_sample(sample); }, "escape move cannot be a proved mate");
}

/*
{
  "責務": "test_missed_win_attribution: 勝ちを逃した手と直前の攻撃側の手へ責任が配られることを確認する",
  "処理": [
    "1: 逃れを許した手が直前の手より大きい責任を受け、合計が1になることを確認する",
    "2: 別の対局は配分しないことを確認する",
    "3: 着手一覧と合わない教師と空の game_id を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": "期待と異なる場合は runtime_error"
}
*/
void test_missed_win_attribution() {
    auto sample = make_sample("m", "g", "p", ProofStatus::disproved_attack, "e");
    sample.category = kadoka::tsume::TsumeCategory::escape_allowing_move;
    sample.ply = 5;
    sample.move_id = "c";
    sample.win_evidence_id = "w";
    const std::vector<TsumeLabeledSample> labeled{kadoka::tsume::label_sample(sample)};
    const std::vector<kadoka::blame::MoveRecord> moves{{1, "a"}, {3, "b"}, {5, "c"}, {7, "d"}};
    const kadoka::blame::BlameConfig config{};

    const auto result = kadoka::tsume::attribute_missed_wins("g", moves, labeled, config);
    require(result.shares.size() == 2, "moves within the horizon share the blame");
    require(result.shares[0].move_id == "b" && result.shares[1].move_id == "c", "attributed moves");
    require(result.shares[1].blame > result.shares[0].blame, "the causal move gets the largest share");
    const double total = result.shares[0].blame + result.shares[1].blame;
    require(total > 0.999999 && total < 1.000001, "shares sum to the severity");
    require(kadoka::tsume::attribute_missed_wins("other", moves, labeled, config).shares.empty(), "other game");

    const std::vector<kadoka::blame::MoveRecord> wrong{{5, "z"}};
    expect_invalid([&] { kadoka::tsume::attribute_missed_wins("g", wrong, labeled, config); },
                   "mismatched move must be rejected");
    expect_invalid([&] { kadoka::tsume::attribute_missed_wins("", moves, labeled, config); },
                   "empty game_id must be rejected");
}

} // namespace

int main() {
    try {
        test_status_mapping();
        test_label_sample_requires_evidence();
        test_label_samples_order_and_duplicates();
        test_split_is_game_level_and_reproducible();
        test_position_leak_detection();
        test_failure_collection();
        test_recipe_resolution();
        test_category_and_source();
        test_missed_win_attribution();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_tsume_dataset_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
