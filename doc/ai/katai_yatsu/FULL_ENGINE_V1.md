# かたいやつ Full Engine 統合 v1

- 目的: 公式AI「かたいやつ」を、実際に対局できる Full Engine として構成する方法を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。学習評価器（#198）と Katai 専用 Fusion の学習・調整版（#199）は、差し替え口だけを用意して未接続です。
- 最終確認日: 2026-12-28
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連Issue: #200（本体）、#15（評価I/F）、#198、#199、#201、#379

> **この文書は日本語正本（canonical document）です。**

## 要約

かたいやつは、最善手を当てるAIではなく、危険な手を除外するAIです。合法手ごとに悪手評価を求め、相手の全応手を調べた危険度を重ね、安全な手を選びます。全手が危険でも投了せず、least-bad の手を返します。USI では `kadoka_usi_engine --ai katai` で起動し、AI Package は `official/katai_yatsu/` にあります。

## 処理順（1手）

```text
Position
  → 合法手生成
  → BadMoveEvaluator（参照実装 RuleBasedBadMoveEvaluator。#198 の学習器はここを差し替える）
  → Risk Search（相手の全応手。最悪ケースまたは CVaR。即詰みは collapse）
  → Score Fusion（KataiFusion。#199 は ScoreFusion を差し替える）
  → unsafe filtering → safest / least-bad
  → 手
```

`FullEngineEvaluator` は `BadMoveEvaluator` を包む形で、応手探索と Fusion を重ねます。`name()` は元の評価器の名前を返すため、`select_katai_move`、`play_katai_game`、`choose_katai_usi_move` にそのまま渡せます。

## 応手の危険度（risk と collapse）

- 応手ごとの駒の収支 = 自分の手で取った駒 − 応手で失う駒 + 取り返せる駒。0 以下で、下限は `-full_loss_value` です。
- 収支を `RiskSearchStrategy` で集約し、`risk_from_replies` で `[0, 1]` の risk にします。
- 応手の中に即詰みがある手は `collapse = 1` です。
- 応手が無い手（相手を詰ませる手）は risk 0 です。
- 思考時間を超えたら、残りの手は risk 1.0 とします。未調査の手を安全とみなさないためです。調査済みの安全な手が必ず優先されます。
- 調べるのは応手1手と取り返し1手だけです。長い取り合いと2手以上の詰みは見ません。

## Score Fusion（KataiFusion）

`統合値 = collapse + (1 - collapse) × 0.99 × (badness と risk の加重平均)` です。即詰みを許す手は 1.0、それ以外は 0.99 以下になります。

## 仕様の選択と理由

| 論点 | 決定 | 退けた案と理由 |
| --- | --- | --- |
| Fusion | KataiFusion | 汎用の加重平均だけでは、駒損の無い即詰み（0.5）が飛車の放置（1.0）より安全になるため退けました。 |
| 応手の集約 | 既定は最悪ケース。`cvar` も選べる | CVaR は少数の致命的な応手を平均で薄めるため、防御特化の既定にしません。 |
| risk の定義 | 取り返しを含む駒の収支 | badness（取られる駒の価値だけ）と同じ計算では、情報が増えず、交換を危険と扱い続けます。 |
| USI の起動 | 既存 `kadoka_usi_engine` の起動引数 `--ai katai` | 別の実行ファイルは、`position` の解析が重複するため退けました。 |
| AI Package の置き場所 | `official/katai_yatsu/` | 名前付きAIは制限ライセンスの領域に分けます（指示 D-34・D-35）。 |
| 乱数と seed | Full Engine は `deterministic` のみで seed を持たない | manifest に使わない seed を書くと再現条件を誤解させます。randomizer を入れる時に追加します。 |
| 勝ち段 | 入れない | 完了条件に無く、#379 の辞書順目的関数で扱います。 |

重み 1:1、`unsafe_threshold` 0.5、`full_loss_value` 10、上限 0.99 は仮値です（#199・#200）。合成局面（即詰み、飛車の放置、ただ取り、取り返せる交換）で期待どおりの順序になることを確認しました。棋力に対する最適値ではありません。実測は #201 の Profile で行います。

## 設定と再現性

`FullEngineConfig` は `profile`、`evaluator_name`、`safety`、`risk_strategy`、`cvar_alpha`、`badness_weight`、`risk_weight`、`full_loss_value` を持ちます。`to_config_map` で全項目を manifest の `config` に入れるため、変更すると `config_hash` が変わります。

## AI Package と league 個体

`build_katai_package` が次の4ファイルを生成し、試験がリポジトリの内容との一致を検査します。

| ファイル | 内容 |
| --- | --- |
| `manifest.json` | Full 層の `kadoka.best_manifest.v1` |
| `permissions.json` | 権限なし、CPU 1、RAM 256 MB（仮値、#200） |
| `ai_metadata.json` | Model Hub 向けの `kadoka.ai_metadata.v1`（起動引数を含む） |
| `participants.tsv` | league の participant registry（かたいやつ1件） |

内容を変えた時は `katai_full_game_test official/katai_yatsu --write` で作り直します。持ち時間の設定は秒読み1秒を仮値にしています（#200）。

## 時間制御とキャンセル

`go` の持ち時間指定から締め切りを作り、超えたら残りの手の応手探索を打ち切ります。元の評価器の実行中は打ち切りません。`stop` コマンドは、既存の USI エンジンと同じく処理しません。

## 検証

| CTest 名 | 内容 |
| --- | --- |
| `katai_full_game_test` | 合成局面の順序、打ち切り、平手から終局までの1局と決定性、AI Package の一致 |
| `katai_usi_protocol_test` | USI で30手の対局、合法手だけで進むこと、決定性、短い持ち時間 |
| `katai_full_engine_test` | 設定検査、安全手選択、least-bad、manifest |
| `katai_engine_test`、`katai_game_test`、`katai_risk_test`、`katai_usi_test` | 選択の核、対局の核、Risk の変換、USI 向けの1手 |

1局の対局の進行と終局の規則は [KATAI_ENGINE_V1](KATAI_ENGINE_V1.md) を参照してください。

## 未接続（依存）

| 項目 | 依存先 |
| --- | --- |
| 学習 BadMoveEvaluator | #198 |
| 学習・調整した Katai 用 Fusion | #199 |
| 採用条件の実測と閾値の確定 | #201 |
| 勝ち段（強制勝ち・唯一応手の扱い） | #379 |
