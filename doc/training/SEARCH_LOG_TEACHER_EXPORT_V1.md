# 探索ログの教師候補出力 v1

- 目的: 探索で得た局面・候補手・訪問回数・事前確率・探索後の評価値を、由来（provenance）付きの教師候補として1行1件のJSON Lines に出力する仕様を定めます。
- 状態: v1（実装済み。exporter・由来の検査・形式の検査）
- 最終確認日: 2026-12-25
- 関連: [Pure Tree v1 永続形式](../ai/tree/PURE_TREE_V1.md)、[教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)、[悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)、Issue #47

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

探索の1ノード分の記録（`SearchLogRecord`）を、教師候補の1行JSONへ変換します。

- 出力には、局面、深さ、ノードの結果、探索後の評価値、候補手の統計、探索方式の名前と版、由来を必ず含めます。
- 由来（出所と実行の識別子）が無い記録は出力しません。出所消失を防ぐためです。
- 形式の規則に違反する記録は拒否します。複数件の出力では、1件でも不正なら何も書きません。
- 出力の形式は `kadoka.search_log_teacher.v1` です。キーの順序と候補の並びは固定します。

## 目的と改善判定

- 到達目標: 木探索の知識を教師資産として活用します。
- 評価指標の候補: 教師品質と下流棋力です。具体的な測り方は未定で、実測後に定めます（#47）。既存の本文の優先順位・制約を維持します。
- 非目標: 出所の消失です。出所を失う出力は行いません。
- 採用条件: 同一条件の未学習評価で固有の目的が改善し、既存の制約を満たすことです。勝率だけで設計変更を正当化しません。非学習型には学習を強制しません。閾値は未定で、実測後に定義します（#47）。

## 入力

`SearchLogRecord` は次の項目を持ちます。

| 項目                | 内容                                                      | 制約                                                                                 |
| ----------------- | ------------------------------------------------------- | ---------------------------------------------------------------------------------- |
| position          | 局面の識別子（`position_identity`）と SFEN（`sfen`）               | 両方とも空不可。UTF-8 で制御文字を含まない                                                           |
| depth             | 探索木での深さ（根は0）                                            | 0以上の整数                                                                             |
| result            | ノードの結果（`win`・`loss`・`draw`・`unknown`）                   | 手番側の視点。定義外の値は拒否する                                                                  |
| post_search_value | 探索後のノードの評価値                                             | 有限で -1 以上 1 以下（手番側の視点）                                                             |
| candidates        | 候補手の一覧（`move_usi`・`visits`・`prior`・`post_search_value`） | 1件以上。着手は USI 形式で重複不可。`prior` は有限で 0 以上 1 以下。`post_search_value` は有限で -1 以上 1 以下    |
| algorithm         | 探索方式の名前（`name`）と版（`version`）                            | 両方とも空不可                                                                            |
| provenance        | 統計の出所（`source`）と実行の識別子（`run_id`）                        | `source` は `self`・`league`・`external`・`human`・`imported_model` のいずれか。`run_id` は空不可 |

## 出力

1ノードにつき1行の JSON オブジェクトを出力します。行末の改行は `write_teacher_jsonl` が付けます。

```json
{"schema":"kadoka.search_log_teacher.v1","position":{"position_identity":"pos-1","sfen":"sfen-x"},"depth":2,"result":"win","post_search_value":0.1,"candidates":[{"move_usi":"2g2f","visits":30,"prior":0.25,"post_search_value":-0.5},{"move_usi":"7g7f","visits":10,"prior":0.3333333333333333,"post_search_value":0.125}],"algorithm":{"name":"uct","version":"1"},"provenance":{"source":"self","run_id":"run-47"}}
```

- キーの順序は `schema`、`position`、`depth`、`result`、`post_search_value`、`candidates`、`algorithm`、`provenance` の順です。候補の各要素は `move_usi`、`visits`、`prior`、`post_search_value` の順です。
- 候補は訪問回数の多い順に並べます。同数の場合は着手の文字列順です。入力の順序には依存しません。
- 数値は小数点を `.` とするロケール非依存の形式で書きます。有効桁数 15・16・17 の順に試し、読み戻して同じ値になった最初の桁数を使います。
- 文字列は JSON の規則に従って、引用符とバックスラッシュを `\"`・`\\` にし、制御文字は `\u00XX` にします。

## 決めた値と根拠

- 評価値の範囲を -1 以上 1 以下にしました。根拠は [Pure Tree v1](../ai/tree/PURE_TREE_V1.md) の平均評価値の規約に合わせるためです。
- 事前確率の範囲を 0 以上 1 以下にしました。確率として扱うためです。候補の事前確率の合計は検査しません（学習側の正規化に任せます）。
- 候補の並びを訪問回数の降順、同数なら着手の文字列順にしました。同じ探索結果から同じ出力を得るためです。
- 候補は1件以上を必須にしました。候補が無い局面（終局など）は、この形式の対象外です。

## 検証

- `kadoka_shogi_search_log_export` が exporter 本体です。`search_log_export_test`（CTest 名は同じ）が形式・由来（5種の出所の受理、空の出所の拒否）・候補の並び・境界値・多バイト文字の往復・不正入力の拒否（定義外の結果を含む）・全件出力の不完全書き込みの禁止を検証します。
- 出力は `kadoka_shogi_json` の解析器で読み戻して、キーの順序と値を確認します。

## 依存先と接続規則

依存先は Issue #12（Pure Tree 永続形式、closed）と Issue #4（Kadoka Best 構成 manifest、closed）です。exporter は依存先の型を読みません。呼び出し側が次の規則で `SearchLogRecord` を組み立てます。

| SearchLogRecord の項目 | 接続元（Pure Tree v1） | 規則 |
| --- | --- | --- |
| position.position_identity | PureTreeNode.position_identity | そのまま写します |
| position.sfen | なし | 呼び出し側が与えます。取得元は未決です（#47） |
| depth | なし | 呼び出し側が与えます。算出規則は未決です（#47） |
| result | PureTreeNode の wins・losses・draws | 規則は未決です。多数決か終局結果かを決めます（#47） |
| post_search_value | PureTreeNode.mean_value | そのまま写します。手番側の視点で一致するかは接続前に確認します（#47） |
| candidates[].move_usi | PureTreeEdge.move_usi | そのまま写します |
| candidates[].visits | PureTreeEdge.visits | そのまま写します |
| candidates[].prior | なし | 呼び出し側が与えます。取得元は未決です（#47） |
| candidates[].post_search_value | PureTreeEdge.mean_value | そのまま写します。視点の一致は接続前に確認します（#47） |
| algorithm | なし | 呼び出し側が与えます |
| provenance.source | PureTreeNode.source_stats（出所別の統計） | 出所の名前が5種に一致するかは未確認です（#47） |
| provenance.run_id | なし | 呼び出し側が与えます |

## 範囲外

- 探索木（PureTree）からの変換器は本仕様の対象外です。PureTree は事前確率と深さを持たないため、上の規則で呼び出し側が与えます。変換器は未実装です（未実装（依存: #12））。
- 教師としての採用条件（どの結果・どの出所を学習に使うか）は、各 AI の recipe と学習側の担当です。
