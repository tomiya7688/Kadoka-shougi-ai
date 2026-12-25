# 横展開Review記録（Sibling Method Review V1）

- 状態: 現行
- 目的: 新規の汎用AI手法を Kadoka Othello AI / Kadoka Tetris AI へ展開できるかを判断するときの、Review記録の項目と記入ルールを定めます。
- 最終確認日: 2026-12-24

## 要約

新規の汎用AI手法を兄弟プロジェクトへ展開するかの判断は、1手法につき1件のReview記録として残します。記録には、適用可能性、期待効果、コスト、ゲーム固有の制約、ライセンス、採否の理由を必ず書きます。未確認の項目を空欄にせず、確認状態を明示します。記録の形式は JSON とし、`tools/sibling_review/review_record_check.py` で必須項目の欠落と不正な値を検出します。

この文書が日本語の正本です。本書の対象は、Kadoka Shougi AI から見た Othello と Tetris への横展開です。

## 対象と対象外

- 対象: 新規の汎用AI手法（探索・評価・学習・データ処理の手法）を、Othello または Tetris へ展開する可否の判断。
- 対象外: 手法の出典・ライセンスの詳細な記録形式（[手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md) が正本）、ゲームの合法手や盤面の仕様、移植後の実装そのもの。

本書の Review 記録は、判断の入力です。採用と判断しても、実装完了や性能向上を意味しません。実装の証跡は移植先の Issue・PR・テストに記録します。

## 記録の位置づけ

| 文書                                              | 役割                                    |
| ----------------------------------------------- | ------------------------------------- |
| 本書（横展開Review記録）                                 | 展開するかの判断前に、適用性・効果・コスト・制約・ライセンス・理由を揃える |
| [手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md) | 採否が決まった移植の出典・不変の参照・ライセンス対象を追跡する       |

採用または不採用と判断した手法は、移植の出典・ライセンス記録にも1件作成します。

## 記録項目

記録は次の12項目を持つJSONオブジェクトです。すべての項目が必須です。余分な項目は許可しません。

| 項目                          | 型      | 記入の内容                         | 必須条件                   |
| --------------------------- | ------ | ----------------------------- | ---------------------- |
| `record_id`                 | 文字列    | 記録の識別子（英小文字・数字・ハイフン）          | 空でないこと                 |
| `method_name`               | 文字列    | 手法の正式名称と、何をするかの要約             | 空でないこと                 |
| `source`                    | 文字列    | 出典（論文、リポジトリ、PR、Issue など）      | 空でないこと                 |
| `target_game`               | 文字列    | 展開先のゲーム                       | `Othello` または `Tetris` |
| `target_issue`              | 文字列    | 展開先の追跡Issue（URL または番号）        | 空でないこと                 |
| `applicability`             | 文字列    | 展開先でも成立する条件と、成立しない条件          | 空でないこと                 |
| `expected_benefit`          | 文字列    | 測定対象と期待値。未測定なら「未測定」と書く        | 空でないこと                 |
| `cost`                      | 文字列    | 計算量、依存、保守負担。測定値がなければ見積りの根拠を書く | 空でないこと                 |
| `game_specific_constraints` | 文字列    | ルール、状態、報酬、合法手、データ形式で変更が必要な点   | 空でないこと                 |
| `license`                   | オブジェクト | 次の3項目を持つ（下記）                  | 下記を満たすこと               |
| `decision`                  | 文字列    | 採否                            | `採用`、`不採用`、`保留` のいずれか  |
| `adopt_reject_reason`       | 文字列    | 採用・不採用・保留の理由と、退けた案            | 空でないこと                 |

`license` は次のオブジェクトです。

| 項目       | 記入の内容                          | 値                       |
| -------- | ------------------------------ | ----------------------- |
| `scope`  | ライセンスの対象（コード、重み、データ、その他を分けて書く） | 空でないこと                  |
| `basis`  | ライセンス名と根拠（文書やURL）              | 空でないこと                  |
| `status` | 確認状態                           | `確認済み`、`未確認`、`矛盾` のいずれか |

