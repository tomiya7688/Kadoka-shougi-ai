# Kadoka USI エンジン（kadoka_usi_engine）

- 目的: Kadoka の合法手生成を USI プロトコルで話す実行ファイル `kadoka_usi_engine` の対象・入出力・検査を定めます。
- 状態: 実装済み（αβ探索で手を選びます。評価は駒の価値の合計だけで、強さは限定的です）
- 最終確認日: 2026-12-18

> 要約: この文書は、既存の合法手生成（`kadoka::shogi`）を USI の標準入出力で公開する `kadoka_usi_engine` の仕様を定めます。局面は `position` で受け取り、`go` では反復深化のαβ探索（`kadoka::alpha_beta`）で最善手を求めて `bestmove` で返します。評価は選択式の評価項目の重み付き和で行い（既定は駒の価値と玉安全点）、`setoption name EvalTerms` で項目と重みを変えられます。探索の深さは `setoption name Depth` で変えられます。同じ局面と同じ設定なら、同じ `bestmove` を返します。時間管理は `go` の `movetime`・`btime`・`wtime`・`byoyomi` で 1 手の思考時間を決める簡易版で、定跡は未対応です。USI 対局ランナー（[USI 対局ランナー](USI_MATCH_RUNNER.md)）から起動して指せることを目的とし、合法手を正しく返すことを強さより優先します。

この文書の日本語版が正本です。

## 適用範囲

- 対象: USI プロトコルで標準入出力を話す実行ファイル `kadoka_usi_engine` と、その中で使う USI 文字列変換（`engine/include/kadoka/usi.hpp`）、および探索に使う αβ 探索（`tools/alpha_beta/include/kadoka/alpha_beta/alpha_beta_search.hpp`）です。
- 非対象: `usi` 応答での `option` 宣言、時間管理、定跡、GUI、`setoption` の Depth・EvalTerms・CandidateReport・MultiPV 以外の設定。`info` 行は候補手の報告（下記「候補手ごとの評価値の出力」）だけを出します。
- 関連: 対局を回すのは [USI 対局ランナー](USI_MATCH_RUNNER.md) です。合法手の規則は [合法手生成](LEGAL_MOVE_GENERATION.md) を参照してください。

## 指し手の文字列

| 種類  | 形式              | 例       |
| --- | --------------- | ------- |
| 通常手 | 元の升 + 移動先の升     | `7g7f`  |
| 成り  | 通常手の末尾に `+`     | `2c2b+` |
| 打ち  | 駒文字 + `*` + 打つ升 | `P*5e`  |

- 筋は 1 から 9 の数字、段は 1 = a の英字です。
- 打ちに使う駒文字は `P L N S G B R` の 7 種です。
- `move_to_usi` は上の形式で文字列にします。表せない指し手（盤外の升、打てない駒種）は空文字列を返します。
- `move_from_usi` は文字列を局面の合法手と完全一致で照合します。合法手に無い文字列、形式が不正な文字列は `nullopt` になります。

## 入出力

標準入力から 1 行に 1 コマンドを読み、標準出力へ応答します。各応答の後に flush します。

