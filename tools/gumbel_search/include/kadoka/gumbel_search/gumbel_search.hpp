#pragma once

/* {
  "責務": "少ない探索回数で方策を改善する Gumbel 型の純粋部分（Gumbel top-k サンプリングと Sequential Halving による候補絞り込み）を提供する",
  "依存": "標準ライブラリのみ",
  "補足": "NN の学習本体は未実装（依存: 学習基盤, Issue #232）。ここでは評価関数を呼び出し側から受け取る"
} */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <span>
#include <vector>

namespace kadoka::gumbel_search {

/* {
  "責務": "GumbelConfig: 完了した Q 値を方策の強化量へ変換する係数を保持する",
  "フィールド": {
    "c_visit": "訪問数の影響を決める定数（既定 50。Gumbel AlphaZero 論文の既定値）",
    "c_scale": "Q 値の影響の大きさを決める係数（既定 1.0。論文の既定値）"
  },
  "エラー": "c_visit・c_scale が負または非有限なら invalid_argument（検証は利用側の関数で行う）"
} */
struct GumbelConfig {
    double c_visit = 50.0;
    double c_scale = 1.0;
};

/* {
  "責務": "sample_gumbels: 標準 Gumbel 分布に従う値を count 個サンプリングする",
  "処理": [
    "1: 一様乱数 u を開区間 (0,1) で引く（0 と 1 は引き直す）",
    "2: g = -log(-log(u)) を返す"
  ],
  "引数": {
    "count": "サンプル数",
    "rng": "乱数生成器（呼び出し側が所有し、状態が進む）"
  },
  "戻り値": "Gumbel 値の列（長さ count）",
  "副作用": "rng の内部状態が進む",
  "エラー": "なし"
} */
[[nodiscard]] std::vector<double> sample_gumbels(std::size_t count, std::mt19937_64& rng);

/* {
  "責務": "gumbel_top_k: logits に Gumbel 値を加えたスコアの上位 k 個の行動を、スコアの降順で返す（Gumbel top-k サンプリング）",
  "処理": [
    "1: logits と gumbels の長さが等しく、全て有限か検証する",
    "2: スコア = logits + gumbels を計算する",
    "3: スコアの降順（同点は添字の小さい順）で上位 min(k, 行動数) 個を返す"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度（有限値）",
    "gumbels": "行動ごとの Gumbel 値（logits と同じ長さ）",
    "k": "選ぶ個数（行動数を超えた分は行動数に丸める）"
  },
  "戻り値": "選んだ行動の添字（スコアの降順）",
  "副作用": "なし",
  "エラー": "長さ不一致・非有限値は invalid_argument"
} */
[[nodiscard]] std::vector<std::size_t> gumbel_top_k(std::span<const double> logits, std::span<const double> gumbels,
                                                    std::size_t k);

/* {
  "責務": "completed_q: 未訪問の行動を混合価値 v_mix で補い、全行動の完了 Q 値を返す",
  "処理": [
    "1: logits の softmax を方策 π とする（数値安定化のため最大値を引く）",
    "2: 訪問済みの行動について Σπ と Σπ・q を求め、v_mix = (root_value + N・Σπq/Σπ) / (1 + N) を計算する（N は訪問数の合計）",
    "3: 訪問済みの行動は q、未訪問の行動は v_mix を返す"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度（有限値）",
    "visits": "行動ごとの訪問回数",
    "q_values": "行動ごとの平均 Q 値（訪問済みの行動だけ読む。有限値）",
    "root_value": "根局面のネットワーク価値（有限値）"
  },
  "戻り値": "行動ごとの完了 Q 値",
  "副作用": "なし",
  "エラー": "長さ不一致・非有限値は invalid_argument",
  "補足": "訪問済みの行動が無ければ v_mix は root_value になる"
} */
[[nodiscard]] std::vector<double> completed_q(std::span<const double> logits, std::span<const std::uint32_t> visits,
                                              std::span<const double> q_values, double root_value);

/* {
  "責務": "sigma: 完了 Q 値を、方策改善に使うスコアの項 (c_visit + max_visits) * c_scale * q へ変換する",
  "処理": [
    "1: 係数の検証を行う",
    "2: (c_visit + max_visits) * c_scale * q を計算する"
  ],
  "引数": {
    "q": "完了 Q 値（有限値）",
    "max_visits": "全行動の訪問回数の最大値",
    "config": "係数"
  },
  "戻り値": "変換後のスコア項",
  "副作用": "なし",
  "エラー": "config が不正・q が非有限なら invalid_argument"
} */
[[nodiscard]] double sigma(double q, std::uint32_t max_visits, const GumbelConfig& config);

/* {
  "責務": "HalvingResult: Sequential Halving の結果（選んだ行動、行動ごとの訪問回数と平均 Q、使ったシミュレーション数）を保持する",
  "フィールド": {
    "action": "選んだ行動の添字",
    "visits": "行動ごとの訪問回数",
    "q_values": "行動ごとの平均 Q（未訪問は 0）",
    "simulations_used": "使ったシミュレーション数（予算以下）"
  }
} */
struct HalvingResult {
    std::size_t action = 0;
    std::vector<std::uint32_t> visits;
    std::vector<double> q_values;
    std::size_t simulations_used = 0;
};

// 1回の評価（シミュレーション）を行う関数。引数は行動の添字、戻り値は有限の価値。
using EvaluateFn = std::function<double(std::size_t)>;

/* {
  "責務": "sequential_halving: 上位 top_k 個の候補を予算内で評価し、半分ずつ絞り込んで最終的に1つの行動を選ぶ",
  "処理": [
    "1: 入力を検証し、Gumbel top-k で候補 m = min(top_k, 行動数) 個を選ぶ",
    "2: 候補を ceil(log2 m) 段に分け、各段で残りの候補に予算 budget / (段数 * 残り数) 回ずつ評価関数を呼ぶ（予算を超えない）",
    "3: 各段の後、g + logits + sigma(完了 Q) の降順で残りの半分（切り上げ）を残す",
    "4: 残りが1つか予算が尽きたら、残りのうちスコア最大の行動を返す"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度（有限値）",
    "gumbels": "行動ごとの Gumbel 値（logits と同じ長さ）",
    "root_value": "根局面のネットワーク価値（有限値）",
    "budget": "シミュレーションの上限回数（1以上）",
    "top_k": "最初に残す候補数（1以上）",
    "config": "完了 Q 値の係数",
    "evaluate": "1回の評価を行い有限の価値を返す関数"
  },
  "戻り値": "HalvingResult（行動・訪問回数・平均 Q・使用回数）",
  "副作用": "evaluate を最大 budget 回呼ぶ",
  "エラー": "不正な入力、評価値の非有限は invalid_argument",
  "補足": "候補が1つの場合は評価を行わず、その行動を返す"
} */
[[nodiscard]] HalvingResult sequential_halving(std::span<const double> logits, std::span<const double> gumbels,
                                               double root_value, std::size_t budget, std::size_t top_k,
                                               const GumbelConfig& config, const EvaluateFn& evaluate);

} // namespace kadoka::gumbel_search
