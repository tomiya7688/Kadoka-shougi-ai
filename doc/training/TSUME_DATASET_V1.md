# 詰み教師データ v1

- 状態: v1 仕様（純粋部分のみ実装。専用 recipe の宣言までを実装。学習・対局評価は未実装）
- 最終確認日: 2026-12-28
- 対象: [#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)（つめるやつ専用の教師データと学習・失敗収集）
- 関連: [Dataset Registry v1](DATASET_REGISTRY_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)、[Mistake Collector v1](MISTAKE_COLLECTOR_V1.md)、[欠落リスト tsumeru](../development/gap_lists/tsumeru.md)

## 要約

証明の結果から、詰み教師の正例・負例・unknown を決めます。正例は証明済みの勝ち、負例は証明済みの不成立だけにします。予算切れ・循環・未検査は unknown にし、負例にしません。分割は対局単位で行い、同じ局面が複数の分割に入ったら検出します。後続の結果との食い違いは、既存の Mistake Collector で収集します。専用の Dataset Recipe は、固定 digest を必須にする宣言として作ります。教師には主張の区分、出典、利用条件を持たせ、勝ちを逃した手への n-step 帰属は `tools/blame` を再利用します。学習本体と対局評価は未実装です。

## 目的と範囲

寄せ専用の AI が学ぶ教師を作るための、正負の決め方、分割、誤判定の収集の規則を定めます。対象は次の純粋な部分です。

- 証明状態から正負・unknown のラベルを決める。
- 証明の参照（`evidence_id`）がない正負の結論を拒否する。
- 出所の重複を拒否し、出所の順に整列する。
- 対局単位で再現可能に分割し、同じ局面が複数の分割に入る場合を検出する。
- 正負のラベルと後続の結果から誤判定を収集する。
- 主張の区分、出典、利用条件を検査する。
- 勝ちを逃した手へ n-step で責任を配る。
- 専用 Dataset Recipe（用途 training、固定 digest 必須）の宣言を作り、既存の `resolve_dataset_recipe` で解決できることを確認する。

対象外は次のとおりです。証明探索（詰み・必至・寄せの判定そのもの）、学習、対局による後続評価、保存形式（JSONL など）、dataset pool への Dataset の登録と digest の確定です。

## 証明状態とラベル

| 証明状態               | ラベル      | 意味                                    |
| ------------------ | -------- | ------------------------------------- |
| `proved_mate`      | positive | 詰みまたは必至の証明が得られた。`evidence_id` が必要     |
| `disproved_attack` | negative | 不詰の証明などで攻撃の成立が反証された。`evidence_id` が必要 |
| `budget_exhausted` | unknown  | 探索の予算が尽きた。負例にしない                      |
| `cycle_detected`   | unknown  | 循環により結論が出なかった。負例にしない                  |
| `not_examined`     | unknown  | 未検査。負例にしない                            |

「未証明を負例にしない」を、負例は反証済みの状態だけにすることで守ります。

## 主張の区分

正負（証明状態）とは別の軸として `TsumeCategory` を持ちます。`unspecified` は拒否します。

| 区分                     | 主張                            | 追加の条件                                                                        |
| ---------------------- | ----------------------------- | ---------------------------------------------------------------------------- |
| `mate`                 | 詰み                            | なし                                                                           |
| `brinkmate`            | 必至                            | なし                                                                           |
| `escape_allowing_move` | 着手後も攻撃が成立するか（負例が「逃れを許した手」）    | `move_id` が必要。`proved_mate` は矛盾として拒否。負例は着手前の勝ちの証明記録 `win_evidence_id` が必要 |
| `yose`                 | 寄せの成功（positive）・失敗（negative） | なし。対局の勝敗だけでは証明にしないため、証明がなければ unknown                                         |
| `attack_preparation`   | 次の攻撃手段（詰めろなど）が成立するか        | なし。証明探索が成立を示した場合だけ positive                                                   |

## 出所と分割

- 出所は `dataset_id`、`dataset_revision`、`sample_id` の組です。空は拒否し、同じ組の重複も拒否します。出力は出所の順に並べ、入力の順番に依存しません。
- 分割は [Dataset Splitter v1](DATASET_SPLITTER_V1.md) の `split_by_game` を使います。対局の識別子 `game_id` が分割の単位で、同じ対局は1つの分割にだけ入ります。比率は既存の既定値（学習 0.8、検証 0.1、テスト 0.1）を使います。新しい数値は決めていません。
- 分割のレコードIDは `出所の長さ:値` の連結です。区切り文字を含む値でも組が曖昧にならないようにします。
- 同じ局面（`position_key`）が2つ以上の分割に入る場合は、`find_position_leaks` が局面の識別子を返します。分割の作り直しは呼び出し側が行います。局面の識別子の定義（手数を除く局面表現など）は呼び出し側が決めます。

## 証明根拠、出典、権利

- `evidence_id` と `win_evidence_id` は、証明探索が発行する不透明な文字列です。形式と保存先は発行側が持ち、この文書では空かどうかだけを検査します。
- すべての教師に `source_ref`（棋譜や詰将棋の出典の参照）と `license`（利用条件）を必須にします。出典と利用条件を確認できないデータは取り込みません。
- 確認の手順は、取り込み側が出典の配布元と利用条件の原文を確認し、その名称を `license` に、参照先を `source_ref` に記録することです。記録内容の真偽は機械検査できません。
- `position_key` は、手数を除き、盤面、手番、持ち駒を含む局面表現（SFEN の先頭3項目に相当）とします。千日手の履歴は含めません。履歴に依存して結論が出ない場合は `cycle_detected`（unknown）になるためです。生成は Core の局面表現の側で行います。

## 勝ちを逃した手への帰属

`attribute_missed_wins` は、区分が `escape_allowing_move` の負例を、[blame](../../tools/blame/include/kadoka/blame/blame_assignment.hpp) の `assign_blame` へ渡します。

- 着手一覧には攻撃側の手だけを渡します。相手の手に責任を配らないためです。
- 崩壊の手数は逃れを許した手の手数+1、深刻度は1です。証明済みの勝ちを失うことを最大の損失とします。
- n は `BlameConfig::horizon`（手数単位）で、減衰は `discount` です。既定値（4、0.5）は `tools/blame` の値をそのまま使います。妥当性は #194 の評価で実測して見直します。
- unknown の教師は配分しません。

## 誤判定の収集

後続の「攻撃が成立した」は、同じ対局内で攻撃側が詰みに到達したことです。到達せずに終局した場合は成立しないとします。中断した対局は収集へ渡しません。期限を手数で区切る案は、根拠のある数値がないため退けました。

正例と負例を、後続の結果と比べて収集します。判定の組は次のとおりです。

| ラベル      | 予測（安全判定）    | 後続の観測         | 収集される種類                |
| -------- | ----------- | ------------- | ---------------------- |
| positive | 危険（攻撃が成立する） | 攻撃が成立しない → 安全 | false_positive（詰みと誤判定） |
| negative | 安全（成立しない）   | 攻撃が成立する → 危険  | false_negative（不詰の誤り）  |

収集と優先度は [Mistake Collector v1](MISTAKE_COLLECTOR_V1.md) の規則に従います。信頼度の下限 0.6 と高優先度の下限 0.9 は、既存の既定値をそのまま使います。unknown の結果は収集せず、`unknown_excluded` に数えます。

## 採否理由

- 採用: 既存の `split_by_game` と `collect_mistakes` を再利用します。同じ規則を二重に書くと、分割の漏洩や収集の基準がずれるためです。
- 採用: 未証明を負例にしない規則を、ラベル変換の中で固定します。負例の誤りは、後続の誤判定として収集されます。
- 退けた案: 予算切れを負例にする案。探索の限界を「不成立」と誤認し、負例が偏るため退けました。
- 退けた案: 新しい分割器を作る案。既存の分割器と役割が重なるため退けました。
- 採用: 区分を正負と別の軸にします。退けた案は、区分ごとに `TsumeLabel` や `ProofStatus` の値を増やす案です。組み合わせが増え、unknown の扱いが区分ごとにずれます。
- 採用: 既存の `tools/blame` を帰属に再利用します。`dataset_registry` の `license` は Dataset 単位なので、出典が混ざる詰み教師ではサンプル単位の `license` も持ちます。

## 専用 Dataset Recipe

`make_tsume_recipe` は、`TsumeRecipeSource`（`dataset_id`、`expected_digest`、`weight`）の一覧から `dataset::DatasetRecipe` を作ります。

- 用途は `training` に固定し、`require_pinned_digest` を true にします。digest を空にした source は、解決時に拒否されます。
- source が空、または `dataset_id` が空なら `std::invalid_argument` を送出します。重み・重複の検査は、既存の `resolve_dataset_recipe` に任せます。
- Dataset の登録（dataset pool への追加）と digest の確定は、#196 の統合で行います。この文書の recipe は、その受け皿の形だけを定めます。

## 未実装（依存先つき）

- 詰み・必至・寄せの証明探索（依存: [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）。この文書の `ProofStatus` は、その出力を受け取る入口です。
- 後続の結果（攻撃が成立したか）の取得（依存: 通常対局の評価。[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)）。
- 局面の識別子（SFEN など）の生成（依存: Core の局面表現）。
- Dataset pool への登録、digest の確定、学習本体（依存: Dataset Recipe の登録と学習本体。[#196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196) で統合）。
- 実データの出典と利用条件の確認（依存: 取り込むデータの選定）。
- 保存形式（JSONL など）と保存先。

## 実測後に決める値

信頼度の下限 0.6、高優先度の下限 0.9、帰属の n と減衰は、既存の既定値を使います。#194 の採用条件のとおり、同一条件の未学習評価で実測して見直します。

## テスト

`kadoka_tsume_dataset_test` は、証明状態からのラベル、証明記録の要否、出所の重複と順序、対局単位の分割と再現性、局面の漏洩の検出、誤判定の収集（unknown の除外と信頼度の下限を含む）、専用 recipe の形と解決（固定 digest の必須を含む）、区分・出典・利用条件の検査、勝ちを逃した手への帰属を確認します。CTest に `kadoka_tsume_dataset_test` の名前で登録しています。

再現手順は次のとおりです（1コアに限定して実行します）。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
taskset -c 0 nice -n 19 cmake --build build --target kadoka_tsume_dataset_test -j1
ctest --test-dir build -R kadoka_tsume_dataset_test --output-on-failure
```
