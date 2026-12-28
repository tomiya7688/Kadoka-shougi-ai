# AI Package サンドボックス実行 runner（process core）

- 目的: AI Package を manifest の権限から作った隔離方針で判定してから、ゲーム本体とは別プロセスとして起動・監視し、終了・timeout・キャンセル・クラッシュを構造化された報告として返します。
- 状態: 一部実装（process core、偽の launcher によるテスト、POSIX 用の実プロセス launcher（`PosixProcessLauncher`）を実装済み。OS 固有の隔離 backend は未実装。Windows の launcher は未実装で、起動を失敗として報告します）
- 最終確認日: 2026-12-28

> **この文書は日本語正本（canonical document）です。** runner の仕様については、この日本語版を正として扱います。

## 要約

`SandboxedRunner` は、AI Package の manifest（`ManifestPermissions`）から既定拒否の方針（`SandboxPolicy`）を作り、`SandboxBackend::prepare` の判定を通った後だけ、注入された `ProcessLauncher` で子プロセスを起動します。起動後は一定の間隔（`poll_interval`）で出力を取り出し、終了・制限時間（`timeout`）・キャンセル要求のいずれかまで監視します。結果は `SandboxedRunnerExitReport` に、最終状態、結果の種類、終了コードまたはシグナル、標準出力と標準エラーの捕捉結果を入れて返します。

隔離を提供しない backend（`NullSandboxBackend` など）は、隔離が必要な方針を明示の許可が無い限り起動しません。この拒否の経路は backend の判定と runner の判定の二段で守ります。

runner の中核は時計とプロセス生成を持ちません。時間は待機回数と `poll_interval` の積で論理的に進め、プロセス生成は `ProcessLauncher` へ閉じ込めます。そのため、テストは偽の launcher で決定的に検査できます。

## 目的と範囲

目的は、AI Package の実行を「判定してから起動し、暴走しても本体を巻き込まない」形で行う process core を定めることです。OS 固有の隔離は `SandboxBackend` の派生クラスに任せ、runner は判定・起動・監視・報告の順序を保証します。

範囲に含むもの:

- 状態機械（created、prepared、running、exited、killed、failed）と遷移の検査
- manifest からの方針作成（`PolicyBuilder`）と backend の判定（`prepare`）
- 隔離の要否に基づく拒否の経路
- 注入可能な起動口（`ProcessLauncher` と `ProcessSession`）
- 権限と資源上限を起動設定へ反映する接続口（`SandboxBackend::apply_to_launch`）
- timeout、キャンセル、強制終了と grace の確認
- 標準出力・標準エラーの上限つき捕捉
- 構造化された終了報告と、本文を含まない要約 JSON

範囲に含まないもの:

- Windows 向けの実プロセス launcher。POSIX 向けは `PosixProcessLauncher`（fork・exec・パイプ）として実装済みです。Windows では起動を失敗として報告します
- OS 固有の完全隔離（seccomp、job object、namespace、cgroup）。`SandboxBackend` の派生として別途実装します
- 作業ディレクトリ以外の資源上限の実強制。上限の強制は backend の責務です
- 許可一覧（ホスト名、読み取りパス）の中身の強制

## 状態

`PosixProcessLauncher` は次を守ります。実行ファイルは絶対パスだけを受け付け、PATH は探しません。子の環境変数は設定で渡したものだけにします。標準入力は `/dev/null` にします。exec に失敗した子は終了コード 127 で終わります。

子は専用のプロセスグループで動かします。timeout とキャンセルではグループ全体へ SIGKILL を送り、正常終了やクラッシュの場合も、回収の直前にグループに残った子孫を止めます。子が `setsid` などでグループを抜けた場合は追跡できないため、その防止は OS 別 backend（#79 の派生）が担います。端末の Ctrl-C は子へ直接届かないため、呼び出し側は `cancel_requested` で中止します。

```mermaid
stateDiagram-v2
    [*] --> created
    created --> prepared: backend が受理
    created --> failed: 設定不正・方針拒否・backend 拒否・隔離拒否
    prepared --> running: 起動成功
    prepared --> failed: 起動失敗
    running --> exited: 子プロセスが終了
    running --> killed: timeout またはキャンセル
    running --> failed: 途中の失敗
```

`exited`、`killed`、`failed` からは遷移しません。`sandboxed_runner_transition_allowed` がこの表を定め、`SandboxedRunner` は表に無い遷移を `std::logic_error` として扱います。

