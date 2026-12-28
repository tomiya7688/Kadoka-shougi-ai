# 詰み教師データ v1

- 状態: v1 仕様（純粋部分のみ実装。専用 recipe の宣言までを実装。学習・対局評価は未実装）
- 最終確認日: 2026-12-28
- 対象: [#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)（つめるやつ専用の教師データと学習・失敗収集）
- 関連: [Dataset Registry v1](DATASET_REGISTRY_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)、[Mistake Collector v1](MISTAKE_COLLECTOR_V1.md)、[欠落リスト tsumeru](../development/gap_lists/tsumeru.md)

## 要約

証明の結果から、詰み教師の正例・負例・unknown を決めます。正例は証明済みの勝ち、負例は証明済みの不成立だけにします。予算切れ・循環・未検査は unknown にし、負例にしません。分割は対局単位で行い、同じ局面が複数の分割に入ったら検出します。後続の結果との食い違いは、既存の Mistake Collector で収集します。攻撃の種類と寄せの観測は証明状態と別の軸で持ち、逃した勝ちは既存の blame で直前の手へ配ります。専用の Dataset Recipe は、固定 digest を必須にする宣言として作ります。学習本体と対局評価は未実装です。

## 目的と範囲

寄せ専用の AI が学ぶ教師を作るための、正負の決め方、分割、誤判定の収集の規則を定めます。対象は次の純粋な部分です。

- 証明状態から正負・unknown のラベルを決める。
- 証明の参照（`evidence_id`）がない正負の結論を拒否する。
- 出所の重複を拒否し、出所の順に整列する。
- 対局単位で再現可能に分割し、同じ局面が複数の分割に入る場合を検出する。
- 正負のラベルと後続の結果から誤判定を収集する。
- 攻撃の種類、寄せの成否、証明根拠、出典と利用条件を区別して持つ。
- 局面の識別子を作り、局面が漏れない分割を作る。
- 逃した勝ちを直前の攻め側の手へ配る。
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

「未証明を負例にしない」を、負例は反証済みの状態だけにすることで守ります。寄せの成否と攻撃準備の区別は、次の節のとおり別の軸で持ちます。

## 攻撃の種類と寄せの観測

`AttackKind` は、何についての証明かを表します。証明状態（`ProofStatus`）とは独立です。

| 種類                | 意味      | 制約                                |
| ----------------- | ------- | --------------------------------- |
| `mate`            | 詰み      | なし                                |
| `hisshi`          | 必至      | なし                                |
| `escape_allowing` | 逃れを許す手  | `proved_mate` は拒否。反証できれば negative |
| `preparation`     | 攻撃準備の局面 | 正負の状態は拒否。常に unknown               |

寄せの成否（`YoseResult`）は実戦の観測です。証明ではないため、正負のラベルを変えません。`judge_yose_result` は終局までを観測し、次のように判定します。

- 成功: 攻め側が詰ませた、または受け側が投了した。
- 失敗: 攻め側が負けた。
- 判定不能: 引き分け、時間切れ、反則、中断。攻めの巧拙が原因とは限らないためです。

## 証明根拠と出典

- `evidence_id` は、証明記録の内容の SHA-256（`sha256:` と小文字16進64桁）です。正負の結論では必須で、証明器の識別子と版（`solver_id`）も必須です。証明記録の本体は、証明器の側（#191）が保存します。
- すべての教師で、出典（`source_ref`）と利用条件（`license`）を必須にします。
- `filter_by_license` は、呼び出し側が確認済みとした利用条件だけを残します。この文書では許可する利用条件を決めません。実データを使う人が出典を確認し、一覧を渡します。一覧が空なら全件を除外します。

## 出所と分割

- 出所は `dataset_id`、`dataset_revision`、`sample_id` の組です。空は拒否し、同じ組の重複も拒否します。出力は出所の順に並べ、入力の順番に依存しません。
- 分割は [Dataset Splitter v1](DATASET_SPLITTER_V1.md) の `split_by_game` を使います。対局の識別子 `game_id` が分割の単位で、同じ対局は1つの分割にだけ入ります。比率は既存の既定値（学習 0.8、検証 0.1、テスト 0.1）を使います。新しい数値は決めていません。
- 分割のレコードIDは `出所の長さ:値` の連結です。区切り文字を含む値でも組が曖昧にならないようにします。
- 局面の識別子は `position_key_from` で作ります。SFEN から手数を除いた、盤面・手番・持ち駒です。千日手の履歴は含めません。先後反転と左右反転は同一視しません。
- `split_without_position_leak` は、局面を共有する対局を推移的に1組にしてから分割します。組の名前は最小の `game_id` です。比率は組の数に適用するため、大きな組があると件数の比率はずれます。割り当ての `game_id` と対局数は元の値です。
- 局面の漏洩は `find_position_leaks` でも検査できます。学習に使う分割は `split_without_position_leak` で作ります。

## 誤判定の収集

正例と負例を、後続の結果と比べて収集します。判定の組は次のとおりです。

| ラベル      | 予測（安全判定）    | 後続の観測         | 収集される種類                |
| -------- | ----------- | ------------- | ---------------------- |
| positive | 危険（攻撃が成立する） | 攻撃が成立しない → 安全 | false_positive（詰みと誤判定） |
| negative | 安全（成立しない）   | 攻撃が成立する → 危険  | false_negative（不詰の誤り）  |

収集と優先度は [Mistake Collector v1](MISTAKE_COLLECTOR_V1.md) の規則に従います。信頼度の下限 0.6 と高優先度の下限 0.9 は、既存の既定値をそのまま使います。unknown の結果は収集せず、`unknown_excluded` に数えます。

## 逃した勝ちの帰属

`attribute_missed_wins` は、1対局の手と、証明済みの勝ちを逃した手数を受け取り、[Blame Assignment v1](BLAME_ASSIGNMENT_V1.md) の `assign_blame` で配ります。

- 配る相手は、逃した手と偶奇が同じ手（攻め側の手）だけです。
- 逃した手自体を最大の重みにするため、次の手数で崩壊を観測したとします。深刻度は、証明済みの勝ちを失うため 1 です。
- 遡る手数と減衰は `BlameConfig` をそのまま渡します。既定値は 4 手（両者の手を数える）と 0.5 です。既定値は仮の値で、妥当性は実測後に見直します（#194）。
- 勝ちを逃した手数は、呼び出し側が証明結果の変化から求めます。

## 採否理由

- 採用: 既存の `split_by_game` と `collect_mistakes` を再利用します。同じ規則を二重に書くと、分割の漏洩や収集の基準がずれるためです。
- 採用: 未証明を負例にしない規則を、ラベル変換の中で固定します。負例の誤りは、後続の誤判定として収集されます。
- 退けた案: 予算切れを負例にする案。探索の限界を「不成立」と誤認し、負例が偏るため退けました。
- 退けた案: 新しい分割器を作る案。既存の分割器と役割が重なるため退けました。漏洩の防止は、単位をまとめてから既存の分割器に渡します。
- 退けた案: 攻撃の種類や寄せの成否を `ProofStatus` の値に加える案。証明の確かさと対象が混ざり、ラベル変換が複雑になるため退けました。
- 退けた案: `evidence_id` を自由な文字列にする案。記録の差し替えを検出できないため、内容のハッシュにしました。
- 退けた案: 漏れた局面の教師を捨てる案。教師が減るため、対局をまとめる案にしました。
- 退けた案: 帰属の計算を新しく作る案。`assign_blame` と重複するため退けました。

## 専用 Dataset Recipe

`make_tsume_recipe` は、`TsumeRecipeSource`（`dataset_id`、`expected_digest`、`weight`）の一覧から `dataset::DatasetRecipe` を作ります。

- 用途は `training` に固定し、`require_pinned_digest` を true にします。digest を空にした source は、解決時に拒否されます。
- source が空、または `dataset_id` が空なら `std::invalid_argument` を送出します。重み・重複の検査は、既存の `resolve_dataset_recipe` に任せます。
- Dataset の登録（dataset pool への追加）と digest の確定は、#196 の統合で行います。この文書の recipe は、その受け皿の形だけを定めます。

## 未実装（依存先つき）

- 詰み・必至の証明探索と証明記録の保存（依存: [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）。`ProofStatus`、`AttackKind`、`evidence_id` が入口です。
- 対局結果から `GameEnd` への変換と、後続の結果の取得（依存: [#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)）。
- Dataset pool への登録、digest の確定、学習本体、保存形式と保存先（依存: [#196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196) で統合）。
- 信頼度の下限 0.6 と高優先度の下限 0.9 は、Mistake Collector の既定値で、仮の値です。同一条件の未学習評価で実測してから見直します（#194）。

## テスト

`kadoka_tsume_dataset_test` は、証明状態からのラベル、証明記録の要否、出所の重複と順序、対局単位の分割と再現性、局面の漏洩の検出、誤判定の収集（unknown の除外と信頼度の下限を含む）、専用 recipe の形と解決（固定 digest の必須を含む）を確認します。あわせて、攻撃の種類の制約、証明根拠と出典の必須、利用条件の絞り込み、局面の識別子、寄せの判定、局面が漏れない分割、逃した勝ちの帰属を確認します。CTest に `kadoka_tsume_dataset_test` の名前で登録しています。

再現手順は次のとおりです（1コアに限定して実行します）。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
taskset -c 0 nice -n 19 cmake --build build --target kadoka_tsume_dataset_test -j1
ctest --test-dir build -R kadoka_tsume_dataset_test --output-on-failure
```
