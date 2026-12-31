#pragma once

/*
{
  "責務": "地下鉄の版と任意の相手（対策の集団や他の専門AI）を先後を入れ替えて対局し、地下鉄の指標とサンプルを集める（Issue #338 の 10.・17.・18.）",
  "依存": ["kadoka_shogi_runtime（対局）", "kadoka_shogi_subway_rook の subway_detail と subway_dataset"],
  "補足": "#337 の Engine はこのブランチの main に無いため、相手に渡す接続だけが未接続（依存: #337）"
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/subway/subway_dataset.hpp"

#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "BenchmarkResult": "地下鉄側から見た対局の集計を保持する" },
  "フィールド": {
    "games": "局数",
    "wins": "地下鉄側の勝ち",
    "losses": "地下鉄側の負け",
    "others": "引き分け・未解決",
    "illegal_outputs": "両者の不正出力",
    "adopted": "地下鉄を作った局数",
    "surfaced": "敵陣へ出た局数",
    "abandoned": "放棄した局数",
    "blocked_games": "塞がれた局面があった局数",
    "rerouted_games": "迂回した局数",
    "samples": "全局の地下鉄側のサンプル"
  }
}
*/
struct BenchmarkResult {
    int games{0};
    int wins{0};
    int losses{0};
    int others{0};
    int illegal_outputs{0};
    int adopted{0};
    int surfaced{0};
    int abandoned{0};
    int blocked_games{0};
    int rerouted_games{0};
    std::vector<SubwaySample> samples;
};

/*
{
  "責務": { "run_subway_benchmark": "各開始局面で先後を入れ替えて2局ずつ対局する" },
  "引数": {
    "subway": "地下鉄側の Engine",
    "opponent": "相手の Engine",
    "openings": "開始局面（空なら std::invalid_argument）",
    "limits": "対局の上限",
    "source": "サンプルの出どころ"
  },
  "戻り値": { "result": "集計とサンプル" },
  "副作用": "両 Engine の search を呼ぶ",
  "エラー": "openings が空なら std::invalid_argument"
}
*/
[[nodiscard]] BenchmarkResult run_subway_benchmark(Engine& subway, Engine& opponent,
                                                   const std::vector<Position>& openings,
                                                   const runtime::MatchLimits& limits, SampleSource source);

} // namespace kadoka::shogi::subway
