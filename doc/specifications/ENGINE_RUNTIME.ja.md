# Engine Runtime Contract（エンジン実行時の契約）

- 状態: 現行
- 目的: player、runtime、Shogi core の間の契約（1手API、結果、外部AIとの境界）を定めます。
- 最終確認日: 2026-12-25
- 関連: [英語版（補助翻訳）](ENGINE_RUNTIME.md)、[文書言語方針](../architecture/DOCUMENTATION_POLICY.md)

> 要約: この文書は、player 実装（human/native/external/script）と権威ある shogi core の間に位置する runtime 層の契約を定めます。game は通常のプレイヤーが知りうる情報だけを公開し、player は action を返し、game はその結果を報告します。runtime は指し手を core の合法性で検証してから正準局面を進めます。投了や入玉宣言などの非指し手の決定は、盤上の手として偽装せず明示的に扱います。

この文書が日本語の正本です。英語版は補助翻訳であり、内容が異なる場合は日本語版が優先します。

## 適用範囲

runtime 層は、player 実装（human/native/external/script）と権威ある shogi core の間に位置します。

公開境界はゲームの形を意図的に保っています。game は通常のプレイヤーが見える、または知りうる情報だけを公開し、player は action を返し、game はその action の結果を報告します。対局が終わると、game は完了した game-history の記録を出力します。runtime は指し手の決定を core の合法性で検証してから、次の正準局面を導きます。投了や入玉宣言のような非指し手の決定は、明示的に公開され、盤上の手として偽装されることはありません。

この境界は、事前計算された合法手リスト、王手フラグ、千日手の履歴、手作りの評価特徴量、探索候補、policy の教師データ、game ID、dataset のメタデータといった、AI 専用または内部の補助データを必要としてはなりません。AI が合法手、王手の状態、千日手の履歴、その他の派生状態を必要とする場合は、AI 自身が再構成して保持します。

## 依存方向

```text
Creator / Training / Analysis
            ↓
       Engine / Adapter
            ↓
          Runtime
            ↓
        Shogi Core
```

runtime は権威ある規則 API に依存してかまいません。rule core は、runtime、具体的な AI、GUI の動作、dataset ツール、transport のコードに依存してはなりません。

## 1手API

```cpp
TurnResult run_engine_turn(
    Engine& engine,
    const Position& position,
    const SearchLimits& limits = {}
);
```

現在の C++ ヘルパーは、native engine に不変の `Position` を渡します。これは in-process engine のための実装上の便宜であり、外部/公開の game protocol の定義ではありません。`SearchResult::action` は既定で `EngineAction::Move` になり、既存の engine の動作を保ちます。runtime は `AIBackend::decide()` の時間を `std::chrono::steady_clock` で計測し、その時間を `TurnResult::decision_time` として返します。Core の手生成と検証は、この player の持ち時間の計測の外にあります。指し手の action は、権威ある合法手の集合と照合します。`Resign` は、通常の game 向けの意味的な action 集合に含まれます。内部/トーナメント向けの runtime 拡張では、さらに `DeclareEnteringKing` と `OfferMutualImpasse` を使ってもかまいませんが、これらの実世界の手続きは通常の公開 Player API で必須の部分ではありません。

外部 AI パッケージは、独自の内部盤面、将棋の手生成器、履歴管理、前処理、画面認識の入力、探索スタックを内包してもかまいません。game が合法手、王手の状態、千日手の履歴、game の管理 ID を送る必要はありません。AI 内部の規則実装にかかわらず、core は返された action を検証し、正準状態の唯一の権威であり続けます。

### `MoveApplied`

engine が合法な指し手を返したことを表します。

- `search_result` が存在します。
- `next_position` が存在します。
- 次の局面は core の検証が成功した後にのみ生成されます。
- `decision_time` は `AIBackend::decide()` に費やした実時間だけを記録します。

### `IllegalMove`

engine が権威ある合法手の集合に含まれない手を返したことを表します。

