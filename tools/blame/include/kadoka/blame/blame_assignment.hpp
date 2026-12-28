#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::blame {

/*
{
  "責務": { "MoveRecord": "対局の1手（手数と着手の識別子）を表す" },
  "フィールド": {
    "ply": "手数（0始まり、対局内で厳密に増加する）",
    "move_id": "着手の識別子（空でない）"
  }
}
*/
struct MoveRecord {
    std::size_t ply = 0;
    std::string move_id;
};

/*
{
  "責務": { "CollapseEvent": "大崩壊が観測された手数と、その深刻度を表す" },
  "フィールド": {
    "ply": "崩壊を観測した手数",
    "severity": "深刻度（有限、0以上1以下）"
  }
}
*/
struct CollapseEvent {
    std::size_t ply = 0;
    double severity = 0.0;
};

/*
{
  "責務": { "BlameConfig": "遡る手数の範囲と、遠い手ほど弱める割合を設定する" },
  "フィールド": {
    "horizon": "崩壊の直前何手まで責任を配るか（1以上、既定6は合成分布で推定した仮の値、#53）",
    "discount": "1手遡るごとに掛ける重みの割合（0より大きく1以下、既定0.6は合成分布で推定した仮の値、#53）"
  }
}
*/
struct BlameConfig {
    std::size_t horizon = 6; // 仮の値: #53
    double discount = 0.6;   // 仮の値: #53
};

/*
{
  "責務": { "BlameShare": "1つの手に付いた責任の大きさを表す" },
  "フィールド": {
    "ply": "手数",
    "move_id": "着手の識別子",
    "blame": "責任の大きさ（0以上）"
  }
}
*/
struct BlameShare {
    std::size_t ply = 0;
    std::string move_id;
    double blame = 0.0;
};

/*
{
  "責務": { "BlameResult": "責任配分の結果と、配る手がなく配れなかった崩壊の件数を保持する" },
  "フィールド": {
    "shares": "責任を受けた手（手数の順）",
    "unattributed_events": "遡る範囲に手がなく配れなかった崩壊の件数"
  }
}
*/
struct BlameResult {
    std::vector<BlameShare> shares;
    std::size_t unattributed_events = 0;
};

/*
{
  "責務": { "assign_blame": "崩壊の直前の手へ、horizon 手までの範囲で責任を配る" },
  "処理": [
    "設定と入力の値域を検査する",
    "各崩壊について、崩壊より前で horizon 手以内の手を集める",
    "手からの距離に応じた重みを掛け、崩壊の深刻度に合わせて正規化して配る",
    "手ごとに合算し手数順に並べる"
  ],
  "引数": {
    "moves": "手数の昇順に並んだ着手一覧",
    "events": "崩壊の一覧",
    "config": "遡る範囲と減衰の設定"
  },
  "戻り値": { "result": "責任配分と未配分の件数" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、深刻度が非有限・範囲外、手数が増加しない、着手識別子が空の場合"
  }
}
*/
BlameResult assign_blame(std::span<const MoveRecord> moves, std::span<const CollapseEvent> events,
                         const BlameConfig& config);

} /* namespace kadoka::blame */
