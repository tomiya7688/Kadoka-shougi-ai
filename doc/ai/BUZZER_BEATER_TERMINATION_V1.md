# ブザービーター（Termination AI）v1

- 目的: Issue #405 のブザービーター（勝敗とは独立に「ゲームを終わらせること」を評価する公式AIの候補）について、終局性を数値にする純粋な部品の仕様と、未着の依存先を定めます。
- 状態: v1 実装（評価・探索ベース v0・Pure/Reference・対局と指標・Dashboard。相手個体と GUI への接続は未接続）
- 最終確認日: 2026-12-28
- 関連: [シーソー v1](SEESAW_V1.md)、[逃げ恥 Courage ablation・Pure/Reference・ベンチマーク v1](FEAR_LAB_V1.md)、[AI実装の接続レビュー](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)

## 要約

ブザービーターは、局面の勝敗評価（BaseOutcome）とは別に、終局へ近づく度合い（Endability・終局圧力・期待残り手数）を数値にする参照AIです。本書の v1 は、数値を作る純粋関数、探索で証拠を集めて着手する v0、5件の Pure/Reference、対局と指標の計算、Terminal Dashboard を定めます。カタツムリ（#344）との実測と、League GUI（#323）への組み込みは、接続口だけを用意した状態です（[未着の依存先](#未着の依存先)）。

## 目的と非目標

- 目的（#405）: 候補手の後の局面 s' について、終局までの近さを `TerminationUrgency` として評価し、勝敗評価と加重和で合わせる。
- 目的（#405）: 終局が早まったかを、対局手数の平均の比較で判定する部品を用意する。
- 非目標（#405）: 勝率の最大化。ブザービーターは勝敗の重みを下げる設計であり、既定の SANE 以外では負けを早める手を選び得ます。
- 非目標（#405）: 学習モデル（remaining-plies head、multi-horizon head、hazard）。v1 は学習を追加しません（#405 の実装順 8〜10）。

## 終了理由（TerminalReason）

Issue #405 の「terminal reason taxonomy」に対応します。ルール上の終了と探索の打切りを区別します（#405）。

| 値 | 意味 | ルール上の終了か |
| --- | --- | --- |
| `Ongoing` | 終了していない | いいえ |
| `Checkmate` | 詰み | はい |
| `NoLegalMoves` | 合法手が無い | はい |
| `Repetition` | 千日手または連続王手の反則 | はい |
| `SearchCutoff` | 探索の打切り | いいえ（実際の終局ではない） |

`classify_terminal_reason` は canonical core の `TerminalPositionStatus` と `RepetitionStatus` から写します（#405）。終局判定は Core を使い、独自の判定を作りません（#217）。

## 評価式

Issue #405 の式を v1 の既定で次のとおり実装します。

```
Endability = (密度 + 強制応手の割合 + (1 - 平均手数 / H)) / 3        （#405）
期待残り手数 = 終局が見つかった時は平均手数、見つからない時は H      （#405）
終局圧力 = alpha * 密度 - beta * (期待残り手数 / H)                    （#405）
```

- 密度は `P_terminal_within_H` の代理値で、探索した節点のうち H 手以内に終局が見つかった割合です（#405）。
- 終局圧力は [-1, 1] に収まります（#405）。
- `FinalScore(a) = outcome_weight * BaseOutcome(a) + termination_weight * TerminationUrgency(a)` を `select_termination_candidate` が実装します（#405）。

## プリセット

| プリセット | 勝敗の重み | 終局性の重み | Outcome Floor | 理由（既定） |
| --- | --- | --- | --- | --- |
| SANE | 1 | 1 | あり | 勝敗を第一にしつつ、近い評価なら終局へ寄せるため（#405） |
| BALANCED | 1 | 1 | なし | 勝敗と終局性を等しく加重するため（#405） |
| END_IT | 0.25 | 1 | なし | 終局性を強く見つつ、勝敗を完全には捨てないため。実測前の提案（#405） |
| PURE_END_GAME | 0 | 1 | なし | 勝敗を見ない参照用。Issue #405 の定義どおり（#405） |

Outcome Floor は、基準評価が最善から `floor_epsilon_cp` 以内の候補だけに絞ってから、終局圧力が最大のものを選ぶ規則です（#405）。

## 既定値（TerminationConfig）

