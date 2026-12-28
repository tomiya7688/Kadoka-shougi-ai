# AI パッケージ推論停止方針

- 目的: 探索や推論のループを止める条件（時間・推論回数・確信度）を、純粋な関数と値だけで表す停止方針の仕様を定めます。
- 状態: 新規（実装済み。CMake に登録済みで、CTest で実行します。取消は未実装で、依存先 #498・#518 の後に扱います）
- 最終確認日: 2026-12-28

## 要約

推論停止方針は、探索や推論ループを止めるかどうかを判定する部品です。モデルではありません。3種類の停止条件（時間、推論回数、確信度）を独立に有効化し、判定ごとに結合して1つの結論を返します。

結論は `StopDecision` で表します。停止する場合は、停止理由の種別（`StopKind`）と人が読める理由を持ちます。複数の条件が同時に成立した場合は、時間、推論回数、確信度の順に固定の優先順位で選びます。

時計は関数オブジェクト（`MillisecondClock`）として注入するため、テストは決定的に動きます。設定は `kadoka.inference_stop_policy` 版1のJSONへ直列化でき、未知の版数と未知の項目は拒否します。

## 目的と範囲

- 対象: `ai_package` の純粋な停止判定、設定の検査、直列化と解析です。
- 対象外: 探索エンジンへの接続、キャンセル（外部からの中断要求）、実際の推論の実行です。これらは呼び出し側の責務とします。
- 既存の時間の語彙（`runtime/include/kadoka/runtime/match_clock.hpp` の `main_time` と `byoyomi`）は参照のみで、変更しません。本方針の時間は、推論1回または探索全体の予算であり、対局時計の持ち時間とは別の概念です。

## 停止条件

| 種別     | 設定                               | 成立条件               |
| ------ | -------------------------------- | ------------------ |
| 時間（予算） | `budget_ms`、`margin_ms`          | 開始からの経過 + 余裕 >= 予算 |
| 時間（期限） | `deadline_ms`、`margin_ms`        | 時計の現在値 + 余裕 >= 期限  |
| 推論回数   | `max_inferences`                 | 観測された推論回数 >= 上限    |
| 確信度    | `threshold`、`consecutive_checks` | 閾値以上の確信度が必要回数だけ連続  |

- 時間の予算と期限は同時に指定できません。どちらか一方を指定します。
- 余裕は停止を早めるための値です。予算指定では余裕が予算を超えてはいけません。
- 開始時刻は、時間判定器の生成時に時計を1回読んだ値です。
- 時計が開始時刻より戻った場合は、経過を0とみなします。

## 判定の流れ

1. 呼び出し側は `StopObservation`（推論回数と、任意の確信度）を渡します。
2. `InferenceStopPolicy` は有効な3種類すべてを評価します。早期に返さないのは、確信度の連続回数を正しく更新するためです。
3. `combine_stop_decisions` が、時間、推論回数、確信度の順で最初に停止する判定を選びます。
4. 全条件が続行なら、続行の判定を返します。

## 不正入力の扱い

不正な入力は、例外 `InferenceStopPolicyError` で拒否します。この例外は `std::invalid_argument` を継承し、`code()` で失敗コード、`field()` で原因の項目名を取り出せます。

| 失敗コード                       | 条件                                                                |
| --------------------------- | ----------------------------------------------------------------- |
| `NegativeBudget`            | 予算が負                                                              |
| `NegativeMargin`            | 余裕が負                                                              |
| `MarginExceedsBudget`       | 予算指定で余裕が予算を超える                                                    |
| `BudgetAndDeadlineConflict` | 予算と期限を同時に指定                                                       |
| `MissingTimeLimit`          | 時間停止が有効なのに予算も期限も無い                                                |
| `ZeroInferenceLimit`        | 推論回数の上限が0                                                         |
| `NaNConfidence`             | 観測された確信度がNaN（状態は変えない）                                             |
| `ConfidenceOutOfRange`      | 観測された確信度が0から1の範囲外（状態は変えない）                                        |
| `InvalidThreshold`          | 閾値がNaNまたは0から1の範囲外                                                 |
| `ZeroConsecutiveChecks`     | 連続回数が0                                                            |
| `NoStopKindEnabled`         | 3種類すべてが無効                                                         |
| `NullClock`                 | 時間停止が有効なのに時計が空                                                    |
| `MalformedJson`             | JSON の構文が不正（整数部に先頭0を付けた `01` や `-01` を含む）、オブジェクト内のキーが重複、入れ子が8を超える |
| `InputTooLarge`             | 解析する JSON 文字列が 1 MiB（1048576 バイト）を超える。構文を読む前に拒否する                 |

