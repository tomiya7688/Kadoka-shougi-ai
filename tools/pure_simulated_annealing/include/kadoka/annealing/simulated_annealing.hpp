#pragma once

// {
//   責務: [根手の候補を状態とするSimulated Annealingの純粋アルゴリズムを提供する。局面や合法手生成に依存せず、候補の評価は呼び出し側の関数で与える],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::annealing {

/*
{
  "責務": { "AnnealingConfig": "Simulated Annealingの設定（乱数seed・初期温度・冷却率・反復上限・校正の標本数）を保持する" },
  "フィールド": {
    "seed": "候補の並べ替えと近傍選択・受理判定に使う乱数seed。同じseedと同じ評価なら結果は同じになる",
    "initial_temperature": "初期温度。空なら校正（最初に評価した候補との評価差の中央値）で決める。0以上",
    "cooling_rate": "反復ごとに温度へ掛ける係数。0以上1以下（T ← cooling_rate * T）。既定0.95は暫定値 #484（20反復で温度が約3分の1になる緩やかな冷却。対局試験で調整する）",
    "max_iterations": "反復の上限。0なら反復しない。既定64は暫定値 #484（評価の上限は候補数が事実上の上限のため、反復数は計算量の目安として置く）",
    "calibration_samples": "初期温度を校正する時に評価差を取る候補数。初期温度を指定しない時は1以上が必要。既定8は暫定値 #484（評価差の中央値を安定させる最小限の標本数）"
  },
  "補足": ["既定値はすべて暫定の設定で、Issue #484 で確定する値ではない。各既定値の理由は上の各フィールドに書く"]
}
*/
struct AnnealingConfig {
    std::uint64_t seed = 0;
    std::optional<double> initial_temperature{};
    double cooling_rate = 0.95; // 暫定値 #484: 緩やかな冷却として置く。対局試験で調整する
    std::size_t max_iterations = 64; // 暫定値 #484: 計算量の目安として置く。対局試験で調整する
    std::size_t calibration_samples = 8; // 暫定値 #484: 評価差の中央値を安定させる最小限の標本数
};

/*
{
  "責務": { "RootScorer": "候補番号を受け取り、その候補の評価値（大きいほど良い）を返す関数" },
  "引数": { "candidate_index": "0以上候補数未満の候補番号" },
  "戻り値": { "score": "評価値。評価予算を使い切った場合は std::nullopt を返して探索を止めさせる" },
  "副作用": ["評価器の内部状態は変わり得る"],
  "補足": ["同じ候補番号には同じ評価値を返すこと。探索側は評価結果を覚えて再評価しない"]
}
*/
using RootScorer = std::function<std::optional<int>(std::size_t candidate_index)>;

/*
{
  "責務": { "StopReason": "探索が止まった理由を表す" },
  "値": {
    "IterationLimit": "反復上限に達した",
    "BudgetExhausted": "評価関数が予算切れ（nullopt）を返した",
    "NoCandidates": "候補が1つも無かった",
    "SingleCandidate": "候補が1つだけだったので近傍が無く、その候補を返した"
  }
}
*/
enum class StopReason : std::uint8_t {
    IterationLimit,
    BudgetExhausted,
    NoCandidates,
    SingleCandidate,
};

/*
{
  "責務": { "AnnealingResult": "Simulated Annealingの結果（最良候補・評価・反復の記録・温度・停止理由）を保持する" },
  "フィールド": {
    "best_index": "評価した候補のうち最も評価値が高い候補番号（同点は先に評価した方）。1つも評価できなければ空",
    "best_score": "best_index の評価値。best_index が空なら0",
    "initial_index": "seedで選んだ初期状態の候補番号。候補が0なら空",
    "iterations": "完了した反復数",
    "evaluations": "評価関数を呼んで得た評価の数（キャッシュ済みの候補は含まない）",
    "proposals": "各反復で提案した近傍の候補番号の列。現在の状態とは必ず別の候補",
    "accepted": "各反復で提案を受理したかの列（proposals と同じ長さ）",
    "temperatures": "各反復の判定に使った温度の列（proposals と同じ長さ）",
    "best_history": "各反復の終わりの最良評価値の列。値は減らず、単調に増加または据え置きになる",
    "initial_temperature": "使った初期温度（校正した値または指定値）",
    "final_temperature": "最後の冷却後の温度",
    "stop": "停止理由"
  }
}
*/
struct AnnealingResult {
    std::optional<std::size_t> best_index{};
    int best_score = 0;
    std::optional<std::size_t> initial_index{};
    std::size_t iterations = 0;
    std::size_t evaluations = 0;
    std::vector<std::size_t> proposals{};
    std::vector<bool> accepted{};
    std::vector<double> temperatures{};
    std::vector<int> best_history{};
    double initial_temperature = 0.0;
    double final_temperature = 0.0;
    StopReason stop = StopReason::IterationLimit;
};

/*
{
  "責務": { "run_simulated_annealing": "候補番号の範囲を近傍（別の候補）への遷移で歩き、評価値の大きい候補を最良として返す" },
  "処理": [
    "seedで候補の並べ替えを決め、先頭の候補を初期状態として評価する",
    "初期温度が未指定なら、並べ替えの後続の候補を calibration_samples 個まで評価し、初期評価との差の絶対値の中央値（下側の中央。1未満なら1）を初期温度にする",
    "現在の状態以外の候補を一様に1つ選んで評価する（評価済みならキャッシュを使う）",
    "差 Δ = 近傍の評価 - 現在の評価 が0以上なら受理し、負なら温度が正の時に確率 exp(Δ/T) で受理する",
    "受理・不受理にかかわらず最良の候補を別に保持し、温度を cooling_rate 倍する",
    "反復上限に達するか評価が予算切れになるまで繰り返す"
  ],
  "引数": {
    "candidate_count": "候補の数",
    "config": "探索の設定",
    "scorer": "候補の評価関数"
  },
  "戻り値": { "result": "最良候補・評価・反復の記録・温度・停止理由" },
  "副作用": ["評価関数を候補ごとに高々1回呼ぶ（予算切れの1回を除く）"],
  "エラー": {
    "std::invalid_argument": "cooling_rate が0から1の範囲外、または initial_temperature が負、または初期温度を校正するのに calibration_samples が0の時"
  },
  "補足": [
    "候補が0なら NoCandidates を返す。候補が1つなら評価だけして SingleCandidate を返す",
    "近傍は現在の状態以外の候補から選ぶ（同じ候補への自己遷移はしない）",
    "温度0では悪化を受理しない（貪欲法と同じ）",
    "乱数は std::mt19937_64 を使い、確率判定は上位53ビットから作る。実装系による分布の差を避けるため"
  ]
}
*/
[[nodiscard]] AnnealingResult run_simulated_annealing(std::size_t candidate_count, const AnnealingConfig& config,
                                                      const RootScorer& scorer);

} // namespace kadoka::annealing
