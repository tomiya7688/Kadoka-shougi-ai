# 全手法カタログ（Preset Technique 一覧）

- 目的: Kadoka で扱う一般的な AI 手法の一覧を、Preset の登録状態と未実装の依存先つきで示します。
- 状態: 一部実装済み（Issue #302）。登録済みは 2 件（alpha-beta、mcts-puct）、未実装は 8 件です。
- 最終確認日: 2026-12-25
- 関連: [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、機械可読な一覧 [preset_technique_catalog_v1.json](preset_technique_catalog_v1.json)

> 要約: 一般的な手法（Technique）は、誰でも Preset として選び、組み合わせ、学習し、保存できます。この文書は、手法ごとに Preset の登録状態を示します。登録済みの手法は CLI と GUI から使えます。未実装の手法は、依存先（Core、学習、対局評価）が揃った後に、手法ごとの Issue で登録します。名前付きの公式 AI は、この一覧には含めません。

この文書の日本語版が正本です。

## 一覧

| 手法 ID              | 手法名                  | 分類           | 状態     | 未実装の依存先                | 関連 Issue |
| ------------------- | -------------------- | ------------ | ------ | ---------------------- | -------- |
| `alpha-beta`        | Alpha-Beta           | search       | 登録済み   | なし                     | #302     |
| `mcts-puct`         | MCTS / PUCT          | search       | 登録済み   | なし                     | #302     |
| `muzero-world-model` | MuZero / World Model | model_based  | 未実装    | Core、学習                 | #302     |
| `cfr-deep-cfr`      | CFR / Deep CFR       | game_theory  | 未実装    | Core、学習                 | #302     |
| `td-policy-value`   | TD / Policy-Value    | learning     | 未実装    | Core、学習、対局評価           | #302     |
| `nnue`              | NNUE                 | evaluation   | 未実装    | Core、学習、対局評価           | #302     |
| `transformer`       | Transformer          | network      | 未実装    | Core、学習                 | #302     |
| `distillation`      | Distillation         | learning     | 未実装    | 学習、対局評価               | #302     |
| `quality-diversity` | Quality-Diversity    | population   | 未実装    | Core、対局評価              | #302     |
| `confidence-routing` | confidence routing   | routing      | 未実装    | 対局評価                   | #302     |

- 登録済み: `tools/preset_catalog/cli/preset_cli.cpp` の内蔵カタログに登録され、CLI と GUI から使えます。
- 未実装: 内蔵カタログに無く、依存先が揃うまで Preset として登録しません。

## 依存先の意味

| 依存先   | 意味                                                                 |
| ----- | ------------------------------------------------------------------ |
| Core  | ゲーム実装と adapter capability の基盤です（合法手の列挙、局面の表現など）。                    |
| 学習    | 学習テンプレートの実行と、学習経路（未学習の状態から学習して checkpoint を保存する流れ）です。              |
| 対局評価  | 対局による強さの測定です（リーグと評価）。                                              |

## 扱いの規則

- 手法 ID（Technique ID）は、公式 AI の ID（`official-` で始まる ID）と分けます。公式 AI の定義は [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md) に従います。
- 「まだない世界」を選ばないと World Model が使えない設計にはしません。`muzero-world-model` は誰でも使える手法です。
- 登録済みでない手法は、Preset として選べません。依存先が揃った時点で、手法ごとの Issue で内蔵カタログへ追加します。
- 数値（playouts などの重い設定の値）は、この一覧には書きません。各 Preset の manifest の config に書き、軽量の既定値と重い config を分けます。

## 検査

- `python3 tools/check_preset_techniques.py` は、機械可読な一覧と、内蔵カタログ（登録済み）、この文書の表記が一致するかを検査します。
- 検査の内容: schema と版、ID の形式と重複、手法名（Issue #302 の 10 件）の有無、登録済みと内蔵カタログの一致、未実装の依存先と Issue 番号の記入、この文書への ID と手法名の記載。
- テストは `tests/preset_technique_catalog_test.py` です。CTest では `preset_technique_catalog_test` として登録しています。

## 関連

- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)
- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- 親の Issue: #205。関連: #208〜#211。
