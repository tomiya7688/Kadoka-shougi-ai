#pragma once

#include "kadoka/foreshadow/reanalysis.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::foreshadow {

/*
{
  "責務": { "mark_opponent_dependent": "相手依存と判定した手のラベルを負例に変える" },
  "引数": { "result": "再解析の結果（書き換える）", "ply": "相手依存の手の手数" },
  "戻り値": { "changed": "該当の手があれば true" }
}
*/
bool mark_opponent_dependent(ReanalysisResult& result, std::size_t ply);

/*
{
  "責務": { "foreshadow_ranking": "正例の手を伏線スコアの降順（同点は手数の順）に並べる（伏線ランキング）" },
  "引数": { "result": "再解析の結果" },
  "戻り値": { "indices": "result.moves の添字" }
}
*/
std::vector<std::size_t> foreshadow_ranking(const ReanalysisResult& result);

/*
{
  "責務": { "explain_move": "対局後の説明文（直後の効果・回収の手数・事象・反事実の差）を作る" },
  "引数": { "result": "再解析の結果", "index": "result.moves の添字" },
  "戻り値": { "text": "日本語の説明。手数は1始まり" },
  "エラー": "添字が範囲外なら std::out_of_range"
}
*/
std::string explain_move(const ReanalysisResult& result, std::size_t index);

/*
{
  "責務": { "to_visualization_json": "GUI（#323）が表示する伏線のデータを JSON にする" },
  "引数": { "result": "再解析の結果" },
  "戻り値": { "json": "手ごとの内訳・credit の時系列・グラフ・停止理由を持つ JSON。手数は0始まり" },
  "補足": [ "描画（棋譜上の線、payoff 曲線）は #323 側で行う。payoff 曲線は ForeshadowPredictor::predict で得る" ]
}
*/
std::string to_visualization_json(const ReanalysisResult& result);

/*
{
  "責務": { "BenchmarkReport": "伏線の固有指標を保持する。分母が 0 の指標は未設定にする" },
  "フィールド": {
    "moves": "解析した手の数",
    "mean_foreshadow_score": "正例の伏線スコアの平均",
    "mean_first_effective_delay": "回収した手の最初の回収までの遅延の平均",
    "payoff_realized_rate": "回収 / (回収 + 未回収)。打ち切りは除く",
    "false_foreshadow_rate": "回収した手のうち正例でない割合",
    "robust_rate": "回収した手のうち相手依存でない割合",
    "quiet_move_rate": "静かな手の割合",
    "long_horizon_discoveries": "遅延が long_delay 以上で回収した正例の数",
    "causal_precision": "正例のうち正解の手数の集合に含まれる割合（正解が無ければ未設定）",
    "replays": "反事実の再生回数の合計（計算コスト）"
  },
  "補足": [ "Rating と人の棋譜レビューはリーグ側の測定のため含めない" ]
}
*/
struct BenchmarkReport {
    std::size_t moves = 0;
    std::optional<double> mean_foreshadow_score;
    std::optional<double> mean_first_effective_delay;
    std::optional<double> payoff_realized_rate;
    std::optional<double> false_foreshadow_rate;
    std::optional<double> robust_rate;
    std::optional<double> quiet_move_rate;
    std::size_t long_horizon_discoveries = 0;
    std::optional<double> causal_precision;
    std::size_t replays = 0;
};

/*
{
  "責務": { "GroundTruth": "1局の中で本当に伏線だった手数の正解を表す" },
  "フィールド": { "game_id": "対局の識別子", "plies": "正解の手数" }
}
*/
struct GroundTruth {
    std::string game_id;
    std::vector<std::size_t> plies;
};

/*
{
  "責務": { "run_benchmark": "再解析の結果から固有指標を集計する" },
  "引数": {
    "results": "再解析の結果の列",
    "truths": "正解（空でよい。正解のある対局だけで causal_precision を計算する）",
    "long_delay": "長期とみなす遅延の下限。既定は仮の値 #371"
  },
  "戻り値": { "report": "指標" }
}
*/
BenchmarkReport run_benchmark(std::span<const ReanalysisResult> results, std::span<const GroundTruth> truths,
                              std::size_t long_delay = 20 /* 仮の値 #371 */);

} // namespace kadoka::foreshadow
