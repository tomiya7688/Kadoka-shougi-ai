#pragma once

// {
//   責務: [根手の候補を状態とするTabu Searchの純粋アルゴリズムを提供する。局面や合法手生成に依存せず、候補の評価は呼び出し側の関数で与える],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::tabu {

/*
{
  "責務": { "TabuConfig": "Tabu Searchの設定（乱数seed・近傍の大きさ・tabu tenure・反復上限・aspiration）を保持する" },
  "フィールド": {
    "seed": "候補の並べ替えに使う乱数seed。同じseedと同じ評価なら結果は同じになる",
    "neighborhood_size": "1反復で評価・比較する候補の最大数。1以上",
    "tenure": "一度選んだ候補をtabuにする反復数。0ならtabuを使わない",
    "max_iterations": "反復の上限。0なら反復しない",
    "aspiration_on_best_update": "最良値が更新された時にtabuを解除するか。falseなら解除しない",
    "time_up": "反復の先頭ごとに呼ぶ停止判定。true を返したら BudgetExhausted で止める。空なら判定しない（#542）"
  },
  "補足": [
    "既定値は暫定の設定で、Issueの確定値ではない（実装時点の既定値。暫定値 #542）",
    "評価済みの候補だけで進む反復は評価関数を呼ばないため、time_up で時間上限を確かめる（#542）",
    "max_evaluations は評価回数の上限（0なら無制限）。stagnation_limit は構造的近傍で最良が更新されない反復がこの数に達したら再出発する（0なら停滞での再出発なし。暫定値 #542）"
  ]
}
*/
struct TabuConfig {
    std::uint64_t seed = 0;
    std::size_t neighborhood_size = 4;
    std::size_t tenure = 5;
    std::size_t max_iterations = 64;
    bool aspiration_on_best_update = true;
    // 反復の先頭で呼ぶ停止判定（空なら判定しない）。時間上限の確認に使う（#542）
    std::function<bool()> time_up{};
    // 評価回数の上限（0なら無制限）。比較実験で条件を揃える（#542）
    std::size_t max_evaluations = 0;
    // 構造的近傍の停滞による再出発までの反復数（0なら無効。暫定値 #542）
    std::size_t stagnation_limit = 4;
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
    "NoCandidates": "候補が1つも無かった"
  }
}
*/
enum class StopReason : std::uint8_t {
    IterationLimit,
    BudgetExhausted,
    NoCandidates,
};

/*
{
  "責務": { "TabuResult": "Tabu Searchの結果（最良候補・評価・反復の記録・停止理由）を保持する" },
  "フィールド": {
    "best_index": "評価した候補のうち最も評価値が高い候補番号。1つも評価できなければ空",
    "best_score": "best_index の評価値。best_index が空なら0",
    "iterations": "実行した反復数",
    "evaluations": "評価関数を呼んで得た評価の数",
    "trace": "各反復で選んだ候補番号の列",
    "best_history": "各反復の終わりの最良評価値の列。値は減らず、単調に増加または据え置きになる",
    "trace_scores": "trace の各候補の評価値",
    "restarts": "構造的近傍で再出発（diversification）した回数",
    "stop": "停止理由"
  }
}
*/
struct TabuResult {
    std::optional<std::size_t> best_index{};
    int best_score = 0;
    std::size_t iterations = 0;
    std::size_t evaluations = 0;
    std::vector<std::size_t> trace{};
    std::vector<int> best_history{};
    StopReason stop = StopReason::IterationLimit;
    std::vector<int> trace_scores{};
    std::size_t restarts = 0;
};

/*
{
  "責務": { "CandidateAttributes": "候補（根手）の構造を表す属性。近傍の定義と tabu 属性に使う" },
  "フィールド": {
    "origin": "移動元の升（打つ手は駒種ごとの別の番号）",
    "target": "移動先の升",
    "promote": "成るかどうか（同じ移動元・移動先の候補を区別する情報）"
  }
}
*/
struct CandidateAttributes {
    int origin = 0;
    int target = 0;
    bool promote = false;
};

