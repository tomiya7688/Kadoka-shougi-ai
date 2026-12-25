# Expert 接続 v1（ユキムラ → 賢者メリースライム）

- 目的: 賢者メリースライム（#443）が専門AIのユキムラ（#305）を Expert として呼ぶ時の、予算の割当と、根の証拠の統合の規則を定めます。
- 状態: 一部実装（純粋部分、SearchLimits への変換、呼び出しの I/F `run_budgeted_experts`。YukiExpert・ExpertRunner の実体への接続、取消し、対局への接続は未実装）
- 最終確認日: 2026-12-25

> 要約: 残り時間とノードを expert へ均等に割り当て、最終確定の分を予約します（`plan_budget`）。割当は `SearchLimits` の時間とノード上限へ変換できます（`to_search_limits`）。各 expert の根の証拠（厳密・推定・境界、完了深さ、停止理由、fallback）を、尺度が同じ時だけ統合します（`fuse_root_evidence`）。異尺度、矛盾する厳密な証拠、全 expert 失敗は、統合せずに理由を返します。この純粋部分は `tools/expert_connection` に実装済みです。呼び出しの I/F（`run_budgeted_experts`）は、呼び出し関数を差し込む形で実装済みです（#518）。ユキムラの Expert 実体と、メリースライムの ExpertRunner への接続は依存先の実装待ちで、未実装です。

この文書の日本語版が正本です。

## 背景と現状

Issue #518 は「ユキムラ側の Expert 境界（`YukiExpert`・`ExpertManifest`・`RootEvidence`）は実装済み」と書いていますが、2026-12-23 時点の origin/main では、これらの名前のコードは見つかりませんでした（`rg` で 0 件）。2026-12-25 の再確認（#518 の続き作業、origin/main db50c94）でも、`YukiExpert`・`ExpertManifest`・`ExpertRunner`・`EvidenceFusion`・`PositionDiagnosis`・`BudgetPlanner` の実体は見つからず、`engine/include/kadoka/engine.hpp` の `SearchLimits` には取消しの項目が無いことを確認しました。そのため、依存先で不可能な項目は実装せず、下の「未実施」に理由を残します。ユキムラの状態は [欠落リスト](../development/gap_lists/yuki.md) と [#305 の棚卸し](../ai_catalog/ISSUES_356-302.md) が正本で、「賢者メリースライムExpertとして利用可能」は未実装です。そのため、この文書は依存先が無くても作れる部分（予算の割当と、根の証拠の統合の純粋関数）だけを実装対象にしました。

上位の方針（ExpertRunner の位置づけ、証拠の種類、予算の扱い）は [賢者メリースライムの構成](../specifications/SAGE_COMPOSITION_V1.md) と [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) の実装詳細 v3 に従います。この文書では、同じ内容を繰り返さず、接続の規則だけを書きます。

## 接続の流れ

1. `PositionDiagnosis` が残り時間と局面の難しさを見る（#443。未実装）
2. `plan_budget` が残量を expert へ割り当て、最終確定分を予約する（実装済み）
3. `ExpertRunner` が各 expert を呼ぶ（I/F の `run_budgeted_experts` は実装済み。Expert 実体の差し込みは未実装。依存: #443 の ExpertRunner、#305 の YukiExpert）
4. `fuse_root_evidence` が根の証拠を統合する（実装済み）
5. `MoveSelector` が最終手を決める（未実装。依存: #443）

## 予算の割当（plan_budget）

Issue #518 の「BudgetPlanner が時間・ノード・取消を SearchLimits へ割り当て、最終確定分を予約する」のうち、割当と予約の計算を実装しました。

| 項目          | 規則                                                       | 値と根拠                                                                 |
| ----------- | -------------------------------------------------------- | -------------------------------------------------------------------- |
| 最終確定の予約（時間） | 残量の1割と下限の大きい方を、残量で切り詰める                                  | 仮の値（#518）: 下限 300 ms。本文に根拠は無い。`tests/usi_match` の `timeout_margin_ms`（既定 500、テストの設定 300）と同じ桁を目安にした |
| 最終確定の予約（割合） | 残量とノード上限の 10%（#518）                                      | 仮の値（#518）: 既存の類似値が無いため Issue #518 の既定値。実測後に見直す                                  |
| 配分          | 残りを expert 数で均等に割る。端数は最終確定に残す                            | 合計は残量と一致する                                                           |
| ノード上限       | 同じ割合で予約し、残りを均等に割る                                        | 合計は上限と一致する                                                           |
| SearchLimits への変換 | `to_search_limits` で時間とノード上限を入れる。深さ上限は空のまま。負の時間は拒否 | `SearchLimits` の既存項目に合わせる                                                 |
| 取消し         | 取消しの伝達は未実装（依存: #443 の ExpertRunner と Engine の cancel 契約） | —                                                                    |

実装: `tools/expert_connection/include/kadoka/expert_connection/expert_connection.hpp` の `plan_budget`。`to_search_limits` は、1つの expert の割当を `SearchLimits`（`engine/include/kadoka/engine.hpp`）の時間とノード上限へ変換します（実装済み）。取消しは `SearchLimits` に項目が無いため含めず、Engine の cancel 契約の確定後に追加します（未実装。依存: #443）。

## 接続の I/F（run_budgeted_experts）