## 記入ルール

- 該当しない項目は「該当なし」と理由を書きます。空欄にしません。
- 未測定の効果は「未測定」と書きます。推測の数値を書きません。
- 雛形の角括弧（例: `[記入]`）のまま残すと、検査で不備になります。
- 「採用」は、`license.status` が `確認済み` のときだけ選べます。ライセンスが未確認・矛盾のときは「保留」にします（[移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md)の方針に従います）。
- 1手法につき1件の記録を作ります。複数の手法を1件にまとめません。
- 同じ手法を Othello と Tetris の両方へ展開する場合は、ゲームごとに別の記録を作ります。

## 判断の基準

- **採用**: 出典と利用条件（`license.status` が `確認済み`）を確認し、展開先の責務境界に合い、期待効果と検証方法を説明できる。
- **不採用**: 利用条件を満たせない、前提が展開先に合わない、または効果に対してコストが大きいなど、採用しない根拠を書ける。
- **保留**: 出典・ライセンス・適用条件・効果のいずれかが未確認で、採否を決める証拠が足りない。

## 検査

`tools/sibling_review/review_record_check.py` は、記録のJSONファイルを読み、次を検査します。

1. 最上位がJSONオブジェクトであること。
2. 必須項目が欠けていないこと。余分な項目がないこと。
3. 文字列項目が空でなく、雛形の角括弧のままでないこと。
4. `target_game`、`decision`、`license.status` が許可された値であること。
5. `decision` が `採用` のとき、`license.status` が `確認済み` であること。

雛形は `tools/sibling_review/review_record_template.json` です。コピーして `[記入]` を埋めます。雛形のままでは検査で不備になります。

使い方: `python3 tools/sibling_review/review_record_check.py <記録.json> [<記録.json> ...]`

終了コード: 0 は全ファイルが合格、1 は不備のあるファイルがある、2 は読み込めないファイルがあることを示します。

テストは `python3 -m unittest tests/sibling_review/review_record_test.py` で実行します。テストは、本書の記入例が検査に合格すること、本書の項目表が検査の必須項目と一致することも確認します。

## 記入例

以下は、[PR #23 の Runtime 境界](https://github.com/tomiya7688/Kadoka-shougi-ai/pull/23) を候補として Othello へ展開する検討の記録例です。移植の完了や効果を示すものではありません。ライセンスは未確認のため、判断は保留です。

```json
{
  "record_id": "example-othello-runtime-boundary",
  "method_name": "AI の出力を非権威の提案として扱い、Core の合法性検証後にだけ状態を更新する Runtime 境界",
  "source": "Kadoka Shougi AI PR #23（https://github.com/tomiya7688/Kadoka-shougi-ai/pull/23）",
  "target_game": "Othello",
  "target_issue": "https://github.com/tomiya7688/Kadoka-othello-AI/issues/13",
  "applicability": "AI の提案を Core が検証する責務分担は成立する。Shogi の合法手と盤面処理は移植せず、Othello の合法手検証へ接続する必要がある。",
  "expected_benefit": "未測定。Core 以外が canonical state を変更しない境界の効果は、Othello 側で測定してから判断する。",
  "cost": "Runtime と Adapter の境界の保守が必要。実測・見積りは未実施。",
  "game_specific_constraints": "Othello の合法手（挟み込みと置けない手の扱い）と状態型へ接続する設計が必要。Tetris へは適用しない。",
  "license": {
    "scope": "Shougi PR #23 のコードと文書",
    "basis": "MIT。Shougi リポジトリの LICENSE を確認する必要がある。",
    "status": "未確認"
  },
  "decision": "保留",
  "adopt_reject_reason": "責務分担の考え方は検討価値があるが、ライセンスの確認と Othello 側の設計・検証の証跡がないため、採否を決められない。"
}
```

## 関連文書

- [兄弟プロジェクトの整合](SIBLING_PROJECT_ALIGNMENT.md)
- [手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md)