- `search_result` が存在するため、adapter/UI/ツールは拒否された試行を調べられます。
- `next_position` は存在しません。
- 入力の `Position` は変化しません。
- 手番は変化しません。
- この結果は非終局です。不正な手だけで敗北や対局終了が起きることはありません。
- 呼び出し側は同じ player に再度問い合わせてもよく、人間に再入力させてもかまいません。
- GUI/CLI は、指された手が不正だったことを画面上で明示的に報告すべきです。
- 拒否された試行は学習・評価のために rejected-action event として記録してもかまいませんが、正準の合法手の列には追加しません。

これは意図した設計です。ルールを知らない AI も学習・評価できるようにし、Kadoka のようなキャラクター型 engine が誤りを犯して再試行できるようにする一方で、game 自体は不正な手を決して受理しないためです。

### `Resigned`

engine が明示的に投了したことを表します。

- `search_result` が存在します。
- `next_position` は存在しません。
- match runtime はこれを `GameEndReason::Resignation` による相手の勝利に変換します。

### 任意のトーナメント/互換 action

内部の Engine/Runtime 契約は、実世界の手続きを、偽の指し手として符号化せずに表現してもかまいません。

- `DeclareEnteringKing`: Runtime は宣言の裁定を権威ある Core に委譲します。
- `OfferMutualImpasse`: Runtime は明示的な二者合意の handshake を行い、その後、点数の裁定を Core に委譲してもかまいません。

これらの action は任意の Runtime 機能です。Issue #84 で定義された通常の JSON Player API では、必須のフィールド/action として定めません。

### `NoLegalMoves`

現在の局面に合法手が存在しないことを表します。

- engine は呼び出されません。
- `search_result` は存在しません。
- `next_position` は存在しません。

対局結果の裁定は、別の責務のままです。このステータスは、合法手の集合が空であることだけを報告します。

## 対局レベルの方針

手番の交代と対局の安全方針は、この 1手API の上に構築される headless match runtime にあります。通常の不正な手は、retry 上限によって敗北に変換されません。盤面と手番は変わらず、明示的な不正結果を返します。

詳細は [ヘッドレス対局 Runtime](HEADLESS_MATCH_RUNTIME.md) を参照してください。

分離は意図的に行っています。

- `run_engine_turn()` は 1 回の決定に対する合法性の検証を担当します。
- headless match runner は、retry 回数、手番の選択、対局の安全上限を担当します。
- 将来の GUI や外部プロセスの coordinator は、異なる retry/提示方針で同じ 1手の primitive を使ってもかまいません。

## 外部 AI との整合

外部 adapter は、game 向けの player 境界を実装しなければなりません。JSON、プロセス I/O、IPC、ネットワーク接続、Python、Rust、Go などの transport の詳細は、shogi core の外側に置きます。

概念的には次の通りです。

```text
Observable game state / ordinary match context
      ↓
External AI Adapter / AI Package
      ↓
Player action
      ↓
Turn Runner
      ↓
Core legal validation
      ↓
Action result / game result
```

transport は、目に見える盤面の状態を SFEN または合意済みの別の表現で符号化してもかまいません。通常の対局文脈の一部である場合は、公開されている時間情報（残り時間、秒読み、指し手の期限）を含めてもかまいません。transport は、core の合法手リスト、王手フラグ、千日手の履歴、対局/game ID を受け取ることに依存してはなりません。AI 固有の探索上限、ノード上限、評価特徴量、候補リスト、履歴から導かれる特徴量は、別途明示的に定義された任意の拡張がない限り、adapter/package の境界の内側に置きます。

完了した対局の履歴は、終局の裁定の後に game/match 層が出力するものです。これは per-turn の PlayerObservation の一部ではありません。game-history の保存には game ID などの管理用メタデータが含まれてもかまいませんが、そのようなメタデータが記録に存在するというだけで player に送られることはありません。

永続プロセスの protocol は、1回の応答につき正確に 1つの決定レコードを受け付けます。

```text
move normal <from_file> <from_rank> <to_file> <to_rank> <promote_0_or_1>
move drop <piece> <to_file> <to_rank>
action resign
action declare_entering_king
action offer_mutual_impasse
```

