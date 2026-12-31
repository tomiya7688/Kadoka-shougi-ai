# ユーザーモデルの通し検査 v1

- 目的: ユーザーがモデルを作成し、登録し、読み込み、実際に対局できることを通常CIで軽量に確かめる契約を定めます。
- 状態: 実装済みです（Issue #101）。CI の成否は PR の結果で確認します。
- 最終確認日: 2026-12-31

> 要約: この文書は、学習データから線形モデルを作り、Model Registry へ登録し、登録から読み直して参照対局相手と短く対局し、対局履歴を書き出すまでを、ビルド成果物（install 後の実行ファイルと同梱データ）で通して確かめる仕様です。モデルの作成は reference trainer、登録と互換判定は Model Registry v1、対局は headless match runtime を使います。

関連: [Model Registry v1](MODEL_REGISTRY_V1.md)、[学習器の共通I/Fと reference trainer（v1）](../training/REFERENCE_TRAINER_V1.md)、[Headless Match Runtime](../specifications/HEADLESS_MATCH_RUNTIME.md)

## 範囲

- 学習データ: `tests/fixtures/user_model_e2e/move_targets.csv`。指し手の特徴量6個と目標値1個の行を持ちます。
- 指し手の特徴量: 打ち・成り・移動先の筋と段・移動元の筋と段（0から1へ正規化、打ちは移動元を0）。
- モデル: 線形モデル（重み6個とバイアス）。`LinearModelEngine` は合法手を採点し、最高点の手を指します。
- 参照対局相手: `FirstLegalEngine`（合法手の先頭を指す）。

## 通しの流れ

| 段階         | 処理                                                                               | 確かめること                                                     |
| ---------- | -------------------------------------------------------------------------------- | ---------------------------------------------------------- |
| 作成         | 固定データで40 epoch 学習し、checkpoint を保存する                                              | 損失が下がり、有限である                                               |
| 登録         | manifest（`user_trained`、`linear_move_scorer`）を作り、`LocalModelRegistry::add` で登録する | 登録が1件あり、読み直しても残る                                           |
| 読込         | `get` で取り出し、互換判定とSHA-256照合を通して Engine にする                                        | 互換判定が通る                                                    |
| 改変拒否       | checkpoint の末尾に1バイト足したコピーを読む                                                     | SHA-256 不一致で拒否される                                          |
| Player API | 初期局面の観測を JSON へ往復させ、作成モデルに1手を指させ、その手を `PlayerAction` の JSON にする                  | 観測と行動の JSON が解析でき、手が適用される                                  |
| 対局         | 作成モデルを先手、参照相手を後手として、最大40手で対局する                                                   | 1手以上を返し、不正な手が0件である                                         |
| 不正手の継続     | 作成モデルの初回の手を不正手に差し替えて、同じ条件で対局する                                                   | 不正手が1件数えられ、再試行で差し替え前と同じ手数・終局局面になる                          |
| 結果と履歴      | 対局を `history/`、不正手を含む対局を `illegal_history/` に書き出して読み直す                           | `history.jsonl` の全局面と、`history_events.jsonl` の全手・終局結果が往復する |

`tests/user_model_e2e_smoke_test.cpp` は、不正手が `IllegalMove` で拒否され、局面が変わらず、以後4手を交互に指せることを確かめます。

`user_model_e2e_smoke_test` は CTest に `user_model_e2e_smoke_test` として登録し、`kadoka_user_model_e2e` と同じ固定データを使います。作成・登録・読込を含み、CI の時間内に終わります。2026-12-31 の計測値（Release、taskset -c 0、ctest の表示）は `kadoka_user_model_e2e` が 0.01 秒、`user_model_e2e_smoke_test` が 0.00 秒です。

## 失敗時の扱い

- 作成・登録・読込・対局・履歴のいずれかが満たされなければ、検査項目名を標準エラーに出して終了コード 1 を返します。
- 引数が足りなければ終了コード 2 を返します。
- 成功時の標準出力には、モデルID・版・損失の推移・手数・履歴ファイルの場所を出します。

## 実行

```sh
kadoka_user_model_e2e <fixture-dir> <work-dir>
```

- 出力は `<work-dir>/history/` と `<work-dir>/illegal_history/` の `history.jsonl`（局面）と `history_events.jsonl`（手と終局結果）です。
- CTest では `tests/fixtures/user_model_e2e` と `build/user_model_e2e_work` を渡します。
- CI（Linux と Windows）では、install 後の `bin/kadoka_user_model_e2e` を `share/kadoka/user_model_e2e` の同梱データで実行します。失敗時は `user-model-e2e-output` を成果物として保存します。

## 非対象

- 配布（download）、GUI、学習テンプレート、実行 sandbox。
- 盤面から学習する本格的な特徴量。v1 の特徴量は指し手だけを見ます。
- 外部プロセスとしての AI 起動（`ProcessAIBackend`）。v1 は Engine を直接使い、Player API の JSON 境界は観測と行動の往復だけを確かめます。

## 設計判断

- **選んだ案**: 指し手の特徴量を固定6個にし、学習データも同じ6個の列で持つ。理由は、学習・推論・登録の形式を1つにそろえ、CI で短時間に終わるため。
- **退けた案**: 局面全体の特徴量を作る。理由は、盤面の表現と特徴量の設計が別の大きな作業になり、このIssueの範囲を超えるため。
- **選んだ案**: 対局後に採用手を `GameHistoryRecorder` で再生し、全局面・全手・終局結果を書き出す。理由は、完了条件の「対局結果と履歴の出力」を既存の履歴形式（[Player JSON と対局履歴](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)）だけで満たせるため。
- **退けた案**: 開始局面と終局局面だけを書く。理由は、手順と終局結果が残らず、結果の出力を確かめられないため。
- **退けた案**: headless match に記録用の callback を足す。理由は、runtime の公開 API の変更になり、このIssueの範囲を超えるため。拒否された手は `MatchResult` に残らないため、不正手の履歴は差し替えた手そのものを記録します。
- **選んだ案**: 不正手の継続は、install 後の `kadoka_user_model_e2e` の中で確かめる。理由は、Issue のビルド成果物テスト原則に沿うため。
- **退けた案**: CTest 専用の実行ファイルだけで確かめる。理由は、配布候補では実行されないため。手番単位の詳細（局面が変わらないこと）は `user_model_e2e_smoke_test` で引き続き確かめます。
