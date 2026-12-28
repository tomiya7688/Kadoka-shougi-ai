# Specialty AI 共通実装基盤 v1（#378）

- 目的: 特殊目的AI群を個別の専用エンジンとして増やさず、既存のKadoka基盤へ小さな交換可能な部品として載せる共通骨組みを定義します。
- 状態: v1 仕様（一部実装。残りは依存先の実装後に続けます）
- 最終確認日: 2026-12-23
- 関連: [逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)、[シーソー v1](SEESAW_V1.md)、[Score Fusion v1](../training/SCORE_FUSION_V1.md)、[Issue の対応状況](../ai_catalog/ISSUES_428-357.md)

## 要約

候補手ごとに `SpecialtyObjective` が `score`（[-1,1]）・`confidence`（[0,1]）・内訳を返し、`final_score` が基準評価と合成します。対局の状態は `EpisodeState` が採用された着手だけで更新します。今回は、評価キャッシュの鍵 `DecisionKey` と、キャンセルと評価失敗を中立結果へ落とす `evaluate_candidates` を追加しました。既存の Objective I/F・設定 hash・Score Fusion adapter・telemetry・シーソーと流砂の参照実装と合わせて、共通骨組みの一部を満たします。

## 対象と対象外

| 項目                                                   | 扱い                                                        | 根拠                                                                |
| ---------------------------------------------------- | --------------------------------------------------------- | ----------------------------------------------------------------- |
| common Objective I/F・ObjectiveResult の範囲検査           | 実装済み（既存）                                                  | `objective.hpp`                                                   |
| EpisodeState の lifecycle（開始・採用着手の遷移）                 | 実装済み（既存）                                                  | `episode_state.hpp`                                               |
| config 解析・config hash・Score Fusion adapter・telemetry | 実装済み（既存）                                                  | `specialty_config.hpp`・`score_fusion_adapter.hpp`・`telemetry.hpp` |
| 参照実装（シーソー・流砂の番人）                                     | 実装済み（既存）                                                  | `piece_symmetry_objective.hpp`・`flow_state.hpp`                   |
| stateful cache rule（DecisionKey）                     | 実装（今回）                                                    | 下記「DecisionKey」                                                   |
| cancellation / fallback（候補評価の実行器）                    | 実装（今回）                                                    | 下記「評価実行器」                                                         |
| replay determinism（履歴の再生で同じ digest になること）            | 一部実装（流砂の番人 FlowStateV0::digest。GameHistory からの再生 API は未実装） | 再生 API の入口が Core 側で決まっていないため（依存: GameHistory）                        |
| EpisodeState の digest 仕様（digest の求め方）                | 一部実装（FlowStateV0 のみ。固定の文字列を fnv1a64 でハッシュ。他 AI は依存: 各 AI の状態設計） | 状態の種類が AI ごとに違うため                                                 |
| fork / preview_transition（候補先読みで使う一時の状態）             | 未実装（依存: 先読みを使う Objective の要件。v1 の後続）                      | 現行の Objective は1手評価のみ                                             |
| Planner（候補の選択）への接続・Move Selector 接続                  | 未実装（依存: Move Selector と Participant Registry への接続の決定）     | 選択の本体は既存の Move Selector が担う                                       |
| example custom Specialty AI                          | 未実装（依存: 上記 Planner 接続）                                    | 接続後に例を作る                                                          |
| 探索結果 EvidenceProvider の共通化                           | 未実装（依存: 未来人（#371）など探索を使う AI の着手）                          | 探索を使う AI が無いため                                                    |

## DecisionKey（stateful cache rule）

`DecisionKey` は次の3成分の組です。

- `position_sfen`: 局面の SFEN（`Position::to_sfen`）。
- `episode_digest`: 対局状態の digest（呼び出し側が渡す64bitの値）。
- `objective_config_hash`: `specialty_config_hash` の値。

局面だけをキーにすると、履歴依存の AI で別の決定を取り違えます。`canonical_decision_key` は `sfen|digest|hash` の形の文字列にします。digest と hash は同じ64bit幅の FNV-1a の値で、16桁の小文字16進数にします（既存の `fnv1a64` と幅を合わせる。#378）。区切りの `|` は SFEN に現れないため、文字列から一意に読み戻せます。

## 評価実行器（cancellation / fallback）

`evaluate_candidates` は候補を先頭から順に評価し、各候補を次のいずれかの状態にします。

- `Evaluated`: Objective が返し、`validate_objective_result` を通った結果。
- `Fallback`: Objective が `std::exception` を投げた、または結果が範囲外・非有限だった候補。失敗理由 `error_message` を残します。
- `Cancelled`: キャンセルフラグが立っていた候補。一度立つと以降の候補もすべて未評価のままです。

失敗・キャンセルの候補は中立結果（score 0、confidence 0、内訳なし）を使います。値 0 と 0 は #378 で決めた値です。`final_score` は specialty の重みに confidence を掛けるため、confidence 0 の成分は統合に効かず、基準評価だけで決まります（#378）。`episode` と候補の列は変更しません。

## 検証

- `tests/specialty_test.cpp` の `test_decision_key`: 局面・digest・設定のどれが違っても別の鍵になること、文字列化の形を検査します。
- `tests/specialty_test.cpp` の `test_evaluate_candidates`: 通常・例外・範囲外・開始前のキャンセル・途中のキャンセルを検査します。
- `tests/specialty_test.cpp` の `test_runner_keeps_episode_and_weight_zero_neutral`: 候補評価の前後で流砂の番人の digest・連続数・手数が変わらないこと、重み0の Integrated が specialty の score に依らないことを検査します。
- `tests/specialty_test.cpp` の `test_flow_state_and_objective`: 同じ履歴を再生した FlowStateV0 は同じ `digest()` になり、履歴が違えば別の値になることを検査します。

## FlowStateV0 の digest（#378）

`FlowStateV0::digest()` は `capture_streak`・`turning_ply`・`ply` を `flow_v0;capture_streak=…;turning_ply=…;ply=…` の固定の形の文字列にし、`fnv1a64` でハッシュした64bitの値を返します。DecisionKey の `episode_digest` に渡せます。他の AI の digest 仕様は未定のため、ここでは流砂の番人だけを定めます。

## 仕様不足（#378）

- replay determinism の再生 API（GameHistory から EpisodeState を作り直す入口）は、対局履歴の入口が決まった後に扱います。依存先: GameHistory（Core 側）。
- EpisodeState の digest 仕様は、流砂の番人（FlowStateV0）だけを定めました。他の AI の digest は、各 AI の状態設計が決まった後に定めます。依存先: #369 以外の各 AI の状態設計。
- DecisionKey の API は、別枝（w26）の `make_decision_key` / `decision_key_text` と本枝（w94）の `canonical_decision_key` で形が違います。今回は w94 の形を採用し、w26 は取り込んでいません。API の統一は別の作業で行います。
- example custom Specialty AI は、Planner と Move Selector への接続の決定後に作ります。
