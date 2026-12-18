# つめるやつ 設計 v1

- 目的: つめるやつの子タスク（#191〜#196）の設計、採否理由、完了条件の照合を記録します。
- 状態: 実装中（v1。仮の値は Issue 番号つきで残す）
- 最終確認日: 2026-12-18
- 関連: [親ページ](README.md)、[Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190)、[#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)、[#193](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193)、[#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)、[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)、[#196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196)

## 要約

この文書は、つめるやつの実装の設計を記録します。探索の入出力（予算・seed・version、停止理由・trace）は `search_contract.hpp` に、詰み証明は `mate_proof.hpp` に、必至・詰めろは `threat_classifier.hpp` に、根の評価は `root_scoring.hpp` に、教師データは `label_dataset.hpp` に、攻撃の測定は `attack_metrics.hpp` に、Engine 境界は `tsumeru_engine.hpp` にあります。実装場所は `tools/tsumeru/` です。

## 依存順

親ページの依存順に従います。#191 の証明木を #192・#193・#194 が使い、#193 の Engine を #196 が使います。#195 の測定仕様は #196 の確認の前提です。

## #191 詰み証明

- 設計: 攻め側の手番で王手だけを試す OR 探索と、防御側の全応手を調べる AND 探索を、深さ（攻め側の手数）つきで再帰します（`prove_mate_in`）。
- 全応手: 防御側の合法手を `generate_legal_moves` で全部列挙し、証明木の枝と一対一に対応させます。
- 再検証: `verify_mate_proof` は王手の合法性、全応手の網羅、手数の上限を、証明探索とは別に確かめます。
- 循環: 探索経路に同じ局面（盤面・持ち駒・手番）が戻った場合は `Unknown` にし、詰みにも不詰にもしません。
- 予算: 展開した局面の数をノード上限と比べ、超えたら `BudgetExhausted` にします（ノード上限の既定値は仮の値 #191）。
- 採否理由:
  - 王手限定にした理由: 王手を限定すると、攻め側の候補が少なく、AND/OR の木が小さくなるためです。ただし王手限定の探索で見つからないことは、その範囲での不詰を意味するだけです。
  - df-pn を採らなかった理由: 今回は、再検証できる証明木を作ることを優先しました。df-pn との比較（#191 本文）は未実施です。
  - 非王手の手は `prove_after_move` で扱い、#192 の必至の判定に使います。

## #192 必至・詰めろ

- 必至: 非王手の手の後で、防御側の全応手に対して N 手以内の詰みが証明できること（`prove_after_move`）。
- 詰めろ: 防御側がパスした局面（`null_move`、手番だけを入れ替えた局面）で N 手以内の詰みが証明できること（`prove_mate_in`）。
- 分類: 必至 > 詰めろ > なし の順に判定し、途中に未確定があれば `Unknown` にします。証明木の再検証に失敗した場合も `Unknown` にします。
- パスの制限: 防御側が王手されている局面ではパスできないため、`null_move` は拒否します（相手玉を取れてしまうため）。
- 採否理由: 脅威を評価値で近似せず、証明だけで決めます（証明とヒューリスティックを分離する #190 の方針）。

## #193 根の評価

- 層: 証明済みの勝ち（`Proven`）、詰めろ（`MateThreat`）、それ以外（`Unproven`）の順です。層の幅は `kTierWidth`（仮の値 #193）。
- 駒の価値: `alpha_beta::MaterialEvaluator` の差を、手番側の視点で使います。層の中で、駒の価値の差は ±(幅/2) に clamp します。
- 重み: 駒の価値の重みは比較実験で決めます。今回は実験をしていません（未達）。
- 探索: `search_root` の `RootScorer` として差し込みます。候補は除外しません。

## #194 教師データ

- ラベル: 証明できたものは `Positive`（再検証済み）、王手限定で不詰なら `Negative`、それ以外は `Unknown`。
- 負のラベルの意味: 王手限定の探索で N 手以内の詰みが無いことです。一般の不詰ではありません。
- 出自: 局面（SFEN）、対局 ID、出自（provenance）、判定の手数、証明に使ったノード数を記録します。
- 分割: 対局 ID と seed から決まる番号で、対局単位に学習・検証・テストへ分けます（同じ対局は1つの分割にだけ入ります）。
- 誤判定の収集: 再検証に失敗した記録を `collect_verification_failures` で集めます。
- 未実施: 学習の recipe と dataset_registry への登録は、今回は行っていません。

## #195 攻撃の測定

- 集計: 攻撃側の勝ち・負け・引き分け・未確定を数え、未確定は分母から除きます。
- 信頼区間: Wilson の 95% 区間（z = 1.959963984540054）を使います。
- 合格閾値: 初回の測定の後に決めます。この版には閾値がありません。
- 未実施: 固定 SFEN 集合の作成、基準探索との比較は行っていません。

## #196 Engine 統合

- 境界: `TsumeruEngine` は `shogi::Engine` を実装します。`SearchLimits` の node_limit と time_limit を予算へ写し、停止理由・ノード数・seed・version を `SearchResult.info` に出します。
- 着手: 候補がない場合は先頭の合法手を返します（fallback。仮の値 #196）。合法手が無ければ投了を返します。
- 合法性: 着手は `run_headless_match`（TurnRunner）が検証します。
- 設定（仮の値）: seed 既定 1、版 `tsumeru-v1`、N=3（#193）、ノード上限 2000（#196）。
- 未実施: Registry への独立した登録、USI や `ai_package` の境界での実行は、今回は行っていません。

## 完了条件の照合

| 子 | 完了条件 | 状態 | 根拠 |
| --- | --- | --- | --- |
| #191 | 日本語正本に設計・採否理由を記録 | 達成 | 本書 #191 |
| #191 | 1手詰・不詰・予算切れ・違法手・証明木の全応手再検証の fixture | 一部（1手詰・不詰・予算切れ・違法手・改ざんの拒否は達成。3手詰・5手詰は未作成。循環の fixture は未作成） | `tests/tsumeru_mate_proof_test.cpp` |
| #191 | ノード・時間の比較 | 未達（ノード数は記録するが、df-pn との比較と時間の計測は未実施） | - |
| #191 | CTest 登録 | 達成 | `kadoka_tsumeru_mate_proof_test` |
| #192 | 設計・採否理由 | 達成 | 本書 #192 |
| #192 | 詰めろ・必至（2手）・非王手の正解の fixture | 一部（玉9i→8i の 1手詰めろ・2手必至を確認。反撃で負ける例と unknown の fixture は未作成） | `tests/tsumeru_threat_test.cpp` |
| #192 | CTest 登録 | 達成 | `kadoka_tsumeru_threat_test` |
| #193 | 設計・採否理由 | 達成 | 本書 #193 |
| #193 | 証明済み勝ちを未証明の高得点より優先、1手詰の選択、全候補 unknown | 一部（層の順・clamp・1手詰の選択・未確定の層は達成。王手の連発・駒捨て・非王手の寄せ・初期局面の fixture は未作成） | `tests/tsumeru_scoring_test.cpp` |
| #193 | 評価器の重みを比較実験で決める | 未達（実験未実施） | - |
| #193 | CTest 登録 | 達成 | `kadoka_tsumeru_scoring_test` |
| #194 | 設計・採否理由 | 達成 | 本書 #194 |
| #194 | 正負 unknown、証明根拠、provenance、再現可能な分割、誤判定収集 | 一部（正負未確定・provenance・分割・収集は達成。証明木そのものは記録していない） | `tests/tsumeru_label_metrics_test.cpp` |
| #194 | 専用 recipe | 未達（recipe と dataset_registry への登録が未実施） | - |
| #194 | CTest 登録 | 達成 | `kadoka_tsumeru_label_metrics_test` |
| #195 | 設計・採否理由 | 達成 | 本書 #195 |
| #195 | 集計テスト・信頼区間・未確定の除外 | 達成 | `kadoka_tsumeru_label_metrics_test` |
| #195 | 固定 SFEN 集合・基準探索との比較・再現コマンド | 一部（再現コマンドは達成。固定 SFEN 集合と基準比較は未達） | 親ページの再現手順 |
| #195 | CTest 登録 | 達成 | `kadoka_tsumeru_label_metrics_test` |
| #196 | 設計・採否理由 | 達成 | 本書 #196 |
| #196 | 固定 seed の通常対局・合法着手・ノード打切り | 一部（headless 対局で合法着手と再現性を確認。相手は合法手の先頭を指すだけの試験用 Engine。時間打切りは info に出すが検証は弱い） | `tests/tsumeru_engine_match_test.cpp` |
| #196 | 独立した登録・USI や ai_package の境界での再現 | 未達（Registry・USI・ai_package への登録は未実施） | - |
| #196 | CTest 登録 | 達成 | `kadoka_tsumeru_engine_match_test` |

## 未解決事項

- 3手詰・5手詰の fixture、循環の fixture（#191）。
- df-pn との比較とノード・時間の計測（#191）。
- 評価器の重みの比較実験（#193）。
- recipe と dataset_registry への登録（#194）。
- 固定 SFEN 集合と基準探索との比較（#195）。
- Registry・USI・ai_package への登録（#196）。
- 仮の値（ノード上限・証明の予算・N・層の幅・既定 seed）の決定（#191、#193、#196）。