ただし、実行中に例外が出て `run` の `catch` へ入った場合の報告確定（`finish_failed`）だけは例外です。この経路では、終端状態（`killed` や `exited`）から `failed` へ直接設定し、報告の状態を `failed` にします。表の遷移として扱わないのは、例外の後始末で再び例外を投げないためです。

## 実行の流れ

0. backend の名前と能力を取得します。取得中に例外が出たら、`internal_error` にして起動しません。
1. オプションと起動設定を検査します。`timeout` と `poll_interval` は正の値で、`poll_interval` は `timeout` 以下である必要があります。作業ディレクトリは空であってはいけません。不正なら起動せず `invalid_config` にします。
2. `PolicyBuilder` で方針を作ります。manifest の検査に失敗したら `policy_rejected` にします。
3. `backend.prepare(policy, launch)` で判定します。`refused` なら `refused_by_backend` にし、未対応の項目を報告に入れます。
4. `required_enforcement(policy)` が空でなく、未隔離で動く起動（backend が隔離を提供しない、または backend が強制できない項目を残したまま `accepted_unisolated` で受理した）で、`allow_unisolated` も無ければ、`refused_unisolated` にします。
5. 起動設定の複製を `backend.apply_to_launch` に渡し、権限と資源上限を反映させます。反映できなければ起動せず `refused_by_backend` にします。
6. 状態を prepared にし、`launcher.launch` を呼びます。失敗なら `launch_failed` にします。
7. 状態を running にし、監視を始めます。

監視では、次の順序を `poll_interval` ごとに繰り返します。

- 出力を取り出して捕捉する
- キャンセル要求を確認する。要求があれば強制終了して `cancelled` にする
- 論理時間を `poll_interval` だけ進め、終了を待つ
- 終了していれば、残りの出力を取り込み、シグナルなら `crashed`、終了コード0なら `completed`、それ以外は `nonzero_exit` にする
- 論理時間が `timeout` 以上なら強制終了して `timed_out` にする

強制終了の後は、`kill_grace_polls` の回数だけ終了を確認します。終了できた場合は、そのシグナルや終了コードを報告に入れます。終わらなければ終了情報は空のままにします。

## 出力の捕捉

標準出力と標準エラーは別々に `CapturedStream` で捕捉します。上限（`stdout_limit_bytes`、`stderr_limit_bytes`）までは本文を保持し、超えた分は捨てて `truncated` を立てます。総バイト数（`total_bytes`）は上限を超えても数え続けます。これにより、暴走した出力でもメモリを使い切らず、どれだけ出力されたかを報告できます。

要約 JSON（`summarize_sandboxed_runner_report`）は本文を含めません。バイト数、保持したバイト数、打ち切りの有無だけを書きます。これにより、ログに AI の出力が漏れません。

## 拒否の経路

隔離が必要な方針を隔離しない backend で起動しないよう、判定は二段になっています。

| 段階          | 条件                                   | 結果                              |
| ----------- | ------------------------------------ | ------------------------------- |
| backend の判定 | 要求項目を強制できない                          | `refused_by_backend`（未対応の項目を報告） |
| runner の判定  | 隔離が必要で、隔離を提供せず、`allow_unisolated` が偽 | `refused_unisolated`            |

`NullSandboxBackend` は既定拒否の方針（ネットワーク・子プロセスなどを許可しない）を強制できません。そのため、manifest が空でも既定拒否の項目が強制対象になり、既定では起動を拒否します。明示の許可（backend の `allow_unenforced_policy` と runner の `allow_unisolated` の両方）がある場合だけ、未隔離のまま起動し、報告の `unisolated` を立てます。

`unisolated` は、次のどちらかの場合に立ちます。

- backend が隔離を提供しない（`provides_isolation` が偽）。
- backend の判定が `accepted_unisolated` になった。`provides_isolation` が真でも、強制できない項目を残して受理された場合が該当します。

## 報告

`SandboxedRunnerExitReport` の主な項目は次のとおりです。

- `state`、`outcome`：最終的な段階と結果の種類
- `backend_name`、`provides_isolation`、`unisolated`：どの backend で、隔離の有無と未隔離での起動かどうか（`unisolated` の規則は上の「隔離が必要な方針」の節を参照）
- `unsupported_features`：backend が強制できなかった項目
- `exit_code`、`signal`：終了の情報。取れなければ空
- `elapsed`：論理時間。`poll_interval` の積み上げ
- `standard_output`、`standard_error`：捕捉結果
- `message`：人が読むための日本語の理由

