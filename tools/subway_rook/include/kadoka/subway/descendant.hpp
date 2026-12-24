#pragma once

/*
{
  "責務": "地下鉄由来の局面（Descendant）の保存項目を値として表し、1行の文字列にする（Issue #338 の 12. Descendant Specialization）",
  "依存": ["kadoka_shogi_subway_rook の route_planner（路線）", "territory（Railway State・データ区分）"],
  "補足": "データの生成と保存は未実装（依存: 対局評価・学習。#338）"
}
*/

#include "kadoka/subway/route_planner.hpp"
#include "kadoka/subway/territory.hpp"

#include <string>
#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "DescendantRecord": "地下鉄由来の局面に保存する項目を保持する" },
  "フィールド": {
    "subway_origin": "地下鉄飛車から始まった局面か",
    "underground_rank": "路線の地下の段（自陣最下段。1〜9）",
    "destination_file": "行き先の筋（1〜9）",
    "surface_exit": "行き先から敵陣へ1手で出られるか",
    "reroute_count": "迂回した回数（0 以上）",
    "bucket": "データ区分（bucket_for_state の結果）"
  },
  "補足": ["route_id は underground_rank と destination_file の組で表す"]
}
*/
struct DescendantRecord {
    bool subway_origin{false};
    int underground_rank{0};
    int destination_file{0};
    bool surface_exit{false};
    int reroute_count{0};
    DatasetBucket bucket{DatasetBucket::Descendant};
};

/*
{
  "責務": { "make_descendant_record": "選んだ路線と進行段階から、地下鉄由来の保存項目を作る" },
  "処理": [
    "reroute_count が 0 未満なら std::invalid_argument を投げる",
    "行き先の筋が 1〜9 の外、または地下の段が 1〜9 の外なら std::invalid_argument を投げる",
    "bucket は bucket_for_state(state) で決める",
    "路線の underground_rank・destination_file・surface_exit を写す"
  ],
  "引数": {
    "route": "選んだ路線",
    "state": "Railway State",
    "subway_origin": "地下鉄飛車から始まった局面か",
    "reroute_count": "迂回した回数"
  },
  "戻り値": { "record": "保存項目" },
  "エラー": "不正な値は std::invalid_argument"
}
*/
[[nodiscard]] DescendantRecord make_descendant_record(const RookRoute& route, RailwayState state, bool subway_origin,
                                                      int reroute_count);

/*
{
  "責務": { "format_descendant_record": "保存項目を1行の文字列にする" },
  "処理": [
    "subway_origin=true|false;route=地下の段-行き先の筋;surface_exit=true|false;reroute_count=n の順に連結する",
    "bucket は含めない（state から再計算できるため）"
  ],
  "引数": { "record": "保存項目" },
  "戻り値": { "line": "1行の文字列（例: subway_origin=true;route=9-7;surface_exit=false;reroute_count=0）" }
}
*/
[[nodiscard]] std::string format_descendant_record(const DescendantRecord& record);

/*
{
  "責務": { "count_reroutes": "進行段階の履歴から、迂回（Rerouting へ入った回数）を数える（Issue #338 の 9. Rerouting）" },
  "処理": [
    "履歴を先頭から順に見て、直前が Rerouting 以外で今回が Rerouting の箇所を1回と数える",
    "Rerouting が続く間は数えない（1つの迂回として扱う）",
    "履歴が空なら 0"
  ],
  "引数": { "history": "手ごとの Railway State の並び（古い順）" },
  "戻り値": { "count": "迂回の回数（0 以上）" },
  "補足": ["reroute_count の値として make_descendant_record に渡せる", "探索の履歴を集める部分は未実装（依存: Engine の履歴。#338）"]
}
*/
[[nodiscard]] int count_reroutes(const std::vector<RailwayState>& history);

} /* namespace kadoka::shogi::subway */
