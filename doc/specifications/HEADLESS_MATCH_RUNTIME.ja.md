# Headless Match Runtime（ヘッドレス対局 Runtime）

- 目的: GUIなしで2つの Engine 実装を対戦させる headless match runner の仕様を定めます。
- 状態: 現行仕様です。
- 最終確認日: 2026-12-28
- 関連: [英語版（補助翻訳）](HEADLESS_MATCH_RUNTIME.md)、[1手API（ENGINE_RUNTIME）](ENGINE_RUNTIME.ja.md)、[対局結果契約](GAME_OUTCOME.md)、[対局時計と時間切れ負け](MATCH_CLOCK.md)

> 要約: この文書は、GUI なしで 2つの `Engine` 実装を対戦させる headless match runner の仕様を定めます。すべての AI の決定は `run_engine_turn()` を通り、単一局面の終局事実、履歴に依存する千日手の事実、持将棋の事実は Core から得ます。不正な出力の retry、対局時計、時間切れ、安全停止の扱いを規定し、結果は `MatchResult::outcome` に集約します。

この文書が日本語の正本です。英語版は補助翻訳であり、内容が異なる場合は日本語版が優先します。

## 適用範囲

headless match runner は、GUI なしで 2つの `Engine` 実装を実行しつつ、権威ある shogi core の境界を保ちます。

すべての AI の決定は `run_engine_turn()` を通ります。単一局面の終局事実、履歴に依存する千日手の事実、持将棋の事実は Core から得ます。runtime の実行失敗と、トーナメントの方針の選択は、Runtime の事実として扱います。

最終的な公開結果は `MatchResult::outcome` であり、共通の契約である [対局結果契約（GAME_OUTCOME）](GAME_OUTCOME.md) に従います。

## API

```cpp
MatchResult run_headless_match(
    Engine& black_engine,
    Engine& white_engine,
    const Position& initial_position,
    const MatchLimits& limits = {}
);
```

`MatchLimits` は、手番ごとの内部 engine の上限、任意の `PlayerTimeControl`、任意の headless-runner の安全上限、任意のトーナメント/互換の持将棋の方針を含みます。

通常の対局そのものには、不正な手の retry 上限を課しません。headless/benchmark のツールは、壊れた、またはルールを知らない engine が永久に動き続けることを防ぐために、明示的な安全停止の設定を公開してもかまいません。ただし、そのような停止はツール側の方針であり、将棋の規則でも、player の敗北でもありません。

## 不正な出力の再試行

1手について次のように処理します。

```text
current canonical Position
        ↓
Engine::search
        ↓
run_engine_turn validation
   ├─ legal   -> advance position
   └─ illegal -> keep same position and retry
```

拒否された指し手の出力は、手番ごとの不正出力カウンターを増やします。しかし、`accepted_moves` には入らず、正準の規則上の履歴にも入らず、正準局面を変更せず、手番を変えず、対局を終わらせません。

`EngineAction::Resign` は、即座に投了による敗北として対局を終わらせます。通常の不正な指し手の試行は、対局の規則上の上限なしに再試行可能なままです。

headless のテスト/benchmark が、繰り返される不正な出力に対する安全停止を明示的に設定している場合、その停止に達すると、未解決のツール/runtime の結果を返します。これは将棋の敗北ではなく、通常の対局規則の一部でもありません。

再試行上限 `max_engine_attempts_per_turn` は `std::optional` で表します。`std::nullopt` は無制限、`0` は従来どおり直ちに停止（`EngineAttemptLimit`）を意味し、`0` を無制限と解釈しません。既定値の `3` は従来の安全上限で、既定の挙動を変えません。無制限の再試行は、停止要求（後述の `cancel_requested`）または外部の監視と組で使います。


## 対局時計と時間切れ

手番に `PlayerTimeControl` がある場合、Runtime は AI backend の決定境界の内側で費やされた時間だけを計測します。Core の合法性の生成、正準状態の遷移、千日手の判定、裁定は、player の思考時間として計上しません。

各 engine の呼び出しの前に、残りの公式の持ち時間が、助言的な engine の時間予算を制限します。計測された決定時間が、残りの持ち時間と秒読みの合計を超えると、相手の勝利となり、`GameEndReason::TimeForfeit` になります。

