#include "kadoka/kirari_policy/kirari_metrics.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::kirari {

namespace {

/*
{
  "責務": { "nearest_rank": "昇順の並びから、最近隣順位法で指定のパーセンタイルの値を取る" },
  "処理": ["順位 = ceil(percent × n / 100) を整数の計算で求め、1 以上 n 以下に収めて値を返す"],
  "引数": {
    "sorted": "昇順に並んだ値（空でないこと）",
    "percent": "0 より大きく 100 以下の整数"
  },
  "戻り値": { "value": "その順位の値" }
}
*/
double nearest_rank(const std::vector<double>& sorted, std::size_t percent) {
    const std::size_t n = sorted.size();
    std::size_t rank = (percent * n + 99U) / 100U;
    rank = std::clamp<std::size_t>(rank, 1U, n);
    return sorted[rank - 1U];
}

} // namespace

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
KirariLatencySummary summarize_latency(std::vector<double> millis) {
    if (millis.empty()) {
        throw std::invalid_argument("kirari latency needs at least one sample");
    }
    for (const double value : millis) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument("kirari latency samples must be finite and non-negative");
        }
    }
    std::sort(millis.begin(), millis.end());
    KirariLatencySummary summary;
    summary.samples = millis.size();
    summary.p50_ms = nearest_rank(millis, 50U);
    summary.p95_ms = nearest_rank(millis, 95U);
    return summary;
}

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
std::vector<double> measure_latency_ms(const std::function<void()>& work, std::size_t iterations) {
    if (iterations == 0U) {
        throw std::invalid_argument("kirari latency iterations must be at least 1");
    }
    if (!work) {
        throw std::invalid_argument("kirari latency needs a work function");
    }
    std::vector<double> millis;
    millis.reserve(iterations);
    for (std::size_t i = 0; i < iterations; ++i) {
        const auto start = std::chrono::steady_clock::now();
        work();
        const auto stop = std::chrono::steady_clock::now();
        millis.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    return millis;
}

/*
{
  "責務": { "model_size_bytes": "モデル版の保存形式の大きさ（バイト）を返す" },
  "処理": ["serialize_model の結果の長さを返す。ファイルに書いた時の大きさと一致する"],
  "引数": { "model": "計測する版と重み" },
  "戻り値": { "bytes": "保存形式の大きさ" },
  "エラー": { "std::invalid_argument": "版または重みが不正" }
}
*/
std::size_t model_size_bytes(const KirariModelFile& model) {
    return serialize_model(model).size();
}

/*
{
  "責務": { "weights_memory_bytes": "重みの配列が占める大きさ（バイト）を、要素数から求める" },
  "処理": ["各配列の要素数の合計に double の大きさを掛ける。計測ではなく形からの計算"],
  "引数": { "weights": "計測する重み" },
  "戻り値": { "bytes": "重みの要素が占める大きさ" }
}
*/
std::size_t weights_memory_bytes(const KirariWeights& weights) {
    const std::size_t elements =
        weights.w_input.size() + weights.w_move.size() + weights.bias.size() + weights.out.size();
    return elements * sizeof(double);
}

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
std::optional<std::size_t> process_resident_bytes() {
    std::ifstream status("/proc/self/status");
    if (!status) {
        return std::nullopt;
    }
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("VmRSS:", 0) != 0) {
            continue;
        }
        try {
            const std::size_t kilobytes = std::stoull(line.substr(6));
            return kilobytes * 1024U;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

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
KirariMatchMetrics summarize_match(const std::vector<KirariGameRecord>& games) {
    if (games.empty()) {
        throw std::invalid_argument("kirari match summary needs at least one game");
    }
    std::size_t wins = 0;
    std::size_t draws = 0;
    std::size_t total_moves = 0;
    std::size_t total_blunders = 0;
    std::size_t total_illegal = 0;
    for (const KirariGameRecord& game : games) {
        if (game.serious_blunders > game.own_moves || game.illegal_moves > game.own_moves) {
            throw std::invalid_argument("kirari game counts exceed the number of own moves");
        }
        switch (game.result) {
        case KirariGameResult::Win:
            ++wins;
            break;
        case KirariGameResult::Draw:
            ++draws;
            break;
        case KirariGameResult::Loss:
            break;
        }
        total_moves += game.own_moves;
        total_blunders += game.serious_blunders;
        total_illegal += game.illegal_moves;
    }
    if (total_moves == 0U) {
        throw std::invalid_argument("kirari match summary needs at least one own move");
    }
    KirariMatchMetrics metrics;
    metrics.games = games.size();
    metrics.win_rate =
        (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / static_cast<double>(games.size());
    metrics.serious_blunder_rate = static_cast<double>(total_blunders) / static_cast<double>(total_moves);
    metrics.illegal_move_rate = static_cast<double>(total_illegal) / static_cast<double>(total_moves);
    return metrics;
}

} // namespace kadoka::shogi::kirari
