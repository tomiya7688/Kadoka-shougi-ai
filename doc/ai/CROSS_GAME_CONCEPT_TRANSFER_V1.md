# ゲーム横断の抽象概念転移 v1

- 目的: ゲームごとの action head を共有せず、抽象的な decision concepts を別ゲームへ転移できるかを記録します。
- 状態: 一部実装（転移記録・判定・negative transfer の集計と台帳。学習による転移は未実装）
- 親 Issue: [#205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)。関連: [#214](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/214)、[#292](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/292)
- 最終確認日: 2026-12-23

> 要約: Shougi / Othello / Mahjong / Chess / Tetris の間で、行動の出力（action head）は共有しません。共有するのは「リスク」「テンポ」などの抽象概念だけです。転移の結果は、転移なしの baseline（scratch）と比べ、悪化した場合を negative transfer として必ず記録します。本 v1 は、記録の形式と判定と集計を実装します。概念を実際に学習で転移する部分は、依存先の完了後に行います。

## 基本方針

1. **action head は共有しない**: 転移の対象は、行動の確率分布（move policy）や行動の出力層ではありません。記録の段階で `action_head_shared` が True の入力を拒否します。
2. **抽象概念だけを移す**: 対象の概念は次の 8 件です（`tools/cross_game_transfer/concept_transfer.py` の `CONCEPTS`）。

| 識別子                       | 意味                     |
| ---------------------------- | ------------------------ |
| `mobility_future_options`    | 機動力・将来の選択肢     |
| `tempo_initiative`           | テンポ・主導権           |
| `risk`                       | リスク                   |
| `uncertainty`                | 不確実性                 |
| `resource_preservation`      | 資源の温存               |
| `irreversible_damage`        | 取り返しのつかない損害   |
| `tactical_forcing`           | 戦術的な強制             |
| `long_term_stability`        | 長期的な安定性           |

3. **negative transfer を正式に残す**: 転移の結果が baseline より悪い場合も、台帳から除きません。`summarize` は negative の一覧と、概念ごとの negative の件数を必ず返します。
4. **baseline は必須**: 各記録は転移なし（scratch）の得点を持ちます。baseline のない比較は作れません。

## 方法候補

| 識別子                          | 内容                                                   |
| ------------------------------- | ------------------------------------------------------ |
| `auxiliary_heads`               | 共有表現の上に、概念ごとの補助 head を置く             |
| `contrastive_representation`    | 概念が近い局面を近づける対照学習で表現を揃える         |
| `shared_latent_game_heads`      | 共有の潜在表現と、ゲームごとの head を分ける           |
| `distillation`                  | 転移元の抽象 head だけを転移先へ蒸留する（[#292](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/292) と対応） |

どの方法も、action head を転移先と共有しない条件で使います。

## 判定の規則

- 転移の得点 `transfer_score` と baseline の得点 `scratch_score` は、0 以上 1 以下の値です（勝率に相当する値を想定します）。
- 差 `delta = transfer_score - scratch_score` で判定します。
  - `delta >= margin` なら `positive`
  - `delta <= -margin` なら `negative`
  - それ以外は `neutral`
- 既定の `margin` は 0.02 です。2 ポイントを、positive または negative と呼ぶ差の下限として決めました。根拠は、得点の揺らぎを測る前に判定の幅を明示し、呼び出し側が `margin` で変えられるようにするためです。実測の揺らぎに合わせた見直しは、[#214](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/214) の評価ベンチマークの結果を待ちます（依存: #214）。

## 実装の範囲

| 項目                         | 実装                                                       | テスト                                                  |
| ---------------------------- | ---------------------------------------------------------- | ------------------------------------------------------- |
| 転移記録の作成と検査         | `make_record`（識別子・得点範囲・action head 共有の拒否）  | `test_make_record_hand_computed`、`test_make_record_rejects_invalid` |
| 判定                         | `judge`（positive / neutral / negative）                   | `test_judge_boundaries`、`test_judge_rejects_invalid`   |
| negative を含む集計          | `summarize`（判定の件数、概念別の negative、一覧）         | `test_summarize_keeps_negative`                         |
| 台帳の保存と再読込           | `write_ledger`、`read_ledger`（JSON Lines、判定の改ざんを拒否） | `test_ledger_round_trip`                            |

実装: `tools/cross_game_transfer/concept_transfer.py`。検査: `tests/cross_game_transfer_test.py`（標準ライブラリの unittest）。

## 純粋部分（対応表と概念重みの合成）

- 概念ごとの重みへの写し（`ConceptMappingTable`）と、重みの和・総和1への正規化（`compose_concept_weights`）は C++ で実装済みです。詳細は [CONCEPT_TRANSFER_V1](../training/CONCEPT_TRANSFER_V1.md) を参照してください（検査: `kadoka_representation_transfer_test`）。

## 未実装（依存）

- 各ゲームの学習器から概念 head を取り出し、補助 head・対照学習・蒸留で実際に転移すること（依存: 各ゲームの学習基盤、[#292](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/292) の蒸留）。
- 転移の得点を実測すること。現時点では得点は呼び出し側が与えます（依存: 横断評価の対局結果、[#214](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/214)）。
- 概念の定義（どの局面を「リスクが高い」と見なすか）を各ゲームで定めること（依存: 各ゲームの評価語彙、[#205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)）。

## 使い方

```python
from concept_transfer import make_record, summarize, write_ledger, read_ledger

rec = make_record("shougi", "chess", "auxiliary_heads", "risk", 0.50, 0.44)
print(rec.verdict)            # negative
print(summarize([rec])["negative_transfers"])
write_ledger(Path("ledger.jsonl"), [rec])
```

検査の実行: `python3 -I tests/cross_game_transfer_test.py`
