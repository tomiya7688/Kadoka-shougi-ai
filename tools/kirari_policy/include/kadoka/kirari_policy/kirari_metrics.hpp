#pragma once

#include "kadoka/kirari_policy/kirari_model.hpp"
#include "kadoka/kirari_policy/kirari_policy.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::shogi::kirari {

/*
{
  "責務": { "KirariLatencySummary": "推論時間の計測結果（件数、p50、p95）をミリ秒で保持する" },
  "フィールド": {
    "samples": "計測した回数",
    "p50_ms": "中央値（最近隣順位法）",
    "p95_ms": "95 パーセンタイル（最近隣順位法）"
  }
}
*/
struct KirariLatencySummary {
    std::size_t samples{0};
    double p50_ms{0.0};
    double p95_ms{0.0};
};

/*
{
  "責務": { "KirariGameResult": "1 局の結果を勝ち・引き分け・負けで表す" },
  "値": {
    "Win": "勝ち",
    "Draw": "引き分け（勝率の集計では 0.5 勝として数える）",
    "Loss": "負け"
  }
}
*/
enum class KirariGameResult : std::uint8_t {
    Win,
    Draw,
    Loss,
};

/*
{
  "責務": { "KirariGameRecord": "1 局の結果と、きらりちゃんの手の質の集計材料を保持する" },
  "フィールド": {
    "result": "きらりちゃんから見た結果",
    "own_moves": "きらりちゃんが指した手数",
    "serious_blunders": "重大悪手と判定された手数（判定は呼び出し側の評価器が行う）",
    "illegal_moves": "合法手でない手を指そうとした回数（通常は 0）"
  },
  "補足": ["対局の実行は含まない。結果は呼び出し側が対局ランナーから受け取る（#469）"]
}
*/
struct KirariGameRecord {
    KirariGameResult result{KirariGameResult::Draw};
    std::uint32_t own_moves{0};
    std::uint32_t serious_blunders{0};
    std::uint32_t illegal_moves{0};
};

/*
{
  "責務": { "KirariMatchMetrics": "複数局の勝率・重大悪手率・違反率を保持する" },
  "フィールド": {
    "games": "集計した局数",
    "win_rate": "(勝ち + 0.5 × 引き分け) ÷ 局数",
    "serious_blunder_rate": "重大悪手の総数 ÷ きらりちゃんの総手数",
    "illegal_move_rate": "非合法手の総数 ÷ きらりちゃんの総手数"
  },
  "補足": ["0.5 の扱いは一般的な勝率の数え方。閾値や目標値は持たない（#469）"]
}
*/
struct KirariMatchMetrics {
    std::size_t games{0};
    double win_rate{0.0};
    double serious_blunder_rate{0.0};
    double illegal_move_rate{0.0};
};

/*
{
  "責務": { "summarize_latency": "計測した推論時間の列から p50 と p95 を求める" },
  "処理": [
    "値が空でなく、すべて有限で 0 以上であることを確かめる",
    "昇順に並べ、最近隣順位法で p50 と p95 の順位を決めて値を取る"
  ],
  "引数": { "millis": "1 回ごとの推論時間（ミリ秒）" },
  "戻り値": { "summary": "件数、p50、p95" },
  "エラー": { "std::invalid_argument": "空、または値が有限でないか負" }
}
*/
[[nodiscard]] KirariLatencySummary summarize_latency(std::vector<double> millis);

/*
{
  "責務": { "measure_latency_ms": "作業を指定回数だけ実行し、1 回ごとの所要時間をミリ秒で返す" },
  "処理": [
    "steady_clock で、作業の前後の時刻の差を 1 回ごとに測る",
    "作業の結果は捨てる（呼び出し側が副作用の無い推論を渡す）"
  ],
  "引数": {
    "work": "計測する作業",
    "iterations": "実行する回数。1 以上"
  },
  "戻り値": { "millis": "回数と同じ長さの所要時間の列（ミリ秒）" },
  "エラー": { "std::invalid_argument": "iterations が 0" },
  "補足": ["計測値は実行環境に依存する。固定の目標値は持たない（#469）"]
}
*/
[[nodiscard]] std::vector<double> measure_latency_ms(const std::function<void()>& work, std::size_t iterations);

/*
{
  "責務": { "model_size_bytes": "モデル版の保存形式の大きさ（バイト）を返す" },
  "処理": ["serialize_model の結果の長さを返す。ファイルに書いた時の大きさと一致する"],
  "引数": { "model": "計測する版と重み" },
  "戻り値": { "bytes": "保存形式の大きさ" },
  "エラー": { "std::invalid_argument": "版または重みが不正" }
}
*/
[[nodiscard]] std::size_t model_size_bytes(const KirariModelFile& model);

/*
{
  "責務": { "weights_memory_bytes": "重みの配列が占める大きさ（バイト）を、要素数から求める" },
  "処理": ["各配列の要素数の合計に double の大きさを掛ける。計測ではなく形からの計算"],
  "引数": { "weights": "計測する重み" },
  "戻り値": { "bytes": "重みの要素が占める大きさ" }
}
*/
[[nodiscard]] std::size_t weights_memory_bytes(const KirariWeights& weights);

/*
{
  "責務": { "process_resident_bytes": "このプロセスの常駐メモリ（バイト）を OS から読む" },
  "処理": [
    "Linux では /proc/self/status の VmRSS を読み、kB をバイトに直す",
    "読めない環境では値を作らない"
  ],
  "戻り値": { "bytes": "常駐メモリ。読めない時は空" },
  "補足": ["Linux 以外では空を返す。その場合の代替値は持たない（#469）"]
}
*/
[[nodiscard]] std::optional<std::size_t> process_resident_bytes();

/*
{
  "責務": { "summarize_match": "複数局の結果から、勝率・重大悪手率・非合法手率を求める" },
  "処理": [
    "局数が 1 以上、各局の悪手数と非合法手数が手数以下、手数の合計が 1 以上であることを確かめる",
    "勝率は (勝ち + 0.5 × 引き分け) ÷ 局数、悪手率と非合法手率は総手数で割る"
  ],
  "引数": { "games": "集計する局の結果の列" },
  "戻り値": { "metrics": "局数と各率" },
  "エラー": { "std::invalid_argument": "局が空、総手数が 0、または個々の局の数が矛盾" },
  "補足": ["対局の実行はしない。重大悪手の判定は呼び出し側の評価器に従う（#469）"]
}
*/
[[nodiscard]] KirariMatchMetrics summarize_match(const std::vector<KirariGameRecord>& games);

} // namespace kadoka::shogi::kirari
