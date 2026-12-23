#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::graph_search {

/*
{
  "責務": { "SharingMode": "同一局面への到達を、木（経路ごとに別ノード）かDAG（局面ごとに1ノード）のどちらで扱うかを表す" },
  "値": {
    "Tree": "経路ごとに別ノードを作る。同一局面も再評価する（比較の基準、#223）",
    "Graph": "局面識別子が同じノードを共有する。共有先は再評価しない（#223）"
  }
}
*/
enum class SharingMode : std::uint8_t {
    Tree,
    Graph,
};

/*
{
  "責務": { "GraphSearchBudget": "1 回の探索の予算。NN 評価回数・ノード数・反復回数・時間で止める" },
  "フィールド": {
    "max_evals": "NN 評価（PolicyValueEvaluator::evaluate）の回数の上限。1 以上が必要（#223 の固定 NN eval 回数の比較に使う）",
    "max_nodes": "格納するノード数の上限。0 は上限なし（メモリ比較に使う）",
    "max_simulations": "選択と逆伝播の回数の上限。1 以上が必要。循環や終端だけを辿る場合も必ず止まるための上限",
    "time_limit": "経過時間の上限。未指定なら上限なし（固定時間の比較に使う。結果は環境に依存する）"
  },
  "補足": ["固定 NN eval 回数・固定ノード数・固定時間のどれで比べるかは、比較の呼び出し側が選ぶ"]
}
*/
struct GraphSearchBudget {
    std::uint64_t max_evals{0};
    std::uint64_t max_nodes{0};
    std::uint64_t max_simulations{0};
    std::optional<std::chrono::milliseconds> time_limit{};
};

/*
{
  "責務": { "GraphSearchConfig": "探索の共有方式と PUCT の探索定数を保持する" },
  "フィールド": {
    "sharing": "木かDAGかの方式。既定は Graph",
    "c_puct": "PUCT の探索定数。有限かつ 0 以上が必要（暫定値、#223）"
  }
}
*/
struct GraphSearchConfig {
    SharingMode sharing{SharingMode::Graph};
    double c_puct{1.5}; // 暫定値。tree 版と同じ値で比べるため変えない（#223）
};

/*
{
  "責務": { "PolicyValueOutput": "NN（または代用の評価器）が 1 局面について返す方策と価値を保持する" },
  "フィールド": {
    "priors": "合法手と同じ順序の事前確率。有限かつ 0 以上で、合計は 0 より大きいこと",
    "value": "手番側の視点の評価値。[-1,1] に丸めて使う"
  }
}
*/
struct PolicyValueOutput {
    std::vector<double> priors;
    double value{0.0};
};

/*
{
  "責務": { "PolicyValueEvaluator": "局面から方策と価値を得る NN の口。学習済み重みの読込は含まない（#223、学習は実行しない）" },
  "処理": [
    "合法手の列と局面を受け取り、同じ順の事前確率と手番側視点の価値を返す",
    "探索は呼び出し回数を GraphSearchStats::evals に数える"
  ],
  "補足": ["評価器は状態を持ってよいが、同じ局面・同じ合法手には同じ結果を返すこと"]
}
*/
class PolicyValueEvaluator {
  public:
    /*
    {
      "責務": { "~PolicyValueEvaluator": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": { "なし": "" }
    }
    */
    virtual ~PolicyValueEvaluator() = default;

    /*
    {
      "責務": { "evaluate": "局面の方策（事前確率）と価値を返す" },
      "引数": {
        "position": "評価する局面（変更しない）",
        "legal_moves": "Core の合法手生成の結果。戻り値 priors はこの順"
      },
      "戻り値": { "output": "事前確率と価値" },
      "エラー": { "実装側": "priors の長さが合法手数と違う場合は、探索側が std::invalid_argument を投げる" }
    }
    */
    [[nodiscard]] virtual PolicyValueOutput evaluate(const Position& position,
                                                     const std::vector<Move>& legal_moves) = 0;
};