| 入力                                                                        | 応答                                          | 内容                                                                                                                                                         |
| ------------------------------------------------------------------------- | ------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `usi`                                                                     | `id name Kadoka`、`id author Tomiya`、`usiok` | 初期化の開始                                                                                                                                                     |
| `isready`                                                                 | `readyok`                                   | 準備完了の確認                                                                                                                                                    |
| `setoption name Depth value <N>`                                          | なし                                          | 探索の深さを変える（[探索の設定](#%E6%8E%A2%E7%B4%A2%E3%81%AE%E8%A8%AD%E5%AE%9A)）                                                                                         |
| `setoption name EvalTerms value <spec>`                                   | `info string EvalTerms error: ...`（不正な時のみ）  | 評価項目と重みを変える（[探索の設定](#%E6%8E%A2%E7%B4%A2%E3%81%AE%E8%A8%AD%E5%AE%9A)）                                                                                       |
| `setoption name CandidateReport value <true/false>`                       | なし                                          | 根の全候補手の評価値と読み筋を出す（[候補手ごとの評価値の出力](#%E5%80%99%E8%A3%9C%E6%89%8B%E3%81%94%E3%81%A8%E3%81%AE%E8%A9%95%E4%BE%A1%E5%80%A4%E3%81%AE%E5%87%BA%E5%8A%9B)）。既定は false |
| `setoption name RiskBackup value <X/off>`                                 | なし                                          | リスク感応の backup 探索へ切り替える（X は -10〜10 のリスク係数。[リスク感応の backup](#%E3%83%AA%E3%82%B9%E3%82%AF%E6%84%9F%E5%BF%9C%E3%81%AE-backup)）。off で通常のαβ探索                     |
| `setoption name ScoreReport value <true/false>`                           | なし                                          | true なら通常の探索の後に `info depth <深さ> nodes <ノード数> score cp <評価値>` を出す                                                                                          |
| `setoption name MultiPV value <N>`                                        | なし                                          | N が 2 以上なら根の上位 N 手を出す。既定は 1（出さない）                                                                                                                          |
| `setoption ...`（上以外）                                                      | なし                                          | 無視                                                                                                                                                         |
| `usinewgame`                                                              | なし                                          | 無視                                                                                                                                                         |
| `position startpos [moves ...]`                                           | なし                                          | 平手の開始局面から指し手を適用                                                                                                                                            |
| `position sfen <sfen> [moves ...]`                                        | なし                                          | 指定した局面から指し手を適用                                                                                                                                             |
| `go [nodes <N>] [movetime <ms>] [btime <ms>] [wtime <ms>] [byoyomi <ms>]` | `bestmove <手>`                              | αβ探索で最善手を選ぶ。合法手が無ければ `bestmove resign`                                                                                                                     |
| `stop`                                                                    | なし                                          | 無視（探索は同期的に終わるため）                                                                                                                                           |
| `quit`                                                                    | なし                                          | 終了コード 0 で終了                                                                                                                                                |
| 未知のコマンド                                                                   | なし                                          | 無視                                                                                                                                                         |

コマンドライン引数は読みません。引数を渡しても起動し、無視します。

### position の扱い

- `moves` の手を 1 手ずつ合法手と照合して適用します。
- 途中で合法でない手があった場合、その `position` コマンド全体を無視し、直前の局面を保ちます。理由を標準エラーに 1 行出します。
- sfen が読めない場合も同じく無視し、標準エラーに出します。

### 探索の設定

- 探索の深さ（`max_depth`）: 既定は 3 です。`setoption name Depth value <N>` で変えられ、`N` は 1 以上の整数です。以後の `go` に効きます。
- `N` が不正（0 以下、整数でない、int に収まらない）の時は、その `setoption` を無視して直前の深さを保ちます。理由を標準エラーに 1 行出します。
- 評価項目（`EvalTerms`）: 既定は `material=1,king_safety=1`（駒の価値と玉安全点。従来の評価と同じ値）です。`setoption name EvalTerms value <spec>` で変えられ、`<spec>` は `ID=重み` をカンマで並べた空白なしの 1 語です（例: `material=1,king_safety=1,mobility=2`）。使える ID は `material`、`king_safety`、`mobility`、`piece_square`、`pawn_advance`、`hanging_piece` で、詳細は [αβ探索 v1](../ai/tree/ALPHA_BETA_SEARCH_V1.md) の「評価項目（選択式）」にあります。
- `<spec>` が不正（空・未知の ID・重みが整数でない・重複・空白を含む）の時は、`info string EvalTerms error: <理由>` を標準出力に 1 行返し、直前の評価関数を保ちます。
- ノード数の上限（`node_limit`）: `go nodes <N>` の `N` を使います（`N` は 1 以上の整数）。`nodes` が無い、または `N` が読めない時は既定の 1000000 を使います。上限に達した時は、完了した最後の深さの結果を返します。
- 評価関数は `MaterialEvaluator` です。盤上と持ち駒の駒の価値（歩 100・香 300・桂 400・銀 500・金 600・角 800・飛 1000。成駒は成った後の価値、玉は 0）を、手番側から相手側を引いた値で評価します。

### go の扱い

- `go` は `kadoka::alpha_beta::AlphaBetaSearch` で局面の最善手を求め、その手を `bestmove` で返します。
- 合法手が無い局面（詰みなど）では `bestmove resign` を返します。
- 探索中に例外が起きた時は、理由を標準エラーに出し、`bestmove resign` を返します。
- 同じ局面・同じ設定なら、同じ `bestmove` を返します（乱数は使いません）。ただし時間指定がある `go` は、実行時間に依存して結果が変わることがあります。
- 時間の指定: `go` は次の語を読み、手番側の 1 手の思考時間（ミリ秒）を決めます。実装は `tools/usi_engine/go_time.hpp` です。
  - `movetime <ms>` があれば、その値を使います。
  - 無ければ、手番側の残り時間（先手は `btime`、後手は `wtime`）を 30 で割った値に、`byoyomi` があればそれを加えます。残り時間と `byoyomi` のどちらかだけでも構いません。
  - どれも無ければ時間制限は無く、従来どおりノード数（`nodes`、既定 1000000）と深さだけで止まります。`nodes` があれば時間と併用し、先に達した方で止まります。
  - 求めた時間が 1 ミリ秒未満の時は 1 ミリ秒にします。値が読めない語は無いものとして扱います。`winc`・`binc` は読みません。
  - 時間の上限に達した時は、完了した最後の深さの最善手を返します（探索側は一定のノード数ごとに時刻を確認するため、上限を少し超えることがあります）。

### 候補手ごとの評価値の出力

真昼のほうき星（[#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308)）が、探索の結果に結果分布を重ねるための出力です。

- `CandidateReport` が true、または `MultiPV` が 2 以上の時、`go` は根の全候補手を全幅の窓（根の枝刈りなし）で探索し、各手の正確な評価値と読み筋を求めます。同じ深さでも通常の探索より多くのノードを使います。`bestmove` は通常の探索と同じ手です（評価値が最大の手のうち、探索順で先のもの）。
- `bestmove` の前に、`info depth <完了した深さ> nodes <ノード数>` を 1 行、続けて評価値の降順（同点は探索順）に `info multipv <順位> depth <深さ> score cp <手番側の評価値> pv <手> <手> ...` を出します。`CandidateReport` が true なら全候補手、そうでなければ上位 `MultiPV` 手です。
- `pv` の先頭は候補手で、最後に完了した深さまでの読み筋です。`score cp` は手番側の視点で、詰みは約 ±1,000,000 から手数を引いた値のまま出します（`score mate` は使いません）。
- 既定（false・1）では `info` 行を出さず、従来と同じ動作です。

### リスク感応の backup

`RiskBackup` を指定すると、`go` は `kadoka::alpha_beta::RiskBackupSearch`（枝刈りなしの反復深化）で探索します（[#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308)）。

- 各ノードの値を「平均と標準偏差（cp）」の組で持ちます。葉は、評価関数の値が平均、取る手を 1 手指した後の値の最大の改善幅（床 10）が標準偏差です。
- 各ノードで、子の分布（符号を反転した平均、同じ標準偏差）のうち、調整点（平均 - リスク係数 × 標準偏差）が最大の子を親へ引き継ぎます。係数 0 は通常の minimax と同じ値になります（単体テストで確認）。正は下振れを避け、負は上振れを取ります。
- `info multipv` 行は `score cp <平均> std <標準偏差>` を出し、`bestmove` は調整点が最大の手です。枝刈りが無いため、同じノード数では αβ 探索より浅くなります。

### 履歴と終局の判定

`position` の指し手列は Core の `GameJudge` で適用します。`go` の前に履歴から終局を判定し、手番側の負け（詰み・合法手なし・連続王手の反則負けなど）なら `info string judge status <番号>` を出して `bestmove resign` を返します。千日手などの引き分けや相手の負けは、通知だけ出して通常どおり探索します。千日手などで対局が終わった履歴の後に手を足す `position` は、局面を進められないものとして無視します。

## 未対応

- 時間管理: `go` の深さの指定と `winc`・`binc` は読みません。深さは `setoption name Depth` だけで指定します。対局ランナーから時間を渡す接続は別作業です。
- 定跡: まだありません。評価関数は駒の価値の合計だけです。
- `ponder`、`go ponder` は出しません。`info` 行は候補手の報告の時だけです。
- 内部例外: 探索や合法手の生成で例外が起きた `go` には `bestmove resign` を返し、標準エラーに理由を出します。

## 検査

- 単体テスト `tests/usi_engine_test.cpp`: 通常手・成り・打ちの文字列化、開始局面と成り・打ちを含む局面の全合法手の往復、不正な文字列・非合法手・形式不正の `nullopt` を確かめます。

- リスク感応の探索の単体テスト `tests/risk_backup_search_test.cpp`: 係数 0 で minimax の値と一致、調整点の降順、ノード上限、不正入力を確かめます。

- 探索の単体テスト `tests/alpha_beta_search_test.cpp`: 最善手・詰み・取る手・決定性・ノード上限・不正入力と、候補手ごとの評価値（全合法手を覆う、降順、先頭が最善手、読み筋が合法に連なる）を確かめます。

- 通信テスト `tests/usi_engine_protocol_test.py`: 標準ライブラリだけで `kadoka_usi_engine` を起動します。`usi`、`isready`、`position startpos moves 7g7f`、`go`、`quit` の応答と終了コード 0 を確かめます。次も確かめます。

  - 同じ局面で `go` を 2 回行い、同じプロセス内でも別プロセスでも `bestmove` が一致すること（決定性）。
  - `go nodes 2000` の応答が合法手の USI 文字列であること。返した手を `position` に適用して合法手として受理されること。
  - 合法手が無い局面（後手番の玉が詰んでいる局面、先手玉が詰まされた局面）で `bestmove resign` になること。
  - 不正な手の無視、不正な `Depth` の報告と探索の継続、`Depth 1` での応答。
  - コマンドライン引数を渡しても起動して正常終了すること。
  - `RiskBackup` の `info multipv` に `std` が付くこと、`ScoreReport` の評価値行、`GameJudge` による詰みの resign と千日手の履歴での探索の継続。
  - `CandidateReport` を true にした時、`info multipv` が全合法手（開始局面で 30 行）を評価値の降順で出し、既定では出さないこと。

  実行ファイルのパスは引数、または環境変数 `KADOKA_USI_ENGINE` で渡します。

- CTest では `usi_engine_test` と `usi_engine_protocol_test` として登録します。