確信度が渡されない判定は、エラーにせず連続を途切れさせます。

## 直列化の形式

- schema は `kadoka.inference_stop_policy`、version は `1` です。
- 有効な条件だけを `time`、`inference`、`confidence` の順に書きます。
- 閾値は往復で同じ値に戻る最短の表記で書きます。
- 解析は次の順に検査します。入力が 1 MiB 以下かを確かめ、構文を読み、schema を確かめ、version を確かめ、既知の項目だけを型つきで読み、最後に値を検査します。入力が 1 MiB を超えれば、読む前に `InputTooLarge` で拒否します。version が1以外なら、中身を読む前に `UnsupportedVersion` で拒否します。
- オブジェクト内のキーの重複は、キーの集合（`std::set`）で検査します。キーが多い入力でも、検査の計算量は O(n log n) です。
- 未知の項目は `UnknownField` で拒否します。黙って無視すると、設定の書き間違いを見逃すためです。
- 入れ子の深さは8までです。配列は使いません。

例（予算1000ms・余裕50ms・上限100回・閾値0.9・連続3回）:

```json
{"schema":"kadoka.inference_stop_policy","version":1,"time":{"budget_ms":1000,"margin_ms":50},"inference":{"max_inferences":100},"confidence":{"threshold":0.9,"consecutive_checks":3}}
```

## 実装の配置

| ファイル                                                             | 役割                               |
| ---------------------------------------------------------------- | -------------------------------- |
| `ai_package/include/kadoka/ai_package/inference_stop_policy.hpp` | 公開の型と関数の宣言                       |
| `ai_package/src/inference_stop_policy.cpp`                       | 実装（判定、検査、直列化、解析）                 |
| `tests/ai_package_inference_stop_policy_test.cpp`                | 検査群（時間の境界、確信度の連続性、優先順位、不正入力、直列化） |

テストは、次のように依存するソースだけをリンクして単独で実行できます。JSON の検査に `common/json` のヘッダを使うため、その include も必要です（ヘッダのみのライブラリで、ソースのリンクは不要です）。

```text
g++ -std=c++20 -Wall -Wextra -Werror -I ai_package/include -I common/json/include \
    tests/ai_package_inference_stop_policy_test.cpp \
    ai_package/src/inference_stop_policy.cpp -o inference_stop_policy_test
```

## 完了条件（Issue #56）の判定

Issue #56 の「停止条件を共通化する」という目的に対し、次のように対応します。

| 完了条件 | 判定 | 根拠 |
| --- | --- | --- |
| 3 modes | 済 | 停止条件の対応は、time（時間の予算・期限）、con（確信度の連続による収束）、inf（推論回数の上限。implementation-limit の inf モード）です。`TimeStopEvaluator`、`ConfidenceStopEvaluator`、`InferenceCountStopEvaluator` が対応します。 |
| cancellation | 未実装 | 依存先の #498（時間と取消の契約）と #518（専門AIの adapter が取消の確認を実装すること）の後に扱います。下の「取消の依存」を参照してください。 |
| tests | 済 | `tests/ai_package_inference_stop_policy_test.cpp` が 115 件の検査を実行し、終了コード 0 です（`taskset -c 0`、`-j1` で確認）。 |

### 取消の依存

- 本方針の `StopKind` に取消は追加しません。取消は呼び出し側の責務で、対象外とした方針（上の「目的と範囲」）を変えません。
- #498 の本文は、`SearchResult` へ `cancel` を勝手に追加しないことと、共通の変更は別 Issue で承認することを定めています。取消の契約の型名は、#498 の承認まで未定です。
- 取消の設計案（協調的な取消）は、#443 の作業枝に記録があります（`doc/specifications/MERRY_SLIME_EXPERT_RUN_V1.md` の取消の選択。`ExpertShare` に取消の合図フィールドを追加する案）。この案は main にまだ入っておらず、採用は #498 の契約と #518 の adapter の後です。
- 依存先 Issue は、本 Issue から作りません。契約の型名が決まった時点で、この節を更新します。

## 未解決事項

- CMake への登録（ライブラリとテスト）は済んでいます。
- 取消（cancellation）は未実装です。依存先は #498（契約）と #518（adapter の確認）です。
- 探索エンジンへの接続方法は、探索側の設計と合わせて決めます。
