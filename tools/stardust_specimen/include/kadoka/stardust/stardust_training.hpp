#pragma once

/*
{
  "責務": "星屑の標本箱の独立データ recipe（固定 seed の自己対局）と、対局・比較の計測を提供する",
  "依存": ["kadoka_shogi_core（対局の進行と終局判定）", "stardust_engine"],
  "補足": ["外部棋譜は使わない", "比較相手は shogi::Engine なので、純粋版（#473）は同じ口へ渡す"]
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/stardust/specimen_archive.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::stardust {

/*
{
  "責務": { "MatchConfig": "対局の条件（両者で同じ予算）を保持する" },
  "フィールド": {
    "seed": "開局の乱数の種",
    "pairs": "先後を入れ替えた2局を1組とする組数",
    "opening_plies": "開局で乱数により指す手数",
    "max_plies": "開局を含む上限手数（到達は引き分け）",
    "node_limit": "1手のノード上限"
  },
  "補足": ["既定値はすべて暫定値（#556）"]
}
*/
struct MatchConfig {
    std::uint64_t seed = 1;
    int pairs = 1;                   /* 暫定値 #556 */
    int opening_plies = 4;           /* 暫定値 #556 */
    int max_plies = 120;             /* 暫定値 #556 */
    std::uint64_t node_limit = 2000; /* 暫定値 #556 */
};

/*
{
  "責務": { "MatchReport": "対象側の視点の対局結果と計測値を保持する" },
  "フィールド": {
    "record": "対象の勝ち・引き分け・負け",
    "captures": "対象が駒を取った手数",
    "moves": "対象が探索して指した手数",
    "difficulty_moves": "対象が指した局面の難度区分ごとの手数",
    "nodes": "対象の探索ノード数の合計",
    "elapsed_ms": "対象の探索時間の合計（ミリ秒、実行ごとに変わる）"
  }
}
*/
struct MatchReport {
    Record record{};
    std::uint32_t captures = 0;
    std::uint32_t moves = 0;
    std::array<std::uint32_t, kDifficultyBins> difficulty_moves{};
    std::uint64_t nodes = 0;
    double elapsed_ms = 0.0;
};

/*
{
  "責務": { "play_match": "対象と相手を、先後を入れ替えた組で対局させる" },
  "処理": [
    "1: seed と組番号から開局手順を作り、組の2局で同じ開局を使う",
    "2: 詰み・合法手なし・千日手（連続王手を含む）で終局し、上限手数は引き分けにする"
  ],
  "引数": { "subject": "対象の探索器", "opponent": "相手の探索器", "config": "対局の条件" },
  "戻り値": { "report": "対象側の結果と計測値" },
  "副作用": "両探索器の search を呼ぶ",
  "エラー": {
    "std::invalid_argument": "pairs・max_plies が1未満、opening_plies が負、node_limit が0の時",
    "std::logic_error": "探索器が非合法手を返した時"
  }
}
*/
[[nodiscard]] MatchReport play_match(shogi::Engine& subject, shogi::Engine& opponent, const MatchConfig& config);

/*
{
  "責務": { "TrainingRecipe": "標本箱を作る独立データ recipe を保持する" },
  "フィールド": {
    "iterations": "候補を作って評価する回数",
    "match": "候補1体の評価の条件（seed は recipe 全体の種を兼ねる）"
  }
}
*/
struct TrainingRecipe {
    int iterations = 8; /* 暫定値 #556 */
    MatchConfig match{};
};

/*
{
  "責務": { "train_archive": "MAP-Elites の反復で標本箱を育てる" },
  "処理": [
    "1: 標本が無い時と4回に1回は一様な乱数、それ以外は既存の標本の変異で候補を作る",
    "2: 候補を既定の方策（駒得だけ）と対局させる",
    "3: 駒取りの割合と、実際に指した局面の難度ごとの区画に入れる（品質が高ければ置き換える）"
  ],
  "引数": { "recipe": "データ recipe", "initial": "続きから育てる標本箱" },
  "戻り値": { "archive": "育てた標本箱（同じ入力なら同じ内容）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "iterations が負、または対局の条件が不正な時" }
}
*/
[[nodiscard]] SpecimenArchive train_archive(const TrainingRecipe& recipe, SpecimenArchive initial = {});

/*
{
  "責務": { "Comparison": "標本箱ありと、固有手法を外した場合の同条件の結果を保持する" },
  "フィールド": { "with_archive": "標本箱から選ぶ場合", "ablation": "既定の方策に固定した場合" }
}
*/
struct Comparison {
    MatchReport with_archive{};
    MatchReport ablation{};
};

/*
{
  "責務": { "compare_ablation": "同じ相手・開局・予算で、標本箱ありと ablation を対局させる" },
  "処理": ["1: 標本箱ありの探索器を対局させる", "2: 空の標本箱の探索器を同じ条件で対局させる"],
  "引数": { "archive": "調べる標本箱", "opponent": "相手の探索器（未見の相手や純粋版を渡せる）", "config": "対局の条件" },
  "戻り値": { "comparison": "両方の結果" },
  "副作用": "opponent の search を呼ぶ",
  "エラー": "play_match と同じ"
}
*/
[[nodiscard]] Comparison compare_ablation(const SpecimenArchive& archive, shogi::Engine& opponent,
                                          const MatchConfig& config);

} // namespace kadoka::stardust
