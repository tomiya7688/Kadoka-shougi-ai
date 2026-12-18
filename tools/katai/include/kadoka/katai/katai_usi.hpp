#pragma once

// {
//   責務: [かたいやつの USI 応答を提供する。標準入力の USI コマンドを読み、かたいやつの選んだ手を bestmove で返す],
//   依存: [kadoka_shogi_core（局面・指し手の文字列）] [kadoka_shogi_katai（着手選択）]
// }

#include "kadoka/katai/katai_selector.hpp"

#include <iosfwd>

namespace kadoka::katai {

// {
//   責務: [run_usi_session: USI のコマンド列を読み、応答を書き出す（quit まで）],
//   処理: [1: 行を読む] [2: usi・isready・usinewgame・setoption・position・go・quit を処理する] [3: 未知のコマンドは無視する],
//   引数: [in: 入力（USI コマンドの列）] [out: 出力（応答）] [base: 既定の選択設定（setoption で変わる）],
//   戻り値: [status: 正常終了なら0],
//   副作用: [in から読み、out へ書く],
//   エラー: [不正なコマンドは info string で報告し、セッションは続ける]
// }
int run_usi_session(std::istream& in, std::ostream& out, const KataiConfig& base);

} // namespace kadoka::katai
