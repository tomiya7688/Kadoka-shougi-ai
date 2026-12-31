#pragma once

/*
{
  "責務": "対局の手順から地下鉄の局面サンプル（Descendant と Anti-Subway の hard 例を含む）を作り、保存形式に変換する（Issue #338 の 12. と 13.）",
  "依存": ["kadoka_shogi_subway_rook の route_tracker と descendant"]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/subway/descendant.hpp"
#include "kadoka/subway/route_tracker.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "SampleSource": "サンプルの出どころを表す（局面だけでは決まらない区分を付ける）" },
  "値": {
    "Gameplay": "通常の対局",
    "Canonical": "基本形・定跡の手順",
    "AntiSubway": "対策の相手との対局（妨害された局面を hard 例にする）",
    "WeirdDeviation": "変則な相手との対局"
  }
}
*/
enum class SampleSource : std::uint8_t {
    Gameplay,
    Canonical,
    AntiSubway,
    WeirdDeviation,
};

/*
{
  "責務": { "SubwaySample": "学習・評価データの1局面を保持する" },
  "フィールド": {
    "sfen": "局面",
    "color": "地下鉄飛車を見る側",
    "state": "Railway State",
    "bucket": "データ区分",
    "subway_origin": "地下鉄由来か",
    "underground_rank": "路線の地下の段（路線が無ければ 0）",
    "destination_file": "行き先の筋（路線が無ければ 0）",
    "surface_exit": "敵陣への出口があるか",
    "reroute_count": "迂回の累計"
  }
}
*/
struct SubwaySample {
    std::string sfen;
    Color color{Color::Black};
    RailwayState state{RailwayState::Outside};
    DatasetBucket bucket{DatasetBucket::OutsideControl};
    bool subway_origin{false};
    int underground_rank{0};
    int destination_file{0};
    bool surface_exit{false};
    int reroute_count{0};
};

/*
{
  "責務": { "collect_subway_samples": "開始局面と手順を順に観測して、各局面のサンプルを作る" },
  "処理": [
    "開始局面と各手の後の局面を RouteTracker に渡す",
    "区分は bucket_for_state の値。Descendant はそのまま残す",
    "Canonical・WeirdDeviation は他の区分を出どころの区分に置き換える",
    "AntiSubway は妨害（塞がれた・迂回・放棄）された局面だけを置き換える"
  ],
  "引数": {
    "opening": "開始局面",
    "moves": "合法な手順",
    "color": "地下鉄飛車を見る側",
    "source": "出どころ"
  },
  "戻り値": { "samples": "手数+1 件のサンプル" }
}
*/
[[nodiscard]] std::vector<SubwaySample> collect_subway_samples(const Position& opening, const std::vector<Move>& moves,
                                                               Color color, SampleSource source);

/*
{
  "責務": { "serialize_subway_samples": "サンプル列をタブ区切りの保存形式にする（1行1件）" },
  "引数": { "samples": "サンプル列" },
  "戻り値": { "text": "保存形式" }
}
*/
[[nodiscard]] std::string serialize_subway_samples(const std::vector<SubwaySample>& samples);

/*
{
  "責務": { "parse_subway_samples": "保存形式をサンプル列へ戻す" },
  "引数": { "text": "保存形式" },
  "戻り値": { "samples": "サンプル列" },
  "エラー": "列数や値が不正なら std::invalid_argument"
}
*/
[[nodiscard]] std::vector<SubwaySample> parse_subway_samples(std::string_view text);

} // namespace kadoka::shogi::subway
