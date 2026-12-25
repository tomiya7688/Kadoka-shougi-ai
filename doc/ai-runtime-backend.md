# AI Runtime バックエンド境界

- 目的: AI実装を対局Runtimeへ接続する単一の提案境界（AIBackend）の役割と、持続型プロセスの扱いを定めます。
- 状態: 現行
- 最終確認日: 2026-12-05

> **日本語正本**: 本ページは日本語の正本（canonical document）です。

## 要約

すべてのAI実装は、単一の提案境界を通して対局のRuntimeに入ります。Runtimeは合法性の検証と状態遷移を担当し、AI実装が権威ある `Position` を変更することはありません。持続型の外部プロセス/スクリプトでは、子プロセスを一度だけ起動して、以降の判断で再利用します。

## 提案の流れ

```text
Position + SearchLimits
        |
     AIBackend
        |
   SearchResult
        |
    TurnRunner
        |
legal move validation
        |
 next Position / rejection
```

## 正規のバックエンド種別

`AIBackendKind` は、Kadoka AI の兄弟プロジェクトで使われる語彙を使います:

- `native`
- `dynamic_library`
- `external_process`
- `script`
- `network`

これらの名前は、実行方式と通信方式を表します。ゲームロジックやモデル構造を表すものではありません。

## ネイティブバックエンド

既存の `Engine` 実装は、ネイティブエンジンの契約として残ります。`NativeEngineBackend` は、エンジンや探索の責務をRuntimeへ移さずに、それらを `AIBackend` へ適合させます。

```text
Engine::search()
      |
NativeEngineBackend
      |
 run_ai_turn()
```

ネイティブの探索・評価は、シリアライズ、プロセスI/O、スクリプト機構を経由しません。

## 持続型の外部プロセス/スクリプトバックエンド

`PersistentProcessAIBackend` は、`external_process` と `script` の両方のバックエンド種別を実装します。

子プロセスは、バックエンドの作成時に一度だけ起動され、以降のすべての判断で再利用されます:

```text
create backend
  -> start child process once
  -> request 1 / result 1
  -> request 2 / result 2
  -> ...
  -> destroy backend / close stdin
```

判断ごとのプロセス起動や、一時的なリクエスト/レスポンスファイルは使用しません。

外部実行ファイルの例:

```cpp
PersistentProcessBackendConfig config;
config.kind = AIBackendKind::ExternalProcess;
config.executable = "my_shogi_ai.exe";
PersistentProcessAIBackend backend(config);
```

スクリプトの例:

```cpp
PersistentProcessBackendConfig config;
config.kind = AIBackendKind::Script;
config.executable = "python";
config.arguments = {"my_shogi_ai.py"};
PersistentProcessAIBackend backend(config);
```

Runtimeは、子プロセスのコマンドラインの末尾に `--kadoka-session` を追加します。

## 持続型のワイヤプロトコル

局面はSFENで転送されます。転送層は、独自の第二の盤面表現を作りません。

リクエスト:

```text
request 1
sfen lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1
time_ms 1000
nodes -1
depth 6
end
```

`-1` は、対応する省略可能な探索制限が設定されていないことを意味します。

通常の指し手に対するレスポンス:

```text
result 1
move normal 7 7 7 6 0
score_cp 25
nodes 12345
depth 6
info example search info
end
```

`move normal` の最後の値は成りの有無で、`0` または `1` です。

打つ手に対するレスポンス:

```text
result 2
move drop P 5 5
score_cp 10
nodes 2500
depth 4
end
```

打つ駒の記号は次のとおりです:

```text
P L N S G B R
```

それぞれ、歩、香、桂、銀、金、角、飛を表します。

必須のレスポンス要素は次のとおりです:

- 一致する `result <request_id>`;
- ちょうど1つの `move ...`;
- 終端の `end`。

`score_cp`、`nodes`、`depth`、`info` は省略可能です。未知の要素や不正な要素は、無視されずに拒否されます。

## 障害時の挙動

Runtimeは、次の場合にエラーを報告します:

- 子プロセスを起動できない;
- プロセスが stdin/stdout を予期せず閉じる;
- レスポンスが完了する前にプロセスが終了する;
- レスポンスが設定されたタイムアウトを超える;
- レスポンスのリクエストIDが誤っている;
- 指し手またはメタデータの要素が不正である。

バックエンドを閉じる/破棄すると、子プロセスの stdin が閉じられます。協調的な子プロセスは EOF で終了します。Runtimeは、速やかに停止しない子プロセスを強制終了します。

各バックエンドは自分の子プロセスを所有します。そのため、ヘッドレス/データセットのワーカーは、1つのグローバルなプロセスをロックで共有するのではなく、それぞれ別のバックエンドインスタンスを所有すべきです。

## 転送アダプタ

`FunctionAIBackend` は、他の場所で実装されたダイナミックライブラリ/ネットワークなどの転送方式向けの、小さな統合アダプタとして残ります。`SearchResult` を返す任意の転送方式は、同じ `run_ai_turn()` の経路に入れます。

転送用のコードはCoreに置いてはいけません。持続プロセス/セッションの管理、スクリプト実行環境、DLLの読み込み、ネットワーククライアントは、Runtimeまたはアダプタのモジュールに置きます。

### Script Player 転送（Issue #65）