/*
{
  "責務": { "run_tabu_search": "候補番号の範囲をtabu付きの近傍探索で歩き、評価値が最も高い候補を返す" },
  "処理": [
    "seedで候補の並べ替え順を決める",
    "tabuでない候補のうち、未評価を並べ順で優先し、足りなければ評価済みを評価値の高い順に近傍へ入れる",
    "近傍の未評価候補を評価し、予算切れならそこで止める",
    "近傍の中で最も評価値が高い候補を選び、tabu列の末尾に加える（tenureを超えた古い項目は捨てる）",
    "全候補がtabuなら最も古いtabuを解除して近傍を作り直す",
    "新しい評価が最良値を更新したらaspiration_on_best_updateの時にtabuを全て解除する",
    "反復の先頭で time_up を確かめ、真なら BudgetExhausted で止める（#542）",
    "反復上限に達するまで繰り返す"
  ],
  "引数": {
    "candidate_count": "候補の数",
    "config": "探索の設定",
    "scorer": "候補の評価関数"
  },
  "戻り値": { "result": "最良候補・評価・反復の記録・停止理由" },
  "副作用": ["評価関数を候補ごとに高々1回呼ぶ（予算切れの1回を除く）"],
  "エラー": {
    "std::invalid_argument": "neighborhood_size が0の時"
  },
  "補足": [
    "候補が0なら NoCandidates を返す",
    "best_index は評価値の最大。同点は seed の並べ順で先の候補を選ぶ"
  ]
}
*/
[[nodiscard]] TabuResult run_tabu_search(std::size_t candidate_count, const TabuConfig& config,
                                         const RootScorer& scorer);

/*
{
  "責務": { "run_random_search": "比較の対照。seedの並べ順で候補を重複なしに評価する（ランダム非復元）" },
  "引数": { "candidate_count": "候補の数", "config": "seed・time_up・max_evaluations を使う", "scorer": "候補の評価関数" },
  "戻り値": { "result": "最良候補・評価の記録・停止理由（全候補を評価し終えたら IterationLimit）" },
  "副作用": ["評価関数を候補ごとに高々1回呼ぶ"],
  "エラー": {}
}
*/
[[nodiscard]] TabuResult run_random_search(std::size_t candidate_count, const TabuConfig& config,
                                           const RootScorer& scorer);

/*
{
  "責務": { "run_structured_tabu_search": "現在の候補と移動元か移動先を共有する候補を近傍にするTabu Search" },
  "処理": [
    "seedの並べ順の先頭を初期解にする",
    "近傍（移動元か移動先が現在解と同じ別の候補）を未評価は並べ順、評価済みは評価値順に neighborhood_size 個まで取る",
    "tabu でない近傍の最良へ移る（現在解より悪くても移る）",
    "tabu の候補は、aspiration が有効で大域の最良を更新する時だけ移れる",
    "移る時に、失われる側の属性（移動元・移動先。両方同じなら候補自体）を tenure 反復の間 tabu にする",
    "移れる近傍が無い、または停滞が stagnation_limit に達して未評価が残る時は、未評価の候補へ再出発して tabu を空にする"
  ],
  "引数": { "candidates": "候補ごとの属性（番号が候補番号）", "config": "探索の設定", "scorer": "候補の評価関数" },
  "戻り値": { "result": "最良候補・評価・反復の記録・再出発回数・停止理由" },
  "副作用": ["評価関数を候補ごとに高々1回呼ぶ（予算切れの1回を除く）"],
  "エラー": { "std::invalid_argument": "neighborhood_size が0の時" }
}
*/
[[nodiscard]] TabuResult run_structured_tabu_search(std::span<const CandidateAttributes> candidates,
                                                    const TabuConfig& config, const RootScorer& scorer);

} // namespace kadoka::tabu