## 検証

`tests/ai_package_sandboxed_runner_test.cpp` は偽の launcher と偽の session を使い、実プロセスを生成せずに検査します。主な検査は次のとおりです。

- 状態機械の遷移表と、終了後に戻れないこと
- 空の方針の成功、出力の捕捉、経過時間
- 隔離 backend の拒否、未隔離の明示許可、runner の隔離拒否
- timeout による強制終了と、終了シグナルの記録
- クラッシュ（シグナル）と0以外の終了コードの区別
- キャンセル、起動失敗、設定不正、方針の拒否
- 出力の上限と打ち切り、run の二重呼び出しの拒否
- 要約 JSON の形式と、本文を含まないこと

`tests/ai_package_sandboxed_runner_posix_test.cpp` は `PosixProcessLauncher` と組み合わせ、実プロセスで検査します（POSIX のみ、CTest 名 `ai_package_sandboxed_runner_posix_test`）。完了と出力の捕捉、0以外の終了コード、timeout による SIGKILL、子が起こした孫プロセスの終了、自分に SIGSEGV を送る子のクラッシュ報告と、その後の runner の再利用、キャンセル、相対パスの起動失敗を確かめます。クラッシュ隔離は、子が落ちても呼び出し側のプロセスが残ることで示します。

標準の検査は次のコマンドで行います。

```text
g++ -std=c++20 -Wall -Wextra -Werror -Iai_package/include \
    tests/ai_package_sandboxed_runner_test.cpp \
    ai_package/src/sandboxed_runner.cpp ai_package/src/sandbox_backend.cpp \
    ai_package/src/sandbox_policy.cpp ai_package/src/manifest_permissions.cpp
```

## 判断記録

- 時間は実時計ではなく論理時間で進めます。待機回数と `poll_interval` の積で `timeout` を判定するため、テストが時間に依存せず、同じ結果を繰り返せます。
- 既定拒否の方針は、隔離が無い backend では必ず強制対象になります。そのため、空の manifest でも `NullSandboxBackend` は起動しません。これは既存の `required_enforcement` の定義に従う意図どおりの動きです。
- 隔離が必要な方針の拒否を backend と runner の二段にしました。backend の実装を誤っても、runner が未隔離の起動を止めます。
- `run` は1回だけ呼べます。再実行は状態機械の観点で不正な遷移になるため、`std::logic_error` にしました。
- 要約 JSON は本文を含めません。AI の出力をログへ流さないためです。
- 権限と資源上限の反映口は3案を比べました。backend の `apply_to_launch`（採用）は、能力を報告する側と反映する側が同じで食い違いません。`ProcessLauncher::launch` に方針を渡す案は起動口の全実装が変わり、runner のオプションに関数を足す案は能力の報告と反映が別々になるため、退けました。

## 接続口と未実装（#63）

Issue #63 の完了条件（isolated process runner、crash isolation、timeout、tests）は、この process core と試験で満たしています。「isolated」はゲーム本体と別プロセスで動かすことを指し、OS による権限の隔離は含みません。次は未接続または未実装です。

- OS 固有の隔離（seccomp、job object、namespace、cgroup）と、資源上限の実強制。`SandboxBackend`（#79 の境界）の派生クラスが `capabilities` で能力を報告し、`apply_to_launch` で起動設定へ反映します。OS 固有の完全な sandbox backend は #63 の非対象です。
- 許可一覧（ホスト名、読み取りパス）の中身の強制。同じく #79 の境界の派生クラスが担います。
- Windows 向けの実プロセス launcher は未実装です（#63 の残り。この作業環境ではビルドと実行を検証できないためです）。現状は起動失敗として報告します。方式は次の2案を比べ、案Aを採用します。
  - 案A（採用）: `CreateProcess` を `CREATE_SUSPENDED` で起動し、job object に入れてから再開します。`TerminateJobObject` と `KILL_ON_JOB_CLOSE` で子孫まで終了できます。
  - 案B（退けた）: `TerminateProcess` だけで監視します。孫プロセスが timeout の後も残るためです。

## 関連文書

- [AI Package サンドボックス backend 共通インターフェース](AI_PACKAGE_SANDBOX_BACKEND.md)
- [AI Package manifest 権限](AI_PACKAGE_MANIFEST_PERMISSIONS.md)
- [AI Package integrity checker](AI_PACKAGE_INTEGRITY_CHECKER.md)
