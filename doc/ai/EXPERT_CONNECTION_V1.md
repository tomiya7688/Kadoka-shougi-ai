# Expert 接続 v1（ユキムラ → 賢者メリースライム）

- 目的: 賢者メリースライム（#443）が専門AIのユキムラ（#305）を Expert として呼ぶ時の、予算の割当と、根の証拠の統合の規則を定めます。
- 状態: 一部実装（呼び出し側の接続は実装済み。ユキムラの実体の登録と、実体を使う対局の確認は未実装。依存: #305）
- 最終確認日: 2026-12-28

> 要約: メリースライム側の `ConnectedExpertEngine` が、局面と1手の残量から経路を決め、予算を割り当てて Expert を呼び、根の証拠を記録して着手を返します。時間が少ない局面と戦術局面は、高速 Alpha-Beta Expert（`yukimura`）だけに割り当てます。取消し・期限切れ・全 expert 失敗・異尺度でも、合法手と記録が残ります。ユキムラの実体（#305 の YukiExpert）は登録の口だけを用意し、未接続です。

この文書の日本語版が正本です。

## 背景と現状

Issue #518 は「ユキムラ側の Expert 境界は実装済み」と書いていますが、2026-12-28 時点の origin/main には含まれていません（#305 の枝にあります）。#443 の ExpertRunner も main にありません。そのため、接続は依存の無い形で本モジュール（`tools/expert_connection`）に作り、#305 の実体を差す口だけを未接続にしました。

上位の方針は [賢者メリースライムの構成](../specifications/SAGE_COMPOSITION_V1.md) と [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) の実装詳細 v3 に従います。

## 接続の流れ

1. `ConnectedExpertEngine` が Core の合法手を作り、戦術局面かを判定する
1. `choose_route` が経路を決め、`plan_budget` が残量を割り当てて最終確定分を予約する
1. `run_experts` が各 expert を順に呼び、根の証拠と実行時間を記録する
1. 全体と尺度ごとに統合し、`select_root_evidence` が着手の証拠を選ぶ
1. 選べなければ最初の合法手を使い、`DecisionRecord` に残す

## 予算の割当（plan_budget）

Issue #518 の「BudgetPlanner が時間・ノード・取消を SearchLimits へ割り当て、最終確定分を予約する」のうち、割当と予約の計算を実装しました。

| 項目                | 規則                                                 | 値と根拠                                                                 |
| ----------------- | -------------------------------------------------- | -------------------------------------------------------------------- |
| 最終確定の予約（時間）       | 残量の1割と下限の大きい方を、残量で切り詰める                            | 下限 300 ms（#518）。根拠は `tests/usi_match` の `timeout_margin_ms=300` と同じ桁 |
| 最終確定の予約（割合）       | 残量とノード上限の 10%（#518）                                | 既存の類似値が無いため Issue #518 の既定値。実測後に見直す                                  |
| 配分                | 残りを expert 数で均等に割る。端数は最終確定に残す                      | 合計は残量と一致する                                                           |
| ノード上限             | 同じ割合で予約し、残りを均等に割る                                  | 合計は上限と一致する                                                           |
| SearchLimits への変換 | `to_search_limits` で時間とノード上限を入れる。深さ上限は空のまま。負の時間は拒否 | `SearchLimits` の既存項目に合わせる                                            |
| 取消し               | `std::stop_token` を呼び出し口へ渡す                        | 下の「取消しと期限」                                                           |

実装: `plan_budget` と `to_search_limits`（`expert_connection.hpp`）。

## 取消しと期限（run_experts）

| 状況                           | 扱い                                                     |
| ---------------------------- | ------------------------------------------------------ |
| 呼ぶ前に取消し済み                    | 呼ばずに根手の無い `Cancelled` を記録する                            |
| 実行中の取消し                      | expert が `stop_token` を見て途中結果（`Cancelled`）を返す。強制停止はしない |
| 割当が 0 ms、または残量から予約を引いた期限を過ぎた | 呼ばずに `Deadline` を記録する                                  |
| 完了を申告したが割当 + 50 ms を超えた      | `Deadline` に変える（猶予は仮値 #518）                            |
| 呼び出し口の例外                     | `Failed` を記録し、他の expert は続ける                           |

比べた案は次のとおりです。

- 取消しの渡し方: `SearchLimits` に項目を足す案は、全 Engine の型を変え、取消しを見ない Engine があるため退けました。呼び出し口の引数 `std::stop_token`（C++20 標準）にしました。
- 超過した結果: 捨てる案は、他に結果が無い時に途中の合法手まで失うため退けました。`Deadline` として順位を下げます。

## 経路の割当（choose_route）

