# UI Analyzer v1（画面の評価機）

- 目的: 画面が仕様どおりに動き、最低限の品質（表示・操作・エラー・配色・基本的な読み上げ）を満たすかを、通常 CI で機械的に判定します。
- 状態: 実装済み（v1）。検査対象は、このリポジトリにある画面（αβ 探索プリセットと Preset 選択の 2 画面）です。対局・AI 作成・学習と評価・Model Hub の各画面は未実装のため、検査対象外です（Issue #103）。
- 最終確認日: 2026-12-28
- 関連: [GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[保存方式（ADR-0002）](../adr/0002-storage-format.md)、Issue #103

## 要約

UI Analyzer は、標準ライブラリのローカルサーバーで画面を配り、ヘッドレス Chromium で各画面を開いて検査します。結果は機械で読める `result.json` と、画面ごとのスクリーンショットに書き出します。判定は「必須の検査が 1 つでも失敗したら不合格」です。終了コードは、合格が 0、必須の検査に失敗が 1、実行できない（画面定義の誤り、Node や Chromium が無い等）が 2 です。

## 実装の構成

| ファイル                                                       | 役割                                                      |
| ---------------------------------------------------------- | ------------------------------------------------------- |
| `tools/ui_analyzer/analyze.py`                             | CLI。サーバーを起動し、probe を動かし、判定して `result.json` を書く          |
| `tools/ui_analyzer/probe.js`                               | Node と Playwright で開き、表示・矩形・色・Tab の順・操作の結果を集める（判定はしない）  |
| `tools/ui_analyzer/rules.py`                               | 判定ロジック（ブラウザを使わない）。コントラスト比、重なり、必須検査の合否、画面定義の検査           |
| `tools/ui_analyzer/screens.json`                           | 画面定義（対象画面、必須の部品、操作の手順、代表の画面サイズ、未実装の画面の一覧）               |
| `tools/ui_server/serve.py`                                 | 既存の静的サーバーを再利用する（127.0.0.1 だけで待ち受け）                      |
| `ui/alpha_beta_preset/`、`ui/preset_select/`                | 検査用の `data-testid` と読み上げ名を主要な部品に付けた（見た目と動作は変えていない）      |
| `tests/ui_analyzer/fixtures/broken/`、`broken_screens.json` | 意図的に不具合を入れた画面。検査が必ず不合格にすることを確かめる                        |
| `tests/ui_analyzer_rules_test.py`                          | 判定ロジックの単体テスト（ctest の `ui_analyzer_rules_test`）          |
| `tests/ui_analyzer_e2e_test.py`                            | 実画面の通し検査と、不良フィクスチャの検査（ctest の `ui_analyzer_e2e_test`）   |
| `.github/workflows/ui-analyzer.yml`                        | 通常 CI のジョブ。Playwright 1.63.0 と Chromium を入れ、検査とテストを実行する |

## 実行方法

```bash
python3 tools/ui_analyzer/analyze.py --out build/ui-analyzer
```

Chromium と Playwright の場所は、`--chromium`、`--playwright`、`--node` または環境変数 `UI_ANALYZER_CHROMIUM`、`UI_ANALYZER_PLAYWRIGHT`、`UI_ANALYZER_NODE` で指定します。省略時は Playwright の既定の場所を使います。

テストは次のとおりです。

```bash
python3 -m unittest tests/ui_analyzer_rules_test.py tests/ui_analyzer_e2e_test.py -v
```

## 配布物の検査

`ui/` は CMake の install で `share/kadoka/ui` に配置します（コンポーネント `kadoka_ui`）。CI の `ui-analyzer` ジョブは、ビルドせずに画面だけを配置し、その配置先を検査します。

```bash
cmake -S . -B build/ui-dist -DBUILD_TESTING=OFF
cmake --install build/ui-dist --component kadoka_ui --prefix build/ui-artifact
python3 tools/ui_analyzer/analyze.py --ui-root build/ui-artifact/share/kadoka/ui --out build/ui-analyzer
```

通し試験は、環境変数 `UI_ANALYZER_UI_ROOT` を指定すると配置先を検査します。未指定ならソースの `ui/` を検査します。

配置方法は次の 2 案を比べました。画面は静的なファイルでコンパイルが不要なため、案 1 を選びました。

1. CMake の install に専用コンポーネントを足す（採用）。配布候補と同じ手順を通り、ビルドが不要です。
2. 検査側で `ui/` を別の場所へコピーする。配布の定義の漏れを検出できないため、退けました。

`ui/` に画面を追加したら `screens.json` にも追加します。漏れは `ui_analyzer_rules_test` が失敗させます。

## 検査項目

| 区分     | 検査（result.json の id）                                               | 必須  |
| ------ | ------------------------------------------------------------------ | --- |
| 表示     | `display.controls_visible`: 必須の操作部品が見える                            | はい  |
| 表示     | `display.controls_present`: 必須の表示領域（エラー表示など）が存在する                  | はい  |
| 操作     | `control.enabled`: 見えている操作部品が無効化されていない（主要操作の無効化を検出）                | はい  |
| 名前     | `label.accessible_name`: 操作部品に読み上げ名（aria-label、label、文字など）がある      | はい  |
| レイアウト  | `layout.overflow_x`: 横方向に画面からはみ出していない                              | はい  |
| レイアウト  | `layout.control_overlap`: 操作部品同士が重なっていない                           | はい  |
| エラー    | `error.region`: エラー表示領域が alert・status・aria-live で読み上げ対象になっている      | はい  |
| エラー    | `error.console`: コンソールエラー・未処理の例外が無い                                | はい  |
| 配色     | `contrast.body_text`: 本文テキストと背景のコントラスト比が 4.5 以上（WCAG 2.1 AA の本文基準） | はい  |
| 操作の到達  | `reach.tab`: Tab キーで主要な操作に到達できる（到達の有無だけ。順序とフォーカス枠の見え方は未定）          | はい  |
| 操作     | `operation.<id>`: 画面定義の操作（例: 評価項目の選択）が手順どおり完了する                    | はい  |
| 失敗時の表示 | `failure.<id>`: 不正な入力でエラーが出て、正しい入力に戻すと再び操作できる                      | はい  |
| 見た目    | `screenshot`: スクリーンショットを保存する（判定には使わない）                             | いいえ |

大きい文字・UI 部品・フォーカス枠の配色は v1 では判定しません。画素比較による見た目の判定は対象外です。

代表の画面サイズは `screens.json` の `sizes` で定めます（既定は desktop 1280x800、tablet 768x1024、mobile 375x667）。すべての検査は、サイズごとに実行します。

## 判定の出力

`--out` のディレクトリに次を書きます。

- `result.json`: 機械で読める報告。`schema` は `kadoka-ui-analyzer-report/1`。`ok`（合否）、`required_failures`（必須の失敗数）、`sizes`、`screens`（画面ごとの検査の一覧。各検査は `id`、`name`、`required`、`size`、`result`（pass / fail）、`reason`）、`planned_screens`（未実装で検査対象外の画面）。
- `screenshots/<画面 id>/<サイズ名>.png`: 画面のスクリーンショット。
- `probe_input.json`、`probe_output.json`: ブラウザ側との受け渡しの記録（原因の調査に使う）。

## 画面定義の書き方

`screens.json` の各画面は、次のキーを持ちます。キーが 1 つでも無ければ、実行せずに終了コード 2 で止まります。

- `id`、`path`: 画面の識別子と、配信する URL のパス。
- `testids_visible`: 見えている必要がある部品の `data-testid`。
- `testids_present`: 存在すればよい表示領域の `data-testid`。
- `labelled`: 読み上げ名が必要な部品の `data-testid`。
- `controls`: 重なりを検査する部品の `data-testid`。
- `error_region`: エラー表示領域の `data-testid`。
- `must_reach`: Tab で到達できる必要がある部品の `data-testid`。
- `operations`: 操作の手順の一覧。`kind` が `operation` なら操作、`failure` なら失敗時の表示の検査になります。手順の `action` は `click`、`fill`、`expect_text`（`contains` または `non_empty`）、`expect_value`（`equals`）のいずれかです。

## 未実装と未完了（Issue #103）

- 対局画面: 未実装（依存: #97）。AI 作成画面: 未実装（依存: #98）。学習・仮対戦画面: 未実装（依存: #99）。Model Hub 主要画面: 未実装（依存: #81 ほか）。このリポジトリに画面が無いため検査できません。実装されたら、`screens.json` に画面を追加します（#103）。
- 操作の到達の順序と、フォーカス枠の見え方は判定していません（#103）。Issue の実装範囲は基本の検査なので、v1 は到達の有無だけを判定します。
- 大きい文字・UI 部品の配色は判定していません（#103）。同じ理由で、v1 は本文の基準だけを判定します。

### 仕様不足（#103）

- Model Hub 主要画面の依存 Issue は「#81 ほか」までしか確定していません。番号が確定するまで、この画面の検査対象は決められません（#103）。
- 操作の到達の順序と、フォーカス枠の見え方の判定方法は仕様が未確定です。仕様が決まるまで判定しません（#103）。
- 大きい文字と UI 部品の配色の基準（対象とする数値）は仕様が未確定です。仕様が決まるまで判定しません（#103）。

## 対象外（v1）

- 見た目の好みの判定（スクリーンショットの画素比較）
- 実機のスマートフォン表示
- 人間の使いやすさの完全な自動判定
