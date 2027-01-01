#pragma once

#include "kadoka/mine_fox/fox_engine.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "TrainingRunnerRequest": "runner 経由で自己対局学習を依頼する内容を保持する" },
  "フィールド": {
    "cores": "使う CPU コア数。1 だけを受け付ける（#504 の指定）",
    "self_play": "自己対局の設定"
  },
  "補足": ["並列化は行わない。複数コアの指定は拒否する（#504）"]
}
*/
struct TrainingRunnerRequest {
    std::uint32_t cores{1};
    SelfPlayConfig self_play{};
};

/*
{
  "責務": { "TrainingRunnerResult": "runner 経由の学習の結果を保持する" },
  "フィールド": {
    "report": "自己対局の集計",
    "checkpoint": "学習後の store の checkpoint テキスト（kadoka.mine_fox_checkpoint.v1）"
  }
}
*/
struct TrainingRunnerResult {
    SelfPlayReport report{};
    std::string checkpoint{};
};

/*
{
  "責務": { "run_training_via_runner": "1コア指定の runner 受け口として、自己対局学習を実行し checkpoint を返す" },
  "処理": [
    "cores が 1 以外なら拒否する（#504 の 1 コア指定）",
    "run_self_play で store を学習させる",
    "学習後の store を serialize_checkpoint で文字列にする"
  ],
  "引数": { "store": "学習対象の経験表（null 不可）", "request": "runner への依頼内容", "opening": "開始局面" },
  "戻り値": { "result": "集計と checkpoint テキスト" },
  "副作用": { "store": "学習され、世代が進む" },
  "エラー": { "std::invalid_argument": "cores が 1 以外、store が null、または自己対局の設定が不正" }
}
*/
[[nodiscard]] TrainingRunnerResult run_training_via_runner(const std::shared_ptr<ExperienceStore>& store,
                                                           const TrainingRunnerRequest& request,
                                                           const Position& opening);

} // namespace kadoka::shogi::mine_fox