| 順   | 条件                         | 経路            |
| --- | -------------------------- | ------------- |
| 1   | `yukimura` が未登録            | 全 expert に均等  |
| 2   | 1手の残量が 1000 ms 以下（仮値 #518） | `yukimura` だけ |
| 3   | 手番が王手されている、または王手をかける合法手がある | `yukimura` だけ |
| 4   | その他                        | 全 expert に均等  |

- 時間が少ない時に分割すると深さが落ちるため、重み付きの分割ではなく単独の割当にしました。重みの根拠となる実測がまだありません。
- 戦術局面の定義は、駒を取れる手を含める案では中盤のほぼ全局面が該当するため、王手に限りました。
- 時間制限の無い要求は、残量 5000 ms（仮値 #518）として扱います。

## ユキムラの登録の口

接続は、ライブラリのリンクにしました。`kadoka_yuki_cli search` の JSON を使う案は、短い持ち時間でプロセス起動の費用がかかり、この CLI も main に無いため退けました。

`register_expert(kYukimuraExpertId, search)` の `search` は、局面・`SearchLimits`・`stop_token` を受け取り、`RootEvidence`（根手は USI）を返します。#305 の YukiExpert を差す時はここで結果を詰め替えます（未実装、依存: #305）。Core の合法手に無い根手、完了なのに根手が無い結果、有限でない評価値は、その expert の失敗になります。

## 根の証拠の統合（fuse_root_evidence）

各 expert は `RootEvidence` を返します。項目は、expert_id、根手（USI）、尺度（センチポーン・勝率）、種別（Exact・Estimate・Lower・Upper）、評価値、完了深さ、ノード数、停止理由（完了・期限・取消し・ノード上限・失敗）、fallback の有無、版です。

統合の順序は次のとおりです。

1. 入力を検証する（expert_id が空、評価値が有限でない、完了した証拠で根手が空、は拒否）
1. 失敗した証拠を外す。残りが無ければ `AllFailed`（全 expert 失敗）
1. 尺度が混在すれば `MixedScale` を返し、統合しない（異尺度）
1. 厳密（Exact）な証拠どうしで根手が違えば `ContradictoryExact` を返す（矛盾）
1. 次の順で1つ選ぶ: 種別（Exact、Estimate、Lower と Upper）、完了した結果（途中停止より優先）、主探索（fallback より優先）、深さ、ノード数、expert_id の辞書順

Lower と Upper は点の値ではないため、点の推定より後に置きます。途中で止まった結果は、期限・取消しの時に「最後の完了結果」へ戻すための扱いです。expert_id の辞書順は、入力の順序に依らず同じ結果にするための最後の基準です（同一条件での再現）。

`fuse_by_scale` は尺度ごとに同じ規則で統合します。全体が `MixedScale` の時、`select_root_evidence` は登録順で最初の使える証拠（主 expert）の尺度の結果を使います。尺度を換算する案は校正の実測が無いため退け、着手しない案は対局が続かないため退けました。根手の無い中断の証拠は、使わないだけで不正にはしません。

証明の検証（終局判定による checker）は本モジュールに含めません。厳密な証拠を Exact として返すのは expert 側の責任です（依存: #217）。

## テストの fixture

`tests/expert_connection_test.cpp`（`kadoka_expert_connection_test`）で次を検証します。

- 予算: 均等割当、最終確定の予約、下限の適用、残量不足、ノード上限の端数、不正入力、SearchLimits への変換（時間・ノード上限・無制限・負の時間の拒否）
- 受け口: 割当が呼び出し口へ渡ること、例外が Failed になること、全失敗、異尺度、空・不正な入力の拒否
- 統合: 空の入力、全失敗、途中結果、厳密な証拠の優先、境界の順位、異尺度、矛盾、入力順、fallback、不正入力

`tests/expert_connection_game_test.cpp`（`kadoka_expert_connection_game_test`）は、短い時間と通常の時間を交互にした最大30手の自己対局で、経路・呼んだ expert・記録を毎手確かめます。王手の局面、取消し、期限切れ、非合法手による全失敗、異尺度も確かめます。`yukimura` の口には汎用 αβ（深さ1）の代役を差しています。ユキムラの実体の確認ではありません（#305）。

## 未実施（依存先を含む）

| 項目                                      | 状態           | 依存   |
| --------------------------------------- | ------------ | ---- |
| YukiExpert の実体を `yukimura` の口に登録する      | 未実装          | #305 |
| ユキムラの実体を使う対局で、呼び出しと根の証拠の記録を確認する（受け入れ条件） | 未実施。代役では確認済み | #305 |

`ConnectedExpertEngine` を #443 の MerrySlimeEngine や Registry へ組み込む作業は、#443 の範囲です。

## 関連

- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- [賢者メリースライムの合格条件](../specifications/SAGE_STRENGTH_TARGET.md)
- [欠落リスト: yuki](../development/gap_lists/yuki.md)
- Issue: [#305](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/305)、[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)、[#518](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/518)
