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
    "多手先の探索（rollout や木探索）は含まない。#362 の探索と評価の接続で扱う",
    "select_music_line は、呼び出し側が作った先の手順（継続）の集合を採点して集約するだけの純粋関数である（#362）"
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

/*
{
  "責務": { "LineAggregate": "1つの候補から出る複数の先の手順の点を、候補の点へまとめ方を表す" },
  "値": {
    "Best": "先の手順のうち最も高い点を候補の点とする",
    "Mean": "先の手順の点の平均（整数の切り捨て）を候補の点とする"
  }
}
*/
enum class LineAggregate {
    Best,
    Mean,
};

/*
{
  "責務": { "CandidateLines": "1つの候補の着手と、その後に続く手順の集合を表す" },
  "フィールド": {
    "first": "候補の着手（手数は state の次の手数）",
    "continuations": "候補の後に続く手順の集合。各手順は手数の連番で、空の手順は候補だけの点として扱う"
  },
  "補足": ["手順の列挙（探索や rollout）は呼び出し側の責務である"]
}
*/
struct CandidateLines {
    MoveEvent first;
    std::vector<std::vector<MoveEvent>> continuations;
};

/*
{
  "責務": { "LineSelection": "多手先の着手選択の結果（選んだ候補・候補ごとの集約点・拒否理由）を表す" },
  "フィールド": {
    "status": "結果の種類（SelectionStatus と同じ）",
    "index": "選んだ候補の番号（Selected の時だけ有効）",
    "totals": "候補ごとの集約点。拒否・終局・空の時は空",
    "error": "拒否理由。Rejected の時だけ値を持つ"
  }
}
*/
struct LineSelection {
    SelectionStatus status = SelectionStatus::NoCandidates;
    std::size_t index = 0;
    std::vector<int> totals;
    std::optional<std::string> error;
};

/*
{
  "責務": { "select_music_line": "候補ごとに先の手順を音列へ追加して点を求め、集約点が最も高い候補を選ぶ多手先の純粋な着手選択を提供する" },
  "処理": [
    "1: 終局なら Terminal を返す",
    "2: 候補が空なら NoCandidates を返す",
    "3: 候補ごとに、手順ごとに state の複製へ first と手順を append_move し、拒否なら Rejected を返す（state は変えない）",
    "4: 手順が空の候補は first だけを追加した点を、手順がある候補は手順ごとの点を集約する（Best は最大、Mean は平均）",
    "5: 集約点が最も高い候補を選ぶ。同点は先頭を選ぶ"
  ],
  "引数": [
    "state: 現在の音列の状態（変更しない）",
    "candidates: 候補ごとの着手と後続の手順の集合",
    "preset: Sonifier の写像",
    "terminal: 局面が終局か",
    "aggregate: 手順の点のまとめ方"
  ],
  "戻り値": ["LineSelection: 選んだ候補と集約点、または理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否と終局は戻り値で返す"],
  "補足": [
    "手順の長さが違う候補同士は、点の比較として公平ではない。長さの正規化は #362 の実測後に決める",
    "Mean の平均は合計を手順数で割った整数商とする。点は 0〜1000 の非負なので、切り捨ては床と同じ"
  ]
}
*/
LineSelection select_music_line(const MusicState& state, std::span<const CandidateLines> candidates,
                                const SonifierPreset& preset, bool terminal, LineAggregate aggregate);

} // namespace kadoka::music