/*
{
  "責務": { "MaterialPolicyValueEvaluator": "NN が未接続の間に使う代用の評価器。方策は一様、価値は駒の価値の差から作る" },
  "処理": [
    "事前確率は全合法手に 1/n を与える（#223 の仮の値。NN 接続時に差し替える）",
    "駒の価値の差（cp）を scale_cp で割り、[-1,1] に丸める（#223 の仮の値）"
  ],
  "フィールド": { "scale_cp": "価値の換算の除数。1 以上（#223 の仮の値）" },
  "補足": ["本クラスの結果は NN の強さを示さない。tree 版と graph 版の比較の口だけを確かめるために使う（#223）"]
}
*/
class MaterialPolicyValueEvaluator final : public PolicyValueEvaluator {
  public:
    /*
    {
      "責務": { "MaterialPolicyValueEvaluator": "換算の除数を受けて代用の評価器を作る" },
      "引数": { "scale_cp": "価値の換算の除数。1 未満なら std::invalid_argument（#223 の仮の値）" }
    }
    */
    explicit MaterialPolicyValueEvaluator(std::int32_t scale_cp = 1000); // 仮の値（#223）

    /*
    {
      "責務": { "evaluate": "一様な事前確率と、駒の価値の差から作った価値を返す" },
      "引数": {
        "position": "評価する局面",
        "legal_moves": "合法手の列。空でないこと"
      },
      "戻り値": { "output": "一様な事前確率と [-1,1] の価値" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "legal_moves が空の場合" }
    }
    */
    [[nodiscard]] PolicyValueOutput evaluate(const Position& position, const std::vector<Move>& legal_moves) override;

  private:
    std::int32_t scale_cp_{1000}; // 仮の値（#223）
};

/*
{
  "責務": { "GraphSearchStats": "1 回の探索で使った量を保持する。A/B 比較の測定値になる" },
  "フィールド": {
    "simulations": "選択と逆伝播を完了した回数",
    "evals": "NN 評価の回数。DAG では共有先の再評価を省くため、木より少なくなる",
    "nodes": "格納したノード数（メモリの代理指標）",
    "transposition_hits": "既存ノードを共有で再利用した回数（評価を省いた回数）",
    "cycle_draws": "経路上の既存ノードへ戻った回数。引分 0 として扱った"
  }
}
*/
struct GraphSearchStats {
    std::uint64_t simulations{0};
    std::uint64_t evals{0};
    std::uint64_t nodes{0};
    std::uint64_t transposition_hits{0};
    std::uint64_t cycle_draws{0};
};

/*
{
  "責務": { "GraphSearchResult": "探索の結果（指し手・根の価値・使用量・停止理由）を保持する" },
  "フィールド": {
    "has_move": "指し手があるなら true。終端や合法手なしの局面では false",
    "best_move": "訪問回数が最大の根の手（同数なら事前確率が大きい手）。has_move が false なら未定義",
    "root_value": "最善手の平均価値（根の手番側の視点、[-1,1]）",
    "stats": "使用量",
    "stop": "停止理由。simulation_limit・eval_limit・node_limit・time_limit・terminal・no_legal_moves のいずれか"
  }
}
*/
struct GraphSearchResult {
    bool has_move{false};
    Move best_move{};
    double root_value{0.0};
    GraphSearchStats stats{};
    std::string stop{};
};

/*
{
  "責務": { "run_graph_search": "PUCT で DAG（または木）を伸ばし、予算内で根の最善手を選ぶ探索本体" },
  "処理": [
    "根を作る。終端なら指さずに stop=terminal を返す。合法手が無ければ no_legal_moves を返す",
    "各反復で根から PUCT（Q + c_puct * P * sqrt(N+1) / (1+n)）で子を選び、未展開の辺では子を作る",
    "Graph では局面識別子（SFEN から手数を除いたもの）が一致する既存ノードを再利用し、評価を省く",
    "経路上の既存ノードへ戻る辺は引分 0 として逆伝播し、cycle_draws を増やす",
    "予算（評価・ノード・反復・時間）のどれかに達したら止める",
    "訪問回数が最大の根の手を返す"
  ],
  "引数": {
    "root": "探索対象の局面",
    "budget": "予算。max_evals と max_simulations は 1 以上",
    "config": "共有方式と探索定数",
    "evaluator": "NN の口（状態を持ってよい）"
  },
  "戻り値": { "result": "指し手、根の価値、使用量、停止理由" },
  "副作用": { "なし": "root と evaluator の状態以外は変更しない。同じ入力と評価器なら結果は同じ" },
  "エラー": {
    "std::invalid_argument": "max_evals・max_simulations が 0、c_puct が有限でないか負、または評価器の priors の長さが合法手数と違う場合"
  },
  "補足": [
    "千日手は Core の判定を使わず、探索内の循環だけを引分 0 とする（v1 の制約。#223）"
  ]
}
*/
[[nodiscard]] GraphSearchResult run_graph_search(const Position& root, const GraphSearchBudget& budget,
                                                 const GraphSearchConfig& config, PolicyValueEvaluator& evaluator);

