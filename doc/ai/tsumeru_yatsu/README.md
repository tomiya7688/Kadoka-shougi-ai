# つめるやつ（攻撃専用 AI）

- 目的: 独立した攻撃専用 AI「つめるやつ」の親ページとして、境界・依存順・子タスク（#191〜#196）の完了状況を記録します。
- 状態: 実装中（#190 は未完了。子タスクは一部だけ実装済み）
- 最終確認日: 2026-12-18
- 関連: [Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190)、[設計の詳細 DESIGN_V1](DESIGN_V1.md)、[AI 構築キュー](../../development/AI_BUILD_QUEUE.md)、[欠落リスト](../../development/gap_lists/tsumeru.md)

## 要約

つめるやつは、かたいやつ（防御側の評価）と混ぜず、相手の逃れを消して勝ちを確定させる専用の探索です。詰み証明（王手限定の AND/OR）、必至・詰めろの判定、証明の層を最上位にした根の評価、教師データ、攻撃の測定、Engine としての通常対局を、順番に積み上げます。証明の結果は、証明木を再検証して確かめます。

## 境界

| 項目 | 扱い |
| --- | --- |
| 対象 | 攻め側の手番の局面。詰み・必至・詰めろの判定と、根の手の選択 |
| 非対象 | かたいやつとの統合、防御評価の加重、既存 AI の評価変更、強さの数値目標の無根拠な確定 |
| 合法手 | AI 側は `engine/` の `generate_legal_moves` で生成し、最終的な合法性は runtime（TurnRunner）が検証する |
| 証明と評価 | 証明済みの勝ちは評価値より上の層として扱い、評価値で証明を置き換えない |

## 依存順

1. #191 詰み証明（`prove_mate_in`、`prove_after_move`、証明木の再検証）
2. #192 必至・詰めろ（#191 の証明を使う。`classify_non_check_move`）
3. #193 根の評価（#191 と #192 の層を使う。`make_tsumeru_scorer`）
4. #194 教師データ（#191 の証明で正負を付ける。`label_position`）
5. #195 攻撃の測定（対局結果が必要。`compute_attack_metrics`）
6. #196 Engine 統合（#191・#193 の完了後。#195 の測定仕様を前提に通常対局で確かめる。`TsumeruEngine`）

依存順は [設計の詳細](DESIGN_V1.md#依存順) にも書きます。

## 完了状況（#190 の完了条件）

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| 日本語正本 `doc/ai/tsumeru_yatsu/` に目的・境界・探索・学習方針を記録 | 達成（本ページと DESIGN_V1） | このページ、DESIGN_V1 |
| 各子タスクの依存順・検証条件を整理 | 達成 | 本ページの依存順、DESIGN_V1 の完了条件照合 |
| 通常対局での専用 AI としての動作と再現可能な評価 | 一部（Engine 境界での固定 seed 対局まで。Registry 登録・USI・統計の基準比較は未実施） | `kadoka_tsumeru_engine_match_test` |

子タスクごとの照合表は [DESIGN_V1 の完了条件照合](DESIGN_V1.md#完了条件の照合) にあります。

## 再現手順

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --target kadoka_tsumeru_search_contract_test kadoka_tsumeru_mate_proof_test kadoka_tsumeru_threat_test kadoka_tsumeru_scoring_test kadoka_tsumeru_label_metrics_test kadoka_tsumeru_engine_match_test
cd build && ctest -R tsumeru --output-on-failure
```