既存の `move` 応答は変更されません。複数の決定レコードは拒否されます。`declare_entering_king` と `offer_mutual_impasse` は、内部/互換の transport 拡張であり、通常の game 向けの Player JSON API の必須要件ではありません。

相互持将棋の申し出は、別の互換的な対話によって帯域外で応答されてもかまいません。

```text
request <id>
interaction mutual_impasse_offer
sfen <position>
end
```

応答側は、`agreement accept` または `agreement decline` の合意レコードを正確に 1つ返します。

意味上の正とするのは、正規化された Runtime の action/result 型であり、transport の文字列ではありません。

## 兄弟プロジェクトとの整合

これは、Kadoka Othello AI や Kadoka Tetris AI と共有する Kadoka AI ファミリーの方向性に従っています。

- AI がインストールされていなくても有用であり続ける、独立した権威ある game core であること
- AI は adapter/interface の境界の背後にあること
- game から AI へ合法手リストを必ず渡す必要がないこと
- AI の出力を runtime で検証すること
- AI が正準の game 状態を直接変更しないこと
- native の高速経路を外部 transport から分離すること
- Creator/Training/Analysis を対局のホットパスの外に置くこと

バイナリ protocol の形式は、ゲーム間で同一である必要はありません。責務の境界は整合させておくべきです。

## 期限と中断の契約（設計案 #544）

> 要約: この節は、着手・持将棋の合意応答・外部プロセスの応答のすべてに期限（deadline）と中断の規則を統一する設計案です。時間の計測は runtime が行い、期限切れは「合意なし」または「その対話の結果の破棄」に変換します。期限切れは勝敗や不正手に直接変換せず、合法な再試行の契約を保ちます。強制停止のために、スレッドを安全でない方法で殺すことはしません。

この節は設計案です。下の「未実装」の項目は、現行のコードには存在しません。静的監査（`runtime/src/headless_match.cpp` などの読み取り）の結果であり、ビルドと再現実験は未実施です。

### 対象の対話と現状

| 対話 | 現状 | 設計案 |
| --- | --- | --- |
| 着手（`Engine::search` / `AIBackend::decide()`） | `run_engine_turn` が `decision_time` を計測し、`MatchClock::effective_search_limits` で残り持ち時間から予算を渡す。 | 既存の計測と課金を維持する。期限超過時の中断を協調中断として追加する（未実装（依存: #545））。 |
| 持将棋の合意応答（`respond_to_mutual_impasse_offer`） | `headless_match.cpp` の `MutualImpasseOffered` 分岐が、時間計測も期限の引渡しもなく同期呼び出しする。応答の時間は時計に課金されない。 | 応答者の時計で計測し、期限を渡す（未実装（依存: #545））。 |
| 外部プロセスの応答 | `PersistentProcessBackendConfig::response_timeout`（既定 5000 ms）がある。 | 期限切れ時の中断とプロセス隔離の方針を定める（未実装（依存: #63, #79））。 |

### 停止理由

期限・中断に関わる停止理由は、次の列挙で表します（`InteractionStopReason`、案）。

- `Completed`: 期限内に正常に応答した。
- `Declined`: 相手が明示的に拒否した。
- `NoResponse`: 期限切れまたは無応答。
- `Cancelled`: 協調中断の要求に応じて止まった。
- `ProcessTerminated`: 外部プロセスが終了または切断した。
- `ProtocolError`: 応答の形式が不正だった。
- `LateResponseDiscarded`: 期限後に届いた応答を破棄した。

勝敗への変換は次のとおりです。

- `NoResponse` と `Declined` は、持将棋では「合意なし」として扱い、対局を続けます。持将棋の承諾は明示的な `accept` だけで成立します。
- `Cancelled` で中断された対話の結果は採用しません。
- `ProcessTerminated` と `ProtocolError` は、既定では「合意なし」とします。外部プロセスの crash の方針は、`HEADLESS_MATCH_RUNTIME.ja.md` の保留事項のままです。

