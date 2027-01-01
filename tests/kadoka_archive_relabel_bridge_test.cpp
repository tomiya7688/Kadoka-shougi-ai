#include "kadoka/archive/relabel_bridge.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::archive::ArchiveObservation;
using kadoka::archive::ArchivePolicy;
using kadoka::archive::PositionArchive;
using kadoka::archive::select_relabel_sources;
using kadoka::archive::to_relabel_source;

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
  "処理": ["1: 出典を固定した観測を作り、局面・出現回数・不一致・損失を設定する"],
  "引数": [
    "sfen: 局面",
    "sample_id: 出典サンプルID",
    "occurrence_count: 出現回数",
    "disagreement: engine disagreement",
    "loss: 損失の深刻度"
  ],
  "戻り値": ["observation: 観測"],
  "エラー": [],
  "副作用": []
} */
ArchiveObservation observation(const std::string& sfen, const std::string& sample_id,
                               const std::uint64_t occurrence_count, const double disagreement, const double loss) {
    ArchiveObservation value;
    value.position_sfen = sfen;
    value.dataset_id = "dataset";
    value.dataset_revision = "rev-1";
    value.sample_id = sample_id;
    value.occurrence_count = occurrence_count;
    value.engine_disagreement = disagreement;
    value.loss_severity = loss;
    return value;
}

/* {
  "責務": "test_conversion_copies_source_and_leaves_labels_empty: 変換が出典と局面を写し、元ラベルを作らないことを検証する",
  "処理": [
    "1: 不一致局面をarchiveへ登録する",
    "2: 保存内容を RelabelSource へ変換する",
    "3: 出典・局面を確認し、着手と評価が空のままであることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["検証の失敗はruntime_errorで報告する"],
  "副作用": []
} */
void test_conversion_copies_source_and_leaves_labels_empty() {
    PositionArchive archive(ArchivePolicy{});
    archive.add_observation(observation(kSfenA, "sample-a", 1, 0.9, 0.0));
    const auto roots = select_relabel_sources(archive, 1);
    require(roots.size() == 1, "保存した局面を1件変換すること");
    require(roots[0].dataset_id == "dataset" && roots[0].dataset_revision == "rev-1" &&
                roots[0].sample_id == "sample-a" && roots[0].position_sfen == kSfenA,
            "出典と局面を写すこと");
    require(!roots[0].observed_move_usi.has_value() && !roots[0].observed_score_cp.has_value(),
            "元の着手と評価を作らないこと");

    const auto* entry = archive.find(kSfenA);
    require(entry != nullptr, "変換元の保存局面が見つかること");
    const auto direct = to_relabel_source(*entry);
    require(direct.sample_id == "sample-a" && direct.position_sfen == kSfenA, "単体変換も同じ内容になること");
}

/* {
  "責務": "test_conversion_rejects_empty_provenance: 出典が空の保存内容を拒否することを検証する",
  "処理": [
    "1: 出典IDを空にした保存内容を作る",
    "2: to_relabel_source が invalid_argument を送出することを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["検証の失敗はruntime_errorで報告する"],
  "副作用": []
} */
void test_conversion_rejects_empty_provenance() {
    PositionArchive archive(ArchivePolicy{});
    archive.add_observation(observation(kSfenB, "sample-b", 1, 0.9, 0.0));
    const auto* entry = archive.find(kSfenB);
    require(entry != nullptr, "保存局面が見つかること");

    kadoka::archive::ArchiveEntry broken = *entry;
    broken.dataset_revision.clear();
    bool rejected = false;
    try {
        (void)to_relabel_source(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "revisionが空の出典を拒否すること");
}

/* {
  "責務": "test_selection_follows_priority_and_count: 選択が優先度順・件数上限に従い、rollout後の順序変化を反映することを検証する",
  "処理": [
    "1: 3件を保存し、1件目を優先させる",
    "2: 0件・上限件数・全件の結果を確認する",
    "3: rolloutで1位の優先度を下げ、順序が変わることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": ["検証の失敗はruntime_errorで報告する"],
  "副作用": []
} */
void test_selection_follows_priority_and_count() {
    PositionArchive archive(ArchivePolicy{});
    archive.add_observation(observation(kSfenA, "sample-a", 1, 0.9, 0.0));
    archive.add_observation(observation(kSfenB, "sample-b", 1, 0.6, 0.0));
    archive.add_observation(observation(kSfenC, "sample-c", 1, 0.5, 0.0));

    require(select_relabel_sources(archive, 0).empty(), "0件なら空を返すこと");
    const auto top_two = select_relabel_sources(archive, 2);
    require(top_two.size() == 2, "上限件数だけ返すこと");
    require(top_two[0].position_sfen == kSfenA && top_two[1].position_sfen == kSfenB, "優先度の降順で返すこと");
    const auto all = select_relabel_sources(archive, 10);
    require(all.size() == 3, "保存数が足りなければ全件返すこと");

    require(archive.record_rollout(kSfenA), "rollout元の局面を記録できること");
    const auto after = select_relabel_sources(archive, 3);
    require(after.size() == 3 && after[0].position_sfen == kSfenB, "rollout後は別の局面が先頭になること");
    require(archive.size() == 3, "選択で保存内容が変わらないこと");
}

} // namespace

/* {
  "責務": "main: archiveからRelabelSourceへの変換と選択の回帰条件を実行する",
  "処理": ["1: 各検証を順に実行する", "2: 失敗があれば理由を表示して終了コード1を返す"],
  "引数": [],
  "戻り値": ["exit_code: 全件成功なら0"],
  "エラー": ["検証の失敗は理由を標準エラーへ出力する"]
} */
int main() {
    try {
        test_conversion_copies_source_and_leaves_labels_empty();
        test_conversion_rejects_empty_provenance();
        test_selection_follows_priority_and_count();
    } catch (const std::exception& error) {
        std::cerr << "archive relabel bridge test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
