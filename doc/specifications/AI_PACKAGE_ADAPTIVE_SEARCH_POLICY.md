# AI パッケージ適応探索方針

- 目的: 探索の停止モード（time・con・inf）と、収束の判定を、純粋な値と判定器として定めます。
- 状態: 一部実装（停止モードの検査、収束判定、time・con・infの停止判定を実装。Hybrid評価器と ConfidenceScorer の adapter は [Hybrid 評価と探索観測](AI_PACKAGE_HYBRID_EVALUATION.md) で実装済み。Engine 接続のうち `SearchLimits` への変換は実装済みです。探索の反復結果の取り出しは未実装です）
- 最終確認日: 2026-12-26

## 要約

適応探索方針は、探索をどの条件で止めるかを明示的に表す部品です。停止モードは3種類です。

- `time`: 時間上限を必ず守ります。収束が成立すれば、上限の前に早期終了できます。
- `con`（収束）: 時間上限を持たず、収束が連続して成立した時だけ止めます。
- `inf`（フル探索）: 既定の値です。収束・確信度・時間では止めません。終了は探索の範囲を読み切ったことによります。

`inf` を「時間無制限」や「確信度が十分になるまで」とは扱いません。`con` とも別物です。

収束は、最善手が変わらず、評価値の変動が上限以下で、確信度が下限以上である状態が、設定した回数だけ連続した時に成立します。確信度と収束は同じ意味ではありません。確信度は現在の判断の確からしさ、収束は反復探索が安定して終えられるかを表します。

本仕様は `ai_package` の純粋な判定だけを扱います。探索エンジン、対局時計、学習器への接続は対象外です。

## 実装の配置

| ファイル | 役割 |
| --- | --- |
| `ai_package/include/kadoka/ai_package/adaptive_search_policy.hpp` | 公開の型と関数の宣言 |
| `ai_package/src/adaptive_search_policy.cpp` | 実装（検査、収束判定、停止判定） |
| `tests/ai_package_adaptive_search_policy_test.cpp` | 検査群（モードの組み合わせ、収束の連続性、infが止まらないこと、timeの境界） |

CMake の target は `ai_package_adaptive_search_policy_test` で、CTest に登録しています。時間の判定には既存の `TimeStopEvaluator`（`inference_stop_policy.hpp`）を使います。

## 停止モード

| モード | 時間上限 | 停止条件 | 既定 |
| --- | --- | --- | --- |
| `time` | 必須（正の値） | 時間上限の成立、または収束の成立（早期終了） | 否 |
| `con` | 不可 | 収束の成立 | 否 |
| `inf` | 不可 | なし（探索の終了は呼び出し側に任せる） | はい |

- `inf` でノード上限・深さ上限を指定すると拒否します。`inf` の意味を壊すためです。
- `time` と `con` では、ノード上限・深さ上限を指定できます。探索を止める処理は呼び出し側の責務です。
- 時間上限が成立し、同時に収束も成立した場合は、停止理由を `time_limit` とします。
- 一度停止したら、以後は同じ停止理由を返し、判定器の状態を更新しません。

## 収束の条件

収束の条件は `ConvergenceConfig` で与えます。

| 項目 | 意味 | 制約 |
| --- | --- | --- |
| `min_confidence` | 確信度の下限 | 0以上1以下、NaN不可 |
| `max_score_delta_cp` | 直前の反復との評価値の差の上限（センチポーン） | 0以上 |
| `stable_iterations` | 条件を連続して満たす必要回数 | 1以上 |

- 固定の既定値はAI本体に埋め込みません。値は呼び出し側が与え、省略した設定は検査で拒否されます。値は実測後に定めます。
- 初回の反復は比較対象が無いため、安定とみなしません。
- 最善手が変わった、評価値の差が上限を超えた、確信度が下限未満または無い、のいずれかで安定回数は0に戻ります。
- 評価値の差がちょうど上限の場合は、安定とみなします。
- 確信度が NaN または範囲外の観測は、例外にして状態を変えません。

## Engine 向けの制限への変換

`to_engine_search_limits(policy, clock_limits)` は、停止モードを明示した方針を `Engine::search` の既存 `SearchLimits` へ落とします。`clock_limits` には `MatchClock::effective_search_limits(色, SearchLimits{})` の結果を渡します。

| モード | 時間上限 | ノード上限・深さ上限 |
| --- | --- | --- |
| `time` | 方針の時間上限と対局時計の残り時間のうち短い方 | 方針の値をそのまま写す |
| `con` | 空（対局時計は runtime が裁定する） | 方針の値をそのまま写す |
| `inf` | 空 | 空 |

- 空の制限は、`inf` では停止条件になりません。探索範囲の読み切りに任せることを表します。
- 対局時計の時間切れ裁定は既存 runtime の責務のままです。`con` と `inf` の探索へ時間上限として渡さないため、時間で止まる経路は `time` だけになります。
- 方針が不正なら、検査と同じ `AdaptiveSearchPolicyError` を投げます。

## 判定の流れ

1. 呼び出し側は、反復ごとに `ConvergenceObservation`（最善手、評価値、任意の確信度）を渡します。
2. `inf` は観測を読まず、常に続行を返します。
3. `time` と `con` は、収束判定器へ観測を渡します。`time` では、さらに時間上限の判定を行います。
4. 時間上限が成立していれば `time_limit`、収束していれば `converged` を返します。どちらも無ければ `none` です。

## 失敗コード

不正な入力は `AdaptiveSearchPolicyError` で拒否します。この例外は `std::invalid_argument` を継承し、`code()` で失敗コード、`field()` で原因の項目名を取り出せます。

| 失敗コード | 条件 |
| --- | --- |
| `MissingTimeLimit` | `time` で時間上限が無い |
| `NonPositiveTimeLimit` | `time` で時間上限が0以下 |
| `TimeLimitNotAllowed` | `con` または `inf` で時間上限を指定 |
| `NodeOrDepthLimitInFull` | `inf` でノード上限または深さ上限を指定 |
| `InvalidMinConfidence` | 確信度の下限がNaNまたは範囲外 |
| `NegativeScoreDelta` | 評価値の変動の上限が負 |
| `ZeroStableIterations` | 連続回数が0 |
| `InvalidConfidence` | 観測の確信度がNaNまたは範囲外（状態は変えない） |
| `NullClock` | `time` で時計が空 |

## 未実装（依存）

次の部分は依存先が必要なため、本仕様の範囲外です。

- Hybrid 評価器の学習評価の供給: 学習済み評価器が必要です。境界（`HybridEvaluator`）は [Hybrid 評価と探索観測](AI_PACKAGE_HYBRID_EVALUATION.md) で実装済みです。
- ConfidenceScorer への接続（探索の反復結果から観測を作る処理）: adapter 本体は実装済みです。探索の反復結果の取り出しが必要です。
- Engine 接続（`SearchLimits` への変換、対局時計 `MatchClock` との整合）: 探索エンジンの変更が必要です。
- 構造化された診断（停止理由、完了深さ、ノード数、経過時間、手作り評価・学習評価・融合後の評価値の内訳）: 探索エンジンの計測と合わせて実装します。
- 学習評価と手作り評価の不一致（disagreement）の記録: 学習パイプラインの接続が必要です。
