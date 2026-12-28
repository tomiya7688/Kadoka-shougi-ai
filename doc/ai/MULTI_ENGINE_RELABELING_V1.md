# Multi-engine Relabeling v1

- 目的: 既存のDatasetサンプルの局面を複数のAI backendで評価し、元レコードを保持したままRelabelRecordとして返す機能を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-28

## 目的と利用

この機能は、既存のDatasetサンプルが持つ局面を複数のAI backendへ渡し、評価結果を元レコードを保持したまま追記可能なRelabelRecordとして返します。呼び出し側は返されたrecordをGameRecordやDatasetの追記先へ保存します。元サンプルの値を置換・削除しません。

呼び出し側はsource sampleと、ParticipantId・model version・config hash・AIBackendの組を2個以上渡します。各AIには同じSFEN局面とSearchLimitsを渡し、既存RuntimeのTurnRunnerが提案手を検証します。

## 保存する情報

RelabelRecordは以下をまとめて返します。

- 評価前のdataset ID、revision、sample ID、SFEN、観測着手、観測評価値
- 各評価個体のParticipantId、model version、config hash
- 評価時点のrating snapshot（呼び出し側が渡した場合のみ。未評価個体はempty）
- 方策・価値・行動価値（`RelabelAuxiliaryOutput`。`auxiliary_provider` を渡した個体だけに記録し、未記録はnullopt）
- record単位で共通の要求SearchLimits（backendでの遵守は保証しない）
- 成功時のTurnStatus、SearchResult、決定時間
- backend例外または違法手のエラー

評価は渡された順に実行し、backendの状態や共有資源は隔離・リセットしません。呼び出し側がbackend間の独立性と、自己申告された個体ID・設定情報と実体の一致を管理します。failedのSearchResultは診断用であり、有効なラベルとして利用しないでください。

各AI結果を独立した行として保持するため、異なる候補手や評価値によるdisagreementを元データと併せて確認できます。失敗したbackendも失敗理由とprovenanceを残し、残りのbackendを続けて実行します。

## 入力検証と境界

- dataset ID、revision、sample ID、SFENは必須
- evaluatorは2個以上で、ParticipantIdは互いに異なる
- evaluatorごとにmodel version、config hash、backendが必要
- 不正局面や呼び出し全体の契約違反は評価開始前に失敗
- 個々のbackend実行失敗や違法手はその評価結果だけをfailedにする
- 合法手のない局面ではRuntimeはbackendを呼ばず、各評価を `NoLegalMoves` とfailedで記録する
- Runtimeが返す元Positionは変更せず、各AIは同じ初期局面から評価する

## 再評価対象の選択

[再評価Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md) は、信頼度・disagreementから元サンプルを重複なく選びます。抽選結果のcandidate indexから `RelabelSource` を取得し、この文書の再評価APIへ渡せます。

## バッチ実行

[再評価バッチ実行 v1](RELABEL_BATCH_V1.md) に、queue、予算、保存先と再開cursorの契約を定義します。

## 単一sampleの完了確認

kadoka_relabeler_testは異なる2個のAI出力、元ラベルとprovenanceの保持、途中AI失敗後の継続、重複個体と不足・未設定入力の拒否、全個体失敗時の元サンプル保持、方策・価値・Qの未記録既定と数値検査を検査します。

## 完了条件の対応

- relabel API: `evaluate_relabel_sample`（tools/relabeler/include/kadoka/relabel/relabeler.hpp）
- 2つ以上のAIで再評価: evaluatorが2個以上の場合だけ受け付け、1個でも失敗しても残りの結果を保持する
- provenance保存: 評価前のsource、各個体のmodel version・config hash・rating（任意）、要求SearchLimitsを `RelabelRecord` に残す
- tests: kadoka_relabeler_test（上記の検査項目。全個体失敗時も元サンプルと失敗理由が残ることを検査する、#8）
- provenanceの「after」: 追記後の状態は `RelabelRecord::evaluations` の個体ごとの行で表す。元サンプルのフィールドは上書きしない、#8
- GameRecord/Datasetへのappend: 元レコードを書き換えず、dataset ID・revision・sample IDで対応付けた `RelabelRecord` を `RelabelBatchFileStore` へ追記する（[再評価バッチ実行 v1](RELABEL_BATCH_V1.md)）

## 方策・価値・Qの取得

`shogi::SearchResult` は着手・評価値・depth・nodesなどだけを持ちます。方策・価値・Qを取得できるbackendは、`RelabelEvaluator::auxiliary_provider` で返します。providerは評価が完了した個体にだけ呼び、数値の範囲と方策着手の合法性を検査します。取得や検査に失敗した場合は `auxiliary_error` に理由を残し、着手と評価値は保持します。

| 案                             | 判断                                                                     |
| ------------------------------ | ------------------------------------------------------------------------ |
| 評価個体ごとの任意provider     | 採用。engineの型を変えず、取得できるbackendから記録できる                |
| `SearchResult` の拡張          | 不採用。全engineと通信形式に影響し、本Issueの範囲を超える                |
| 追加情報の失敗で評価をfailedに | 不採用。有効な着手と評価値まで使えなくなる                               |
| 取得できない値を0で埋める      | 不採用。学習や比較で実測値と区別できない                                 |

方策確率の合計の許容誤差 1e-6 は仮の値です（#8）。

## 未接続の部分

| 接続先                                 | 依存Issue | 現状                                                                             |
| -------------------------------------- | --------- | -------------------------------------------------------------------------------- |
| GameRecord（対局履歴）からの参照と追記 | #85       | 呼び出し側が `RelabelSource` を組み立てる。対局履歴の形式は変更しない            |
| TrainingRecordの教師値への反映         | #6        | schema v1には評価値・方策の欄がないため、`RelabelRecord` を別に保持する          |

## 既定値と退けた案

- 探索制限 `SearchLimits`: 全項目 `nullopt`（制限なし）。固定の既定時間は評価条件が暗黙になるため退けました。
- rating snapshot: `nullopt`（未評価）。仮のratingで埋める案は、実測値と誤読されるため退けました。非有限のratingは入力で拒否します。
- 元サンプル: 上書きせず追記だけにします。
- 失敗した個体: `failed` として残し、他の個体の評価を続けます。
