# Player JSON と対局履歴 v1

- 目的: プレイヤー向け Player API（JSON）と対局履歴（BoardState / GameAux の JSON Lines）の仕様を定めます。
- 状態: 現行（v1）
- 最終確認日: 2026-12-25

このドキュメントは、プレイヤー向けの公開 Player API（JSON）と、対局終了時に出力する対局履歴（BoardState / GameAux の JSON Lines）の仕様を定義します。
Player API は、通常のプレイヤーが見たり知ったりできる情報だけを扱います。合法手一覧などの AI 内部の情報は含みません。
不正な手は適用前に拒否され、正規の盤面と手番は変わりません。
対局履歴の 2 つの JSONL は `game_id` と `ply` で結合します。

この文書が日本語の正本です。

## Player API JSON

公開されるプレイヤー向け API は JSON です。通常のプレイヤーが見られる、または知っている情報だけを含みます。主に学習・評価・テスト用の補助であり、AI 関連パッケージは、他の将棋ソフトがこの API を提供していると想定してはいけません。

### PlayerObservation

```json
{
  "schema": "kadoka.player_observation",
  "version": 1,
  "board": { "sfen": "..." },
  "side_to_move": "black",
  "clock": {
    "black": { "main_ms": 0, "byoyomi_ms": 0, "increment_ms": 0 },
    "white": { "main_ms": 0, "byoyomi_ms": 0, "increment_ms": 0 },
    "per_move_limit_ms": null
  }
}
```

通信データの盤面状態は SFEN を使います。指し手は USI 表記を使います。時間の値は整数のミリ秒です。未知のオプションフィールドは、前方互換性のために無視します。

### PlayerAction

```json
{
  "schema": "kadoka.player_action",
  "version": 1,
  "type": "move",
  "move": "7g7f"
}
```

または、次のとおりです。

```json
{
  "schema": "kadoka.player_action",
  "version": 1,
  "type": "resign"
}
```

### ActionResult

```json
{
  "schema": "kadoka.action_result",
  "version": 1,
  "status": "accepted"
}
```

不正な手の場合は、次のとおりです。

```json
{
  "schema": "kadoka.action_result",
  "version": 1,
  "status": "illegal",
  "reason": "illegal_move"
}
```

不正な手は、適用前に拒否されます。正規の盤面と手番は変わりません。対局は終了せず、同じプレイヤーが再び指すことができます。

Player API は、合法手一覧、王手フラグ、繰り返し履歴、対局 ID、探索の制限、評価関数の特徴量、その他の AI 内部の補助情報を送信しません。

## 対局履歴の出力

完了した対局から、2 つの UTF-8 JSON Lines ストリームを出力します。

### BoardState JSONL

正規の手ごとに 1 レコードを出力します。ply 0 も含みます。

必須フィールドは次のとおりです。

- `schema = "kadoka.board_state"`
- `version = 1`
- `game_id`
- `ply`
- `sfen`
- `side_to_move`
- プレイヤーに見える持ち時間の状態

### GameAux JSONL

盤面以外の対局の事実とイベントを格納します。

必須の中核フィールドは次のとおりです。

- `schema = "kadoka.game_aux"`
- `version = 1`
- `game_id`
- `ply`
- `event_index`
- `event_type`
- `actor`
- `action`
- `result`
- `terminal`

BoardState と GameAux は `game_id + ply` で結合します。同じ ply で不正な手が複数回発生した場合は、`event_index` によってイベントの順序が一意に決まります。

`game_id` は ULID 文字列です。`ply` は、合法と受理された手だけを数えます。不正な手は `ply` を増やしません。不正な手は、GameAux の拒否イベントとしてのみ保存されます。

これらの JSONL ファイルは、読みやすい正規の元データです。データセット用のツールは、後から圧縮形式、バイナリ形式、列指向の学習用形式へ変換してもかまいません。

## C++ Player API v1 の実装

Runtime の実装は、次のヘッダから公開されます。

```cpp
#include "kadoka/runtime/player_api.hpp"
```

公開される v1 の型は、次のとおりです。

- `PlayerObservation`
- `PlayerClock` / `PlayerClockSide`
- `PlayerAction`
- `ActionResult`
- `NativeActionApplication`

wire codec のエントリポイントは、次のとおりです。

```cpp
serialize_player_observation(...)
deserialize_player_observation(...)
serialize_player_action(...)
deserialize_player_action(...)
serialize_action_result(...)
deserialize_action_result(...)
move_to_usi(...)
move_from_usi(...)
```

`make_player_observation()` は、正規の `Position` と、プレイヤーに見える持ち時間の情報を、公開用の observation に変換します。observation は利用者の便宜のために `side_to_move` を繰り返し持ちます。ただし、デコード時には、その値が SFEN に含まれる手番と一致することを検証します。これにより、矛盾する 2 つの正規の状態を受け入れないようにします。

`apply_player_action()` は、通常の公開 Player API のための native / reference の橋渡しです。通常の move と resign のアクションだけを受け付けます。

- 合法な手: `accepted` と、新しい正規の `Position`
- 不正な手: `illegal / illegal_move`。新しい `Position` は作りません。
- resign: `accepted`。新しい `Position` は作りません。`resigned=true` になります。

入力の `Position` は変更されません。

`find_forbidden_player_api_fields()` は、Player API の JSON に「渡さない情報」のフィールドが含まれていないかを検査します。見つかった場所は `$.clock.black.candidate_moves` のような形式の一覧で返します。検査は送信側の出力を対象とします。読み取り側は、未知のフィールドを従来どおり無視します。禁止するフィールド名は、合法手一覧、王手フラグ、繰り返し履歴、候補手、評価特徴量、方策・価値、探索の制限、対局 ID などです。名前は完全一致で比べ、値の中の文字列は対象にしません。

