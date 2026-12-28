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
- record単位で共通の要求SearchLimits（backendでの遵守は保証しない）
- 成功時のTurnStatus、SearchResult、決定時間
- backend例外または違法手のエラー

評価は渡された順に実行し、backendの状態や共有資源は隔離・リセットしません。呼び出し側がbackend間の独立性と、自己申告された個体ID・設定情報と実体の一致を管理します。failedのSearchResultは診断用であり、有効なラベルとして利用しないでください。

各AI結果を独立した行として保持するため、異なる候補手や評価値によるdisagreementを元データと併せて確認できます。失敗したbackendも失敗理由とprovenanceを残し、残りのbackendを続けて実行します。

## ratingの扱いと追記先

ratingは評価時点の出典情報です。別個体のratingが混ざると出典を誤るため、次の案を比べて、不一致と非有限値を入力エラーにする案を選びました。

- 不一致をそのまま記録する案: 後から誤りを区別できないため退けました。
- ratingだけを捨てて評価を続ける案: 呼び出し側の誤りに気付けないため退けました。

ファイル保存でのratingは [再評価バッチ実行 v1](RELABEL_BATCH_V1.md) のKRB3形式で保持します。GameRecordやDataset（Issue #6 の学習データschema）へ直接追記する接続は未実装で、呼び出し側が返されたrecordを保存します。

## 入力検証と境界

- dataset ID、revision、sample ID、SFENは必須
- evaluatorは2個以上で、ParticipantIdは互いに異なる
- evaluatorごとにmodel version、config hash、backendが必要
- ratingは任意。渡す場合は同じParticipantIdの有限値が必要
- 不正局面や呼び出し全体の契約違反は評価開始前に失敗
- 個々のbackend実行失敗や違法手はその評価結果だけをfailedにする
- 合法手のない局面ではRuntimeはbackendを呼ばず、各評価を `NoLegalMoves` とfailedで記録する
- Runtimeが返す元Positionは変更せず、各AIは同じ初期局面から評価する

## 再評価対象の選択

[再評価Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md) は、信頼度・disagreementから元サンプルを重複なく選びます。抽選結果のcandidate indexから `RelabelSource` を取得し、この文書の再評価APIへ渡せます。

## バッチ実行

[再評価バッチ実行 v1](RELABEL_BATCH_V1.md) に、queue、予算、保存先と再開cursorの契約を定義します。

## 単一sampleの完了確認

kadoka_relabeler_testは異なる2個のAI出力、元ラベルとprovenanceの保持、途中AI失敗後の継続、重複個体と不足・未設定入力の拒否を検査します。
