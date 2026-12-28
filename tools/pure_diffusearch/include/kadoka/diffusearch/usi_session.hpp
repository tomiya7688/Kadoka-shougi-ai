#pragma once

#include <iosfwd>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "run_usi_session": "誰も知らないせかいを USI エンジンとして 1 セッション動かす" },
  "処理": [
    "usi・isready・usinewgame・setoption（ModelPackage・Passes・Samples・Seed）・position・go・stop・quit を扱う",
    "go は別スレッドで探索し、stop と持ち時間（movetime・btime/wtime・byoyomi）と nodes で打ち切って合法手を返す",
    "ModelPackage が未指定なら未学習の既定モデルを使い、info string で知らせる"
  ],
  "引数": { "in": "コマンドの入力", "out": "応答の出力" },
  "副作用": { "out": "USI の応答を書く" },
  "補足": ["詰み探索（go mate）は未対応で checkmate notimplemented を返す（#444）"]
}
*/
void run_usi_session(std::istream& in, std::ostream& out);

} // namespace kadoka::shogi::diffusearch
