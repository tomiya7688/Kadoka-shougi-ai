# つめるやつ（攻撃専用 AI）

- 目的: 独立した攻撃専用 AI「つめるやつ」の親ページとして、境界・依存順・子タスク（#191〜#196）の完了状況を記録します。
- 状態: 実装中（#190 は未完了。子タスクは大半を実装済み。未達は DESIGN_V1 の照合表に書いています）
- 最終確認日: 2026-12-18
- 関連: [Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190)、[設計の詳細 DESIGN_V1](DESIGN_V1.md)、[AI 構築キュー](../../development/AI_BUILD_QUEUE.md)、[欠落リスト](../../development/gap_lists/tsumeru.md)

## 要約

つめるやつは、かたいやつ（防御側の評価）と混ぜず、相手の逃れを消して勝ちを確定させる専用の探索です。詰み証明（王手限定の AND/OR）、必至・詰めろの判定、証明の層を最上位にした根の評価、教師データ（証明木の記録と Dataset Recipe）、攻撃の測定（df-pn との比較と固定 SFEN 集合）、Engine・USI・共通 Registry 用の個体を、順番に積み上げます。証明の結果は、証明木を再検証して確かめます。

## 境界

| 項目 | 扱い |
| --- | --- |
| 対象 | 攻め側の手番の局面。詰み・必至・詰めろの判定と、根の手の選択 |
| 非対象 | かたいやつとの統合、防御評価の加重、既存 AI の評価変更、強さの数値目標の無根拠な確定 |
| 合法手 | AI 側は `engine/` の `generate_legal_moves` で生成し、最終的な合法性は runtime（TurnRunner）が検証する |
| 証明と評価 | 証明済みの勝ちは評価値より上の層として扱い、評価値で証明を置き換えない |
| 証明の方式 | 本番は王手限定の `prove_mate_in`。df-pn は比較用で、循環を不詰として扱うため本番に使わない |

## 依存順

1. #191 詰み証明（`prove_mate_in`、`prove_after_move`、証明木の再検証。比較用に `prove_mate_dfpn`）
2. #192 必至・詰めろ（#191 の証明を使う。`classify_non_check_move`）
3. #193 根の評価（#191 と #192 の層を使う。`make_tsumeru_scorer`。駒の測り方の比較）
4. #194 教師データ（#191 の証明で正負を付ける。`label_position`、`serialize_mate_proof`、`default_tsumeru_recipe`）
5. #195 攻撃の測定（対局結果が必要。`compute_attack_metrics`。固定 SFEN 集合と基準比較は実装済み）
6. #196 Engine 統合（#191・#193 の完了後。`TsumeruEngine`、`run_tsumeru_usi`、`make_tsumeru_participant`）

依存順は [設計の詳細](DESIGN_V1.md#依存順) にも書きます。

## 完了状況（#190 の完了条件）

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| 日本語正本 `doc/ai/tsumeru_yatsu/` に目的・境界・探索・学習方針を記録 | 達成（本ページと DESIGN_V1） | このページ、DESIGN_V1 |
| 各子タスクの依存順・検証条件を整理 | 達成 | 本ページの依存順、DESIGN_V1 の完了条件照合 |
| 通常対局での専用 AI としての動作と再現可能な評価 | 一部（固定 seed の headless 対局、USI の合法な bestmove、実時間の打切りは達成。勝ち切り率は 5 勝 4 敗の小標本、かたいやつとの 40 局は全て千日手で未達） | `kadoka_tsumeru_engine_match_test`、`kadoka_tsumeru_usi_test`、`kadoka_tsumeru_realtime_test`、`kadoka_tsumeru_katai_match` |

子タスクごとの照合表は [DESIGN_V1 の完了条件照合](DESIGN_V1.md#完了条件の照合) にあります。

## 固定 SFEN 集合（#195）と比較の結果

- 集合: [tools/tsumeru/fixtures/fixed_sfen_v1.txt](../../../tools/tsumeru/fixtures/fixed_sfen_v1.txt)（32局面）。作り方は DESIGN_V1 の「固定 SFEN 集合と fixture の作り方」にあります。
- 詰み証明の比較（本番 `prove_mate_in` と df-pn）: N=3 は32局面すべて結論が一致、N=5 は30局面が一致し、循環の2局面で df-pn が不詰と誤ります（既知の差）。
- 重みの比較（#193、駒の測り方）: WorstReply の平均後悔値が最小（118.75）で、AfterMove（178.125）と None（312697）より良いため、既定にします。

## 再現手順

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --target kadoka_tsumeru_search_contract_test kadoka_tsumeru_mate_proof_test kadoka_tsumeru_threat_test kadoka_tsumeru_scoring_test kadoka_tsumeru_label_metrics_test kadoka_tsumeru_engine_match_test kadoka_tsumeru_fixture_test kadoka_tsumeru_usi_test kadoka_tsumeru_realtime_test kadoka_tsumeru_registry_file_test
cd build && ctest -R tsumeru --output-on-failure
# 比較の実験（固定 SFEN 集合）
cmake --build build --target kadoka_tsumeru_mate_bench kadoka_tsumeru_weight_bench kadoka_tsumeru_fixture_gen kadoka_tsumeru_usi
build/kadoka_tsumeru_mate_bench tools/tsumeru/fixtures/fixed_sfen_v1.txt 3 200000
build/kadoka_tsumeru_weight_bench tools/tsumeru/fixtures/fixed_sfen_v1.txt 3 2000
# 反撃・駒捨ての走査（#192、#193）と、かたいやつとの対局（#195、#196）
cmake --build build --target kadoka_tsumeru_fixture_scan kadoka_tsumeru_katai_match kadoka_tsumeru_write_registry
build/kadoka_tsumeru_fixture_scan counter 4000 11
build/kadoka_tsumeru_katai_match finish tools/tsumeru/fixtures/fixed_sfen_v1.txt 5 60 2000
build/kadoka_tsumeru_katai_match match 40 300 2000
build/kadoka_tsumeru_write_registry > tools/tsumeru/registry/participants.v1.tsv
```
