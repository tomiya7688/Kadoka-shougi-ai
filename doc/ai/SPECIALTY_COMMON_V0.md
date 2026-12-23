# Specialty AI共通実装基盤（#378）v0

- 目的: 特殊目的AI群を個別の専用エンジンにせず、既存の Kadoka 基盤へ交換可能な部品として載せるための共通骨組みを定義します。
- 状態: v0 仕様（Phase A の骨組みと参照実装は実装済み。docs とカスタムAIの例は未実装）
- 最終確認日: 2026-12-23
- 関連: [シーソー v1](SEESAW_V1.md)、[逃げ恥 v1](FEAR_LAB_V1.md)、[Issue #378 の対応状況](../ai_catalog/ISSUES_428-357.md)

## 要約

候補手は `CandidateContext`、評価は `SpecialtyObjective`、対局の状態は `EpisodeState` に分けます。状態は採用された着手に対してだけ更新し、候補の仮想評価では変えません。意思決定のキャッシュキーは `DecisionKey`（局面 SFEN・対局状態ダイジェスト・設定 hash）とし、同じ局面でも履歴が違えば別の決定として扱います。

## 対象と対象外

| 項目                                   | 扱い                      | 根拠               |
| ------------------------------------ | ----------------------- | ---------------- |
| CandidateContext / Objective I/F     | 実装済み                    | Issue #378 の完了条件 |
| EpisodeState lifecycle               | 実装済み                    | Issue #378 の完了条件 |
| config + hash / Score Fusion adapter | 実装済み                    | Issue #378 の完了条件 |
| telemetry schema                     | 実装済み                    | Issue #378 の完了条件 |
| replay determinism（ダイジェスト）           | 実装（FlowStateV0::digest） | Issue #378 の完了条件 |
| stateful cache rule（DecisionKey）     | 実装（decision_key.hpp）    | Issue #378 の完了条件 |
| cancellation / fallback              | 未実装（後続。仕様が本文にない）        | Issue #378 の完了条件 |
| docs + example custom Specialty AI   | 未実装（後続）                 | Issue #378 の完了条件 |

## EpisodeStateDigest

`FlowStateV0::digest()` は `capture_streak`・`turning_ply`・`ply` を `flow_v0;capture_streak=…;turning_ply=…;ply=…` の固定書式の文字列にし、FNV-1a 64bit でハッシュします。同じ履歴の再生は同じ値になり、`on_game_start` で初期値に戻ります。

## DecisionKey

| フィールド            | 内容                                         |
| ---------------- | ------------------------------------------ |
| `position_key`   | 局面の SFEN（`Position::to_sfen`）              |
| `episode_digest` | 対局状態のダイジェスト（stateless な Objective は 0 を使う） |
| `config_hash`    | `specialty_config_hash` の値                 |

`decision_key_text` は `SFEN|ダイジェスト16桁|設定hash16桁` の1行にします。

## 検査

`tests/specialty_test.cpp` の `test_decision_key_and_replay` が、再生の決定性、履歴による区別、設定 hash による区別、候補評価で状態が変わらないこと、`on_game_start` での復元を確かめます。