/*
{
  "責務": { "position_key": "局面の同一性の識別子を作る。SFEN から手数を除き、盤面・手番・持ち駒だけを使う" },
  "処理": ["Position::to_sfen の末尾の手数（最後の空白の後）を取り除く"],
  "引数": { "position": "識別子を作る局面" },
  "戻り値": { "key": "同じ盤面・手番・持ち駒なら等しい文字列" },
  "副作用": { "なし": "" }
}
*/
[[nodiscard]] std::string position_key(const Position& position);

/*
{
  "責務": { "SharingComparison": "1 局面について、木版・DAG版・基準（大予算の木版）の結果を保持する" },
  "フィールド": {
    "sfen": "対象局面の SFEN",
    "reference": "基準の結果（tree・大予算）",
    "tree": "木版の結果",
    "graph": "DAG版の結果"
  }
}
*/
struct SharingComparison {
    std::string sfen;
    GraphSearchResult reference;
    GraphSearchResult tree;
    GraphSearchResult graph;
};

/*
{
  "責務": { "RejectedEvidence": "DAG版が木版より悪化した局面を、棄却の証拠として残す記録" },
  "フィールド": {
    "sfen": "悪化した局面",
    "tree_move": "木版の指し手（USI）",
    "graph_move": "DAG版の指し手（USI）",
    "reference_move": "基準の指し手（USI）",
    "reason": "悪化の理由（基準と一致した手が、DAG版で一致しなくなった）"
  }
}
*/
struct RejectedEvidence {
    std::string sfen;
    std::string tree_move;
    std::string graph_move;
    std::string reference_move;
    std::string reason;
};

/*
{
  "責務": { "SharingVerdict": "局面集合での木版とDAG版の A/B 判定の結果を保持する" },
  "フィールド": {
    "comparisons": "局面ごとの結果",
    "tree_agreements": "木版の指し手が基準と一致した局面数",
    "graph_agreements": "DAG版の指し手が基準と一致した局面数",
    "verdict": "graph_agreements が tree_agreements 以上なら adopted、未満なら rejected",
    "rejected_evidence": "木版が基準と一致し、DAG版が一致しなかった局面の記録。verdict が adopted でも悪化分は残す"
  }
}
*/
struct SharingVerdict {
    std::vector<SharingComparison> comparisons;
    std::size_t tree_agreements{0};
    std::size_t graph_agreements{0};
    std::string verdict;
    std::vector<RejectedEvidence> rejected_evidence;
};

/*
{
  "責務": { "compare_sharing": "同じ固定予算で木版とDAG版を各局面に走らせ、基準との一致で A/B を判定する" },
  "処理": [
    "各局面について基準（reference_budget、木版）を求める",
    "同じ budget で木版と DAG 版を走らせる",
    "基準と一致した手の数を数え、DAG 版が悪化した局面を rejected_evidence に残す",
    "graph_agreements が tree_agreements 以上なら adopted、未満なら rejected とする"
  ],
  "引数": {
    "positions": "比較する局面の列",
    "budget": "木版とDAG版に与える固定予算",
    "reference_budget": "基準に与える予算（budget より大きいこと）",
    "config": "探索定数。sharing は両方の版で上書きする",
    "make_evaluator": "局面ごとに新しい評価器を作る関数（評価器の状態を比較間で混ぜないため）"
  },
  "戻り値": { "verdict": "A/B の判定結果" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "positions が空、または reference_budget.max_evals が budget.max_evals 以下" }
}
*/
[[nodiscard]] SharingVerdict
compare_sharing(const std::vector<Position>& positions, const GraphSearchBudget& budget,
                const GraphSearchBudget& reference_budget, const GraphSearchConfig& config,
                const std::function<std::unique_ptr<PolicyValueEvaluator>()>& make_evaluator);

} // namespace kadoka::shogi::graph_search
