# 公式AIの共有契約 v1

- 目的: Issue #382 の共有契約と、仕様を決めた理由を記録します。
- 状態: 現行
- 最終確認日: 2026-12-28
- 関連: [監査](OFFICIAL_AI_ARCHITECTURE_AUDIT_V1.md)、[分類表](../ai_catalog/ARCHITECTURE_CLASSES.md)

## 要約

公式 AI は、合法手生成・局面遷移・`Engine`・探索を再利用し、選択・状態の寿命・探索の根拠・リーグ DB・盤面変化量を共有部品として使います。実装は `tools/ai_contracts` と `tools/representative_ai` です。

## 契約と決定

| 契約       | 型                                                                   | 決定と理由                                                                                                | 退けた案                                                |
| -------- | ------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------- | --------------------------------------------------- |
| 候補選択     | `CandidateSelector`、`CandidateProvider`、`EvaluationProvider`        | 新しい I/F にして、評価を手ごとに呼びます。猫の手のように全候補を評価しない AI を表せます。既存の `MoveSelector` は `ScoredSelectorAdapter` で使います | `MoveSelector` の拡張（入力が採点済みの列で、遅延評価を表せず、利用側の変更が必要です） |
| 寿命       | `TurnContext`、`EpisodeState`、`PersistentProfile`、`ContextLifecycle` | 呼び出し順を1か所で守らせます。Episode は局ごとに初期化し、Profile は局の開始で読み、終了で保存します                                          | Profile を `EpisodeState` に含める案（局の初期化で消えます）          |
| 探索の根拠    | `SearchEvidence`                                                    | 探索の結果型は変えず、写像します。推定できない不確かさは空にします。αβ は読み筋を返さないため、pv は最善手だけです                                         | `alpha_beta::SearchResult` の置き換え（利用側の変更が広がります）      |
| リーグ DB   | `LeagueDBSnapshot`                                                  | 局面キーは手数を除いた SFEN です。違法手を含む棋譜と重複 ID は丸ごと除外し、強さでは絞りません。cutoff と checksum を identity に含めます              | 棋譜の途中まで使う案（壊れた棋譜の内容を信用できません）                        |
| 盤面変化量    | `BoardDeltaEvaluator`（CMake の `kadoka_shogi_board_delta`）           | 既存の計算器を、AI 本体と分けたライブラリにします                                                                           | 新しい計算器を作る案（同じ役割が2つになります）                            |
| #378 の対象 | 監査の「#378 の対象・非対象」                                                   | 主分類で切り分けます                                                                                           | 全 AI を `SpecialtyObjective` に統一する案                  |
| Core の境界 | `tools/check_core_isolation.py`                                     | `engine/` の include と Core のリンク先を CTest で検査します                                                       | 目視の確認だけにする案                                         |

## 代表 AI

- B `FlowEpisodeEngine`: 呼び出しごとに対局履歴から `FlowStateV0` を作り直します。隠れた状態を持たないため、同じ要求は同じ手になります。流れの評価の重み `kFlowBonusCp` は仮の値です（#382）。
- E `LeagueFrequencyEngine`: 完全一致局面の最頻手を指し、未知の局面は基準 `Engine` に任せます。backoff と blend は #346 の範囲です。
- A、C、D は既存の実装を使います（分類表を参照）。

## 未接続の口

- 棋譜ファイルから `LeagueGame` を作る読み込み: #346。
- `PersistentStore` のファイルなどへの永続化: #307。
