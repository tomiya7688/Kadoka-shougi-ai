# かたいやつの Safe Conversion v1 設計

- 目的: 「かたいやつ」が相手のミスを検出し、安全性を保ったまま勝ちを回収する3モード（SURVIVE・PRESSURE・CONVERT）の遷移規則を定める。
- 状態: 純粋部分を実装済み（Issue #380）。探索・局面・対局評価への接続、公式AIへの組み込みは未実装（依存: 独立再探索の結果、#297 の PunishmentEvent、Core の局面、対局評価）。
- 最終確認日: 2026-12-28
- 関連文書: [ISSUES_428-357（#380 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[ISSUES_301-252（#297・#298・#300 の関連）](../ai_catalog/ISSUES_301-252.md)、[ROM_DISENGAGEMENT_V0](ROM_DISENGAGEMENT_V0.md)

## 要約

Safe Conversion は、通常は SURVIVE（負けないことを優先する通常状態）で指します。相手のミスの強さが確認期間の間続くと PRESSURE へ移り、安全な勝ち筋が確認期間の間成立すると CONVERT へ移ります。危険な増加が見えたら、CONVERT は PRESSURE へ、PRESSURE は SURVIVE へ1段階ずつ戻します。遷移は閾値の帯（hysteresis）と連続手数の確認を持ち、一時的な評価ノイズで CONVERT へ飛びません。SURVIVE から CONVERT へ直接は移りません。

## 範囲

- 対象: `tools/safe_conversion`（ライブラリ `kadoka_shogi_safe_conversion`）、`tests/safe_conversion_test.cpp`（試験 `kadoka_safe_conversion_test`）。
- 実装済み: モードと遷移の純粋関数（`step`）、ミス検出 I/F（`OpponentMistakeDetector`）と既定の検出器（`ScaledMistakeDetector`）、着手の評価値・駒得・玉の安全度からミスの根拠を作る純粋関数（`build_mistake_evidence`、入力 `MoveEvaluationInput`）、複数評価器の一致の既定式と高信頼の不一致の判定（`assess_evaluator_agreement`、入力 `EvaluatorVerdict`、閾値 `AgreementConfig`）、安全な勝ち筋の判定（`is_safe_conversion`）、大きな有利の連続手数（`update_advantage_plies`）、勝率の標本からの下限と危険の計算（`estimate_outcome_bounds`）、モード別の着手選択（`select_move`）、1手分の判断記録と JSON Lines の1行化（`telemetry_to_json_line`）、既定の閾値（`default_conversion_config`、deterministic profile の基準）。
- 未実装（依存を明記）:
  - 相手のミスの根拠の入力値（最善手と着手の評価値、着手前後の駒得と玉の安全度、強制負けの圏）の取得。依存: 独立再探索の結果と複数評価器（#380 の候補 signal）。純粋な差分の計算（`build_mistake_evidence`）は実装済み。
  - 評価器の実際の評価値と信頼度の取得。依存: 評価器と対局評価。一致の既定式（`assess_evaluator_agreement`）は実装済みで、その出力を根拠の `confidence` へ渡すのは呼び出し側の責任とする。
  - ミスの根拠の共通型としての接続。依存: #297 の PunishmentEvent（未実装）。
  - 勝率の標本と相手の強制負け確率の生成。依存: 対局評価（#300 の uncertainty の評価器）と詰み探索。標本から危険と下限を求める計算は実装済み。
  - 局面と探索からの入力作成と公式AIへの組み込み。依存: Core の局面と対局評価。
  - 採用条件（同一条件の未学習評価での固有目的の改善）の測定。依存: 対局評価。

## 状態モデル

```text
SURVIVE --(ミスが確認期間続く)--> PRESSURE --(安全な勝ち筋が確認期間続く)--> CONVERT
SURVIVE <--(ミスが確認期間解消)-- PRESSURE <--(勝ち筋の喪失・危険超過で1段階)-- CONVERT
SURVIVE <--(危険超過で1段階)-- PRESSURE
```

- SURVIVE: 強さが `mistake_enter` 以上の手が `pressure_confirm_plies` 連続したら PRESSURE へ移る。強さが `mistake_exit` 未満の手で連続数を解消する。その間の帯の手は連続数を保つ。
- PRESSURE: 安全な勝ち筋の条件（`is_safe_conversion`）が `convert_confirm_plies` 連続したら CONVERT へ移る。ミスが解消された手（強さが `mistake_exit` 未満、強制負けの圏でない）が `pressure_confirm_plies` 連続したら SURVIVE へ戻る。
- CONVERT: 安全な勝ち筋の条件が崩れたら、その手で PRESSURE へ戻す（理由 `conversion_lost`）。
- 全モード共通: 致命的な危険（`catastrophic_risk`）が `danger_cap` を超えた手は、攻めを続けず 1 段階戻す（CONVERT は PRESSURE、PRESSURE は SURVIVE）。連続数はすべて 0 に戻す。

## 安全な勝ち筋の条件

`is_safe_conversion` は次のすべてを満たす時だけ真です。

1. 致命的な危険が `danger_cap` 以下。
1. 強制勝ち（`forced_win`）が成立しているか、次の両方を満たす。
   - 勝ち筋の信頼下限が `win_lower_bound_min` 以上、または相手の強制負け確率（下限値）が `forced_loss_probability_min` 以上。
   - 大きな有利が維持された手数が `min_advantage_plies` 以上。

大きな有利の手数は `update_advantage_plies` で数え、有利が閾値未満の手で 0 に戻します。強制負け確率を有利の手数なしで認める案は、1手の推定誤差で CONVERT へ近づくため退けました。

## 下限と危険の計算

`estimate_outcome_bounds` は、評価器や読み筋ごとの勝率の標本を受け取ります。下限は下側 `tail_alpha` の件数（切り上げ、最低1件）の平均（CVaR）、危険は `catastrophic_win_probability` 以下の標本の割合です。標本が少ない時は、1件の悪い標本が危険を大きくするため、安全側に働きます。

最小値を下限にする案は、標本が増えるほど外れ値1件に支配されるため退けました。平均と標準偏差から区間を作る案は、分布の仮定が必要で裾の悪い結果を薄めるため退けました。

## モード別の着手選択

`select_move` は、どのモードでも危険が `danger_cap` 以下の候補だけから選びます。該当がなければ危険が最小の手を選び、`least_bad` を真にします。

| モード      | 選び方                                                        |
| -------- | ---------------------------------------------------------- |
| SURVIVE  | 危険が小さい順、下限が大きい順、相手の安全な応手が少ない順                              |
| PRESSURE | 下限が最大の手を基準に、危険が増えず下限が `retention_tolerance` 以内の手から、応手が少ない手 |
| CONVERT  | 危険が最小値から `risk_tolerance` 以内の手に絞り、強制勝ち（短い順）、下限が大きい順、短い順    |

残る同順位は識別子の昇順で決めます。加重和で1つの点にする案は、危険を勝ち筋で相殺できて安全不変条件を保証できないため退けました。PRESSURE で応手の数を最優先にする案は、有利を失う手や危険が増える手を選ぶため退けました。

## deterministic profile

本モジュールの全関数は乱数・時刻・外部状態を使いません。`default_conversion_config`、`SelectionConfig`、`OutcomeBoundConfig` の既定値を固定し、同じ状態と入力を与えれば、同じ遷移・選択・判断記録になります。`select_move` は候補の並び順に依らず、`estimate_outcome_bounds` は標本の順に依りません。探索側の乱数シードは、入力を作る呼び出し側で固定します。

## 数値（採用値と根拠）

数値は仕様が固まっていないため、既存の類似実装の桁に合わせた採用値です。実測後に見直します（#380）。

| 項目                                        | 既定値            | 根拠                                                                |
| ----------------------------------------- | -------------- | ----------------------------------------------------------------- |
| `kMistakeScaleCp`                         | 1000 cp        | `score_fusion_adapter` の `kBaseScaleCp` と同じ桁（#380）                |
| `mistake_enter`                           | 0.1（100 cp 相当） | 正規化した強さの 1 割。#380 の桁合わせ                                           |
| `mistake_exit`                            | 0.05           | `mistake_enter` の半分。帯による hysteresis（#380）                         |
| `pressure_confirm_plies`                  | 4              | `kForecastHorizonPlies`（4手）の桁。「数ply維持」の確認（#380）                   |
| `convert_confirm_plies`                   | 4              | 同上（#380）                                                          |
| `danger_cap`                              | 0.05           | 致命的な危険を確率の桁で扱う採用値。実測後に定める（#380）                                   |
| `win_lower_bound_min`                     | 0.9            | 勝ち筋の信頼下限の採用値。実測後に定める（#380）                                        |
| `min_advantage_plies`                     | 4              | `pressure_confirm_plies` と同じ桁（#380）                               |
| `forced_loss_probability_min`             | 0.95           | 点推定に近い値を使うため下限の閾値より厳しくする仮の採用値（#380）                               |
| `large_advantage_cp`                      | 300 cp         | `mistake_enter` の 3 倍を大きな有利とする仮の採用値（#380）                         |
| `tail_alpha`                              | 0.2            | `kReferenceCvarAlpha` と同じ値（#380）                                  |
| `catastrophic_win_probability`            | 0.1            | `win_lower_bound_min` の裏側の仮の採用値（#380）                             |
| `retention_tolerance`                     | 0.02           | 有利を保ったと見なす幅の仮の採用値（#380）                                           |
| `risk_tolerance`                          | 0.01           | `danger_cap` の 5 分の 1 とする仮の採用値（#380）                              |
| `AgreementConfig::min_confidence`         | 0.6            | 全評価器の信頼度の下限。仕様不足のための仮の採用値（#380、実測後に定める）                           |
| `AgreementConfig::disagreement_spread_cp` | 100 cp         | `kMistakeScaleCp` の 1 割で `mistake_enter` と同じ桁。仕様不足のための仮の採用値（#380） |

`minimax_regret` の破局閾値（1.0）は、危険の定義が異なるため用いません。

## 検出 I/F

- `OpponentMistakeDetector::detect` は、根拠（`MistakeEvidence`）からミスの信号（`MistakeSignal`）を返す。実装は Core や対局評価へ接続する時に差し替える。
- 既定の `ScaledMistakeDetector` は、強制負けの圏へ入った手を強さ 1 とし、それ以外は `max(regret_cp, tactical_drop_cp) / kMistakeScaleCp` を 1 で頭打ちにして信頼度を掛ける。
- 根拠は `build_mistake_evidence` で作る。regret は `max(0, best_cp - played_cp)`、悪化量は駒得と玉の安全度の `max(0, before - after)` の大きい方とする。独立再探索の値と信頼度は呼び出し側が与える。

## 評価器の一致（既定式）

候補 signal の「複数評価器での高信頼の不一致」は、仕様が未定のため次の既定式を採る（#380）。

- 開き `spread_cp` は評価値の最大と最小の差。
- 一致の信頼度 `confidence` は、最低の評価器信頼度 × (1 - min(1, 開き / `kMistakeScaleCp`))。ミスの根拠の `confidence` へ渡せる。
- 高信頼の不一致 `high_confidence_disagreement` は、全評価器の信頼度が `min_confidence` 以上で、開きが 0 より大きく `disagreement_spread_cp` 以上の時だけ真。
- 評価器が2件未満、評価値が有限でない、信頼度や閾値が範囲外なら拒否する。

理由: 信頼度の下限で低信頼の評価器を不一致の根拠から外し、開きの閾値で評価ノイズを不一致と数えない。開きの正規化は既存の `kMistakeScaleCp` を使い、桁を揃える。

退けた案:

- 標準偏差や中央値で外れ値を除く案: 評価器が2件の時に意味が薄く、閾値の仕様も増えるため退けた。
- 多数決で不一致を決める案: 評価器が2件では決まらず、信頼度を反映できないため退けた。
- 不一致の解消を本関数の中で状態として持つ案: 解消の遷移は確認期間（`convert_confirm_plies` など）と重複するため、呼び出し側の責任とした。

## telemetry

1手ごとに次を記録できます（`SafeConversionTelemetry`）。schema は `safe_conversion_telemetry_v1`。

- `ply`、`mode_before`、`mode_after`、`reason`（遷移の理由）、`fallback`（安全側へ戻した理由）
- `safety_margin`（`danger_cap` から危険を引いた値。負なら超過）、`detected_regret`（検出したミスの強さ）、`conversion_confidence`（強制勝ちなら 1、それ以外は勝ち筋の信頼下限と相手の強制負け確率の大きい方）

## テスト観点

- ミスの正規化、信頼度と強制負けの扱い（`test_detector`）。
- 大きな有利の連続手数と、相手の強制負け確率による条件（`test_advantage_and_forced_loss_probability`）。
- 標本からの下限と危険、不正な標本の拒否（`test_outcome_bounds`）。
- モード別の選択、並び順に依らないこと、安全な候補がある限り上限超の手を選ばないこと（`test_select_move`）。
- 評価器の一致の既定式（一致の信頼度、開きの頭打ち、高信頼の不一致の閾値、信頼度の下限未満の除外、開き 0 の扱い）と不正入力の拒否（`test_evaluator_agreement`）。
- 着手の評価からの根拠の作成（regret は最善手との差の負でない部分、悪化量は駒得と玉の安全度の減少分の大きい方、NaN・範囲外の拒否）（`test_build_evidence`）。
- 閾値の帯による連続数の保持と解消（hysteresis）。
- 交互のノイズで PRESSURE へ飛ばないこと。
- PRESSURE から CONVERT へ、確認期間の後だけ移ること。有利の手数不足では移らないこと、強制勝ちは条件を満たすこと。
- 危険の増加で CONVERT から PRESSURE、PRESSURE から SURVIVE へ 1 段階ずつ戻ること。
- CONVERT で勝ち筋が崩れたら PRESSURE へ戻ること。
- SURVIVE から CONVERT へ直接移らないこと。
- 同じ入力列から同じ判断記録の列になること（deterministic profile）。
- 安全不変条件: 危険が上限を超えた手で CONVERT にならず、CONVERT は常に安全な勝ち筋の上にあること（乱数列 5000 手）。
- 不正な閾値・入力（NaN、範囲外）を拒否すること。

## 仕様不足（#380）

Issue #380 の本文に次の値・定義がないため、推測で決めていません。実装は純粋部分に限り、下記は依存先の仕様が決まってから定めます。

- 相手のミスの候補 signal の計算方法（独立再探索の深さ、counterfactual regret の定義）。依存: 独立再探索。
- 「高confidence disagreement」の信頼度の下限と開きの閾値の実測値。現在の値（`AgreementConfig`）は仮の採用値です（#380）。
- 「強制負け・詰みの圏（forced-loss / mate territory）」の判定方法。本モジュールは入力の真偽として受け取るだけです（#380）。
- 下限の算出に使う勝率の標本の作り方と uncertainty の定義。依存: 対局評価（#300）。計算式は「下限と危険の計算」の採用案です。
- 「数ply維持」の確認期間の正確な手数。現在の値は仮の採用値です（#380）。
- 判断記録（telemetry）の保存先と、既存の学習・対局ログとの接続形式。依存: 対局ログの形式。

## 未解決事項

- 採用値（`danger_cap`・`win_lower_bound_min`・確認期間・閾値・`AgreementConfig`）の実測による見直し（#380）。
- 相手のミスの根拠の計算（独立再探索）と、#297 の PunishmentEvent との接続（依存: 探索・#297）。
- 公式AIへの組み込みと、同一条件の未学習評価での採用条件の測定（依存: 対局評価）。
