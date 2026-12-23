#pragma once

/*
{
  "責務": "Gumbel AlphaZero / Gumbel MuZero の少simulation policy improvement の純粋アルゴリズムを提供する（Issue #232）。局面・合法手生成・ニューラル評価器には依存せず、根の候補の評価は呼び出し側の関数（LeafValueFn）で与える",
  "依存": "標準ライブラリのみ",
  "補足": [
    "Gumbel top-k、Sequential Halving、補完価値（completed Q）、policy improvement の式を実装する",
    "ニューラルの policy logits / value と Core 局面への接続は、この文書の口（GumbelProblem）だけを定めている。実体は未実装で、前提は報告書の未解決点に書く"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::gumbel {

/*
{
  "責務": { "GumbelConfig": "Gumbel探索の設定（乱数seed・simulation予算・考慮する根の手数・補完価値の尺度）を保持する" },
  "フィールド": {
    "seed": "Gumbel雑音の乱数seed。同じseedと同じ評価なら結果は同じになる",
    "simulation_budget": "根の候補に対する評価（simulation）の総数の上限。0なら評価せず、Gumbel top-1 を返す",
    "max_considered_actions": "Sequential Halving に入れる根の候補数の上限（論文の m）。1以上。実際の候補数は min(これ, simulation_budget, 合法手数) になる",
    "c_visit": "sigma変換の visit 項の定数。既定値は論文で用いられる値を参考にし、Issue #232 で照合する",
    "c_scale": "sigma変換の尺度。既定値は論文で用いられる値を参考にし、Issue #232 で照合する。0以上"
  },
  "補足": ["policy logits と value は同じ手番側の視点で扱う。value は [-1, 1] を想定する"]
}
*/
struct GumbelConfig {
    std::uint64_t seed = 0;
    std::size_t simulation_budget = 16;
    std::size_t max_considered_actions = 16;
    double c_visit = 50.0;
    double c_scale = 1.0;
};

/*
{
  "責務": { "LeafValueFn": "根の候補番号を受け取り、その候補を1回 simulate した後の value（根の手番側の視点）を返す関数。ニューラル評価と Core 局面の展開はこの関数の内側で行う（口）" },
  "引数": { "action_index": "根の合法手の並びでの番号。0以上 logits の要素数未満" },
  "戻り値": { "value": "simulate 1回分の value（[-1, 1] を想定）。評価予算が尽きた場合は std::nullopt を返し、探索を止めさせる" },
  "副作用": ["評価器やノード木の内部状態は変わり得る"],
  "補足": ["同じ候補でも呼び出しごとに別の値を返してよい。探索側は候補ごとの平均 Q を記録する"]
}
*/
using LeafValueFn = std::function<std::optional<double>(std::size_t action_index)>;

/*
{
  "責務": { "GumbelProblem": "根の1局面分の入力（方策の logits・根の value・simulate 関数）を保持する。ニューラル評価器と Core の代わりになる口" },
  "フィールド": {
    "logits": "根の各合法手の方策 logits（policy の対数に相当。定数の加算には不変）。要素数が合法手数",
    "root_value": "根の value v_theta（根の手番側の視点）。補完価値の計算に使う",
    "simulate": "LeafValueFn。候補を1回評価する関数"
  }
}
*/
struct GumbelProblem {
    std::vector<double> logits;
    double root_value = 0.0;
    LeafValueFn simulate;
};

/*
{
  "責務": { "GumbelStopReason": "Gumbel探索が止まった理由を表す" },
  "値": {
    "NoActions": "合法手が1つも無かった",
    "BudgetExhausted": "simulation 予算を使い切った、または simulate が nullopt を返した",
    "Completed": "Sequential Halving を最後まで実行した"
  }
}
*/
enum class GumbelStopReason : std::uint8_t {
    NoActions,
    BudgetExhausted,
    Completed,
};

/*
{
  "責務": { "SequentialHalvingPhase": "Sequential Halving の1段（残す候補数と、候補ごとの評価回数）を表す" },
  "フィールド": {
    "candidates": "この段で評価する候補数",
    "visits_per_candidate": "この段で候補1つあたりに行う評価回数。1以上"
  }
}
*/
struct SequentialHalvingPhase {
    std::size_t candidates = 0;
    std::size_t visits_per_candidate = 0;
};

/*
{
  "責務": { "GumbelResult": "Gumbel探索の結果（選んだ手・改善後の方策・評価の記録・停止理由）を保持する" },
  "フィールド": {
    "selected_action": "選んだ根の手の番号。合法手が無ければ std::nullopt",
    "improved_policy": "policy improvement の結果の分布（全合法手、和が1）。学習の教師に使う",
    "visit_counts": "各合法手の評価回数",
    "completed_q": "各合法手の補完価値（評価済みは平均 Q、未評価は混合価値）",
    "simulations_used": "実際に使った評価の総数。simulation_budget 以下",
    "considered_actions": "Sequential Halving に入れた候補数",
    "stop": "停止理由"
  }
}
*/
struct GumbelResult {
    std::optional<std::size_t> selected_action{};
    std::vector<double> improved_policy{};
    std::vector<std::size_t> visit_counts{};
    std::vector<double> completed_q{};
    std::size_t simulations_used = 0;
    std::size_t considered_actions = 0;
    GumbelStopReason stop = GumbelStopReason::Completed;
};

/*
{
  "責務": "候補数 count と seed から、Gumbel(0,1) 雑音を count 個作る",
  "引数": { "count": "作る個数", "seed": "乱数seed" },
  "戻り値": "雑音の列。各要素は -log(-log(u)) で、u は (0,1) の一様乱数。同じ seed なら同じ列",
  "処理": [
    "std::mt19937_64 の出力だけから u を作る（処理系によらず同じ値になる）",
    "u は 2^53 分割の中点にして 0 と 1 を避ける"
  ]
}
*/
std::vector<double> gumbel_noise(std::size_t count, std::uint64_t seed);