### 時計課金の方針（案）

- 着手: 既存どおり `decision_time` を手番側の時計に課金します。
- 持将棋の合意応答: 応答の実時間を応答者の時計に課金します。期限は応答者の残り持ち時間と秒読みの合計を超えません。
- 応答が期限を超えた場合、その応答は「合意なし」とします。応答者を時間切れで敗北させることはしません。承諾の遅延を敗北に変えると、安全側の既定値（合意なし）と矛盾するためです。
- 拒否された申し出も、応答の時間を応答者の時計に課金します。

### 期限の競合

- 期限後に届いた応答は、`LateResponseDiscarded` として破棄し、対局結果に影響させません。
- 期限判定は、応答を受け取った時刻（`std::chrono::steady_clock`）で行います。期限後の `accept` は無効です。
- 着手と時間切れの競合は、既存の規則に従います。遅れて届いた `action` が時間切れの結果を覆すことはありません。

### 中断の段階

1. 協調中断: 期限に達すると、engine へ中断要求を渡します。要求は停止トークン（案）で表し、native engine は停止点で戻る義務を負います。
2. 非協調の native engine: 協調しない場合でも、同じプロセス内のスレッドを強制終了しません。結果を破棄し、対局を未解決（`EngineUnresponsive`、案）で止めるか、プロセス隔離版へ移します（未実装（依存: #63, #79））。
3. 外部プロセス: 期限に達すると終了を要求し、猶予の後にプロセス単位で強制終了します。猶予の時間は「仮の値（#544）」です。

### ルールを知らない AI の合法な再試行

- 期限切れと中断は `IllegalMove` ではありません。不正手の回数には加えません。
- 同じ手番の時計は、既存の規則どおり消費します。
- 再試行の回数は `max_engine_attempts_per_turn` に従います。期限切れで回数の上限を超えた場合は、既存の `EngineAttemptLimit` による未決着とします。
- 局面は変わらないため、期限切れ後も同じ局面で同じ player に再び問い合わせられます。

### インターフェースの口（案、未実装（依存: #63, #79, #545））

```text
InteractionDeadline { hard_deadline: steady_clock の時刻 }
InteractionStopReason { Completed, Declined, NoResponse, Cancelled, ProcessTerminated, ProtocolError, LateResponseDiscarded }
InteractionOutcome<T> { reason: InteractionStopReason, value: 任意の T }
```

`MutualImpasseResponse` の呼び出し経路は、この `InteractionOutcome` を返す形に統一します。既存の `respond_to_mutual_impasse_offer` の戻り値は、移行期間の互換のために残します。

### テストの計画（未実装（テスト: なし））

- 無応答: 期限切れを「合意なし」として扱い、対局が続くこと。時計が課金されること。
- 明示的な拒否: 同じ手番で再試行でき、合意なしのまま続くこと。
- 期限の競合: 期限後の `accept` が破棄されること。
- 着手と時間切れの競合: 既存の規則で時間切れになり、遅れた `action` が結果を覆さないこと。
- 再試行: `IllegalMove` と期限切れのカウンターが別であること。
- 協調しない native engine: 強制停止せず、結果を破棄すること。

### 仮の値（#544）

| 項目 | 仮の値（#544） | 理由 | 確定に必要な測定 | Issue |
| --- | --- | --- | --- | --- |
| 持将棋の合意応答の期限 | 5000 ms（仮の値） | 外部プロセスの既定 `response_timeout` と揃える | 外部 AI の応答時間の分布 | #544 |
| 協調中断後の猶予 | 500 ms（仮の値） | 根拠は本文にない | 協調中断の完了時間の測定 | #544 |

## 保留事項

この層では、まだ次の事項を定義していません。

- `SearchLimits` を超える timeout/cancellation の結果方針の実装（設計案は「期限と中断の契約（設計案 #544）」を参照）
- JSON/USI のシリアライズ
- dataset のロギング

これらは、この runtime 契約を迂回するのではなく、この契約の上に構築されるべきです。
