# AI Runtime バックエンド境界

> **最終確認日**: 2026-12-05

> **日本語正本**: 本ページは日本語の正本（canonical document）です。

## 要約

すべてのAI実装は、単一の提案境界を通して対局のRuntimeに入ります。Runtimeは合法性の検証と状態遷移を担当し、AI実装が権威ある `Position` を変更することはありません。持続型の外部プロセス/スクリプトでは、子プロセスを一度だけ起動して、以降の判断で再利用します。

## 目的

すべてのAI実装は、単一の提案境界を通して対局のRuntimeに入ります。Runtimeは合法性の検証と状態遷移を担当し、AI実装が権威ある `Position` を変更することはありません。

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
