#pragma once

#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>

namespace kadoka::pure_knn {

/*
{
  "責務": { "SelectionLimits": "1 手の選択で評価する合法手数の上限を保持し、固定 node 予算による再現可能な打ち切りを表す" },
  "フィールド": {
    "max_evaluations": "評価できる合法手の最大数。既定は無制限。0 は拒否する。時間予算は呼び出し側の停止要求で別に扱う（#480）"
  }
}
*/
struct SelectionLimits {
    std::size_t max_evaluations{std::numeric_limits<std::size_t>::max()};
};

/*
{
  "責務": { "SelectionResult": "選んだ合法手の番号と、評価の完了数、打ち切りや fallback の有無を保持する" },
  "フィールド": {
    "index": "選んだ合法手の候補列での番号。候補列の範囲内であることを保証する",
    "value": "選んだ手の評価値（手番視点）。1 手も評価できなかった時は 0",
    "evaluated": "評価が完了した合法手の数",
    "interrupted": "停止要求または評価回数の上限で、候補の途中で打ち切った場合は true",
    "fallback": "1 手も評価できないまま打ち切った場合は true。先頭の合法手を返す"
  },
  "補足": ["合法性は候補列が Core の合法手であることを呼び出し側が保証する。本ファイルは独自に合法手を生成しない（#480）"]
}
*/
struct SelectionResult {
    std::size_t index{0};
    double value{0.0};
    std::size_t evaluated{0};
    bool interrupted{false};
    bool fallback{false};
};

/*
{
  "責務": { "to_mover_value": "根視点の評価値を手番視点へ変換する。手番が根の側と異なる時は符号を反転する" },
  "引数": {
    "root_value": "根視点の評価値 [-1,1]",
    "mover_is_root": "手番が根の側なら true"
  },
  "戻り値": { "value": "手番視点の評価値" },
  "副作用": { "なし": "引数だけを使う純粋関数" }
}
*/
[[nodiscard]] inline double to_mover_value(double root_value, bool mover_is_root) {
    return mover_is_root ? root_value : -root_value;
}

/*
{
  "責務": { "select_best_move": "合法手の候補列を順に評価し、評価値が最大の手の番号を返す。停止要求か評価回数の上限で途中打ち切りができる" },
  "処理": [
    "候補が空なら拒否する",
    "各候補の評価の前に、評価回数の上限と停止要求を確認する。打ち切る時は interrupted を true にする",
    "評価値が有限でなければ拒否する",
    "同じ評価値は先に評価した手（候補列の番号が小さい手）を優先する",
    "1 手も評価できずに打ち切った時は先頭の合法手を fallback として返す",
    "途中打ち切りで評価済みの手がある時は、最後に評価完了した合法手を返す（Issue #480 の完了条件「探索中断時は最後に評価完了した合法手を返す」に従う）"
  ],
  "引数": {
    "legal_moves": "Core が生成した合法手の候補列",
    "evaluate": "手を 1 つ受け取り、手番視点の評価値を返す呼び出し可能オブジェクト",
    "should_stop": "停止要求の有無を返す呼び出し可能オブジェクト。各評価の前に呼ばれる",
    "limits": "評価回数の上限"
  },
  "戻り値": { "SelectionResult": "選んだ手の番号と評価の根拠" },
  "副作用": { "なし": "評価関数と停止判定の呼び出し以外に状態を変えない" },
  "エラー": {
    "std::invalid_argument": "候補が空、max_evaluations が 0、評価値が有限でない場合"
  }
}
*/
template <class Move, class Evaluate, class ShouldStop>
[[nodiscard]] SelectionResult select_best_move(std::span<const Move> legal_moves, Evaluate&& evaluate,
                                               ShouldStop&& should_stop, SelectionLimits limits = {}) {
    if (legal_moves.empty()) {
        throw std::invalid_argument("legal_moves は 1 手以上必要です");
    }
    if (limits.max_evaluations == 0) {
        throw std::invalid_argument("max_evaluations は 1 以上が必要です");
    }

    SelectionResult result{};
    bool has_best = false;
    // 途中打ち切り時に返す「最後に評価完了した手」の番号と評価値
    std::size_t last_index = 0;
    double last_value = 0.0;
    for (std::size_t i = 0; i < legal_moves.size(); ++i) {
        if (result.evaluated >= limits.max_evaluations || should_stop()) {
            result.interrupted = true;
            break;
        }
        const double value = evaluate(legal_moves[i]);
        if (!std::isfinite(value)) {
            throw std::invalid_argument("評価値は有限な値が必要です");
        }
        ++result.evaluated;
        last_index = i;
        last_value = value;
        // 厳密な大小比較のみを使うため、同点では先に評価した（番号の小さい）手が残る
        if (!has_best || value > result.value) {
            has_best = true;
            result.value = value;
            result.index = i;
        }
    }

    if (!has_best) {
        // 1 手も評価できなかった時は先頭の合法手を返し、評価値は 0 とする
        result.index = 0;
        result.value = 0.0;
        result.fallback = true;
    } else if (result.interrupted) {
        // 途中打ち切りの時は最後に評価完了した合法手を返す（Issue #480 の完了条件）
        result.index = last_index;
        result.value = last_value;
    }
    return result;
}

} /* namespace kadoka::pure_knn */
