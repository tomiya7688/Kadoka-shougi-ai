# Expert 接続 v1（ユキムラ → 賢者メリースライム）

- 目的: 賢者メリースライム（#443）が専門AIのユキムラ（#305）を Expert として呼ぶ時の、予算の割当と、根の証拠の統合の規則を定めます。
- 状態: 一部実装（純粋部分、SearchLimits への変換、ユキムラの YukiExpert からの根の証拠の作成。ExpertRunner・取消し・対局への接続は未実装）
- 最終確認日: 2026-12-26

> 要約: 残り時間とノードを expert へ均等に割り当て、最終確定の分を予約します（`plan_budget`）。割当は `SearchLimits` の時間とノード上限へ変換できます（`to_search_limits`）。各 expert の根の証拠（厳密・推定・境界、完了深さ、停止理由、fallback）を、尺度が同じ時だけ統合します（`fuse_root_evidence`）。異尺度、矛盾する厳密な証拠、全 expert 失敗は、統合せずに理由を返します。この純粋部分は `tools/expert_connection` に実装済みです。ユキムラの YukiExpert から根の証拠を作る接続（`make_yukimura_root_evidence`）も実装済みです。メリースライムの ExpertRunner への接続と取消しは依存先の実装待ちで、未実装です（依存: #443）。

この文書の日本語版が正本です。

## 背景と現状

Issue #518 は「ユキムラ側の Expert 境界（`YukiExpert`・`ExpertManifest`・`RootEvidence`）は実装済み」と書いていますが、2026-12-23 時点の origin/main では、これらの名前のコードは見つかりませんでした（`rg` で 0 件）。ユキムラの状態は [欠落リスト](../development/gap_lists/yuki.md) と [#305 の棚卸し](../ai_catalog/ISSUES_356-302.md) が正本で、「賢者メリースライムExpertとして利用可能」は未実装です。そのため、この文書は依存先が無くても作れる部分（予算の割当と、根の証拠の統合の純粋関数）だけを実装対象にしました。

2026-12-26 に #305 の枝（`YukiExpert`・`ExpertManifest`・`choose_move`）を取り込み、`make_yukimura_root_evidence` で YukiExpert の結果を根の証拠にする接続を追加しました。ExpertRunner（#443）は未実装です。

上位の方針（ExpertRunner の位置づけ、証拠の種類、予算の扱い）は [賢者メリースライムの構成](../specifications/SAGE_COMPOSITION_V1.md) と [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) の実装詳細 v3 に従います。この文書では、同じ内容を繰り返さず、接続の規則だけを書きます。

## 接続の流れ

1. `PositionDiagnosis` が残り時間と局面の難しさを見る（#443。未実装）
2. `plan_budget` が残量を expert へ割り当て、最終確定分を予約する（実装済み）
3. `ExpertRunner` が各 expert を呼ぶ（ユキムラの呼び出し口 `make_yukimura_root_evidence` は実装済み。ExpertRunner 本体は未実装。依存: #443）
4. `fuse_root_evidence` が根の証拠を統合する（実装済み）
5. `MoveSelector` が最終手を決める（未実装。依存: #443）

## ユキムラの根の証拠への接続（make_yukimura_root_evidence）

`tools/expert_connection/src/yukimura_adapter.cpp` の `make_yukimura_root_evidence` は、#305 の `YukiExpert::choose` を予算（ミリ秒）で呼び、結果を `RootEvidence` にします。別ライブラリ `kadoka_shogi_expert_yukimura_adapter` にしてあるため、純粋部分（`kadoka_shogi_expert_connection`）はリンクを増やしません。

| 項目 | 規則 | 値と根拠 |
| ---- | ---- | ---- |
| expert_id・版 | `ExpertManifest` の id（yukimura）と network_version（1） | #305 の定義 |
| 根手 | `move_to_usi` で USI にする。合法手が無い、または表せない時は失敗 | 既存の USI 変換 |
| 種別 | Estimate（NNUE の評価は推定で、証明された値ではない） | Exact は検証済みの証明に限る（#217） |
| 尺度・単位 | Centipawn。score は整数の固定小数点 | 仮の値（#518）。単位は #305 の確定待ち |
| 停止理由 | 完了深さが帯の最大深さに届けば Completed、届かなければ Deadline | 仮の値（#518）。ChoiceResult に停止理由が無いため |
| fallback | false | 主探索のみ |
| 予算 0 以下 | 探索せず Failed（根手は空） | ExpertRunner 側の扱いは #443 で定める |
| 例外 | 送出せず、Failed の証拠として返す | — |

