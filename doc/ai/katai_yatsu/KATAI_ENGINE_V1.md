# かたいやつ Engine（1局対局の核）v1

- 目的: 公式AI「かたいやつ」が、局面から合法手を選び、終局まで1局を通して進められる純粋ロジックを定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。Risk Search の危険度変換（adapter）は実装済みです。USI 統合・AI Package 化・league 登録・Katai 専用 Fusion・対局への Risk 接続は未完了です。
- 最終確認日: 2026-12-23
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は、危険な手を除外し、投了せずに指し続けるAIです。本 v1 では、悪手評価器（`BadMoveEvaluator`）で合法手ごとの危険度を求め、安全手を選び、1手ずつ局面を進めて終局まで対局する核を定めます。選択は [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md) の `choose_katai_move` を使います。対局の進行は `play_katai_game` が担います。乱数は合法手の列順のシャッフルにだけ使い、seed は対局記録に保存します。閾値は仮値から始め、リーグ集計による更新関数で自動調整します。

## 処理順（1手あたり）

1. 終局判定（`adjudicate_terminal_position`）。詰みなら手番側の負けで対局を終える。合法手無しで王手でない場合は勝者を作らず引き分けとする。
1. 合法手を生成する（`generate_legal_moves`）。
1. tie-break seed があれば、合法手の列順を seed で決定的にシャッフルする。無ければ生成順のまま使う。
1. `choose_katai_move` で安全手を選ぶ（評価 → 安全集合 → 最小 badness。全危険なら least-bad）。候補が信頼度の下限で尽きた場合は、下限を 0 にして選び直し、回数を記録する。
1. 手を適用し、千日手を判定する（`adjudicate_repetition`）。連続王手の千日手は反則側の負けとする。
1. 最大手数に達したら引き分けとして終える。

**未接続（後続）**: 対局の手選択への Risk 接続（`BadMoveScore.risk` の供給）、Katai 専用 Score Fusion（#199）、normal value の tie-break。対局の選択は今も `BadMoveEvaluator` の `badness` をそのまま使います。Risk の変換部品は後述の Risk Search 接続（v1）に定めます。

## 方針の決定（主担当の承認対象）

| 論点           | 決定                                                                                     | 理由と退けた案                                                 |
| ------------ | -------------------------------------------------------------------------------------- | ------------------------------------------------------- |
| 処理順          | 上の 1〜6 の順                                                                              | Issue 本文の基本パイプラインに従う。v3 の「勝機検証」段は #379 の後続で扱う           |
| 目的           | 危険手の除外を主とし、投了しない。全危険時は least-bad                                                       | Issue 原則に従う。勝ち切り（win conversion）は今回入れない                 |
| Fusion の採用先  | 今回は未採用。`badness` を直接使う                                                                 | 汎用 SCORE_FUSION_V1 は Katai 用の重みを持たない。Katai 専用は #199 で作る |
| #15 との依存順    | 参照評価器 `RuleBasedBadMoveEvaluator` を接続し、学習 Evaluator は `BadMoveEvaluator` I/F で後から差し替える | #15 の学習器を待つと 1局の核が進まない                                  |
| seed の用途と保存先 | 合法手の列順の決定的シャッフルにだけ使う。`KataiGameRecord::tie_break_seed` に保存する                           | 評価値の乱数化は避ける（再現性）。manifest への保存は AI Package 化で行う         |
| 信頼度の扱い       | 信頼度の下限で候補が無くなった場合、下限を 0 にして再選択し、その回数を記録する                                              | 投了せず指し続けるため。記録により後で評価器の信頼度を点検できる                        |
| 千日手          | `adjudicate_repetition` の結果を用いる（連続王手は反則側の負け）                                           | 既存の終局判定の規則に合わせる                                         |
| 最大手数         | 既定 256 手。到達したら引き分け                                                                     | 無限対局を防ぐ安全側の既定値。入玉宣言・500手インペースは runtime 規則の統合で扱う（後続）     |

## Risk Search 接続（v1）

- 目的: 応手ごとの効用（高いほど良い）を既存の `RiskSearchStrategy`（最悪・CVaR）で集約し、`BadMoveScore.risk`（高いほど危険）へ明示的に変換する。
- 処理: `risk_from_replies` が応手の効用を検査し、戦略で集約し、`utility_to_risk` で `risk = (best - 効用) / (best - worst)` を求めて `[0, 1]` に収める。
- 範囲: 効用の上限（`best`）と下限（`worst`）は呼び出し側が与える。符号反転と正規化は暗黙に行わず、この変換だけで行う（[BadMoveEvaluator v1 の接続境界](BAD_MOVE_EVALUATOR_V1.md) に従う）。
- 効用が範囲外（浮動小数の誤差 1e-12 は許す）、非有限、`best` が `worst` 以下の場合は `std::invalid_argument` で拒否する。応手が無い場合は危険度を作らず `nullopt` を返す。
- 未決: 範囲の具体値（実測後に定める）と、対局の評価器へ Risk を載せる評価器の組み立ては後続。Katai 専用の Fusion（#199）は未実装のまま。

## 閾値の自動調整

