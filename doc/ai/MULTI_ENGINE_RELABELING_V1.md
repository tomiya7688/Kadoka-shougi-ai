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
- 方策・価値・行動価値（`RelabelAuxiliaryOutput`。現行の評価経路では記録されず、未記録はnullopt。未実装（依存: 番号未確認））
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
- GameRecord/Datasetへのappend: 呼び出し側が返された `RelabelRecord` を保存先へ追記する。追記先の保存形式は RELABEL_BATCH_V1 の契約に従う、#8

## 未対応の項目と依存先

- policy/value/Q の記録: 未実装（依存: 番号未確認）。接続の口のみ実装し、値は未記録。現行の `shogi::SearchResult`（engine/include/kadoka/engine.hpp）は best_move・score_cp・nodes・depth・info・action のみを持ち、policy/value/Q を返さない。依存先は engine の SearchResult 拡張（対応する Issue 番号は未確認）。
  - 口: `RelabelAuxiliaryOutput`（方策の着手と確率、value、q）を `RelabelEvaluation::auxiliary` に任意で持つ。既定は未記録（nullopt）。
  - 検査: `validate_auxiliary_output` が、有限値、方策着手の非空と重複なし、確率の範囲（0以上1以下）、確率合計の上限（1 + 許容誤差）を検査する。許容誤差 1e-6 は仮の値（#8）。
  - 接続規則（engine 拡張が入った時）: (1) engine の SearchResult 拡張から `RelabelAuxiliaryOutput` を作る変換を1つの純粋関数にまとめる。(2) 変換結果は必ず `validate_auxiliary_output` を通してから `auxiliary` に入れる。(3) 方策の着手が局面で合法かの検査は、この変換側で行う（#8）。(4) 拡張が無い backend の結果は未記録のまま残し、偽の値で埋めない。
- 学習を伴う再評価の実測: 未実行（依存: 番号未確認）。runner（tools/heavy_job/run_heavy_slot.sh）は main に未着のため、学習・重い推論は runner が main に入った後に 1 件ずつ・1 コア固定（taskset -c 0 nice -n 19）で実行する。runner 未着。

## 既定値と退けた案

仕様が未定だった値は次のとおり定めます。以下の数値は Issue 本文に無いため、仮の値（#8）です。

- 探索制限 `SearchLimits`: 既定は全項目 `nullopt`（時間・ノード・深さの制限なし）、仮の値（#8）。呼び出し側が必ず指定する前提のため、既定で固定の制限を入れると評価条件が暗黙になり再現性を損なうので退けました。固定の既定時間（例 1秒）は、評価条件が暗黙になるため退けました。
- rating snapshot: 既定は `nullopt`（未評価）、仮の値（#8）。評価時点のratingを持たない個体を偽の値で埋めないためです。0や仮のratingで埋める案は、比較時に誤った値として使われうるので退けました。
- 決定時間 `decision_time`: 既定は0、仮の値（#8）。backend未実行時の値であり、実行時間は成功した評価の値だけを有効とします。
- 方策・価値・Q（`auxiliary`）: 既定は未記録（nullopt）、仮の値（#8）。engine 側に値が無いものを 0 で埋めると、学習や比較で誤った値として使われうるので退けました。
- 元サンプルの置換: 行わない。上書き案は元ラベルを失うため退けました。追記のみとします。
- 失敗した個体: 結果を捨てず `failed` で残す。全体を失敗させる案は、他AIの結果を失うため退けました。

この文書の追加は、既存実装の既定値を明文化するもので、コードの挙動は変更していません。
