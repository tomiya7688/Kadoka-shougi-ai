#pragma once

#include "kadoka/datagen/game_record.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "SourceRecipe: 出所ごとの上限割合で学習に使う棋譜を選ぶ条件を保持する",
  "フィールド": {
    "target_games": "選ぶ局数の目標",
    "max_share": "SourceKind 順の目標に対する上限割合（生成・公式・自己・外部）",
    "seed": "出所内の抽出順を決める seed"
  },
  "補足": "割合は仮値（#500）。AI ごとに別の recipe を使う。自己棋譜を中心にし、供給量では混合比を決めない"
} */
struct SourceRecipe {
    std::size_t target_games = 0;
    std::array<double, 4> max_share{0.3, 0.2, 1.0, 0.2}; // 仮値 #500
    std::uint64_t seed = 0;
};

/* {
  "責務": "select_training_games: recipe に従って学習に使う棋譜の添字を選ぶ",
  "引数": "records: 候補の棋譜 / recipe: 出所ごとの上限",
  "戻り値": "選んだ添字（昇順）。上限に達した出所の残りは選ばず、足りなくても他の出所で上限を超えて埋めない",
  "処理": "各記録を検査し、異常停止と job_key の重複を除き、出所ごとに seed 順で上限まで取る",
  "補足": "着手は正解ラベルにしない（判定元の欄をそのまま残す）",
  "エラー": "割合が0〜1の外、または外部棋譜の上限が0.5を超える recipe は std::invalid_argument"
} */
[[nodiscard]] std::vector<std::size_t> select_training_games(const std::vector<GameRecord>& records,
                                                             const SourceRecipe& recipe);

} // namespace kadoka::datagen
