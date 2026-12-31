#pragma once

#include <iosfwd>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "run_usi_session": "「誰も知らないせかい」を USI エンジンとして動かし、quit か入力終端まで処理する" },
  "処理": [
    "usi・isready・setoption（ModelFile・Passes・Samples・Seed）・position・go・stop・quit を扱う",
    "go は別スレッドで探索し、movetime・持ち時間・秒読みの時間停止、nodes（順伝播回数）の上限、stop の取消に対応する",
    "go infinite は stop が来るまで bestmove を出さない。ponder は扱わない"
  ],
  "引数": { "input": "USI コマンドの入力", "output": "応答の出力" },
  "戻り値": { "exit_code": "正常終了は 0" },
  "補足": ["ModelFile を指定しない場合は seed で初期化した未学習モデルを使い、info string でその旨を出す（棋力はありません、#444）"]
}
*/
int run_usi_session(std::istream& input, std::ostream& output);

} // namespace kadoka::shogi::diffusearch