Game 向けの公開 Player API v1（Issue #84）を、持続型のスクリプト実行環境へ接続する転送です。実装は `runtime/include/kadoka/runtime/script_player_transport.hpp` と `runtime/src/script_player_transport.cpp` にあります。

- 1手ごとに、見える情報だけの `PlayerObservation` を JSON 1行で送る。送るのは局面・手番・持ち時間などの観察情報だけで、合法手の一覧、王手フラグ、千日手の履歴、game ID は送らない。
- 応答行を `PlayerAction` として読み、`apply_player_action()` で合法性を判定する。Script AI が必要とする盤面・合法手・履歴は、AI 側が自前で保持する。
- `ActionResult` を相手へ通知する。不正な手は `illegal` として通知し、Runtime の `Position` を変えず、同じ局面で再要求できる。
- 応答時間は `response_timeout`（既定 5000 ms、`PersistentProcessBackendConfig` と同じ。仮の値（#65））で制限する。超過は `Timeout`、送信失敗・EOF は `ChannelClosed`、PlayerAction として解釈できない行は `MalformedAction` として、`Error` の結果に写す。
- 子プロセスの起動は POSIX（fork/exec とパイプ）で行う。Windows の子プロセス通信は未対応で、構築時に例外を投げる。Windows 対応は Issue #65 の後続で扱う。

退けた案: 合法手一覧や王手フラグを observation に含める案は、#84 の「見える情報だけ」に反するため退けた。AI 内部の SearchLimits を公開 Player API に含める案も、公開 API を AI 内部から分離する原則に反するため退けた。

テストは `tests/script_player_transport_test.cpp`（CTest 名 `script_player_transport_test`）で、observation に禁止語（legal・repetition・game_id・search）が含まれないこと、不正な手で盤面が変わらないこと、Timeout・ChannelClosed・MalformedAction の写像を検証する。テストは `assert` を使うため、NDEBUG を定義しない構成（Debug）で実行する。

#### 接続規則（対局側が守ること）

対局側（Runtime の対局ループ、将来の Script アダプタ）は、1手ごとに `ScriptPlayerTransport::request_action()` を1回呼び、結果を次のとおり扱う。

- `Accepted`: `next_position` を正規の局面として採用し、手番を進める。
- `Illegal`: 局面と手番を変えず、同じ局面で `request_action()` を再度呼ぶ。再要求の上限回数は未決定（#65）。
- `Resigned`: 対局を投了で終える。
- `Error`: `error_kind` で原因を分ける。どの原因をどの対局結果（負け、中断など）にするかは未決定（#65）。`Error` の時は `ActionResult` を通知しない（送信失敗を除く。現行の挙動）。
- 入力の `Position` は転送が変更しない。採用するかどうかは対局側が決める。
- 子プロセスの実行ファイルと引数は、パッケージ sandbox 方針が決まるまで未決定（#65）。現時点では `ProcessScriptPlayerChannel` を対局側が直接構築し、停止もその所有者が行う。

未実装（依存: パッケージ sandbox 方針、Model Hub 管理、対局履歴の最終出力。依存先の Issue 番号は未確定（#65））: Script AI の実際の起動設定は、本 Issue の非対象で、それぞれの親ページの責務とする。上の接続規則は、依存先が決まるまで対局側の受け口として固定する。

## 権威の規則

バックエンドの結果は、常に非権威的です。

- Runnerが、権威ある合法手の一覧を生成する。
- バックエンドは1手を提案する。
- Runnerが、提案を合法手の一覧と照合する。
- 不正な出力は、現在の `Position` を変更しない。
- 合法手が存在しない場合、バックエンドは呼び出されない。

この規則は、ネイティブ、プロセス、スクリプトのいずれの実装にも同様に適用されます。

## 性能の規則

ネイティブモデルに、遅い転送方式を強制してはいけません。共通の境界では、判断ごとにRuntimeレベルの呼び出しが1回発生します。探索や評価のホットループは、バックエンドの内部に留めます。

同じモデルが複数のRuntimeを扱える場合の、優先する実行順序は概ね次のとおりです:

```text
native / in-process
-> dynamic_library
-> persistent external_process / script
-> one-shot compatibility transport, if ever required
```

プロセス間のシリアライズは外部バックエンドのコストであり、ネイティブの探索のホットパスに持ち込んではいけません。

## テスト

`process_ai_backend_test` は次を検証します:

- 外部実行ファイルが、複数のリクエストで再利用される;
- 実際のPythonスクリプトが、同じRunnerの境界を使う;
- 不正な出力は、正規の `Position` を変更しない;
- 不正な出力は拒否される;
- プロセスの終了が検出される;
- タイムアウトが検出される;
- 合法手が存在しない局面では、バックエンドの判断経路が呼ばれない。

## 兄弟プロジェクトとの対応

- Othello: `IAIEngine` + 持続型パッケージ転送 -> 権威ある `Game::play`
- Shogi: `AIBackend` -> `TurnRunner` -> 権威ある `Position::after_move`
- Tetris: 観測 -> AIアダプタ/バックエンド -> 意味的なコマンド -> 権威あるゲームコア

各ゲームは、手や状態のバイナリ型を共有しません。共有するのは、境界の意味、持続型転送の方針、バックエンドの語彙です。
