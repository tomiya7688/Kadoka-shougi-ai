#pragma once

/* {
  "責務": "Anytime Policy + Value（#256）の純粋部分を提供する。与えられた計算予算（ノード数）を段階ごとの上限に割り振り、途中結果を採用規則で置き換えながら best-known move を返す。学習された方策・価値と Core 接続は含まない（依存: 学習基盤 / Core、未実装）",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::anytime_policy {

/* {
  "責務": {
    "StageSpec": "段階1つの名前と、その段階が1回の探索で使えるノード数の上限を保持する"
  },
  "処理": [
    "名前と上限を値として持つ。整合性は validate_schedule で検証する"
  ],
  "フィールド": {
    "name": "段階の表示名（例: fast_policy）",
    "node_limit": "この段階の探索に与えるノード数の上限（1以上、段階間で単調増加）"
  },
  "補足": "node_limit は段階の累積ではなく段階単独の上限。段階ごとに探索を独立に行う"
} */
struct StageSpec {
    std::string name;
    std::uint64_t node_limit = 0;
};

/* {
  "責務": {
    "default_schedule": "#256 の構成例（fast policy、cheap value verification、candidate expansion、deeper search）に対応する既定の4段階を返す"
  },
  "処理": [
    "上限を 1000、10000、100000、1000000 ノードの10倍刻みで並べる",
    "1000 は pure_best_first_search の既定 expansion_budget と同じ桁に合わせる（#256 の 1ms/10ms/100ms/1s の10倍刻みに対応）"
  ],
  "引数": [],
  "戻り値": {
    "stages": "既定の段階の列"
  },
  "副作用": [],
  "エラー": [],
  "補足": "上限の値は既存類似実装の桁に合わせた決定値。学習で調整する値ではない"
} */
std::vector<StageSpec> default_schedule();

/* {
  "責務": {
    "validate_schedule": "段階の列が探索に使える形かを検証する"
  },
  "処理": [
    "段階が1つ以上あることを確認する",
    "名前が空でないことを確認する",
    "上限が1以上で、前の段階より厳密に大きいことを確認する（深い段階ほど大きい予算を持つため）"
  ],
  "引数": {
    "stages": "検証する段階の列"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "段階が空、名前が空、上限が0、または上限が単調増加でないならinvalid_argument"
  ]
} */
void validate_schedule(std::span<const StageSpec> stages);

/* {
  "責務": {
    "StageCap": "計画された1段階の実行（段階の添字と、与えるノード数上限）を表す"
  },
  "フィールド": {
    "stage": "段階の添字",
    "cap": "この段階に与えるノード数上限"
  }
} */
struct StageCap {
    std::size_t stage = 0;
    std::uint64_t cap = 0;
};

/* {
  "責務": {
    "plan_caps": "総予算を段階の上限に割り振った計画を返す（各段階が上限いっぱいまで使うと想定した場合の計画）"
  },
  "処理": [
    "段階を先頭から順に、残り予算と段階の上限の小さい方を割り当てる",
    "残り予算が0になったら以降の段階は計画に含めない"
  ],
  "引数": {
    "stages": "段階の列（validate_schedule で検証する）",
    "total_budget": "総ノード予算"
  },
  "戻り値": {
    "caps": "段階ごとの上限の列（予算の外に出る段階は含まない）"
  },
  "副作用": [],
  "エラー": [
    "段階の列が不正なら invalid_argument"
  ]
} */
std::vector<StageCap> plan_caps(std::span<const StageSpec> stages, std::uint64_t total_budget);

/* {
  "責務": {
    "StageOutcome": "1段階の探索が返す結果（最善手、評価値、使ったノード数、完了の有無）を保持する"
  },
  "フィールド": {
    "move": "その段階での最善手（空でないこと）",
    "value": "その段階での評価値（有限値、手番側から見て高いほど良い）",
    "nodes_used": "探索が使ったノード数（与えられた上限以下）",
    "complete": "上限に達する前に探索が終わったかどうか"
  }
} */
struct StageOutcome {
    std::string move;
    double value = 0.0;
    std::uint64_t nodes_used = 0;
    bool complete = false;
};

/* {
  "責務": {
    "BestKnown": "現時点で採用している best-known move と、それを出した段階の情報を保持する"
  },
  "フィールド": {
    "stage": "採用した結果を出した段階の添字",
    "complete": "その結果が完了した探索から得られたか",
    "move": "採用中の最善手",
    "value": "採用中の評価値"
  }
} */
struct BestKnown {
    std::size_t stage = 0;
    bool complete = false;
    std::string move;
    double value = 0.0;
};

