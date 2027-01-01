# 逃げるは恥だが役に立つ（#376）Courage ablation・Pure / Reference・ベンチマーク v1

- 目的: 恐れ（Fear）の強さを変えた時の着手の差を同一 base で測り、各恐れの技法を単独の参照実装と突き合わせ、評価指標を集計する仕組みを定義します。
- 状態: v1 仕様（実装済み。対局を回す本番のベンチマークは後続）
- 最終確認日: 2026-12-18
- 関連: [逃げ恥の Issue #376 の対応状況](../ai_catalog/ISSUES_428-357.md)、[Pure / Reference #317](../ai_catalog/ISSUES_356-302.md)、[Risk Search 戦略](../training/RISK_SEARCH_STRATEGY_V1.md)

## 要約

同じ局面の集合に対して、恐れを外した `FEAR_OFF`、平常の `NORMAL_RISK`、公式 default の `COWARD`、極端な `EXTREME_PARANOIA` で候補手を選び直します。選んだ手の実現値を正解として、生存率・破滅率・逃げ成功率・不要な退却率・勝機の取りこぼし率などを集計します。恐れの技法ごとの参照実装（`pure_*_v1`）は、他の恐れの部品に頼らない単独の式として持ち、統合版の部品と値が一致するかを検査します。

## 対象と対象外

| 項目                                             | 扱い                                              | 根拠                          |
| ---------------------------------------------- | ----------------------------------------------- | --------------------------- |
| Courage ablation（4設定の比較）                       | 実装                                              | Issue #376 の完了条件            |
| Pure / Reference（6件）                           | 実装                                              | Issue #376 の完了条件、#317 の命名規約 |
| benchmark（集計・比較・曲線・JSON）                       | 実装（局面集合を入力とする集計）                                | Issue #376 の完了条件            |
| Fear Meter（GUI）                                | 対象外。#323 待ちの後続単位                                | 利用者の指示                      |
| vs かたいやつ の対局比較                                 | 後続単位（対局の実行基盤が要る）                                | 本作業は局面集合の集計まで               |
| Fear selective deepening・Training・Telemetry 拡張 | 対象外（既存の fear_horizon・telemetry を流用し、本作業では変更しない） | 依頼の3項目の範囲外                  |

## 構成

- `tools/fear_lab/include/kadoka/fear_lab/courage_ablation.hpp` と `src/courage_ablation.cpp`: 恐れの設定の種類、候補手の選択。
- `tools/fear_lab/include/kadoka/fear_lab/pure_reference.hpp` と `src/pure_reference.cpp`: 参照実装 6 件と manifest。
- `tools/fear_lab/include/kadoka/fear_lab/fear_benchmark.hpp` と `src/fear_benchmark.cpp`: 集計、同一 base の比較、強さの曲線、JSON。
- `tests/fear_lab_test.cpp`: 検証（CTest 名 `kadoka_fear_lab_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_fear_lab` とテストの追記のみ。既存の `kadoka_shogi_specialty` は変更しません。

既存の `tools/specialty`（FearState・ScariestResponse・PanicController・FearOrdering・FearHorizon・FearTransform）は API を変更せず、その API を呼び出します。変更は `fear_horizon.hpp` の注釈の語（初期値と Issue 番号）だけです。

## Courage ablation

同じ base（候補手の評価・相手の応手評価・破滅閾値・安全閾値）で、恐れの強さ（paranoia）と重み（fear_weight）だけを変えます。候補手の選択は `fear_adjusted_score(board_value, perceived_fear, fear_weight)` の最大で決めます。

| 設定               | paranoia | fear_weight | 意味                    |
| ---------------- | -------- | ----------- | --------------------- |
| FEAR_OFF         | 0.0      | 0.0         | 恐れを完全に外す（同一 base の基準） |
| NORMAL_RISK      | 0.5      | 0.5         | 平常の慎重さ                |
| COWARD           | 1.0      | 0.5         | 公式 default の強さ        |
| EXTREME_PARANOIA | 3.0      | 0.5         | 極端な強さ                 |

- 応手が空の候補は、危険も恐れも 0 として扱います。
- 同点は先に出た候補を選びます。
- FEAR_OFF の選択は、fear_weight に関係なく board_value の最大になります。

## Pure / Reference

#317 の命名規約に従い、機械名は `pure_*_v1` にします。表示名や公式名は付けません。統合版の `fear_state_v0` などを呼ばず、各式を単独で書きます。

| 機械名                          | 技法の識別子               | 値（[0,1] に頭打ち）                      | 代表の応手   |
| ---------------------------- | -------------------- | ---------------------------------- | ------- |
| pure_scariest_response_v1    | scariest_response    | 最小評価の不利さ（-r の最大）                   | 最小評価の応手 |
| pure_fear_amplification_v1   | fear_amplification   | paranoia × 不利さ（max(0,-r)）の平均       | 最小評価の応手 |
| pure_escape_value_v1         | escape_value         | 安全応手（r が安全閾値以上）の割合                 | 最良の応手   |
| pure_unknown_fear_v1         | unknown_fear         | 母標準偏差                              | 最小評価の応手 |
| pure_fear_search_v1          | fear_search          | 怖い順（評価の昇順）に調べ、安全応手に着くまでの割合         | 最も怖い応手  |
| pure_catastrophe_aversion_v1 | catastrophe_aversion | ((危険度 - 閾値) / (1 - 閾値))^2（閾値超過分のみ） | 最小評価の応手 |

manifest は、技法の識別子・機械名・実装の版（1）・補助部品（なし）・禁止する統合版の部品・決定性（true）を持ちます。統合版と値が一致する項目（scariest・unknown_fear・escape_value・catastrophe_penalty）は、テストで乱数の応手列により一致を確かめます。

## Benchmark

判定閾値は `BenchmarkParams` で指定します。局面は候補手ごとに「実現値」（実際に得られた結果の評価）を持つ必要があり、これが正解になります。

| 指標                              | 定義                                               |
| ------------------------------- | ------------------------------------------------ |
| survival_rate                   | 選んだ手の実現値が破滅的損失より大きい局面の割合                         |
| catastrophic_loss_rate          | 選んだ手の実現値が破滅的損失以下の局面の割合（生存率と合わせて 1）               |
| escape_success_rate             | 退却を選んだ局面のうち、実現値が安全閾値以上の割合                        |
| unnecessary_retreat_rate        | 退却を選んだが、退却しない候補の最良の実現値が安全閾値以上だった局面の割合            |
| missed_win_rate                 | 全候補の最良の実現値が勝ち閾値以上の局面のうち、選んだ手が勝ちに届かなかった割合         |
| overestimation                  | 選んだ手の知覚された恐れの平均 - 客観的な危険度の平均（危険の過大評価）            |
| rare_response_survival_rate     | 稀な応手を含む局面での生存率                                   |
| tactical_surprise_survival_rate | 戦術的奇襲を含む局面での生存率                                  |
| mean_realized_value             | 選んだ手の実現値の平均（Rating の代わりの簡易値。Rating は対局基盤の後続単位）   |
| same-base 比較                    | FEAR_OFF との生存率・破滅率・不要な退却率・勝機の取りこぼし率の差と、同じ手を選んだ割合 |
| paranoia-strength curve         | 指定された強さの列ごとの集計（強さだけを変える）                         |

該当件数が 0 の率は 0.0 とします。`benchmark_report_json` は1行の JSON を返し、`schema_version` は 1 です。

## 既定値と理由（1行ずつ）

- kCourageFearWeight = 0.5: 知覚された恐れを評価から引く重み。初期値で、設計確認が必要（#376）。
- kNormalRiskParanoia = 0.5: 「平常の慎重さ」として 1.0 未満にする。初期値（#376）。
- kCowardParanoia = 1.0: 設計書の「中: 公式default候補」に対応させる。
- kExtremeParanoiaValue = 3.0: 「極端」を COWARD より十分大きくする。初期値（#376）。
- BenchmarkParams.catastrophe_loss = -0.8: 実現値の評価が -0.8 以下を破滅的損失とする。初期値（#376。[-1,1] の端寄り）。
- BenchmarkParams.safe_threshold = 0.0: 実現値が 0 以上なら安全（互角以上）とする。
- BenchmarkParams.win_threshold = 0.5: 実現値が 0.5 以上なら勝ちとする。初期値（#376）。
- FearStateParams の破滅閾値・安全閾値・panic 閾値: 呼び出し側が指定する（既定値を持たない。fear_state_v0 の方針に従う）。
- PureReferenceParams の既定（paranoia 1.0・安全 0.0・破滅 0.5）: 参照実装の検査用。統合版の既定と同じ値にそろえる。
- 集計の率の分母 0: 0.0 とする（件数が 0 の指標は「該当なし」として扱う）。

## 検証

- `cmake --build <build> --target kadoka_fear_lab_test` が警告なしで通ること。
- `ctest -R kadoka_fear_lab_test` が通ること（テスト関数は 9 件）。
- 主な検証: 4設定の選択（手計算の期待値）、同点は先に出た候補を選ぶこと、同一 base で paranoia 0 が FEAR_OFF と一致すること、入力の不備（空の候補・範囲外・NaN・負の強さ）の拒否、参照実装の手計算値と統合版との一致（乱数 100 件）、manifest の機械名、集計の手計算、曲線と JSON。

## Issue #376 の完了条件との対応

既存の `tools/specialty`（統合版）の部品は呼び出すだけで変更せず、足りない部分だけを本作業で実装します。

| 完了条件                                           | 状態                                    | 実装場所・根拠                                                                             |
| ---------------------------------------------- | ------------------------------------- | ----------------------------------------------------------------------------------- |
| FearState                                      | 既存                                    | `tools/specialty/include/kadoka/specialty/fear_state.hpp`                           |
| ScariestResponse                               | 既存                                    | `tools/specialty/include/kadoka/specialty/scariest_response.hpp`                    |
| FearEvaluator                                  | 既存                                    | `fear_transform.hpp` の `fear_from_risk`（応手評価と危険度の方式から恐れを求める）。別クラスは作らず重複を避ける         |
| FearAmplification                              | 既存（検査は本作業）                            | `fear_from_risk` の paranoia 倍。`pure_fear_amplification_v1` で値を検査                    |
| EscapeValue                                    | 既存（検査は本作業）                            | `fear_components.hpp` の `escape_value`。`pure_escape_value_v1` で値を検査                 |
| UnknownFear                                    | 既存                                    | `fear_components.hpp` の `unknown_fear`                                              |
| catastrophe utility                            | 既存                                    | `fear_components.hpp` の `catastrophe_penalty`                                       |
| FearOrdering                                   | 既存（探索への接続は未実装）                        | `fear_ordering.hpp` の `OpponentReplyFeatures`。探索器への組み込みは未実装（依存: Core の合法手・探索器 #217） |
| Fear selective deepening                       | 部品は既存（探索への接続は未実装）                     | `fear_horizon.hpp` の `fear_horizon_extensions`。探索の延長は未実装（依存: Core の探索器 #217）        |
| Panic mode                                     | 既存                                    | `panic_controller.hpp` の `PanicPolicy`                                              |
| Courage ablation                               | 本作業で実装                                | `courage_ablation.hpp`（4設定の選択）                                                      |
| Pure / Reference                               | 本作業で実装                                | `pure_reference.hpp`（6件と manifest）                                                  |
| #323 Fear Meter                                | 未実装（依存: #323 の GUI）                   | 表示は本作業の範囲外                                                                          |
| benchmark（局面集合の集計）                             | 本作業で実装                                | `fear_benchmark.hpp`                                                                |
| benchmark（対局による Rating・vs かたいやつ・同一 compute 対照） | 未実装（依存: Core #217、対局の実行基盤、#317 の登録契約） | 対局を回す経路がないため                                                                        |
| Training（学習データの抽出）                             | 未実装（依存: 対局の記録と学習基盤）                   | 本作業の範囲外                                                                             |
| Telemetry 拡張                                   | 未実装（依存: 対局の記録）                        | 既存の telemetry を流用する                                                                 |

## 未解決と後続単位

- Fear Meter（GUI）: #323 待ちの後続単位。
- 対局を回す本番ベンチマーク（Rating・vs かたいやつ・同一 compute の対照 participant）: 対局基盤（#317 の登録契約）を使う後続単位。本作業は局面集合の集計まで。
- 探索器への接続（FearOrdering・Fear selective deepening）: Core の探索器（#217）に依存する未実装。
- 上の既定値は、対局の実測の後に見直します。

## 仕様不足（#376）

Issue #376 の本文で確定していない点と、依存先が未実装のため試験できない点を、推測で決めずに書きます。

- 取消・終局・先後反転の試験（#376 の実装着手仕様 v2）: 合法手・履歴・終局判定を持つ Core（依存先: #217）が main にないため未試験です。本作業の集計と選択は局面の入力だけで動き、Core の値には依存しません。
- Fear Meter の表示（#376 の #323 項目）: 依存先は #323 の GUI です。表示の項目（候補手ごとの BoardValue・ObjectiveRisk・PerceivedFear・EscapeValue）は Issue に書かれていますが、画面の仕様は #323 側で決まるため未実装です。
- 対局による Rating・vs かたいやつ・同一 compute の対照（#376 の benchmark 項目）: 依存先は対局基盤（#217 の Core と #317 の登録契約）です。同一 compute の定義は Issue に無いため、後続で決めます。
- FearOrdering と Fear selective deepening の探索への接続（#376 の Fear Search 項目）: 依存先は探索器（#217）です。怖い枝をどれだけ延長するかの値は Issue に無く、未決です。
- Training（学習データの抽出）と Telemetry 拡張（#376 の Training・Telemetry 項目）: 依存先は対局の記録と学習基盤です。抽出する項目の順位と閾値は Issue に無く、未決です。
- 既定値（kCourageFearWeight 0.5、kExtremeParanoiaValue 3.0、catastrophe_loss -0.8、win_threshold 0.5 など）: Issue の採用条件に「閾値は実測後に定義する」とあるため、本作業では初期値として置きました。実測後に見直します。