/*
{
  "責務": "スコアの大きい順に k 個の添字を取り出す（Gumbel top-k の選択）",
  "引数": { "scores": "各候補のスコア（有限値）", "k": "取り出す個数。要素数を超えれば全件" },
  "戻り値": "スコアの大きい順の添字の列。同点は添字の小さい方を先にする",
  "処理": ["添字の列を作り、(スコアの大きい順, 添字の小さい順) で安定に並べ、先頭 k 件を取る"]
}
*/
std::vector<std::size_t> top_k_indices(const std::vector<double>& scores, std::size_t k);

/*
{
  "責務": "候補数と予算から、Sequential Halving の段の計画を作る",
  "引数": { "candidates": "最初に入れる候補数（m）", "budget": "使ってよい評価の総数" },
  "戻り値": "段の列。段数は ceil(log2(m)) で、1 以上。候補数は m から各段で半分（1未満にはならない）",
  "処理": [
    "段数 P を数え、1段あたりの予算を budget / P（1以上）にする",
    "各段の候補1つあたりの評価回数は、段の予算を候補数で割った値（1以上）にする"
  ],
  "補足": ["候補数が0なら空の列を返す。予算が候補数より少ない場合は、段ごとに1回以上の評価を割り当てるため総数が予算を超え得る。実行側は予算で止める"]
}
*/
std::vector<SequentialHalvingPhase> plan_sequential_halving(std::size_t candidates, std::size_t budget);

/*
{
  "責務": "評価済みの候補の平均 Q と根の value から、混合価値（未評価候補の補完値）を求める",
  "引数": {
    "root_value": "根の value v_theta",
    "policy": "各合法手の方策の確率（softmax(logits)、和が1）",
    "visits": "各合法手の評価回数",
    "q": "各合法手の平均 Q。評価回数0の要素は使わない"
  },
  "戻り値": "混合価値 v_mix。評価が1つも無ければ root_value",
  "処理": [
    "N を評価回数の総和とする",
    "評価済みの候補について sum_pi = Σπ、sum_pi_q = Σπq を求める",
    "v_mix = (v_theta + (N / sum_pi) * sum_pi_q) / (1 + N) を返す"
  ],
  "補足": ["式は論文（Danihelka et al., ICLR 2022）の補完価値の定義に基づく。原典の式との照合は Issue #232 の未解決点"]
}
*/
double mixed_value(double root_value, const std::vector<double>& policy, const std::vector<std::size_t>& visits,
                   const std::vector<double>& q);

/*
{
  "責務": "補完価値 q を sigma 変換して、logits に加える尺度にする",
  "引数": { "q": "補完価値", "max_visit_count": "全合法手の評価回数の最大値", "config": "c_visit と c_scale を含む設定" },
  "戻り値": "sigma(q) = (c_visit + max_visit_count) * c_scale * q",
  "処理": ["式を計算する"]
}
*/
double sigma_transform(double q, std::size_t max_visit_count, const GumbelConfig& config);

/*
{
  "責務": "全合法手の補完価値（completed Q）を求める。評価済みは平均 Q、未評価は混合価値にする",
  "引数": {
    "root_value": "根の value v_theta",
    "policy": "各合法手の方策の確率",
    "visits": "各合法手の評価回数",
    "q": "各合法手の平均 Q"
  },
  "戻り値": "各合法手の補完価値の列",
  "処理": ["mixed_value で v_mix を求め、評価回数が0の候補だけ v_mix に置き換える"]
}
*/
std::vector<double> completed_q_values(double root_value, const std::vector<double>& policy,
                                       const std::vector<std::size_t>& visits, const std::vector<double>& q);

/*
{
  "責務": "値の列を softmax で確率の列にする",
  "引数": { "values": "実数の列" },
  "戻り値": "和が1の確率の列。空なら空",
  "処理": ["最大値を引いてから exp を取り、和で割る（数値の桁あふれを避ける）"]
}
*/
std::vector<double> softmax(const std::vector<double>& values);

/*
{
  "責務": "Gumbel AlphaZero/MuZero の根の探索を行い、選んだ手と改善後の方策を返す。少ない simulation 予算でも、Gumbel top-k と Sequential Halving で候補を絞って評価する",
  "引数": {
    "config": "Gumbel探索の設定",
    "problem": "根の入力（logits・root_value・simulate）"
  },
  "戻り値": "GumbelResult。合法手が無ければ selected_action は空で stop は NoActions",
  "処理": [
    "1: logits の softmax を方策とし、seed から Gumbel 雑音を作る",
    "2: logits + 雑音 の上位 m 件を候補にする（m = min(max_considered_actions, simulation_budget, 合法手数)）",
    "3: 予算が0なら評価せず、logits + 雑音 の最大を選ぶ",
    "4: 段ごとに残っている候補を評価し、予算切れか nullopt で止める",
    "5: 段の終わりに logits + 雑音 + sigma(補完価値) の上位半分を残す",
    "6: 最後に候補の中で logits + 雑音 + sigma(補完価値) が最大の手を選ぶ",
    "7: 全合法手の logits + sigma(補完価値) の softmax を improved_policy にする"
  ],
  "エラー": "max_considered_actions が0なら std::invalid_argument を送出する",
  "副作用": ["problem.simulate を最大 simulation_budget 回呼ぶ"]
}
*/
GumbelResult run_gumbel_search(const GumbelConfig& config, const GumbelProblem& problem);

} // namespace kadoka::gumbel
