# Engine Runtime Contract（エンジン実行時の契約）

- 状態: 現行
- 目的: player、runtime、Shogi core の間の契約（1手API、結果、外部AIとの境界）を定めます。
- 最終確認日: 2026-12-22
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

### 仕様不足（#544）

- 未実装（依存: 協調中断用の別 Issue。番号は未確認）: 中断トークンを Engine インターフェイスへ渡す方式。engine.hpp の変更を伴うため、別 Issue で決めます。それまで native engine は期限超過後も計算を続けることがあります。
- 未実装（依存: 持ち時間のない native 対局の着手期限の別 Issue。番号は未確認）。期限の値を仕様として決めていないため、この層では定めません。推測の値は置きません。
- 未実装（依存: 設定の仕様化の別 Issue。番号は未確認）: 外部プロセスの応答全体の期限（`PersistentProcessBackendConfig::response_timeout`）と、対局の `mutual_impasse_response_limit` の関係。実装の既定値は 5000 ms ですが、この契約では仕様として定めていません。両者の対応は設定の仕様化として別に決めます。

## 保留事項

この層では、まだ次の事項を定義していません。

- 協調中断（Engine への中断トークンの受け渡し）は #544 の後続。期限超過の結果方針は上の「対話の期限と中断の契約（#544）」に定める
- JSON/USI のシリアライズ
- dataset のロギング

これらは、この runtime 契約を迂回するのではなく、この契約の上に構築されるべきです。
