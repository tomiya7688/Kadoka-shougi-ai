# 山の上のプロペラスライム v1（MBConv 盤面モデル）

- 目的: Issue #399 の Board-EfficientNet（MBConv / SE / 9x9 を縮小しない残差網）の仕様と、完了条件ごとの実装状況を定めます。
- 状態: v1 の部分実装（モデル本体と単体試験のみ。対局・ベンチマーク・Registry 登録は未実装。理由は「完了条件の達成状況」に書きます）
- 最終確認日: 2026-12-25

## 要約

プロペラは、EfficientNet 系の MBConv（1x1 拡張、depthwise kxk、任意の SE、1x1 射影、残差）を将棋盤の Policy/Value 向けに用いるモデルです。`tools/learning_core/models.py` の `MBConvPV` が、盤面の 9x9 を縮小せずに胴体を通し、方策ロジットと価値（tanh）を返します。大きさは S / M / L / XL の初期構成（`PROPELLER_PRESETS`）で選びます。Fused-MBConv（kxk の通常畳み込みで拡張する型）も同じ設定で切り替えられます。

現時点で確かめられるのは、モデルの形状・構造・設定の検査だけです。強さ、FLOPs、実機の遅延、対局の Elo は測っていません。

## 目的と非目標

- 目的: 9x9 の盤面解像度を保ったまま、MBConv / SE / 拡張率 / カーネル / 幅・深さを設定で比較できる Policy/Value 網を作ること。
- 非目標: 学習の実行、対局による強さの評価、GTX1080 上での実測、公式 AI としての登録。これらは後続の作業（依存先の節を参照）で行います。
- 画像用 EfficientNet の B0 から B7 の段構成や解像度縮小は使いません。B0 から B7 の名前は参照ラベルに留めます。

## 構成（実装済み）

| 要素 | 実装 | 既定値（初期値） |
| --- | --- | --- |
| 入力の stem | 3x3 畳み込み、GroupNorm、SiLU | 幅は `width` |
| MBConv ブロック | `_MBConvBlock`。拡張、depthwise、任意の SE、1x1 射影、残差 | 拡張率 4、kernel 3、SE 比 0.25 |
| Fused 型 | `block="fused_mbconv"`。拡張を kxk の通常畳み込みで行う | 既定は `mbconv` |
| SE | `_SqueezeExcite`。全体平均、1x1 縮小、SiLU、1x1 拡大、sigmoid | `se_ratio=0` で無効 |
| 正規化 | GroupNorm（グループ数はチャンネル数と 8 の最大公約数） | BatchNorm は採用しない |
| 方策ヘッド | 1x1 畳み込み（8ch）、SiLU、線形層で `policy_dim` へ | 仮の構成（#399 の仕様不足を参照） |
| 価値ヘッド | 1x1 畳み込み（4ch）、SiLU、隠れ 64、線形、tanh | 仮の構成（#399 の仕様不足を参照） |
| 大きさ | `PROPELLER_PRESETS`。S は幅 96・深さ 4、M は 128・6、L は 192・8、XL は 256・10 | 初期値 |

- 胴体は `stem` と `blocks` の全体で 9x9 のままです。ダウンサンプルは行いません（試験 `test_no_downsample_keeps_9x9` で確かめます）。
- `ModelSpec` に `expansion`、`kernel`、`se_ratio`、`block` を追加しました。既存の `resnet` / `transformer` / `residual_mlp` の振り分けは変えていません。
- 不正な設定（拡張率 1 未満、偶数カーネル、SE 比の範囲外、未知の block、未知の大きさ）は `ValueError` にします。

## 完了条件の達成状況（Issue #399）

