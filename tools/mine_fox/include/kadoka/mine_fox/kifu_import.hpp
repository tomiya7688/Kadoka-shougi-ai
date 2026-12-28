#pragma once

#include "kadoka/mine_fox/learner.hpp"

#include <cstddef>
#include <string_view>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "ImportReport": "外部棋譜の取り込み件数を保持する" },
  "フィールド": { "games": "取り込んだ対局数", "experiences": "学習した着手数" }
}
*/
struct ImportReport {
    std::size_t games{0};
    std::size_t experiences{0};
};

/*
{
  "責務": { "import_external_games": "外部棋譜を、出自 External の局面経験として学習する" },
  "処理": [
    "1行が1局。形式は `startpos [moves ...] result black|white|draw` か `sfen <4項目> [moves ...] result ...`",
    "空行と # で始まる行は読み飛ばす",
    "全行の着手を Core の合法手で検証してから学習する。1行でも不正なら store は変わらない",
    "着手を正解として固定せず、終局結果を指した側の値にして learner へ渡す"
  ],
  "引数": { "store": "学習対象", "learner": "教師値の作り方", "text": "棋譜テキスト" },
  "戻り値": { "report": "取り込み件数" },
  "副作用": { "store": "出自 External の統計が更新される" },
  "エラー": { "std::invalid_argument": "形式不正、不正な局面、合法でない着手" }
}
*/
ImportReport import_external_games(ExperienceStore& store, ValueLearner& learner, std::string_view text);

} // namespace kadoka::shogi::mine_fox
