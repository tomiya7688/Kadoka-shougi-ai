# LUGL 型の非 incremental 学習器の自己対局組み込み v1

- 目的: LUGL（arXiv:2609.03660）の考え方に沿い、LightGBM などの非 incremental な学習器を、自己対局の再学習サイクルへ組み込む純粋部分の仕様を定義します。
- 状態: 現行（v1）。学習本体は未実装です（依存: 学習基盤）。
- 最終確認日: 2026-12-23
- 関連: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Learning Profile v1](LEARNING_PROFILE_V1.md)、[学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

## 要約

`tools/league_learning/lugl_cycle.py` は、自己対局で得た行を蓄積し、再学習を起動すべきかを判定し、起動するときは毎回新しい学習器を直近の窓の行だけで学習させます。学習器は「差し替え口」（`LearnerRegistry`）から生成関数として受け取ります。LightGBM の学習本体はこの口に登録しません。学習基盤の実装後に登録します（依存: 学習基盤、#227）。

## 目的と範囲

- 解決する問題: LUGL の「非 incremental な学習器を、対局の蓄積から繰り返し学習させる」流れのうち、再学習のスケジュール、学習データの蓄積と切り出し、学習器の差し替えを、学習本体と切り離して検査できるようにします。
- 対象:
  - 再学習の起動判定（`learning_trigger.should_trigger` をそのまま使う）。
  - 対局IDで重複を除いた学習行の蓄積（`SampleStore`）。
  - 直近の窓の切り出し（`take_window`）と、学習用・評価用（直近）への分割（`split_holdout`）。
  - 学習器の差し替え口（`LearnerRegistry`）と、毎回新しい学習器を作る非 incremental な学習（`fit_fresh_learner`）。
  - 起動判定と学習を1回にまとめる `run_retrain_cycle`。
- 対象外:
  - LightGBM など学習器の実装と学習本体（未実装。依存: 学習基盤、#227）。
  - 学習データの永続化（蓄積はメモリ上だけです）。
  - 学習の評価（holdout での予測と Adoption Gate への接続）。
  - 特徴量の作り方（盤面から特徴量を作るのは学習基盤の仕事です）。
  - 実際の CLI と、自己対局の実行（usi_match）との接続。

## 非 incremental の扱い

- 起動するたびに、登録口から学習器を新しく1つ生成します。前回の学習器は引き継ぎません。
- 学習器の `fit` は、その時点の窓の学習用の行を全部まとめて受け取ります。部分的な追加学習（partial fit）はしません。
- 学習器の `fit` と `predict` を持たないものは、登録口で不備にします。

## 蓄積と切り出し

- 行は対局単位で追加します。同じ対局IDの再追加は無視し、二重に数えません。
- 行は `features`（数値の配列、空でない）と `target`（有限の数）を持ちます。nan・inf、次元の不一致、bool は不備です。不備の対局は1行も追加しません（途中の失敗で状態を変えません）。
- 窓は追加順の末尾から `WINDOW_ROWS` 行です。行数が足りなければ全部を使います。
- 分割は窓の末尾（直近）を評価用に回し、先頭側を学習用にします。評価用の割合 `HOLDOUT_RATIO` の分だけ評価に回し、評価行は 1 行以上、学習行は 1 行以上残します。学習と評価が重なることはありません。
- 行数が 2 未満のときは分けられないため、エラーにします。

## 既定値（仕様が未確定のため #227 で決める値）

| 値               | 既定値      | 根拠                                                                 |
| --------------- | -------- | ------------------------------------------------------------------ |
| `WINDOW_ROWS`   | 100000 行 | 既存の類似実装の桁（10 万行の単位）に合わせた値です。既存の実測値は確認できなかったため、学習基盤の実測で見直します（#227）。 |
| `HOLDOUT_RATIO` | 0.1      | 一般的な検証分割の割合です。評価は直近の対局に限ります（LEARNING_PROFILE の holdout の方針に合わせます）。 |

この2つは定数として一箇所にまとめ、呼び出し側で上書きできる引数にもします。既定値を暗黙に使うことはありません。

## 起動判定

- 起動の要否は [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md) の `should_trigger` で決めます。
- 判定に使う終了局の累計は、`SampleStore` の重複を除いた対局数です。
- 起動したときの戻り値の `finished_games_total` を、次回の `last_trigger_total` として呼び出し側が保存します。

## 関数の入口

- `SampleStore.add_game(game_id, rows)`: 1 局分の行を追加します。重複なら `False` を返します。
- `take_window(store, window_rows)`: 直近の行を返します。
- `split_holdout(rows, holdout_ratio)`: 学習用と評価用に分けます。
- `LearnerRegistry.register(kind, factory)` と `create(kind, params)`: 学習器を登録し、新しく生成します。
- `fit_fresh_learner(...)`: 窓の行で新しい学習器を学習させます。
- `run_retrain_cycle(...)`: 起動判定と学習を行います。起動しないときは学習器を作りません。

## エラー

| 例外                                 | 条件                                                                                |
| ---------------------------------- | --------------------------------------------------------------------------------- |
| `CycleError`                       | 行・対局ID・窓幅・割合が不正、行数不足、未登録または不備な学習器、学習器の種類の重複登録、学習しない種類（`none`）や未選定（`undecided`）の登録 |
| `TriggerError`（`learning_trigger`） | 起動判定の入力が不正（`run_retrain_cycle` はそのまま送出します）                                        |

未登録の種類（例: `lightgbm`）を作ろうとすると、「LightGBM 本体は未実装。依存: 学習基盤、#227」のメッセージを出します。

## 未対応

- LightGBM の学習本体（依存: 学習基盤、#227）。
- 学習器の登録（学習基盤の実装後に、同じ口へ登録します）。
- 行の永続化と、再起動をまたぐ蓄積（後続）。
- 学習の評価と Adoption Gate への接続（後続）。
- 自己対局の実行と、リアルタイムの契機（後続）。