不正/拒否された試行も、同じ手番の時計を消費します。遅れて届いた意味的な action が、時間切れの結果を覆すことはありません。`MatchResult::clock` は、残りの持ち時間と、計測された決定時間の合計を公開します。詳細は [対局時計と時間切れ負け（MATCH_CLOCK）](MATCH_CLOCK.md) を参照してください。

## 詰みと合法手なしの扱い

`run_engine_turn()` は、勝者を割り当てずに `NoLegalMoves` を報告します。

その後、Headless Match Runtime は、単一局面の権威ある事実を Core の `adjudicate_terminal_position()` に問い合わせます。

手番側が詰まされている場合は、次のようになります。

```text
result = opponent win
reason = Checkmate
winner = opponent
loser = side to move
```

engine は呼び出されません。

合法手がない合成/非標準の局面で、Core が詰みを認定しない場合、runtime は次を返します。

```text
result = Unresolved
reason = NoLegalMoves
```

これにより、不正な局面が暗黙のうちに勝敗へ変換されることを防ぎます。

## 千日手

runner は、初期局面と、受理されたすべての指し手の後の局面からなる正準の局面履歴を保持します。受理された指し手ごとに、Core の千日手判定器を呼び出します。

通常の四回の千日手は、次のように対応付けます。

```text
result = ReplayRequired
reason = Repetition
```

連続王手による千日手は、通常の勝敗に対応付けます。

```text
result = opponent-of-checker win
reason = PerpetualCheckViolation
winner/loser = present
```

受理された指し手の後は、自動的な持将棋より前に千日手を判定します。そのため、連続王手による千日手の敗北が、後続の結果規則によって隠されることはありません。

## 実世界の裁定手続き

入玉宣言と合意による持将棋は、実世界/トーナメントの手続きであり、通常のソフトウェア対局の Player API で必須の部分ではありません。それでも Headless Runtime は、規則が完全な自動対局が権威ある Core の裁定器を使えるように、それらを任意の内部/トーナメントの機能として支援します。

`EngineAction::DeclareEnteringKing` は、Core の宣言の裁定を呼び出します。`EngineAction::OfferMutualImpasse` は、明示的な相手の承諾/拒否の handshake を引き起こしてもかまいません。承諾された場合にのみ、選択された 24/27 点方式の Core 方針を適用します。既存の engine は、既定で拒否してもかまいません。

通常の公開 Player API は、盤面の観察 → player の action → 検証/結果のままであり、これらの手続きを要求しません。JSA の 500手による自動持将棋規則も同様に、選択可能な Runtime の規則プロファイルであり、PlayerObservation に注入される情報ではありません。

## 手数の安全ガード

公式の結果に達する前に `max_plies` に到達した場合は、次のようになります。

```text
result = Unresolved
reason = PlyLimit
```

これは runtime の安全装置であり、対局規則上の引き分けではありません。

`max_plies` も `std::optional` で表します。`std::nullopt` は無制限、`0` は対局を開始せず `PlyLimit` で止まることを意味します。無制限の手数は JSA の 500 手による自動持将棋規則（`automatic_impasse_rule`）の無効化を意味しません。500 手規則の有効・無効は、手数上限とは独立に設定します。千日手の判定も、手数上限の有無に関係なく従来どおり行います。

## 停止要求（Cancelled）

`MatchLimits::cancel_requested` は、管理上の停止要求を返す任意の関数です。空の関数は、停止要求がないことを意味します。

- 各 Engine の出力を確定した後、その出力を受理または再試行する前に呼び出されます。
- 真を返すと、次のように終わります。

```text
result = Unresolved
reason = Cancelled
stopped_side = 停止時の手番
```

- 停止要求は、真の引き分けや敗北ではありません。勝敗の集計では未解決として扱います。
- 正式な終局（詰み、投了、時間切れ、千日手、入玉宣言、合意持将棋など）は、停止要求より先に判定します。詰みの局面では、停止要求が真でも `Checkmate` を返します。
- 停止要求で破棄された出力は、時計を消費済みのまま `accepted_moves` に入りません。
- 不正な出力の数は上限で飽和させ、無制限の再試行でも桁あふれしません。

## 管理上の実行時間の上限