- 閾値: `SafetySelectionConfig::unsafe_threshold`（badness がこの値未満なら安全）と `min_confidence`。初期値 0.5 は実測前の仮値で、Issue #200 の採用条件に従い実測後に置き換えます。
- 更新関数 `update_katai_thresholds` は、リーグ対局の集計（対局数・敗局数・判断数・least-bad の判断数）を受け取り、閾値を 1 ステップだけ動かします。
  - 敗率が上限を超えたら閾値を下げる（厳しくする。安全側を優先する）。
  - それ以外で least-bad 率が上限を超えたら閾値を上げる（安全手を増やす）。
  - 結果は `[min, max]` に収める。対局数または判断数が 0 なら変えない。
- 方針の値（ステップ幅、上下限、率の上限）は `KataiTuningPolicy` の既定値で、仮値です。Issue #201 の防御性能の基準で実測して定義します。リーグを繰り返すと、この関数で値が更新されます。

## I/F

- `play_katai_game(start, evaluator, options)`: 開始局面から1局を終局まで進め、`KataiGameRecord`（手順、終局の結果と理由、判断数、least-bad 数、信頼度の再選択数、seed）を返す。
- `update_katai_thresholds(current, summary, policy)`: 閾値の1ステップ更新。入力の不正は `std::invalid_argument`。

## 非対象

- USI 統合、AI Package / manifest 化、Model Hub metadata、league participant 登録（後続。Issue #200 の未完了節）
- time-control / cancellation、Risk Search 接続、Katai 専用 Fusion、normal value の tie-break
- 入玉宣言・500手インペース・持将棋の規則（runtime の対局規則は後続で統合）

## テスト

`tests/katai_game_test.cpp`（CTest 名 `katai_game_test`）で次を検証します。

- 詰みの局面は手を指さずに終わり、勝者が正しい。
- 平手から固定 seed で最大手数まで進み、全手が合法で、同じ入力で同じ手順になる。
- seed を変えると同点の手の選ばれ方が変わり、seed を外すと生成順になる。
- 全手が危険なら least-bad を指し続け、判断数と least-bad 数が一致する。
- 信頼度が全候補で不足すると再選択し、その回数を記録する。
- 閾値の更新は、敗率が高いと下がり、least-bad 率が高いと上がり、範囲に収まる。不正な入力は拒否する。

`tests/katai_risk_test.cpp`（CTest 名 `katai_risk_test`）で、Risk の変換（最悪・CVaR・端の値・誤差の吸収）、応手が無い場合の `nullopt`、不正な範囲と値の拒否を検証します。

## Issue #200 の完了条件の照合（残り）

- 目的: #200 の完了条件のうち、どこまで済んでいて何が残るかを示します。
- 状態: 1局の核・安全手選択・least-bad・Risk 変換は実装とテストが揃っています。残りは下表の通りです。

| 完了条件 | 状態 | 根拠・残りの理由 |
| --- | --- | --- |
| 1局通して対局可能 | 済（純粋ロジック） | `play_katai_game`、`katai_game_test` で終局まで検証。USI からの対局は未統合 |
| #15 evaluator接続 | 済 | `BadMoveEvaluator` I/F（main 済）を `choose_katai_move` が使う。参照評価器を接続 |
| least-bad fallback | 済 | 全候補危険時は least-bad を選び `KataiChoice::least_bad` を立てる。`katai_engine_test` で検証 |
| RiskSearchStrategy接続 | 部分 | `risk_from_replies` の変換は済。対局の手選択へ供給する評価器は未接続（仕様不足 #200 参照） |
| Score Fusion接続 | 未 | Katai 専用 Fusion は #199 に依存し、#199 が未実装（仕様不足 #200 参照） |
| USI統合 | 未 | time-control・cancellation・対局の Risk 接続の仕様が未定（仕様不足 #200 参照） |
| AI Package化 | 未 | manifest の項目と保存先が未定（仕様不足 #200 参照） |
| league participant化 | 未 | AI Package（manifest）に依存（仕様不足 #200 参照） |
| deterministic smoke test | 部分 | 固定 seed の終局、seed による tie-break 変化、全危険時の least-bad を検証。強制勝ち・唯一応手・異常・中断の fixture は未作成 |
| doc | 済 | 本書（KATAI_ENGINE_V1.md）と目次の登録 |

## 仕様不足（#200）

次の項目は、依存先が未実装か仕様が未定のため実装していません。推測で数値や形式を入れていません。

- **Risk の範囲と評価器の接続（#200、実測後に定める）**: `best_utility` と `worst_utility` の具体値、および応手ごとの効用を出す評価器が未定です。対局の手選択へ Risk を載せるには、この2点が必要です。
- **Katai 専用 Score Fusion（#199）**: #199 が未実装です。汎用の SCORE_FUSION_V1 を使うか、Katai 専用にするかは #199 の仕様で決めます。
- **USI 統合（#200、#498）**: time-control と cancellation の扱い、対局中の中断時の戻り値が未定です。#498 の設計レビューの後に定めます。
- **AI Package / manifest（#200）**: manifest に保存する項目（evaluator・risk・fusion 設定、seed、version）の一覧と保存先が未定です。
- **league participant 登録（#200、#498）**: AI Package に依存するため、manifest の仕様が決まった後に行います。
- **deterministic smoke fixture（#200）**: 強制勝ち・唯一応手・異常・中断の局面は、実測で確かめた SFEN が必要です。未確認の SFEN を書かないため、作成は後続とします。

## 関連

- [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- [着手選択器（Move Selector）v1](../../training/MOVE_SELECTOR_V1.md)
- [RiskSearchStrategy v1](../../training/RISK_SEARCH_STRATEGY_V1.md)

## 承認

- 承認: 主担当 / 承認日: 2026-12-23