取消し（cancel）は YukiExpert に入口が無いため含めません（未実装。依存: #305、#443）。

## 予算の割当（plan_budget）

Issue #518 の「BudgetPlanner が時間・ノード・取消を SearchLimits へ割り当て、最終確定分を予約する」のうち、割当と予約の計算を実装しました。

| 項目          | 規則                                                       | 値と根拠                                                                 |
| ----------- | -------------------------------------------------------- | -------------------------------------------------------------------- |
| 最終確定の予約（時間） | 残量の1割と下限の大きい方を、残量で切り詰める                                  | 下限 300 ms（#518）。根拠は `tests/usi_match` の `timeout_margin_ms=300` と同じ桁 |
| 最終確定の予約（割合） | 残量とノード上限の 10%（#518）                                      | 既存の類似値が無いため Issue #518 の既定値。実測後に見直す                                  |
| 配分          | 残りを expert 数で均等に割る。端数は最終確定に残す                            | 合計は残量と一致する                                                           |
| ノード上限       | 同じ割合で予約し、残りを均等に割る                                        | 合計は上限と一致する                                                           |
| SearchLimits への変換 | `to_search_limits` で時間とノード上限を入れる。深さ上限は空のまま。負の時間は拒否 | `SearchLimits` の既存項目に合わせる                                                 |
| 取消し         | 取消しの伝達は未実装（依存: #443 の ExpertRunner と Engine の cancel 契約） | —                                                                    |

実装: `tools/expert_connection/include/kadoka/expert_connection/expert_connection.hpp` の `plan_budget`。`to_search_limits` は、1つの expert の割当を `SearchLimits`（`engine/include/kadoka/engine.hpp`）の時間とノード上限へ変換します（実装済み）。取消しは `SearchLimits` に項目が無いため含めず、Engine の cancel 契約の確定後に追加します（未実装。依存: #443）。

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
- ユキムラ接続（`kadoka_expert_yukimura_adapter_test`）: 実の YukiExpert から根手・種別・尺度・版を得ること、予算 0 の失敗、失敗の証拠を外すこと、異尺度の拒否、全 expert 失敗、予算配分から探索までの経路
- 統合: 空の入力、全 expert 失敗、期限切れと取消しの途中結果、厳密な証拠の優先、境界の順位、異尺度（失敗した異尺度は除外）、矛盾する厳密な証拠、入力順に依らない決定、fallback の順位、不正入力

## 未実施（依存先を含む）

| Issue #518 の項目                                                                 | 状態                                             | 依存                                                                        |
| ------------------------------------------------------------------------------ | ---------------------------------------------- | ------------------------------------------------------------------------- |
| ExpertRunner から YukiExpert を呼ぶ接続（ライブラリのリンクまたは `kadoka_yuki_cli search` の JSON） | 呼び出し口（`make_yukimura_root_evidence`）は実装済み。ExpertRunner 本体は未実装 | #443（ExpertRunner）                                |
| BudgetPlanner から SearchLimits への変換、取消しの伝達                                      | 変換（時間・ノード上限）は実装済み（`to_search_limits`）。取消しは未実装 | #443、Engine の cancel 契約                                                   |
| RootEvidence を EvidenceFusion が尺度ごとに扱う                                         | 純粋部分を実装（統合の規則）。対局中の証拠の記録は未実装                   | #443、#305                                                                 |
| 取消し・期限切れ・全 expert 失敗・異尺度の fixture                                              | 純粋関数の fixture と、YukiExpert を使う fixture（失敗・異尺度・全失敗）は実装済み。取消しは未実装 | 取消し: #443 の v3 と Engine の cancel 契約（未実装。依存: #443）                  |
| メリースライムが時間の少ない・戦術局面でユキムラへ予算を割り当てる経路                                            | 未実装                                            | #443（PositionDiagnosis と BudgetPlanner の接続）、#305                          |
| 対局での確認（ユキムラが Expert として呼ばれ、root evidence が記録される）                               | 未実施                                            | #305、#443、USI 対局ランナー（[USI 対局ランナー](../specifications/USI_MATCH_RUNNER.md)） |

## 関連

- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- [賢者メリースライムの合格条件](../specifications/SAGE_STRENGTH_TARGET.md)
- [欠落リスト: yuki](../development/gap_lists/yuki.md)
- Issue: [#305](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/305)、[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)、[#518](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/518)