`MatchLimits::max_match_duration` は、1 局の実時間の上限です。公式持ち時間とは独立で、`std::nullopt` は無制限です。停止要求と同じ位置（Engine の出力を確定した後、正式終局の判定の後）で調べ、超過は `Unresolved`（`MatchDurationLimit`）になります。`0` は最初の着手を受理せずに止まります。応答しない Engine を途中で打ち切る機能ではありません（監視と隔離は #544）。

合意持将棋は `mutual_impasse_enabled` で無効にできます。無効の時は相手に確かめず、受理されなかった申し出として扱います。

## 実効上限の記録

`describe_match_limits()` は、対局に使った実効上限を `{"schema":"match_limits.v1",...}` の正規化文字列にします。無制限は文字列 `"unlimited"`、`0` は数値の `0` として書きます。500 手規則と合意持将棋の点数方針は、固定の英字名で書きます。合意持将棋の有無、実行時間の上限、先後の公式持ち時間（時計なしは `"none"`）も書きます。停止要求と探索の設定は含めません。

`match_limits_hash()` は、その文字列の FNV-1a 64bit を `fnv1a64:` と 16 桁の 16 進数で返します。これは設定を識別するための値であり、改ざんを検出するものではありません。対局ログ、棋譜、データセット、rating pool には、正規化文字列と hash の両方を保存します。既定値（3 回・512 手・500 手規則有効）は従来のままで、明示して記録します。

## MatchResult のフィールド

`MatchResult` は、`outcome`、`final_position`、`accepted_moves`、手番ごとの不正出力の回数、そして未解決の runtime 停止のための任意の `stopped_side` を含みます。

得点とデータセットのメタデータには `outcome` を使うべきです。`stopped_side` は診断専用です。

## 保留中の結果の発生源

外部プロセスのクラッシュや切断の方針も、まだ保留中です。明示的な対局方針でそう定めない限り、公式の対局の敗北と混同すべきではありません。

## データセットとリーグでの利用

リーグ、benchmark、データセットの書き出しは、`outcome.result` と `outcome.reason` の両方を、関連する場合は明示的に選択されたトーナメント/互換の方針とともに保存しなければなりません。

公式リーグの手数上限と再試行上限は原則無制限です。データ生成リーグと benchmark は、有限値または無制限を明示して選びます。上限は `MatchLimits` として各 runner から渡し、個別の AI が上書きしてはいけません（#548）。

共通の設定は `LeagueConfig` です（[AIリーグ対局 Scheduler v1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)）。記録の保存先は、対局ログ（[対局結果ストア](MATCH_RESULT_STORE_V1.md)。棋譜へは `record_reference` で結びます）と rating pool（[Rating Store](../ai/LEAGUE_RATING_STORE_V1.md)）です。

### ランダムAIの打切り率と手数分布

`league_match_rules_test` は、seed を固定したランダムAIの 20 局を、512 手上限と無制限で実行して分布を出力します。2026-12-28 の実測（局の手数）は次のとおりです。

| 500 手規則 | 上限 | 打切り | 中央値 | 90 パーセンタイル | 最大 |
| --- | --- | --- | --- | --- | --- |
| 有効 | 512 | 0 / 20 | 471 | 500 | 502 |
| 有効 | 無制限 | 0 / 20 | 471 | 500 | 502 |
| 無効 | 512 | 9 / 20 | 471 | 512 | 512 |
| 無効 | 無制限 | 0 / 20 | 471 | 2352 | 3594 |

500 手規則が無効の時、512 手上限は約半数の局を打ち切り、長手数側の分布が失われます。局数が少ないため、割合は目安です。

長期戦特化の AI（カタツムリ、かたいやつ）との比較は、実装が main に無いため未実測です（#548）。

これにより、詰み、千日手の再試行、持将棋の再試行、runtime の失敗、時間切れ、投了、トーナメント固有の最大手数の規則を区別できる状態を保ちます。

## 兄弟プロジェクトとの整合

Kadoka Shougi、Othello、Tetris では、ゲーム固有の理由が異なっていても、同じ概念的な結果スキーマを使うべきです。

```text
result + reason + winner/loser when known
```

これにより、ゲームごとの規則の実装を同一にしなくても、リーグ、データセット、Model Hub、benchmark のツールの互換性を保てます。
