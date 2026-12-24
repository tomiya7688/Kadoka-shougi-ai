#pragma once

/*
{
  "責務": {
    "music_selector": "合法手の候補ごとに音を1手追加して点を求め、最も高い候補を選ぶ純粋な着手選択を提供する"
  },
  "依存": ["kadoka/music/music_evaluator.hpp", "kadoka/music/sonifier.hpp"],
  "補足": [
    "候補の列挙（合法手）は Core の責務。本ファイルは呼び出し側が渡した MoveEvent の候補だけを扱う",
    "状態は変更しない。取消は結果を捨てるだけで、副作用は無い",
    "同点は候補の並びで先頭のものを選ぶ（決定論的）",
    "多手先の探索（multi-ply Music Search）は含まない。#362 の探索と評価の接続で扱う"
  ]
}
*/

#include "kadoka/music/music_evaluator.hpp"
#include "kadoka/music/sonifier.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::music {

/*
{
  "責務": { "SelectionStatus": "着手選択の結果の種類を表す" },
  "値": {
    "Selected": "候補を1つ選んだ",
    "NoCandidates": "候補が空で、選べなかった",
    "Terminal": "局面が終局のため、選ばなかった",
    "Rejected": "候補のどれかが音楽の入力として妥当でなく、選ばなかった"
  }
}
*/
enum class SelectionStatus {
    Selected,
    NoCandidates,
    Terminal,
    Rejected,
};

/*
{
  "責務": { "MusicSelection": "着手選択の結果（選んだ候補の番号・点・各候補の点・拒否理由）を表す" },
  "フィールド": {
    "status": "結果の種類",
    "index": "選んだ候補の番号（Selected の時だけ有効）",
    "score": "選んだ候補を追加した後の点（Selected の時だけ有効）",
    "totals": "候補ごとの合計点。拒否・終局・空の時は空",
    "error": "拒否理由。Rejected の時だけ値を持つ"
  },
  "補足": ["取消は、この結果を捨てることで行う"]
}
*/
struct MusicSelection {
    SelectionStatus status = SelectionStatus::NoCandidates;
    std::size_t index = 0;
    MusicScoreBreakdown score;
    std::vector<int> totals;
    std::optional<std::string> error;
};

/*
{
  "責務": { "select_music_move": "候補ごとに1手追加した音列の点を求め、合計点が最も高い候補を選ぶ" },
  "処理": [
    "1: 終局なら Terminal を返す",
    "2: 候補が空なら NoCandidates を返す",
    "3: 候補ごとに state の複製へ append_move し、拒否なら Rejected を返す（state は変えない）",
    "4: 複製の score の合計点を候補ごとに記録する",
    "5: 合計点が最も高い候補を選ぶ。同点は先頭を選ぶ"
  ],
  "引数": [
    "state: 現在の音列の状態（変更しない）",
    "candidates: 合法手から作った候補の着手（手数は state の次の手数）",
    "preset: Sonifier の写像",
    "terminal: 局面が終局か"
  ],
  "戻り値": ["MusicSelection: 選んだ候補と各候補の点、または理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否と終局は戻り値で返す"],
  "補足": ["1手先のみを評価する。多手先の探索は含まない"]
}
*/
MusicSelection select_music_move(const MusicState& state, std::span<const MoveEvent> candidates,
                                 const SonifierPreset& preset, bool terminal);

} // namespace kadoka::music
