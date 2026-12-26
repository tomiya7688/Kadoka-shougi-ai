# AI作成画面 v1（データ選択からモデル生成まで）

- 目的: 内部のPipelineを知らない利用者が、学習データの親フォルダを選ぶだけで、学習済みモデルを作り、Model Registryへ登録し、対局へ進めるようにします。
- 状態: 実装済み（v1）。学習は線形の指し手評価（基本テンプレート）だけが実行できます。
- 最終確認日: 2026-12-20
- 関連: [Issue #98](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/98)、[GUI技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[再帰import](../training/RECURSIVE_TRAINING_IMPORT_V1.md)、[αβ探索プリセット画面](ALPHA_BETA_PRESET_UI_V1.md)、[UI Analyzer 設計](UI_ANALYZER_V1.md)、[1.0.0 リリース範囲](../release/1.0.0.md)

## 要約

画面は `ui/ai_create/` にあり、αβ探索プリセット画面と同じ静的配信サーバー（`tools/ui_server/serve.py`）と同じスタイルを共有します。サーバーに `/api/ai_create/` の API を足し、C++ の `kadoka_ai_create` コマンドへ橋渡しします。

利用者の操作は4段です。

1. 学習データの親フォルダを入力するか、「フォルダを探す」で選び、「読み込み確認」を押します。配下の対局サブフォルダを再帰importし、Kadoka Core標準形式（BoardState JSONLとGameAux JSONL）を自動で認識します。Parserの設定は必須にしません。
2. プリセット（軽量・標準。標準が推奨で初期選択）と学習テンプレートを選びます。
3. 「学習を開始」を押します。進み具合、ログ、失敗理由が表示されます。
4. 完了すると、モデルが Model Registry に登録され、「このモデルで対局へ進む」リンクが出ます。

## 構成

| 層      | 場所                                                                             | 役割                                                    |
| ------ | ------------------------------------------------------------------------------ | ----------------------------------------------------- |
| 画面     | `ui/ai_create/index.html`・`app.js`・`style.css`                                 | 入力検査、表示、API 呼び出し                                      |
| 配信とAPI | `tools/ui_server/serve.py`                                                     | 静的配信と `/api/ai_create/`。子プロセスで `kadoka_ai_create` を実行 |
| 作成処理   | `tools/ai_creation/`（ライブラリ `kadoka_shogi_ai_creation`、コマンド `kadoka_ai_create`） | 走査、プリセット、学習、checkpoint保存、Registry登録                   |

## 推奨の前処理（Issue #98）

- Parser は Kadoka Core 標準形式（BoardState JSONL と GameAux JSONL）を自動で選びます。利用者に Parser の設定は求めません。画面では `recommended-settings` の案内文で、この推奨を示します。
- 局面の負例は、選んだプリセットの上限（局面ごとの負例の上限）で等間隔に抜き出します。上限を変える操作は、この画面には置きません（全高度パラメータは非対象）。

## 学習の内容

- 取り込んだ各局面で、実際に指された手（GameAuxの受理された手）を目標 1、他の合法手を目標 0 として、線形の指し手評価（6特徴量）を学習します。負例は局面ごとに等間隔で上限件数まで選び、同じ入力から同じ結果になります。
- プリセットは次のとおりです。

| ID         | 表示名 | epoch | 局面ごとの負例の上限 | 位置づけ |
| ---------- | --- | ----- | ---------- | ---- |
| `light`    | 軽量  | 10    | 4          | 動作確認 |
| `standard` | 標準  | 40    | 16         | 推奨   |

- 学習方式のテンプレートは `linear_move_scorer_v1`（基本）だけが実行できます。`supervised_policy` と `policy_value_baseline` は一覧に出しますが選べず、理由として「学習基盤（Issue #302）の完了後に使えます」と表示します。
- 保存したcheckpointと登録するmanifestは、`kadoka_shogi_user_model_e2e` の `load_registered_engine` で読める形式（`kadoka.checkpoint.v1`、`linear_move_scorer`）です。モデルIDの既定は `kadoka.user.model`、版は未使用の最小の `1.0.N` です。

## API

すべて 127.0.0.1 だけで待ち受けます。POST は見出し `X-Requested-By: kadoka-ui` が必須で、無いと 403 です。Host が `127.0.0.1` か `localhost` 以外でも 403 です。

| メソッドとパス                           | 内容                                                  |
| --------------------------------- | --------------------------------------------------- |
| `GET /api/ai_create/info`         | プリセットとテンプレートの一覧                                     |
| `GET /api/ai_create/browse?path=` | サブフォルダの一覧（空なら利用者のホーム）                               |
| `POST /api/ai_create/scan`        | `{folder}` を走査し、形式・対局数・局面数・警告・失敗理由を返す               |
| `POST /api/ai_create/jobs`        | `{folder, preset, template, model_id}` でジョブを開始（202） |
| `GET /api/ai_create/jobs/<id>`    | 状態（running・succeeded・failed）、進捗、結果、失敗理由             |
| `GET /api/ai_create/models`       | Model Registry の登録済みモデル一覧                           |

起動の例（`kadoka_ai_create` をビルド済みの場合）:

```
python3 tools/ui_server/serve.py --ai-create-cli build/kadoka_ai_create --data-dir ~/.kadoka/ai_create
```

Registry は `<data-dir>/registry`、checkpoint は `<data-dir>/work/<job_id>` に置きます。

## 失敗理由の表示

走査・学習・登録のどこで失敗したかを段階つきで表示します。主な理由は、フォルダが無い、Core形式の対局が無い、GameAuxの欠落（警告）、同じ対局IDの重複、学習に使える指し手が無い、損失が下がらない、モデルIDの文字が不正、Registryへの登録失敗です。

## 対局への導線

完了後のリンクは `../match/index.html?model=<モデルID>@<版>` です。対局画面は Issue #97 の担当で、この契約でモデルを渡します。対局画面が無い間はリンク先が開けません。

## UI Analyzer の対象

`ui/analyzer_targets.json` に画面 `ai_create` を登録し、必須の `data-testid` と主要操作（読み込み確認、学習開始）を定義しています。`tests/ui_ai_create_test.py` が、画面の HTML に必須の `data-testid` が揃っていることを検査します。ヘッドレスブラウザでの実行は Analyzer 本体（Issue #103）の担当です。

## 検査

- `ctest -R ai_creation_test`: 走査、プリセット、失敗理由、学習、Registry登録、登録モデルの読込を確かめます。
- `ctest -R ui_ai_create_test`: 画面の配信、API（info・browse・scan・jobs・models）、基本フロー、失敗理由、CSRF対策、Analyzer対象、JavaScriptの関数テストを確かめます。

## 非対象と未了

- 全高度パラメータの編集（非対象）。
- ニューラルネットなどの学習テンプレート（`supervised_policy`・`policy_value_baseline`）の実行: 未実装（依存: #302）。
- 対局画面での実際の対局: 未実装（依存: #97）。
- ヘッドレスブラウザによる UI Analyzer の実行: 未実装（依存: #103）。
- 手動での使いやすさの確認: 未実装（依存: #105）。

## 仕様不足（#98）

Issue #98 の本文に根拠が無いため、次の値と判定は実装者が選んだ暫定の既定値です。根拠が決まるまで、この節で追跡します。

- プリセットの epoch（軽量 10、標準 40）と局面ごとの負例の上限（軽量 4、標準 16）: Issue 本文に値の指定が無く、計測による根拠も未確認です。
- 学習の失敗判定（最後の損失が最初の損失より大きい、または有限でない場合に失敗とする）: Issue 本文に判定条件が無く、閾値を使わない単純な比較にしています。
- 対局への導線 `../match/index.html?model=<モデルID>@<版>`: 契約は暫定です。対局画面の仕様（Issue #97）で確定します。
