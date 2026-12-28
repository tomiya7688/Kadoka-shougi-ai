# 探索の取消契約 v1

- 状態: 下書き（未承認。共通型の変更を含むため、主担当の承認が必要です）
- 目的: 探索の取消について、型・伝播・確認方法を定めます（Issue #498。賢者メリースライム #443 が依存します）。
- 最終確認日: 2026-12-28
- 関連: [全公式AIの実装接続仕様](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)、[探索要求 Search Request v1](SEARCH_REQUEST_V1.md)

> 要約: 呼び出し側は探索ごとに `CancelSource` を作り、その `CancelToken` を `SearchRequest::cancel` で渡します。対応する Engine は `cancel_aware()` が true で、探索の区切りごとに `cancel_requested()` を確認し、合法な手を返して止まります。

## 型

定義は `engine/include/kadoka/cancellation.hpp` です。

| 型・メンバ                    | 内容                                                 |
| ----------------------------- | ---------------------------------------------------- |
| `CancelSource`                | 取消を出す側です。`request_cancel()` と `token()` を持ちます。 |
| `CancelToken`                 | 読み取り専用の値です。`cancel_requested()` で確認します。   |
| `SearchRequest::cancel`       | この探索の token です。省略時は取り消されません。          |
| `Engine::cancel_aware()`      | token を確認する実装だけが true を返します。既定は false です。 |

`SearchResult` と `SearchLimits` は変えません。

## 伝播

- 統括側は、受け取った token から専門家ごとに子を作ります（`CancelSource child(request.cancel)`）。子の token を専門家の `SearchRequest` へ入れます。
- 親を取り消すと、すべての子と孫が取り消されます。子を取り消しても、親と兄弟は取り消されません。専門家の時間切れは、子だけを取り消します。
- 取消は一方向です。解除はありません。次の探索には新しい `CancelSource` を使います。
- token は状態を共有所有します。発行元が先に破棄されても安全に読めます。

## 確認方法と停止後の結果

`cancel_aware()` が true の Engine は、次を守ります。

1. `search(const SearchRequest&)` で、探索の区切り（試行、rollout の各手、根の手、反復深化の深さなど）ごとに `cancel_requested()` を呼びます。区切りの間隔は、各 AI の欠落リストに書きます。
2. 取消を検知したら、例外を投げずに戻ります。通常の局面では、完了した評価の最善手か、開始時に確保した合法な fallback を返します。途中の評価は捨てます。
3. 開始前に取り消されていても同じです。終局と合法手なしは、取消より優先し、既存の扱いに従います。
4. `info` に停止理由 `stop=cancel` を書きます。

時間の上限は token に含めません。上限は従来どおり `SearchLimits::time_limit` です。

`cancel_aware()` が false の Engine は、token を無視します。既定の互換アダプタも確認しません。統括側は、この Engine には必ず有限の `limits` を渡します。取消から停止までの遅れは保証しないため、時間の余白に含めます。

## 比べた案と採否

| 案                                                | 採否   | 理由                                                                                |
| ------------------------------------------------- | ------ | ----------------------------------------------------------------------------------- |
| `SearchRequest` の token と親子の連動              | 採用   | 探索ごとに独立し、専門家へ伝播できます。末尾の省略可能なメンバなので、既存の呼び出しは変わりません。 |
| `Engine` の仮想 `request_cancel` / `clear_cancel` | 不採用 | 旗が Engine に残り、解除と次の探索が競合します。専門家ごとの伝播も書きにくくなります。 |
| `std::stop_token`                                 | 不採用 | 親子の連動に、コピーできない `std::stop_callback` を呼び出し側が保持する必要があります。 |
| `std::function<bool()>`                           | 不採用 | スレッド安全性が呼び出し側の実装しだいで、取消を出す型が定まりません。              |
| `const std::atomic<bool>*`                        | 不採用 | 寿命の切れた参照が起こりえます。親子の連動もできません。                            |
| `SearchLimits` へ追加                             | 不採用 | `SearchLimits` は固定の予算です。実行中に変わる状態を混ぜません。                   |

## 対応状況

| 実装                                                                              | 状況                                               |
| --------------------------------------------------------------------------------- | -------------------------------------------------- |
| `pure_flat_monte_carlo`                                                           | 対応しました。既存の `request_cancel` も残します。 |
| `pure_thompson`、`pure_cma_es`、`pure_best_first_search`、`mei`、`minimax_regret` | 未対応です。独自の取消手段だけを持ちます。         |
| runtime の `run_engine_turn` と、αβ などの他の Engine                             | 未対応です。                                       |

未対応の移行は、後続の作業です。Issue は未起票です。

## 試験

- `tests/cancellation_test.cpp`: 親子の伝播、寿命、既定アダプタ。
- `tests/pure_flat_monte_carlo_test.cpp` の `test_cancel_token`: 開始前の取消、次の探索への非持ち越し、別スレッドからの取消。
