#pragma once

#include "kadoka/archive/position_archive.hpp"
#include "kadoka/relabel/relabeler.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::archive {

/* {
  "責務": "to_relabel_source: archiveの保存局面を、Active Re-evaluationの入力RelabelSourceへ変換する",
  "処理": [
    "1: 出典のdataset_id、dataset_revision、sample_idが空でないか検証する",
    "2: 局面と出典を写す",
    "3: 元の着手ラベルと評価ラベルはarchiveに保持しないため、空（nullopt）のまま残す"
  ],
  "引数": ["entry: archiveに保存された局面"],
  "戻り値": ["source: 再評価へ渡せる元サンプル識別子と局面"],
  "エラー": ["出典IDまたはrevisionが空の場合はstd::invalid_argument"],
  "副作用": []
} */
[[nodiscard]] relabel::RelabelSource to_relabel_source(const ArchiveEntry& entry);

/* {
  "責務": "select_relabel_sources: 優先度の高い保存局面を、再評価の入力RelabelSourceの一覧として返す",
  "処理": [
    "1: PositionArchive::select_branch_rootsで優先度順の起点を選ぶ",
    "2: 各起点の保存内容を探し、to_relabel_sourceで変換する",
    "3: 起点の順序を保ったまま返す"
  ],
  "引数": [
    "archive: 起点を選ぶ保存領域",
    "count: 返す最大件数。0なら空"
  ],
  "戻り値": ["sources: 優先度の降順の再評価入力。保存数が足りなければ全件"],
  "エラー": ["変換できない保存内容はstd::invalid_argument、起点が見つからない場合はstd::logic_error"],
  "副作用": ["archiveの内容は変更しない"]
} */
[[nodiscard]] std::vector<relabel::RelabelSource> select_relabel_sources(const PositionArchive& archive,
                                                                         std::size_t count);

} /* namespace kadoka::archive */