既定値は実測前の提案です。仮の値ではなく、下表の理由で決めています。実測後に設定で差し替えます（#405）。

| フィールド | 既定 | 理由 |
| --- | --- | --- |
| `horizon_ply` | 32 | Issue #405 の Termination Horizon の最大値（#405） |
| `alpha` | 1.0 | 密度と終局圧力の係数を等しくする初期値。実測の根拠はまだ無い（#405） |
| `beta` | 1.0 | 期待残り手数の係数を等しくする初期値。実測の根拠はまだ無い（#405） |
| `floor_epsilon_cp` | 50 | 基準評価の差が小さい候補を同等とみなす提案値（#405） |
| `base_cp_scale` | 1000 | 基準評価を [-1, 1] に正規化する提案値（#405） |

数値の閾値（Buzzer vs Snail で「早まった」と言える差）は、実測後に定義します（#405）。

## 探索ベース v0（termination_search）

候補手の後の局面から全合法手を読み、詰み・合法手なし・千日手を Core で判定します（#405、#217）。

| 項目 | 採った仕様 | 理由と退けた案 |
| --- | --- | --- |
| 深さ | 反復深化で、予算内に読み切れた最も深い段を使う。既定は深さ 2、節点予算 20000（全段の合計） | 予算で途中打切りにすると合法手の順で密度が偏るため退けた（#405） |
| 打切り | `truncated` と記録し、終局に数えない | ルール上の終了と区別するため（#405） |
| `P(T<=H)` | 一様ランダムな応手を仮定した終局確率。読み切った深さより先は null（確率が既に 1 の場合を除く） | 節点割合は確率ではないため退けた。未読の手数の外挿は根拠が無いため退けた。節点割合は `terminal_density` として別に持つ（#405） |
| 強制応手 | 王手または駒取りの応手 | 成りや利きまで含める案は、判定の根拠が薄いため退けた（#405） |
| 勝敗評価 | `OutcomeEvaluator` で差し替える。既定は駒割り | 学習を追加しない方針のため（#405）。即時の終局と、次の1手で詰まされる手は ±30000 で上書きし、SANE の Outcome Floor が自滅を除けるようにする（#405） |
| 同点 | 勝敗を見る preset は勝敗評価、次に Endability。PURE は Endability だけ | 合法手の順のままだと、終局が見つからない局面で悪手が選ばれるため（#405） |
| TerminationProgress | `Endability(後) - Endability(前)` | Issue #405 の定義どおり（#405） |

自滅の警告と Outcome Floor の抑制は、深さ 1 以上を読み切った場合だけ働きます（#405）。

## Pure/Reference（termination_reference）

分析器・プリセット・勝敗評価を使わず、探索の事実だけで値を出します（#317、#405）。`register_termination_references` が family `buzzer_beater` として競技個体 Registry へ登録します。

| 機械名 | 値 |
| --- | --- |
| `pure_termination_probability_v1` | 読み切った深さ以内の終局確率（#405） |
| `pure_remaining_plies_min_v1` | `1 - 最短終局手数 / (H + 1)`。見つからなければ 0（#405） |
| `pure_terminal_density_v1` | 終局節点の割合（#405） |
| `pure_endability_v1` | 上記の Endability 式（#405） |
| `pure_buzzer_beater_v1` | alpha = beta = 1 の終局圧力。勝敗の重みは 0（#405） |

## 対局と指標（termination_benchmark）

- 対局者は `TerminationPlayer`（局面列から合法手を返す関数）です。カタツムリ（#344）などはここへ接続します（#405）。
- `run_termination_benchmark` は、開始局面ごとに先後を入れ替え、「候補 対 相手」と「基準 対 相手」を指します。勝率だけでなく、平均・中央値手数、16/32手以内の終局率、敗率、引分け率、自滅率、即終局の逃し、打切り局数を出します（#405）。
- 手数上限で打切った対局は、上限手数を下限値として平均に含めます。除外すると長い対局が落ちて短く偏るため、除外案は退けました（#405）。
- ルール上の終了で終わった対局だけ、各局面の実際の残り手数を記録します（#405）。

## Terminal Dashboard

