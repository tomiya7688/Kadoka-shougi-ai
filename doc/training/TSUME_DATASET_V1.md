# 詰み教師データ v1

- 状態: v1 仕様（純粋部分のみ実装。専用 recipe の宣言までを実装。学習・対局評価は未実装）
- 最終確認日: 2026-12-24
- 対象: [#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)（つめるやつ専用の教師データと学習・失敗収集）
- 関連: [Dataset Registry v1](DATASET_REGISTRY_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)、[Mistake Collector v1](MISTAKE_COLLECTOR_V1.md)、[欠落リスト tsumeru](../development/gap_lists/tsumeru.md)

## 要約

証明の結果から、詰み教師の正例・負例・unknown を決めます。正例は証明済みの勝ち、負例は証明済みの不成立だけにします。予算切れ・循環・未検査は unknown にし、負例にしません。分割は対局単位で行い、同じ局面が複数の分割に入ったら検出します。後続の結果との食い違いは、既存の Mistake Collector で収集します。専用の Dataset Recipe は、固定 digest を必須にする宣言として作ります。学習本体と対局評価は未実装です。

## 目的と範囲

寄せ専用の AI が学ぶ教師を作るための、正負の決め方、分割、誤判定の収集の規則を定めます。対象は次の純粋な部分です。

- 証明状態から正負・unknown のラベルを決める。
- 証明の参照（`evidence_id`）がない正負の結論を拒否する。
- 出所の重複を拒否し、出所の順に整列する。
- 対局単位で再現可能に分割し、同じ局面が複数の分割に入る場合を検出する。
- 正負のラベルと後続の結果から誤判定を収集する。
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

「未証明を負例にしない」を、負例は反証済みの状態だけにすることで守ります。寄せの成功・失敗や攻撃準備の区別は、証明探索（#191、#192）が状態を出す段階で行い、この文書の範囲外です。

## 出所と分割

- 出所は `dataset_id`、`dataset_revision`、`sample_id` の組です。空は拒否し、同じ組の重複も拒否します。出力は出所の順に並べ、入力の順番に依存しません。
- 分割は [Dataset Splitter v1](DATASET_SPLITTER_V1.md) の `split_by_game` を使います。対局の識別子 `game_id` が分割の単位で、同じ対局は1つの分割にだけ入ります。比率は既存の既定値（学習 0.8、検証 0.1、テスト 0.1）を使います。新しい数値は決めていません。
- 分割のレコードIDは `出所の長さ:値` の連結です。区切り文字を含む値でも組が曖昧にならないようにします。
- 同じ局面（`position_key`）が2つ以上の分割に入る場合は、`find_position_leaks` が局面の識別子を返します。分割の作り直しは呼び出し側が行います。局面の識別子の定義（手数を除く局面表現など）は呼び出し側が決めます。

## 誤判定の収集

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

## 専用 Dataset Recipe

`make_tsume_recipe` は、`TsumeRecipeSource`（`dataset_id`、`expected_digest`、`weight`）の一覧から `dataset::DatasetRecipe` を作ります。

- 用途は `training` に固定し、`require_pinned_digest` を true にします。digest を空にした source は、解決時に拒否されます。
- source が空、または `dataset_id` が空なら `std::invalid_argument` を送出します。重み・重複の検査は、既存の `resolve_dataset_recipe` に任せます。
- Dataset の登録（dataset pool への追加）と digest の確定は、#196 の統合で行います。この文書の recipe は、その受け皿の形だけを定めます。

## 未実装（依存先つき）

- 詰み・必至・寄せの証明探索（依存: [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）。この文書の `ProofStatus` は、その出力を受け取る入口です。
- 後続の結果（攻撃が成立したか）の取得（依存: 通常対局の評価。[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)）。
- 局面の識別子（SFEN など）の生成（依存: Core の局面表現）。
- 勝ちを逃した原因手への帰属（依存: 既存の `tools/blame` への接続。未着手）。
- Dataset pool への登録、digest の確定、学習本体（依存: Dataset Recipe の登録と学習本体。[#196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196) で統合）。
- 棋譜や詰将棋の権利と出典の管理（依存: Dataset Registry の `license` 項目の運用。実データの確認は出典確認後）。
- 保存形式（JSONL など）と保存先。

## 仕様不足（#194）

次の点は、Issue の本文だけでは値や規則を決められないため、この文書では決めていません。推測の数値は入れていません。

- 勝ちを逃した原因手へのn-step帰属。帰属の窓の幅 n、減衰の式と係数、既存 `tools/blame`（[Blame Assignment v1](BLAME_ASSIGNMENT_V1.md)）への接続方法を、Issue 本文で決める必要があります。現時点では未着手です（#194）。
- 寄せの成功・失敗と攻撃準備の区別の具体的な判定基準。証明探索の出力（[#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）が決まってから定めます（#194）。
- 棋譜・詰将棋の権利と出典の確認手順。出典が未確認のデータは使わない方針ですが、確認の対象と合格の基準は Issue 本文に無いため未定です（#194）。
- 分割の比率を既定値以外にする場合の根拠。既定値（0.8 / 0.1 / 0.1）を使い、変更は実測の後に決めます（#194）。

## テスト

`kadoka_tsume_dataset_test` は、証明状態からのラベル、証明記録の要否、出所の重複と順序、対局単位の分割と再現性、局面の漏洩の検出、誤判定の収集（unknown の除外と信頼度の下限を含む）、専用 recipe の形と解決（固定 digest の必須を含む）を確認します。CTest に `kadoka_tsume_dataset_test` の名前で登録しています。

再現手順は次のとおりです（1コアに限定して実行します）。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
taskset -c 0 nice -n 19 cmake --build build --target kadoka_tsume_dataset_test -j1
ctest --test-dir build -R kadoka_tsume_dataset_test --output-on-failure
```
