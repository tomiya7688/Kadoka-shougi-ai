# Research Registry / Evidence Graph v1

- 状態: v1 仕様（純粋部分のみ実装。状態と不採用の理由を含む）
- 最終確認日: 2026-12-24
- 関連: [Issue #293](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/293)、[再評価Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)

## 要約

AI の設計思想・参照論文・実験結果・採否の理由を、根拠（evidence）の関係でたどれる形で登録します。
登録の項目、根拠の参照の検査（存在しない参照・自己参照・循環の拒否）、ある項目から根拠の全集合を決定的な順序で返すことを、純粋なC++の台帳として実装します。
論文の取り込み、実験の自動記録、Core への接続は未実装です（依存: 実験記録 / Core。#293）。

## 目的と使い方

不採用の手法も削除せず、「何をなぜ試したか」を根拠の鎖で残します。
台帳は値として完結し、ファイル・時刻・乱数に依存しません。同じ入力からは同じ結果を返します。

```text
philosophy（設計思想）  technique（手法）
        ^                   ^
        |                   |
        |             paper（論文）
        |                   ^
        |                   |
        |             implementation（実装）
        |                   ^
        |                   |
        +----------- experiment（実験）
                            ^
                            |
                       result（結果）
                            ^
                            |
                       decision（採否理由）
```

矢印は「根拠として参照する」向きです。`decision` の根拠をたどると、`result` と `experiment` と `implementation` と `paper` と `technique` と `philosophy` の全集合が得られます。手法の鎖は、どの種類からどの種類へ根拠を張ってもよい（v1 は種類の組み合わせを制限しない）ものとします。

## 登録項目

| フィールド          | 内容                                                 |
| -------------- | -------------------------------------------------- |
| `id`           | 一意な識別子。英数字で始まり、英数字・`.`・`_`・`-` のみ。128文字以下          |
| `kind`         | `philosophy` / `technique` / `paper` / `implementation` / `experiment` / `result` / `decision`。Technique → Paper → Implementation → Experiment → Result → Decision の順に根拠を張る |
| `summary`      | 本文の要約。空でなく、4096バイト以下                               |
| `evidence_ids` | 根拠として参照する項目の識別子の列。登録順を保ち、重複を持たない                   |
| `status`       | 状態。`proposed` / `implementing` / `tested` / `adopted` / `rejected` / `superseded`。登録時は `proposed` |
| `verdict`      | 不採用の理由。`conditions`（試した条件）・`failure_reason`（失敗理由）・`revalidation_condition`（再検証の条件）。各4096バイト以下 |

識別子の規則は `tools/model_registry` の `valid_key` と同じです。値の上限（128文字・4096バイト）も、同モジュールの上限に合わせました。

## 検査

- `add`: 識別子・要約の形式、識別子の重複、自己参照、重複した根拠、未登録の根拠を拒否します。拒否時は登録を変更しません。
- `set_status`: 既存の項目の状態を変えます。未登録は `std::out_of_range`、`rejected` への変更は拒否します（`reject` を使います）。
- `reject`: 項目を `rejected` にし、不採用の理由3つを保存します。理由が空または4096バイト超なら拒否し、項目を変えません。
- `rejected` で `add` する場合も、不採用の理由3つが必要です。
- `link`: 既存の2項目の間に根拠の辺を後から張ります。未登録の項目（`std::out_of_range`）、自己参照、重複、循環（`to` から `from` へ根拠をたどって到達する場合）を拒否します。
- 新しい項目は登録時点で誰からも参照されていないため、`add` では循環が生じません。循環の検査は `link` で行います。

## 不採用の保存

不採用の手法は削除しません。台帳には削除の操作がありません。`reject` で保存した条件・失敗理由・再検証条件は、後から状態を `superseded` などへ変えても残ります。
状態の遷移規則は仕様不足のため、v1 では任意の遷移を許します（Issue #293）。

## たどり

`trace_evidence(id)` は、`id` から根拠として直接・間接に参照される項目の全集合を返します。

- 起点自身は含みません。
- 結果は識別子の昇順（バイト順）です。
- 共有する根拠も1回だけ現れます。
- 根拠が無い項目は空を返します。未登録の起点は `std::out_of_range` を投げます。

## 未実装

- 関係の種類（反証・派生）: v1 は根拠の辺だけを扱います。反証・派生の辺は #293 の後続で追加します。
- 論文の取り込み、実験の自動記録: 依存先の実験記録の仕様が決まってから追加します（依存: 実験記録。#293）。
- Core への接続: 依存先の Core の仕様が決まってから追加します（依存: Core。#293）。
- 永続化（ファイルへの保存と読込）: 未実装（#293）。

## 検証

- `tests/research_registry_test.cpp`: 識別子の規則、Technique から Decision までの6種類の鎖と全根拠の集合、`add` の拒否と状態不変、`link` の循環拒否、根拠の全集合と昇順、一覧の順序、状態の文字列変換、`reject` の理由の保存と拒否、不採用の項目が削除されないことを検査します。
- ビルド: CMake の `kadoka_shogi_research_registry` と `research_registry_test`（`BUILD_TESTING=ON`）。
