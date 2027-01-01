#pragma once

/* {
  "責務": "探索式の段階的評価（固定局面screening）の純粋関数を提供する。successive halving の計算配分、同点を決まった順で扱う選抜、段階1の結果だけで昇格させない判定を含む",
  "依存": "標準ライブラリのみに依存する。固定局面の探索・対局の実行は含まない（局面集合・予算の単位を決める作業は #433 の仕様不足として未実装）",
  "補足": [
    "段階は 0 静的検査、1 固定局面の短予算探索、2 paired対局（holdout）、3 多予算・複数相手・複数評価器の独立検証",
    "eta・keep・基準予算は呼び出し側が与える。本モジュールは既定値を持たない（具体値は pilot で決め、評価前に固定する）",
    "successive halving の途中結果は計算の配分にだけ使い、昇格の根拠にはしない"
  ]
} */

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": "探索式の評価段階。数値が大きいほど強い根拠を要する",
  "フィールド": {
    "kStaticCheck": "段階0: 静的検査と境界テスト",
    "kFixedPositionScreen": "段階1: 固定局面の短予算探索",
    "kPairedLeague": "段階2: paired対局（holdout を含む）",
    "kIndependentVerification": "段階3: 多予算・複数相手・複数評価器での独立検証"
  }
} */
enum class EvaluationStage : int {
    kStaticCheck = 0,
    kFixedPositionScreen = 1,
    kPairedLeague = 2,
    kIndependentVerification = 3,
};

/* {
  "責務": "successive halving の入力。候補数・残す数・縮小率・基準予算を束ねる",
  "フィールド": {
    "candidates": "最初の段階で評価する候補数（1以上）",
    "keep": "最後の段階まで残す候補数（1以上、candidates以下）",
    "eta": "各段階で候補を縮小する比率であり、予算もこの比率で増やす（2以上）",
    "base_budget_nodes": "最初の段階の1候補あたりのノード数（1以上）"
  }
} */
struct SuccessiveHalvingConfig {
    std::size_t candidates = 0;
    std::size_t keep = 0;
    std::size_t eta = 0;
    std::size_t base_budget_nodes = 0;
};

/* {
  "責務": "successive halving の1段階。その段階で評価する候補数と1候補あたりの予算",
  "フィールド": {
    "candidates": "この段階で評価する候補数",
    "budget_nodes": "この段階の1候補あたりのノード数"
  }
} */
struct ScreeningRound {
    std::size_t candidates = 0;
    std::size_t budget_nodes = 0;
};

/* {
  "責務": "候補1つの固定局面スコア",
  "フィールド": {
    "formula_id": "式ID（空は不可、一覧内で重複不可）",
    "score": "候補側のスコア（有限値、大きいほど良い）"
  }
} */
struct ScreeningScore {
    std::string formula_id;
    double score = 0.0;
};

/* {
  "責務": "successive halving の段階計画を作る。候補数を eta で割りながら keep まで減らし、予算を eta 倍にする",
  "処理": [
    "candidates・keep・eta・base_budget_nodes の範囲を検証する",
    "最初の段階を candidates 件・基準予算で登録する",
    "候補数が keep を超える間、候補数を max(keep, 候補数 / eta) に減らし、予算を eta 倍して段階を追加する",
    "予算の乗算がオーバーフローする場合は例外にする"
  ],
  "引数": {"config": "候補数・残す数・縮小率・基準予算"},
  "戻り値": "段階の列（先頭が最初の段階）。最後の段階の候補数は keep と一致する",
  "副作用": {},
  "エラー": {"std::invalid_argument": "候補数・keep・基準予算が1未満、eta が2未満、keep が candidates を超える、または予算がオーバーフローするとき"}
} */
std::vector<ScreeningRound> plan_successive_halving(const SuccessiveHalvingConfig& config);

/* {
  "責務": "固定局面スコアの上位 keep 件の式IDを決まった順で返す。同点は式IDの昇順で決める",
  "処理": [
    "keep が 1 以上かつ件数以下であることを確かめる",
    "各スコアが有限値であり、式IDが空でなく重複しないことを確かめる",
    "スコアの降順、同点なら式IDの昇順で並べ、先頭 keep 件のIDを返す"
  ],
  "引数": {
    "scores": "候補ごとのスコア",
    "keep": "残す件数"
  },
  "戻り値": "残す式IDの列（上記の順）",
  "副作用": {},
  "エラー": {"std::invalid_argument": "keep が範囲外、スコアが非有限、式IDが空または重複しているとき"}
} */
std::vector<std::string> select_survivors(std::span<const ScreeningScore> scores, std::size_t keep);

/* {
  "責務": "段階の結果が昇格の根拠として足りるかを判定する",
  "処理": ["stage が kPairedLeague 以上なら true を返す。段階0・1の結果だけでは昇格の根拠にしない"],
  "引数": {"stage": "根拠として示す段階"},
  "戻り値": "昇格の根拠に使えるなら true",
  "副作用": {},
  "エラー": {}
} */
bool is_promotion_evidence(EvaluationStage stage);

} // namespace kadoka::formula_search