| 完了条件 | 状況 | 根拠・理由 |
| --- | --- | --- |
| shared feature/action schema | 未達 | 依存先: #397 / #398 と共有する契約（仕様不足を参照） |
| Board MBConv | 達成（モデル単体） | `MBConvPV`、`_MBConvBlock`、試験 `tests/mbconv_model_test.py` |
| SE | 達成（モデル単体） | `_SqueezeExcite`、`se_ratio=0` で無効 |
| no-downsample trunk | 達成 | 9x9 のまま保つ試験あり |
| expansion ratio configs | 達成（設定可能） | 比較値 2 / 4 / 6 を指定できる。実測の比較は未実施 |
| kernel configs | 達成（設定可能） | 比較値 3 / 5 / 7 を指定できる。実測の比較は未実施 |
| S/M/L configs | 達成（初期値） | 幅・深さは初期値。parameter matching 後に固定（仕様不足を参照） |
| Raw | 未達 | 依存先: 学習・評価の実行口（runner は main に無い）。モデル単体は作成可能 |
| Integrated | 未達 | 依存先: Core adapter（#217 の履歴・合法手・終局判定） |
| Full | 未達 | 依存先: 探索と時間管理（Integrated の後） |
| MBConv/Fused benchmark | 未達 | 実機の計測が必要。学習・対局は本作業では実行しない |
| GTX1080 benchmark | 未達 | 実機の計測が必要 |
| matched-param tournament | 未達 | 依存先: 対局基盤・Rating |
| matched-latency tournament | 未達 | 依存先: 対局基盤・実機計測 |
| efficiency Pareto frontier | 未達 | 依存先: 実測値の蓄積 |
| Pure/Reference | 未達 | 依存先: Registry（#317 の参照個体の登録） |
| Propeller Dashboard | 未達 | 依存先: GUI（#323） |

## 試験

- `tests/mbconv_model_test.py`（13 件）: 出力形状、9x9 の維持、SE の有無、拡張率・カーネルの構造、Fused の構造、残差の恒等性、不正な設定の拒否、大きさ別の初期構成、既存モデルの振り分けへの影響。
- 実行: `python3 -m unittest tests/mbconv_model_test.py`（終了コード 0）。

## 仕様不足（#399）

Issue #399 の本文で決まらない点は、推測で確定せず次の初期値で進めています。どれも実測または合意で決めます。

- 幅と深さ: S / M / L / XL の数値（96 / 128 / 192 / 256 と深さ 4 / 6 / 8 / 10）は Issue の「およそ」の記述からの初期値です。Issue が述べる「microbenchmark と parameter matching 後に固定」まで変えません。
- 拡張率・カーネル・SE 比の既定値（4、3、0.25）: 比較対象であり、既定を決める根拠がありません。
- 正規化: GroupNorm を初期値にしました。BatchNorm と GroupNorm の比較は、Issue が「architecture sweep と norm sweep を混ぜない」と定めるため、別の実験で決めます。
- 方策・価値ヘッドの容量（8ch、4ch、隠れ 64）: Issue は「head 容量を可能な限り合わせる」としか書いていません。他の系統（#397 / #398）との合わせ方が未定です。
- 採用条件の数値閾値: Issue が「実測後に定義」と定めています。現時点では定義しません。
- 効率指標の式（Elo/ms、Elo/GFLOP、Elo/MB VRAM）: 単純比率と Pareto の扱いは、実測の単位を決めてから定めます。
- Fused の採用範囲: 「early Fused / later MBConv」の混合は研究候補として書かれているだけで、配置の規則がありません。
- 入力 feature schema と action encoding: #397 / #398 と共有する契約が未確定です。

## 依存先

- #217 Core（履歴・合法手・終局判定）: Integrated / Full の接続に必要です。
- #397 / #398 の共有契約（feature schema、action encoding、Policy/Value head 契約）: shared feature/action schema の完了に必要です。
- 学習の runner: main に無いため、学習と対局の実行は本作業で行いません。
- Registry（#317 の参照個体）、対局基盤、GUI（#323）: Pure/Reference、tournament、Dashboard の完了に必要です。

## 関連文書

- [シーソー v1](SEESAW_V1.md): 別系統の参照 AI の仕様と、完了条件の書き方の例です。
- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md): 公式 AI の契約の参照先です。
