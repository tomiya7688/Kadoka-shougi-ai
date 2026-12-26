# Headless Match Runtime（ヘッドレス対局 Runtime）

- 目的: GUIなしで2つの Engine 実装を対戦させる headless match runner の仕様を定めます。
- 状態: 現行仕様です。
- 最終確認日: 2026-12-22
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

## 対話の期限と中断の契約（#544）

Runtime が AI と行うすべての対話（着手の決定と、相互持将棋の合意応答）は、同じ期限・中断の契約に従います。

- 期限: 着手は対局時計の残りと秒読みで決まります。合意応答は `MatchLimits::mutual_impasse_response_limit`（仮の値（#544）: 5000 ms）に達すると期限超過になり、遅れて届いた応答は採用しません。
- 時計課金: 合意応答の計測時間は、応答した側の時計に課金します。その時間で時間切れになれば、申し出た側の勝ちで `GameEndReason::TimeForfeit` になります。着手の決定は従来どおり手番側に課金します（#544）。
- 停止理由: `InteractionStopReason` は `Responded`、`DeadlineExceeded`、`BackendFailed` の 3 つです。`Responded` 以外では応答を採用しません。
- 無応答・例外・遅延応答: 合意応答では Decline と同じに扱います。着手と合意応答の例外は対局の外へ出さず、試行回数として数えます（#544）。
- 再試行: 拒否・無応答・例外の後も、申し出た側は同じ手番で再試行できます。試行上限に達すると `EngineAttemptLimit` で未解決になります。
- 合意条件を満たさない局面での申し出は、応答を求めずに再試行させます。合意条件を知らない AI の合法な再試行を保ちます（#544）。
- 外部プロセス: 応答待ちが期限を超えたら `InteractionDeadlineError` を送出し、子プロセスを終了させます。終了後の要求は失敗し、遅れた応答を次の要求の応答として読みません（#544）。期限は応答フレーム全体（`result` から `end` まで）に対する期限で、行ごとには適用しません（#544）。
- 同一プロセス内の native engine: 協調中断の仕組みを持たず、スレッドの強制終了もしません。期限は応答の計測で判定し、遅れた応答は捨てます。応答が返らない非協調なコードは、外部プロセスとして隔離します（#544）。
- 保留: 協調中断（Engine への中断トークンの受け渡し）と、持ち時間のない native 対局の着手期限は、Engine インターフェイスの変更を伴うため #544 の後続とします。

## MatchResult のフィールド

`MatchResult` は、`outcome`、`final_position`、`accepted_moves`、手番ごとの不正出力の回数、そして未解決の runtime 停止のための任意の `stopped_side` を含みます。直近の AI 対話の停止理由 `last_interaction_stop` も含みます（#544）。

得点とデータセットのメタデータには `outcome` を使うべきです。`stopped_side` と `last_interaction_stop` は診断専用です。

## 保留中の結果の発生源

外部プロセスのクラッシュや切断の方針も、まだ保留中です。明示的な対局方針でそう定めない限り、公式の対局の敗北と混同すべきではありません。

## データセットとリーグでの利用

リーグ、benchmark、データセットの書き出しは、`outcome.result` と `outcome.reason` の両方を、関連する場合は明示的に選択されたトーナメント/互換の方針とともに保存しなければなりません。

これにより、詰み、千日手の再試行、持将棋の再試行、runtime の失敗、時間切れ、投了、トーナメント固有の最大手数の規則を区別できる状態を保ちます。

## 兄弟プロジェクトとの整合

Kadoka Shougi、Othello、Tetris では、ゲーム固有の理由が異なっていても、同じ概念的な結果スキーマを使うべきです。

```text
result + reason + winner/loser when known
```

これにより、ゲームごとの規則の実装を同一にしなくても、リーグ、データセット、Model Hub、benchmark のツールの互換性を保てます。
