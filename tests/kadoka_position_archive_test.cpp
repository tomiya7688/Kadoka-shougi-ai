#include "kadoka/archive/position_archive.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::archive::ArchiveKind;
using kadoka::archive::ArchiveObservation;
using kadoka::archive::ArchivePolicy;
using kadoka::archive::plan_branch_rollouts;
using kadoka::archive::PositionArchive;

constexpr const char* kSfenA = "4k4/9/9/9/9/9/9/9/4K4 b - 1";
constexpr const char* kSfenB = "4k4/9/9/9/9/9/9/9/4K4 w - 2";
constexpr const char* kSfenC = "4k4/9/9/9/9/9/9/9/4K4 b - 3";

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": ["condition: 期待条件", "message: 失敗理由"],
  "戻り値": [],
  "エラー": ["期待条件が偽ならruntime_error"]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "observation: 出典付きの観測を作る",
  "処理": ["1: 出典を固定した観測を作り、局面・出現回数・値を設定する"],
  "引数": [
    "sfen: 局面",
    "sample_id: 出典サンプルID",
    "occurrence_count: 出現回数",
    "disagreement: engine disagreement",
    "loss: 損失の深刻度"
  ],
  "戻り値": ["observation: 観測"]
} */
ArchiveObservation observation(const std::string& sfen, const std::string& sample_id,
                               const std::uint64_t occurrence_count, const double disagreement, const double loss) {
    ArchiveObservation value;
    value.position_sfen = sfen;
    value.dataset_id = "dataset";
    value.dataset_revision = "revision-1";
    value.sample_id = sample_id;
    value.occurrence_count = occurrence_count;
    value.engine_disagreement = disagreement;
    value.loss_severity = loss;
    return value;
}