`termination_dashboard_json` が #405 の項目（Endability、期待残り手数、P(T<=4/8/16/32)、予測終局種別、終局密度、TerminationProgress、勝敗と終局性の重み、自滅警告、実際の残り手数）を出します。`termination_dashboard_html` は単独で開ける表です。League GUI への組み込みは #323 の接続部分です（#405）。

## 純粋関数の一覧

| 関数 | 役割 | 実装 |
| --- | --- | --- |
| `is_rule_terminal` | ルール上の終了かを判定する | `termination.hpp`（#405） |
| `classify_terminal_reason` | Core の終局事実を終了理由へ写す | `termination.hpp`（#405、#217） |
| `preset_weights` | プリセットの重みを返す | `termination.hpp`（#405） |
| `validate_termination_config` | 設定の範囲を検査する | `termination.hpp`（#405） |
| `TerminationAnalyzer::analyze` | 探索の証拠から Endability・期待残り手数・終局圧力を作る | `termination.hpp`（#405） |
| `select_termination_candidate` | プリセットに従って候補の添字を選ぶ | `termination.hpp`（#405） |
| `summarize_game_lengths` | 対局手数の平均と中央値を求める | `termination.hpp`（#405） |
| `is_earlier_termination` | 候補側が基準側より平均手数で厳密に短いかを判定する | `termination.hpp`（#405） |
| `make_remaining_plies_records` | 終局した対局から各局面の実際の残り手数を作る（探索打切りは拒否） | `termination.hpp`（#405） |

試験は `tests/termination_test.cpp`（`kadoka_termination_test`）と `tests/termination_search_test.cpp`（`kadoka_termination_search_test`）で、ctest に登録します（#405）。

## 受け入れ条件の達成状況（Issue #405）

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| terminal reason taxonomy | 達成 | `TerminalReason`（#405） |
| TerminationAnalyzer | 達成 | `TerminationAnalyzer`（#405） |
| Endability | 達成 | 式は上記（#405） |
| terminal depth/density | 達成 | `SearchTerminationEvidence`（#405） |
| SANE preset | 達成 | `preset_weights`（#405） |
| PURE_END_GAME preset | 達成 | `preset_weights`（#405） |
| Outcome Floor | 達成 | `select_termination_candidate`（#405） |
| remaining plies telemetry | 達成 | `play_termination_game` が記録する（#405） |
| Avg/Median game length metrics | 達成 | `run_termination_benchmark`（#405） |
| Buzzer vs Snail benchmark | 実行系は達成、実測は未 | 相手は接続口。カタツムリ（#344）が main に無い（#405） |
| Pure/Reference | 達成 | `termination_reference`（#317、#405） |
| Buzzer Dashboard | データと単独 HTML は達成、GUI 組み込みは未 | #323（#405） |

## 未着の依存先

main に無い依存は、ここに明記します（#405）。

- カタツムリ（#344）の対局者。`TerminationPlayer` へ接続して Buzzer vs Snail を実測します（#405）。
- League GUI（#323）。`termination_dashboard_json` を描画します（#405）。
- 学習した勝敗評価（`OutcomeEvaluator`）と、remaining-plies head などの学習モデル（#405 の実装順 8〜10、非目標）。

## 仕様不足（推測せず未決のまま残す）

以下は Issue #405 の本文から読み取れないため、推測で決めていません。

- 仕様不足（#405）: `P_terminal_within_H` の正確な定義。式の終局圧力は探索の節点割合を代理値にし、表示の `P(T<=H)` は一様ランダム応手の確率にした。実戦の方策での確率は未定義。
- 仕様不足（#405）: Endability の 3 成分（密度・強制応手・終局の早さ）の重み。v1 は均等平均としたが、根拠は未確認。
- 仕様不足（#405）: 「早まった」と判定する差の閾値。v1 は厳密な大小比較のみ。
- 仕様不足（#405）: SANE の Outcome Floor の `epsilon` の値の根拠。v1 は提案値 50 cp（単位は cp と定義する）。
- 仕様不足（#405）: END_IT の勝敗の重み 0.25 の根拠。v1 は提案値。

## 変更の記録

- 2026-12-25（#405）: 既存枝 `claude/ai-issue-405-cont-i405`（終局性部品・残り手数記録・早まり判定）を取り込み、本書を追加した。
- 2026-12-28（#405）: 探索ベース v0、Pure/Reference、対局と指標、Terminal Dashboard を追加した。
