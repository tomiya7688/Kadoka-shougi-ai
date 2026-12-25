#pragma once

// {
//   責務: [根手の候補を状態とするTabu Searchの純粋アルゴリズムを提供する。局面や合法手生成に依存せず、候補の評価は呼び出し側の関数で与える],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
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
    "aspiration_on_best_update": "最良値が更新された時にtabuを解除するか。falseなら解除しない"
  },
  "補足": ["既定値は暫定の設定で、Issueの確定値ではない（実装時点の既定値）"]
}
*/
struct TabuConfig {
    std::uint64_t seed = 0;
    std::size_t neighborhood_size = 4;
    std::size_t tenure = 5;
    std::size_t max_iterations = 64;
    bool aspiration_on_best_update = true;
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
  "責務": { "StopCheck": "反復の先頭で外部の停止条件（時間上限など）を確かめる関数" },
  "戻り値": { "stop": "true なら探索を BudgetExhausted で止める" },
  "副作用": ["呼び出し側の状態を読むだけにする（評価器を呼ばない）"],
  "補足": [
    "評価済みの候補だけの反復では評価関数が呼ばれないため、時間上限はこの関数で確かめる（#542）",
    "空の関数なら停止条件は無い"
  ]
}
*/
using StopCheck = std::function<bool()>;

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
    "反復上限に達するまで繰り返す",
    "各反復の先頭で should_stop を確かめ、真なら BudgetExhausted で止める（評価済みのみの反復も含む）"
  ],
  "引数": {
    "candidate_count": "候補の数",
    "config": "探索の設定",
    "scorer": "候補の評価関数",
    "should_stop": "反復の先頭で呼ぶ停止条件。空なら停止条件は無い（既定）"
  },
  "戻り値": { "result": "最良候補・評価・反復の記録・停止理由" },
  "副作用": ["評価関数を候補ごとに高々1回呼ぶ（予算切れの1回を除く）"],
  "エラー": {
    "std::invalid_argument": "neighborhood_size が0の時"
  },
  "補足": [
    "候補が0なら NoCandidates を返す",
    "best_index は評価値の最大。同点は seed の並べ順で先の候補を選ぶ",
    "反復の数は max_iterations で有限に抑えられる"
  ]
}
*/
[[nodiscard]] TabuResult run_tabu_search(std::size_t candidate_count, const TabuConfig& config,
                                         const RootScorer& scorer, const StopCheck& should_stop = {});

} // namespace kadoka::tabu