/* {
  "責務": {
    "should_replace": "現在の採用結果を、新しい段階の結果で置き換えてよいかを判定する"
  },
  "処理": [
    "完了した結果を、途中で打ち切られた結果より優先する（打ち切りの結果は不完全なため）",
    "同じ完了状態なら、より深い段階（添字が大きい）の結果で置き換える",
    "同じ段階や浅い段階の結果では置き換えない（同点は先に得た結果を保つ）"
  ],
  "引数": {
    "current": "現在採用している結果",
    "stage": "新しい結果を出した段階の添字",
    "complete": "新しい結果が完了した探索からか"
  },
  "戻り値": {
    "replace": "置き換えるならtrue"
  },
  "副作用": [],
  "エラー": [],
  "補足": "完了状態を先に比べる理由は、打ち切られた深い段階の結果が完了済みの浅い段階の結果を置き換えると、途中で不完全な手が選ばれるため。代案の「深い段階なら常に置き換える」は退けた"
} */
bool should_replace(const BestKnown& current, std::size_t stage, bool complete);

/* {
  "責務": {
    "TraceEntry": "1段階の実行記録（上限、使用量、結果、採用されたかどうか）を保持する"
  },
  "フィールド": {
    "stage": "段階の添字",
    "node_cap": "与えた上限",
    "nodes_used": "使ったノード数",
    "complete": "完了したか",
    "adopted": "best-known move として採用されたか",
    "move": "この段階の最善手"
  }
} */
struct TraceEntry {
    std::size_t stage = 0;
    std::uint64_t node_cap = 0;
    std::uint64_t nodes_used = 0;
    bool complete = false;
    bool adopted = false;
    std::string move;
};

/* {
  "責務": {
    "AnytimeRun": "anytime 実行の結果（最終の best-known move、段階の記録、総使用量、最善手の入れ替わり回数）を保持する"
  },
  "フィールド": {
    "best": "最終の best-known move（1段階も結果を出さなければ nullopt）",
    "trace": "段階ごとの記録",
    "nodes_used": "全段階の合計ノード数",
    "flips": "採用中の最善手が別の手に変わった回数（順位反転の記録）"
  }
} */
struct AnytimeRun {
    std::optional<BestKnown> best;
    std::vector<TraceEntry> trace;
    std::uint64_t nodes_used = 0;
    std::size_t flips = 0;
};

/* {
  "責務": {
    "StageSearch": "段階の探索を行う関数の型。段階の添字と上限を受け取り、結果を返す"
  },
  "引数": {
    "stage": "段階の添字",
    "node_cap": "この探索に許すノード数の上限"
  },
  "戻り値": {
    "outcome": "探索結果。結果を出せなかった場合は nullopt"
  }
} */
using StageSearch = std::function<std::optional<StageOutcome>(std::size_t stage, std::uint64_t node_cap)>;

/* {
  "責務": {
    "run_anytime": "総予算を段階へ順に割り振って探索を行い、途中結果を採用規則で置き換えながら最終の best-known move を返す"
  },
  "処理": [
    "段階の列を検証する",
    "残り予算と段階の上限の小さい方を、その段階の上限として探索を呼ぶ",
    "探索が使ったノード数を残り予算から引く（早く終わった段階の余りは後の段階に回る）",
    "結果を should_replace の規則で採用し、採用手の入れ替わりを数える",
    "探索が nullopt を返したら、以降の段階は実行せずに終える（合法手がない等の理由で深い段階も結果を出せないため）",
    "残り予算が0になったら終える"
  ],
  "引数": {
    "stages": "段階の列",
    "total_budget": "総ノード予算（学習や時間ではなく、決定的に再現できるノード数で表す）",
    "search": "段階の探索関数"
  },
  "戻り値": {
    "run": "実行の結果"
  },
  "副作用": [
    "search を段階ごとに呼ぶ"
  ],
  "エラー": [
    "段階の列が不正なら invalid_argument",
    "探索結果の nodes_used が上限を超える、評価値が非有限、または手が空なら invalid_argument"
  ],
  "補足": "時間（秒）から予算への換算は含まない。換算は Core 接続（未実装）で行う"
} */
AnytimeRun run_anytime(std::span<const StageSpec> stages, std::uint64_t total_budget, const StageSearch& search);

} // namespace kadoka::anytime_policy
