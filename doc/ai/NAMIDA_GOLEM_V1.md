# 涙のハートゴーレム v1 設計（CFR 参照実装）

- 状態: v1 実装（Issue #309 の一部。欠落リストは未承認）
- 最終確認日: 2026-12-18
- 関連: [欠落リスト](../development/gap_lists/namida-golem.md)、[CFR 系の Preset 契約](PRESET_CONTRACT_V1.md)

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

涙のハートゴーレム（#309）は、選ばなかった行動の後悔（regret）を学習資源にする公式 AI です。v1 では、その中核である CFR / CFR+ / DCFR を、Kuhn poker（3枚・2人・1ベット）の参照実装として作りました。後悔和と平均戦略和を別の artifact に分け、未選択候補の反実仮想値と、その品質（source・confidence・provenance）を記録できるようにしました。Deep CFR、対局基盤との接続、リーグ登録、メリースライムとの接続は未実装です。

## 目的と範囲

- 目的: 実際に選んだ手だけを教師にせず、未選択候補の反実仮想値から後悔を求めて戦略を更新する仕組みを、検査できる最小の形で作る。
- 範囲: `tools/namida_golem/` の C++ ライブラリ（namespace `kadoka::namida_golem`）と、テスト `tests/namida_golem_cfr_test.cpp`。
- 非目的: 将棋・麻雀への適用、ニューラル近似、学習の永続化、公式 AI としての登録。これらは欠落リストに残します。

## ゲームと情報集合

| 項目     | 内容                                                          |
| ------ | ----------------------------------------------------------- |
| ゲーム    | Kuhn poker。札は J・Q・K の3枚、各プレイヤーに1枚（異なる2枚）、ante 1、ベットは1回まで    |
| 配札     | 6通りの一様分布（確率 1/6）                                            |
| 行動     | 最初の手番は check（p）または bet（b）。ベット後は call（c）または fold（f）          |
| 情報集合キー | `手番:自分の札:行動履歴`（例: `0:0:pb`）。12個                             |
| 利得     | 上位の札が勝つ。無ベットの showdown は ±1、ベットの call は ±2、fold はベットを失う側 ∓1 |

## アルゴリズム

- 同時更新の反復です。各反復で、配札ごとに両手番の後悔差分と戦略和の差分を集め、反復の終わりに一括で反映します。
- 後悔は regret matching（正の部分の比）で戦略にします。正の後悔が無い時は一様分布です。
- 後悔の差分は、相手の到達確率（チャンスを含む）と、候補行動の価値と現戦略の価値の差から求めます。
- 更新規則は次の3つです。

| 規則               | 後悔                                         | 戦略和                       |
| ---------------- | ------------------------------------------ | ------------------------- |
| vanilla          | 加算                                         | 重み1で加算                    |
| plus（CFR+）       | 加算後に0以上へ切り捨て                               | 反復番号 t で重み付け              |
| discounted（DCFR） | 正の後悔は t^α/(t^α+1)、負は t^β/(t^β+1) で割引してから加算 | (t/(t+1))^γ で割引してから重み1で加算 |

- DCFR の既定値は α=1.5、β=0、γ=2 です。#309 の本文に具体値がないため仮値で、実測後に定め直します（#309）。

## 搾取可能性とゲーム値

- 搾取可能性は、平均戦略に対する各手番の最良応答の差を2で割った値です。最良応答は全純粋戦略（各手番6情報集合、2^6通り）を列挙して求めます。ナッシュ均衡では0です。
- Kuhn poker のゲーム値（Player 0 の期待値）は理論値 -1/18 です。テストで確かめます。
- 規模が大きいゲームでは全列挙できないため、この方法は Kuhn poker に限ります。

## artifact の分離と版

| artifact         | 中身              | 種類                      |
| ---------------- | --------------- | ----------------------- |
| regret           | 情報集合ごとの後悔和      | `kind=regret`           |
| average strategy | 情報集合ごとの平均戦略（確率） | `kind=average_strategy` |

- テキスト形式の1行目は `namida_golem_artifact<TAB>v1<TAB>kind=…<TAB>variant=…<TAB>adapter=kuhn-1<TAB>iterations=N` です。2行目以降は `キー<TAB>値…` です。
- 値は十分な桁数で書き、往復で完全一致します。
- 版が違う、形式が不正、値が有限でない場合は読み込みを拒否します。
- 2つの artifact は互いに読み替えません。平均戦略は後悔和から導けないため、別々に保存します。

## 反実仮想記録（データセット項目）

`CounterfactualRecord` は、共通データセットの項目を持ちます。

- 必須: game、state_ref、legal_candidates、candidate_action、instantaneous_regret、cumulative_regret、source_engine、source_confidence、relabel_provenance、model_version
- nullable: actual_action（観測がなければ nullopt）、actual_value（推定がなければ nullopt）、counterfactual_value、reach_probability（不完全情報のみ）、search_depth / search_nodes / search_time_ms（探索なしなら nullopt）

`build_counterfactual_records` は、各情報集合の全合法候補について記録を作ります。反実仮想値は、相手の到達確率と平均戦略の続きから求めます。瞬間的な後悔は、候補の反実仮想値から現方策の値を引いたものです。観測した手は持たないので actual_action は nullopt、信頼度は厳密列挙のため 1、source_engine は `exact_enumeration` です。

`validate_record` は、信頼度が [0,1]、候補が合法手、値が有限であることを検査します。

## 検証

テスト `tests/namida_golem_cfr_test.cpp` で次を確かめます。

- 3000 反復で CFR / CFR+ / DCFR の搾取可能性が 0.01 未満、ゲーム値が -1/18 の ±0.005 以内。
- 反復を増やすと搾取可能性が下がる（100 反復より 3000 反復が小さい）。一様戦略の搾取可能性は正。
- regret と平均戦略の artifact が別々に往復し、版違いと非有限値を拒否する。
- 1反復後の記録は 24 件で、未選択候補にも瞬間的な後悔が出る。平均戦略で重み付けした瞬間的後悔の和は 0 になる。
- 記録検査が、信頼度の範囲外・合法でない手を拒否する。

## 未達と今後

- Deep CFR パイプライン、Active Regret Reanalysis、同一計算量の ablation、held-out 評価、リーグ登録、メリースライム Expert I/F、公式 AI manifest は未実装です（欠落リスト参照）。
- 完全情報ゲーム向けの反実仮想学習は未実装です。記録の reach_probability などは nullable のままにしています。
- 学習の再開（checkpoint からのソルバー復元）は未実装です。artifact は保存と検査のみ対応します。

## 学習の共通規則

この AI の学習は、[学習の共通規則 v1](LEARNING_LOOP_RULE_V1.md)（D-54）に従います。自己対局による強化、明示的な高速化の実装、初期データの扱いを、この AI の完了条件として満たします。