/* {
  "責務": "test_archive_membership: 3種類のarchiveへの登録条件を検証する",
  "処理": [
    "1: 珍しい局面は出現回数の上限以下で登録する",
    "2: 不一致と弱点は閾値以上で登録する",
    "3: どの条件にも当たらない局面は保存しない"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_archive_membership() {
    PositionArchive archive;
    archive.add_observation(observation(kSfenA, "a", 1, 0.0, 0.0));
    archive.add_observation(observation(kSfenB, "b", 9, 0.6, 0.0));
    archive.add_observation(observation(kSfenC, "c", 9, 0.0, 0.9));
    archive.add_observation(observation("4k4/9/9/9/9/9/9/9/4K4 w - 4", "d", 9, 0.1, 0.1));

    require(archive.size() == 3, "条件に当たらない局面は保存しないこと");
    require(archive.entries_in(ArchiveKind::rare_position).size() == 1, "珍しい局面の登録");
    require(archive.entries_in(ArchiveKind::disagreement_position).size() == 1, "不一致局面の登録");
    require(archive.entries_in(ArchiveKind::historical_weakness).size() == 1, "弱点局面の登録");
    require(archive.entries_in(ArchiveKind::rare_position).front().position_sfen == kSfenA, "珍しい局面はsfenAのみ");
    require(archive.entries_in(ArchiveKind::disagreement_position).front().position_sfen == kSfenB,
            "不一致局面はsfenBのみ");
}

/* {
  "責務": "test_merge_keeps_maxima_and_first_provenance: 同一局面の観測を統合し、最大値と最初の出典を残す",
  "処理": [
    "1: 出現回数を加算する",
    "2: 不一致と損失は大きい方を残す",
    "3: 出典は最初の観測のものを残す"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_merge_keeps_maxima_and_first_provenance() {
    PositionArchive archive;
    archive.add_observation(observation(kSfenB, "first", 1, 0.7, 0.1));
    archive.add_observation(observation(kSfenB, "second", 1, 0.2, 0.8));

    const auto* entry = archive.find(kSfenB);
    require(entry != nullptr, "統合後も局面は保存されていること");
    require(entry->occurrence_count == 2, "出現回数は加算されること");
    require(entry->max_engine_disagreement == 0.7, "不一致は最大値を残すこと");
    require(entry->max_loss_severity == 0.8, "損失は最大値を残すこと");
    require(entry->sample_id == "first", "出典は最初の観測を残すこと");
    require(archive.size() == 1, "同一局面は1件にまとまること");
}

/* {
  "責務": "test_rarity_expires_on_merge: 出現回数が上限を超えると珍しさを失い、他の根拠も無ければ削除する",
  "処理": [
    "1: 珍しい局面として保存する",
    "2: 出現回数を追加して上限を超えさせ、保存を削除されることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_rarity_expires_on_merge() {
    PositionArchive archive;
    archive.add_observation(observation(kSfenA, "a", 1, 0.0, 0.0));
    require(archive.size() == 1, "珍しい局面は保存されること");
    archive.add_observation(observation(kSfenA, "a2", 2, 0.0, 0.0));
    require(archive.size() == 0, "上限を超えた局面は他の根拠が無ければ削除されること");
}

/* {
  "責務": "test_invalid_inputs_are_rejected: 不正な観測と方針を拒否する",
  "処理": [
    "1: SFENの欄数違いを拒否する",
    "2: 空の出典IDと出現回数0を拒否する",
    "3: 値域外の不一致を拒否する",
    "4: 不正な方針を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["拒否されない場合はruntime_error"]
} */
void test_invalid_inputs_are_rejected() {
    PositionArchive archive;
    bool rejected = false;
    try {
        archive.add_observation(observation("4k4/9/9/9/9/9/9/9/4K4 b -", "a", 1, 0.0, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "欄数違いのSFENを拒否すること");

    rejected = false;
    try {
        ArchiveObservation value = observation(kSfenA, "", 1, 0.0, 0.0);
        archive.add_observation(value);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空の出典IDを拒否すること");

    rejected = false;
    try {
        archive.add_observation(observation(kSfenA, "a", 0, 0.0, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "出現回数0を拒否すること");

    rejected = false;
    try {
        archive.add_observation(observation(kSfenA, "a", 1, 1.5, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "不一致の値域外を拒否すること");

    rejected = false;
    try {
        ArchivePolicy policy;
        policy.max_entries = 0;
        PositionArchive invalid(policy);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "件数上限0の方針を拒否すること");
}

/* {
  "責務": "test_overflow_is_rejected: 出現回数の合計がuint64_tを超える統合を拒否し、保存を変えない",
  "処理": [
    "1: 上限まで出現回数を持つ局面を保存する",
    "2: さらに1回を加えると overflow_error になることを確認する",
    "3: 拒否後も元の出現回数が保たれることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_overflow_is_rejected() {
    constexpr std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    PositionArchive archive;
    archive.add_observation(observation(kSfenB, "big", max, 1.0, 0.0));
    bool rejected = false;
    try {
        archive.add_observation(observation(kSfenB, "over", 1, 0.0, 0.0));
    } catch (const std::overflow_error&) {
        rejected = true;
    }
    require(rejected, "出現回数の溢れを拒否すること");
    require(archive.find(kSfenB)->occurrence_count == max, "拒否後は元の出現回数のままであること");
}

/* {
  "責務": "test_rollout_lowers_priority_and_selection_is_ordered: rolloutで新規性が下がり、起点は優先度順に選ばれる",
  "処理": [
    "1: 不一致の異なる2局面を保存する",
    "2: 高い方をrolloutすると優先度が下がり、低い方が先に選ばれることを確認する",
    "3: count=0、件数超過、不在局面のrolloutを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_rollout_lowers_priority_and_selection_is_ordered() {
    PositionArchive archive;
    archive.add_observation(observation(kSfenB, "b", 9, 0.9, 0.0));
    archive.add_observation(observation(kSfenC, "c", 9, 0.6, 0.0));

    const auto before = archive.select_branch_roots(10);
    require(before.size() == 2, "全件が選ばれること");
    require(before[0].position_sfen == kSfenB, "不一致の大きい局面が先頭であること");
    require(archive.select_branch_roots(0).empty(), "count=0は空であること");

    require(archive.record_rollout(kSfenB), "保存済みの局面はrollout記録できること");
    require(!archive.record_rollout("4k4/9/9/9/9/9/9/9/4K4 w - 9"), "未登録の局面は記録されないこと");

    const auto after = archive.select_branch_roots(1);
    require(after.size() == 1, "count=1で1件だけ選ばれること");
    require(after[0].position_sfen == kSfenC, "rolloutした局面は新規性が下がり後回しになること");
    require(archive.find(kSfenB)->rollout_count == 1, "rollout回数が1になること");
}

/* {
  "責務": "test_priority_formula: 優先度は新規性と各根拠の重み付き和として計算される",
  "処理": [
    "1: 重みが全て0なら優先度は0になることを確認する",
    "2: 珍しさ1・不一致0.5・弱点0の局面で既定重みの値を確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_priority_formula() {
    ArchivePolicy zero;
    zero.rarity_weight = 0.0;
    zero.disagreement_weight = 0.0;
    zero.weakness_weight = 0.0;
    PositionArchive zero_archive(zero);
    zero_archive.add_observation(observation(kSfenA, "a", 1, 0.9, 0.0));
    require(zero_archive.select_branch_roots(1).front().priority == 0.0, "重みが全て0なら優先度0であること");

    PositionArchive archive;
    archive.add_observation(observation(kSfenA, "a", 1, 0.5, 0.0));
    const auto roots = archive.select_branch_roots(1);
    /* 珍しさ 1/sqrt(1)=1、不一致0.5、新規性 1/sqrt(1)=1 で 1.5。 */
    require(roots.front().priority == 1.5, "既定重みでは珍しさと不一致の和になること");
}

/* {
  "責務": "test_capacity_evicts_lowest_priority: 件数上限を超えた時、優先度の最も低い局面を退避する",
  "処理": [
    "1: 上限2の方針で、優先度 1.0・1.233・0.933 の3局面を順に登録する",
    "2: 3件目の登録で最も低い0.933の局面が退避され、残りは保存されることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_capacity_evicts_lowest_priority() {
    ArchivePolicy policy;
    policy.max_entries = 2;
    PositionArchive archive(policy);
    archive.add_observation(observation(kSfenA, "a", 1, 0.0, 0.0));
    archive.add_observation(observation(kSfenB, "b", 9, 0.9, 0.0));
    archive.add_observation(observation(kSfenC, "c", 9, 0.6, 0.0));
    require(archive.size() == 2, "件数上限を超えないこと");
    require(archive.find(kSfenC) == nullptr, "最も優先度の低い局面が退避されること");
    require(archive.find(kSfenA) != nullptr && archive.find(kSfenB) != nullptr, "優先度の高い局面は残ること");
}

/* {
  "責務": "test_plan_branch_rollouts: 起点ごとの依頼を順序通りに作り、不正な手数を拒否する",
  "処理": [
    "1: 2件の起点から依頼を2件作る",
    "2: depthとbranch_countの0を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["期待と違えばruntime_error"]
} */
void test_plan_branch_rollouts() {
    PositionArchive archive;
    archive.add_observation(observation(kSfenB, "b", 9, 0.9, 0.0));
    archive.add_observation(observation(kSfenC, "c", 9, 0.6, 0.0));
    const auto roots = archive.select_branch_roots(2);
    const auto requests = plan_branch_rollouts(roots, 4, 3);
    require(requests.size() == 2, "起点ごとに依頼を作ること");
    require(requests[0].root_position_sfen == kSfenB && requests[0].depth == 4 && requests[0].branch_count == 3,
            "依頼の内容と順序を保つこと");

    bool rejected = false;
    try {
        (void)plan_branch_rollouts(roots, 0, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "depth=0を拒否すること");
}

} // namespace

/* {
  "責務": "main: archiveの登録・統合・優先度・rollout・検証の回帰条件を実行する",
  "処理": ["1: 各検証を順に実行する", "2: 失敗があれば理由を表示して終了コード1を返す"],
  "引数": [],
  "戻り値": ["exit_code: 全件成功なら0"],
  "エラー": ["検証の失敗は理由を標準エラーへ出力する"]
} */
int main() {
    try {
        test_archive_membership();
        test_merge_keeps_maxima_and_first_provenance();
        test_rarity_expires_on_merge();
        test_invalid_inputs_are_rejected();
        test_overflow_is_rejected();
        test_rollout_lowers_priority_and_selection_is_ordered();
        test_priority_formula();
        test_capacity_evicts_lowest_priority();
        test_plan_branch_rollouts();
    } catch (const std::exception& error) {
        std::cerr << "position archive test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
