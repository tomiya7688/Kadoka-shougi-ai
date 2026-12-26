#pragma once

/* {
  "責務": "木探索と Monte-Carlo Graph Search（局面の transposition 共有）を同じ予算で動かし、NN評価回数・ノード数・重複評価・探索品質を比べるゲーム非依存の探索器とA/B判定を提供する",
  "依存": ["標準ライブラリのみ"],
  "補足": "NN評価は Game::evaluate で差し替える。将棋・チェス・オセロの局面アダプタと NN 評価器は未実装（依存: 局面アダプタ、NN評価器）"
} */

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::graph_search {

/* {
  "責務": "局面の識別子。同じ値は同じ局面（transposition key）として扱う",
  "補足": "局面の表現は呼び出し側が決める。木版では経路ごとにノードを作るため、この値は共有に使わない"
} */
using StateKey = std::uint64_t;

/* {
  "責務": "1手で進んだ先の情報を保持する",
  "フィールド": {
    "move": "局面内の合法手の番号（0から始まる）",
    "child": "着手後の局面の識別子"
  }
} */
struct ChildEdge {
    std::uint32_t move = 0;
    StateKey child = 0;
};

/* {
  "責務": "探索対象のゲームを抽象化する。同じ局面へ複数の経路から届く非巡回の有向グラフを前提とする",
  "補足": [
    "局面の値は手番側の視点で、-1以上1以下",
    "終局局面は children が空で、terminal_value を返す",
    "evaluate は NN 評価の代わりに呼ばれ、呼び出し回数を評価回数として数える"
  ]
} */
class Game {
  public:
    /* {
      "責務": "派生クラスを通じて破棄するためのデストラクタ",
      "副作用": [],
      "エラー": []
    } */
    virtual ~Game() = default;

    /* {
      "責務": "開始局面の識別子を返す",
      "戻り値": "開始局面の識別子",
      "副作用": [],
      "エラー": []
    } */
    virtual StateKey root() const = 0;

    /* {
      "責務": "局面が終局かを調べる",
      "引数": { "state": "調べる局面の識別子" },
      "戻り値": "終局ならtrue",
      "副作用": [],
      "エラー": []
    } */
    virtual bool is_terminal(StateKey state) const = 0;

    /* {
      "責務": "終局局面の勝敗値を返す",
      "引数": { "state": "終局局面の識別子" },
      "戻り値": "手番側の視点の値（-1以上1以下）",
      "副作用": [],
      "エラー": "終局でない局面に対する値は未定義"
    } */
    virtual double terminal_value(StateKey state) const = 0;

    /* {
      "責務": "局面の合法手と着手後の局面を列挙する",
      "引数": { "state": "展開する局面の識別子" },
      "戻り値": "合法手の一覧（終局なら空）",
      "副作用": [],
      "エラー": []
    } */
    virtual std::vector<ChildEdge> children(StateKey state) const = 0;

    /* {
      "責務": "非終局局面を評価する（NN評価の代わり）",
      "引数": { "state": "評価する局面の識別子" },
      "戻り値": "手番側の視点の評価値（-1以上1以下）",
      "副作用": [],
      "エラー": []
    } */
    virtual double evaluate(StateKey state) const = 0;
};

/* {
  "責務": "探索の共有方式。tree は経路ごとにノードを作り、graph は同じ局面のノードを共有する",
  "補足": "同じ予算・同じ評価関数で両方式を比べる"
} */
enum class SharingMode {
    kTree,
    kGraph,
};

/* {
  "責務": "探索を止めた理由",
  "補足": "予算が複数同時に尽きた場合は、列挙の順（反復、評価、ノード、時間）で最初のものを記録する"
} */
enum class StopReason {
    kIterations,
    kEvaluations,
    kNodes,
    kTime,
};

/* {
  "責務": "探索の予算。0は上限なしを表す（max_iterations を除く）",
  "フィールド": {
    "max_iterations": "反復（経路の選択から逆伝播まで）の上限。1以上が必要",
    "max_evaluations": "非終局局面の評価回数の上限",
    "max_nodes": "ノード数（memory の代理指標）の上限",
    "max_milliseconds": "経過時間の上限（ミリ秒）。時間は実行ごとに変わるため判定には使わない"
  }
} */
struct SearchBudget {
    std::uint64_t max_iterations = 1;
    std::uint64_t max_evaluations = 0;
    std::uint64_t max_nodes = 0;
    double max_milliseconds = 0.0;
};

/* {
  "責務": "探索の設定",
  "フィールド": {
    "exploration": "UCB の探索項の係数。既定値は UCT の標準値 √2 で、調整は未実施"
  }
} */
struct SearchConfig {
    double exploration = 1.4142135623730951;
};

/* {
  "責務": "根の合法手1つの統計",
  "フィールド": {
    "move": "合法手の番号",
    "child": "着手後の局面の識別子",
    "visits": "この手の訪問回数",
    "mean_value": "根の手番側の視点での平均値（訪問0なら0）"
  }
} */
struct RootMove {
    std::uint32_t move = 0;
    StateKey child = 0;
    std::uint64_t visits = 0;
    double mean_value = 0.0;
};

/* {
  "責務": "1回の探索の結果と測定値",
  "フィールド": {
    "mode": "探索方式",
    "stop_reason": "探索を止めた理由",
    "has_move": "最善手が得られたか（根が終局なら false）",
    "best_move": "訪問回数が最も多い根の合法手",
    "best_child": "最善手の着手後の局面",
    "root_moves": "根の合法手ごとの統計（合法手の番号順）",
    "iterations": "完了した反復回数",
    "evaluations": "非終局局面の評価回数（NN評価の回数）",
    "duplicate_evaluations": "既に評価した局面を再び評価した回数（木版で発生し、graph版では0）",
    "unique_states_evaluated": "評価した相異なる局面の数",
    "node_count": "作ったノード数（memory の代理指標）",
    "edge_count": "展開した辺の数",
    "elapsed_ms": "経過時間（ミリ秒、情報のみ）"
  }
} */
struct SearchResult {
    SharingMode mode = SharingMode::kTree;
    StopReason stop_reason = StopReason::kIterations;
    bool has_move = false;
    std::uint32_t best_move = 0;
    StateKey best_child = 0;
    std::vector<RootMove> root_moves;
    std::uint64_t iterations = 0;
    std::uint64_t evaluations = 0;
    std::uint64_t duplicate_evaluations = 0;
    std::uint64_t unique_states_evaluated = 0;
    std::uint64_t node_count = 0;
    std::uint64_t edge_count = 0;
    double elapsed_ms = 0.0;
};

/* {
  "責務": "非終局局面の最適値を全探索（メモ化）で求める。探索の品質（regret）の基準に使う",
  "補足": "ゲームの木が大きい場合は計算量が大きい。テストと小さな合成ゲームでだけ使う"
} */
class ExactSolver {
  public:
    /* {
      "責務": "全探索の対象ゲームを受け取る",
      "引数": { "game": "探索対象のゲーム（寿命は呼び出し側が保証する）" },
      "副作用": [],
      "エラー": []
    } */
    explicit ExactSolver(const Game& game);

    /* {
      "責務": "局面の手番側の視点での最適値を返す",
      "引数": { "state": "局面の識別子" },
      "戻り値": "最適値（-1以上1以下）",
      "副作用": "メモを増やす",
      "エラー": "非終局で合法手が無い局面は std::logic_error"
    } */
    double value(StateKey state);

  private:
    const Game& game_;
    std::unordered_map<StateKey, double> memo_;
};

/* {
  "責務": "木版とgraph版の A/B 比較の結果。悪化した場合は reasons を残す（rejected evidence）",
  "フィールド": {
    "tree": "木版の結果",
    "graph": "graph 版の結果",
    "exact_root_value": "根の最適値",
    "tree_regret": "木版の最善手の regret（最適値との差、0以上。手が無ければ2）",
    "graph_regret": "graph 版の最善手の regret",
    "rejected": "悪化の理由が1つ以上あるか",
    "reasons": "悪化の理由の一覧（空なら採用）"
  }
} */
struct AbReport {
    SearchResult tree;
    SearchResult graph;
    double exact_root_value = 0.0;
    double tree_regret = 0.0;
    double graph_regret = 0.0;
    bool rejected = false;
    std::vector<std::string> reasons;
};

/* {
  "責務": "同じ予算・同じ設定で木版とgraph版を動かし、同じ基準で比べる",
  "引数": {
    "game": "探索対象のゲーム",
    "budget": "両方式に同じ予算",
    "config": "両方式に同じ設定"
  },
  "戻り値": "A/B の結果（悪化の理由を含む）",
  "処理": [
    "木版を実行する",
    "graph 版を同じ予算で実行する",
    "全探索で根の最適値を求め、両方の regret を計算する",
    "judge_ab で悪化の理由を求める"
  ],
  "副作用": [],
  "エラー": "予算・設定が不正なら std::invalid_argument"
} */
AbReport run_ab(const Game& game, const SearchBudget& budget, const SearchConfig& config);

/* {
  "責務": "木版とgraph版の結果を比べ、graph版が悪化した理由を列挙する",
  "引数": {
    "tree": "木版の結果",
    "graph": "graph 版の結果",
    "tree_regret": "木版の regret",
    "graph_regret": "graph 版の regret"
  },
  "処理": [
    "graph の NN 評価回数が木版より多ければ理由に加える",
    "graph のノード数が木版より多ければ理由に加える",
    "graph の重複評価が木版より多ければ理由に加える",
    "graph の regret が木版より大きければ理由に加える（許容誤差 1e-12。仮の値（#223））"
  ],
  "戻り値": "悪化の理由の一覧（空なら採用）",
  "副作用": [],
  "エラー": []
} */
std::vector<std::string> judge_ab(const SearchResult& tree, const SearchResult& graph, double tree_regret,
                                  double graph_regret);

/* {
  "責務": "木版とgraph版が同じ予算の同じ停止条件で止まったかを確かめ、固定予算の A/B として比べられるかの注記を返す。悪化の判定（judge_ab）には使わない",
  "引数": {
    "tree": "木版の結果",
    "graph": "graph 版の結果"
  },
  "処理": [
    "停止理由が違えば注記に加える（例: 評価回数の上限で止まった木版と、反復上限で止まった graph 版）",
    "完了した反復回数が違えば注記に加える"
  ],
  "戻り値": "注記の一覧（空なら両方式が同じ条件で止まった）",
  "副作用": [],
  "エラー": [],
  "補足": "注記があっても rejected にはしない。固定予算の比較として読む前に、記録の注記を確かめるために使う"
} */
std::vector<std::string> budget_use_notes(const SearchResult& tree, const SearchResult& graph);

/* {
  "責務": "1回の A/B 結果を、評価の記録に残す1行の文字列にする（rejected evidence の保存用）",
  "引数": {
    "case_name": "事例の名前（空白を含まない）",
    "report": "A/B の結果"
  },
  "戻り値": "key=value を空白で区切った1行（改行を含まない）",
  "副作用": [],
  "エラー": []
} */
std::string format_evidence_line(const std::string& case_name, const AbReport& report);

/* {
  "責務": "1行の evidence を追記専用のファイルへ末尾に加え、rejected の記録を消さずに残す",
  "引数": {
    "path": "保存先のファイルパス（空なら不可）",
    "line": "format_evidence_line の戻り値（改行を含まないこと）"
  },
  "処理": [
    "行に改行が含まれていれば拒否する",
    "ファイルを追記モードで開き、行と改行1つを末尾に書く",
    "既存の内容は書き換えない"
  ],
  "戻り値": "なし",
  "副作用": ["path のファイルの末尾に1行を追加する（無ければ作成する）"],
  "エラー": "行に改行がある、または path が空なら std::invalid_argument。開けない・書けない場合は std::runtime_error"
} */
void append_evidence_line(const std::string& path, const std::string& line);

/* {
  "責務": "木版またはgraph版で1回の探索を行う",
  "引数": {
    "game": "探索対象のゲーム（非巡回の有向グラフ）",
    "mode": "探索方式",
    "budget": "探索の予算（max_iterations は1以上）",
    "config": "探索の設定"
  },
  "戻り値": "探索の結果と測定値",
  "処理": [
    "予算と設定を検証する",
    "根を作り、予算が尽きるまで反復する（選択、必要なら展開と評価、逆伝播）",
    "訪問回数が最も多い根の合法手を最善手とする"
  ],
  "副作用": [],
  "エラー": "予算・設定が不正、循環や合法手の無い非終局局面がある場合は std::invalid_argument または std::logic_error"
} */
SearchResult run_search(const Game& game, SharingMode mode, const SearchBudget& budget, const SearchConfig& config);

} // namespace kadoka::graph_search
