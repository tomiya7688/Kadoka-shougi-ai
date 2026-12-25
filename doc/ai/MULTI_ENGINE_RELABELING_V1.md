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

## 単一sampleの完了確認

kadoka_relabeler_testは異なる2個のAI出力、元ラベルとprovenanceの保持、途中AI失敗後の継続、重複個体と不足・未設定入力の拒否を検査します。

## 教師候補手の異尺度集約（#563）

- 対象（実装済み）: 教師ごとの候補手を尺度（cp・mate・WDL）別に順位付けし、尺度内のregretと教師間の合意度を集約する `aggregate_teacher_candidates` と、既存 `RelabelEvaluation` を cp の教師判定へ変換する `make_judgement_from_relabel` を `tools/relabeler` に置きます。
- 状態: cp・mate・WDLの順位とregret、欠損と失敗の区別、合意度、既存relabelingとの比較を、`kadoka_teacher_aggregation_test` で検査します。

### 集約の規則

- 尺度を混ぜません。cp・mate・WDLの値は、同じ教師の中でだけ比べ、平均も尺度ごとに分けます。
- 順位（教師内）: cpは評価値の大きい順、mateは勝つ詰みが短い順、負ける詰みが長い順、WDLは勝ち確率から負け確率を引いた値の大きい順です。同点は同順位にし、次の順位は飛ばします（競争順位）。
- regret: 教師内の最善キーと候補のキーの差です。mateはキーの差（順位換算）なので、単位は尺度ごとに報告します。
- 状態: `completed`（評価済み）、`missing`（教師の候補集合に無い、または欠損）、`failed`（評価の失敗、または教師全体の失敗）を分けて数えます。regretの平均と最大は評価済みだけで求めます。
- 合意度: 両方が評価済みのtop候補を持つ組だけを比べ、top候補集合が交わる組を一致とします。失敗または欠損の組は分母から外し、`excluded_pairs` に数えます。
- 入力順: 教師をIDの順に並べてから集約するため、教師の入力順を入れ替えても結果は変わりません。
- 契約違反（教師IDや候補手の重複、完了なのに評価値なし、尺度と値の型の不一致、失敗教師の完了候補、WDLの和が1でない、mateの手数が0）は `std::invalid_argument` で拒否します。

### 既存relabelingとの比較

- 既存の `evaluate_relabel_sample` は集約を持たず、各AIの結果を並べるだけです。本機能は重複しないため、既存APIは変更しません。
- 既存の再評価結果（cp、各AIのbest_move1手）から作った教師判定で、2つのAIが異なる手を返す場合に、既存の disagreement（手が異なる）と合意度0が一致することを、テストの7番で確かめます。失敗したAIは分母から外れます。
- 固定seedの比較は行いません（集約は乱数を使わず決定的です）。性能の実測は未実施です。

### 未実装

- 未実装（依存: 未特定）: 詰み（mate）とWDLの評価値を `SearchResult` から取り出す経路。現在の `SearchResult` は `score_cp` だけを持ちます。open な Issue の題名検索（WDL・詰み・mate・尺度・MultiPV）では該当が見つからず、依存先の番号を特定できていません。
- 未実装（依存: 未特定）: 1教師の複数候補（MultiPV相当）の取得。現在の `make_judgement_from_relabel` は各AIの best_move 1手だけを候補にします。
- 仮の値（#563）: 詰みのキー基準値 `kMateKeyBase` と詰み手数の上限 `kMaxMatePlies` は、Issue 本文に根拠が無い仮の値です。