依存先（#305 の YukiExpert、#443 の ExpertRunner）が無くても試験できるように、呼び出しの骨組みを関数として実装しました（#518）。

| 項目 | 規則 |
| ---- | ---- |
| 差し込み点 | `ExpertCall` は `SearchLimits` を受け取り `RootEvidence` を返す関数です。`ExpertEntry` が expert_id と呼び出し関数の組を持ちます |
| 予算 | `plan_budget` の割当を expert ごとに `to_search_limits` で変換して渡します。`expert_count` は expert の数で置き換えます |
| 例外 | 呼び出し中に例外が出た expert は `Failed` の証拠にし、他の expert の結果は使えるようにします |
| expert_id | 返された証拠の expert_id は entry の値に揃えます（登録名を正とする） |
| 統合 | `fuse_root_evidence` で統合し、結果（`FusionResult`）と証拠の一覧を `ExpertRunOutcome` で返します |
| 入力の拒否 | expert が空、expert_id が空、残量が負は `std::invalid_argument` です |

実装: `run_budgeted_experts`（`tools/expert_connection/src/expert_connection.cpp`）。YukiExpert を `ExpertCall` として包む処理は、#305 の実体の実装後に追加します（未実装）。

## 根の証拠の統合（fuse_root_evidence）

各 expert は `RootEvidence` を返します。項目は、expert_id、根手（USI）、尺度（センチポーン・勝率）、種別（Exact・Estimate・Lower・Upper）、評価値、完了深さ、ノード数、停止理由（完了・期限・取消し・ノード上限・失敗）、fallback の有無、版です。

統合の順序は次のとおりです。

1. 入力を検証する（expert_id が空、評価値が有限でない、完了した証拠で根手が空、は拒否）
2. 失敗した証拠を外す。残りが無ければ `AllFailed`（全 expert 失敗）
3. 尺度が混在すれば `MixedScale` を返し、統合しない（異尺度）
4. 厳密（Exact）な証拠どうしで根手が違えば `ContradictoryExact` を返す（矛盾）
5. 次の順で1つ選ぶ: 種別（Exact、Estimate、Lower と Upper）、完了した結果（途中停止より優先）、主探索（fallback より優先）、深さ、ノード数、expert_id の辞書順

Lower と Upper は点の値ではないため、点の推定より後に置きます。途中で止まった結果は、期限・取消しの時に「最後の完了結果」へ戻すための扱いです。expert_id の辞書順は、入力の順序に依らず同じ結果にするための最後の基準です（同一条件での再現）。

証明の検証（Core の合法手・終局判定による checker）は本モジュールに含めません。厳密な証拠を Exact として受け取るのは、呼び出し側の責任です（依存: #217 の Core 正本）。

## テストの fixture

`tests/expert_connection_test.cpp`（`kadoka_expert_connection_test`）で次を検証します。

- 予算: 均等割当、最終確定の予約、下限の適用、残量不足、ノード上限の端数、不正入力、SearchLimits への変換（時間・ノード上限・無制限・負の時間の拒否）
- 接続の I/F: 残量の割当が SearchLimits に渡ること、例外の expert が Failed になり残りが採用されること、返された expert_id の上書き、全 expert 失敗、空の入力・expert_id 空・負の残量の拒否
- 統合: 空の入力、全 expert 失敗、期限切れと取消しの途中結果、厳密な証拠の優先、境界の順位、異尺度（失敗した異尺度は除外）、矛盾する厳密な証拠、入力順に依らない決定、fallback の順位、不正入力

## 未実施（依存先を含む）

| Issue #518 の項目                                                                 | 状態                                             | 依存                                                                        |
| ------------------------------------------------------------------------------ | ---------------------------------------------- | ------------------------------------------------------------------------- |
| ExpertRunner から YukiExpert を呼ぶ接続（ライブラリのリンクまたは `kadoka_yuki_cli search` の JSON） | I/F（`run_budgeted_experts`）は実装済み。YukiExpert の差し込みは未実装                                            | #305（YukiExpert の実体と境界）、#443（ExpertRunner）                                |
| BudgetPlanner から SearchLimits への変換、取消しの伝達                                      | 変換（時間・ノード上限）は実装済み（`to_search_limits`）。取消しは未実装 | #443、Engine の cancel 契約                                                   |
| RootEvidence を EvidenceFusion が尺度ごとに扱う                                         | 純粋部分を実装（統合の規則）。対局中の証拠の記録は未実装                   | #443、#305                                                                 |
| 取消し・期限切れ・全 expert 失敗・異尺度の fixture                                              | 純粋関数の fixture は実装済み。Expert の実体を使う fixture は未実装 | #305、#443 の v3                                                            |
| メリースライムが時間の少ない・戦術局面でユキムラへ予算を割り当てる経路                                            | 未実装                                            | #443（PositionDiagnosis と BudgetPlanner の接続）、#305                          |
| 対局での確認（ユキムラが Expert として呼ばれ、root evidence が記録される）                               | 未実施                                            | #305、#443、USI 対局ランナー（[USI 対局ランナー](../specifications/USI_MATCH_RUNNER.md)） |

## 関連

- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- [賢者メリースライムの合格条件](../specifications/SAGE_STRENGTH_TARGET.md)
- [欠落リスト: yuki](../development/gap_lists/yuki.md)
- Issue: [#305](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/305)、[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)、[#518](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/518)