### JSON の互換性

v1 のデコーダは、次のように動作します。

- `schema` が完全に一致することを要求します。
- `version == 1` を要求します。
- 必須フィールドの型を検証します。
- SFEN と USI の構文を検証します。
- 持ち時間の値は、0 以上の整数または `null` であることを要求します。
- ネストしたオブジェクトや配列の値を含め、未知のフィールドを無視します。
- 曖昧なペイロードを避けるため、重複した JSON オブジェクトのキーを拒否します。

したがって、未知のフィールドは前方互換性を保ちます。一方で、形式が不正な必須フィールドは拒否されます。

### 通常の Player API と任意の対局手続き

通常の公開 `PlayerAction` スキーマに含まれるのは、次の 2 つだけです。

- `move`
- `resign`

入玉宣言、相互合意による持将棋、リーグのメタデータ、探索の制限、合法手一覧、その他の内部・大会用の手続きは、Player API v1 には含まれません。Runtime は、これらの手続きを別の内部経路または互換経路を通じてサポートしてもかまいません。ただし、通常のプレイヤー向けの契約は拡張しません。

## 対局ループとの接続規則（Issue #84）

対局ループ（`turn_runner`）と Player の接続は、次の順で行います。これは接続の規則であり、対局ループ本体はまだ呼び出していません。

1. 対局ループは、現在の `Position` と対局時計のスナップショットから `make_player_clock()` で `PlayerClock` を作ります。
2. `make_player_observation()` で observation を作り、`serialize_player_observation()` で JSON にして Player へ渡します。
3. Player は `PlayerAction` の JSON を返します。対局ループは `deserialize_player_action()` で読みます。
4. `apply_player_action()` の結果で分岐します。
   - `accepted` かつ `resigned=false`: `next_position` を新しい正規の局面にし、手番を進めます。
   - `illegal`: 盤面と手番を変えず、同じ Player に再操作を求めます。終局にしません。
   - `accepted` かつ `resigned=true`: 投了として対局を終えます。終局の扱いは対局ループ側で決めます。
5. 時計の写し方は次のとおりです。
   - `main_ms`: 対局時計の残り時間（ミリ秒）。残りが無い側は `null`。負の値は拒否します。
   - `byoyomi_ms`: 秒読みの残りではなく、時間制御の設定値を渡します（仮の値（#84））。
   - `increment_ms`: 時間制御に対応する設定が無いため `null` とします（仮の値（#84））。
   - `per_move_limit_ms`: 時間制御に対応する設定が無いため `null` とします（仮の値（#84））。
   - 時間切れは、対局ループが `ClockChargeResult::time_forfeit` で判定してから、observation を渡す前に扱います。

Player 種別（Human / Native / External / Script）の抽象は、まだ作っていません。Player はこの JSON 往復の上に載せます。

## Issue #84 の完了状況

Issue #84 の「Game-facing Player API v1」のうち、Core・Runtime・対局評価に依存しない部分を実装済みです。

- 実装済み: 対局時計から `PlayerClock` を作る接続の口（`make_player_clock()`、負の残り時間と負の秒読みは拒否）。試験は `tests/player_api_test.cpp`
- 実装済み: schema v1 の型（`PlayerObservation` / `PlayerAction` / `ActionResult`）
- 実装済み: JSON の直列化と逆直列化、schema と version の検査
- 実装済み: native adapter（`make_player_observation()` と `apply_player_action()`）。不正な手は盤面と手番を変えません。
- 実装済み: 渡さない情報の検査（`find_forbidden_player_api_fields()`）
- 実装済み: 往復、未知フィールドの無視、SFEN と USI の往復、時間の値、不正な手、投了の検査（`tests/player_api_test.cpp`）
- 実装済み: observation と action_result の schema と version の検査、必須フィールドの欠落の検査（`tests/player_api_test.cpp`、Issue #84）
- 未実装（Issue #84。依存: Runtime の対局ループ。`runtime/src/turn_runner.cpp`）: 対局中の各手番で observation を組み立てて Player へ渡す経路。持ち時間の値も対局ループの時計から供給します。
- 未実装（Issue #84。依存: Human / Native / External / Script Player の Runtime 側の Player 抽象）: 各 Player 種別への接続。
- 未実装（Issue #84。依存: GUI / CLI）: 違法手の表示と、人間が挙動を見るテスト。
- 未実装（Issue #84。依存: AI Package の画面認識アダプタ）: 画面認識入力を observation へ変換する経路。
- 未実装（Issue #84。依存: 対局評価）: 対局を通した Player API の評価。

数値の既定値は、既存の Player API の実装に合わせています。新しい数値の決定はありません。

## 通常CIでの回帰検証

Player API と対局履歴の入出力は、次の経路で通常CIに入っています（Issue #102）。

- CTest: `player_api_test`（Player JSON の往復、schema と version の検査、未知の任意フィールドの無視、不正な手の拒否）と `game_history_test`（BoardState / GameAux JSONL の往復、`game_id` と `ply` による結合、不正な手で `ply` が変わらないこと、clock の往復）。`BUILD_TESTING=ON` の `ctest` で実行されます。
- 配布候補の検証: `tests/fixtures/wire_v1/` を install した `share/kadoka/wire_v1` に対して、install 済みの `kadoka_wire_compat` を実行します（`.github/workflows/ci.yml` の Linux 手順）。source tree の fixture パスは直接渡しません。ソースの fixture を CTest に直接登録すると、この方針と一致しないため行いません。
