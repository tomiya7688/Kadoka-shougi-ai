# Multi-engine Relabeling v1

- 目的: 既存のDatasetサンプルの局面を複数のAI backendで評価し、元レコードを保持したままRelabelRecordとして返す機能を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-25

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

## 反事実エントリ（#264）

`build_counterfactual_entries` は、RelabelRecord から観測着手以外の候補手を推定器ごとに1件ずつ取り出します。元の観測着手、候補手、推定器の評価値、推定器のprovenance、探索予算、不確かさを別々の列に保存します。

- 不確かさ（必須）: 完了した推定器が2個以上ある時だけ作ります。`agreement` は同じ候補手を選んだ推定器の割合（信頼度）、`score_spread_cp` は完了した推定器の評価値の最大と最小の差（不確かさ）です。推定器が1個以下なら値を保存しません。保存の前に `is_storable_counterfactual` で不確かさの揃いを確認し、揃わないエントリを受け付けません。
- 観測着手と同じ候補手は反事実ではないため除きます。観測着手が無い元サンプルでは全候補を対象にします。
- `hindsight_result`（対局の最終結果、先手視点）は別の列で、本処理では未設定です。推定値へ混ぜず、実際に負けたことから候補手の勝敗を推定しません。

未実装（依存: 候補手ごとの制限探索、reanalysis、対局結果と元サンプルの接続、model ensembleの学習データ接続）。現状は、観測着手以外に各推定器が選んだ手だけを対象にします。選ばなかった手ごとの値は、探索側が根ごとの候補制限を受け付けるまで作りません。

### 仕様不足（#264）

- 保存先: 反事実エントリの保存先（テーブル、ファイル形式、キー）は未定です。`is_storable_counterfactual` が真のエントリだけを受け付ける保存処理は、保存先の仕様が決まるまで作りません（依存: 反事実エントリの保存先の設計）。
- 候補手の評価方法: 観測着手以外の候補手を、探索で個別に評価する方法（根の候補制限、reanalysis の予算配分）は未定です。現状は推定器が選んだ手だけを対象にします。
- hindsight_result の接続: 対局の最終結果を元サンプルへ結び付ける方法（棋譜IDの対応付け）は未定です。本処理では未設定のままにします。
- 不確かさの定義: 不確かさは評価値の最大と最小の差（cp）としました。単位や、推定器が1個のときの扱い（保存しない）の妥当性は、利用側の仕様が決まった時に見直します。

## 単一sampleの完了確認

kadoka_relabeler_testは異なる2個のAI出力、元ラベルとprovenanceの保持、途中AI失敗後の継続、重複個体と不足・未設定入力の拒否を検査します。
