# MuZero / World Model の Preset 設計（Issue #221）

- 目的: MuZero 系（learned latent dynamics と planning を組み合わせる手法）を、Preset 契約（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）の Technique Preset として登録する設計を定めます。
- 状態: 一部実装済み（Preset 登録のみ）。representation / dynamics / prediction の分離と Full Engine 接続は未実装（#221）。
- 最終確認日: 2026-12-20
- 関連文書: [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)、[Trainer v1](../training/TRAINER_V1.md)

> 要約: `muzero` という Technique Preset を内蔵カタログ（`preset_cli`）に登録します。Issue #221 の本文には設定値・入出力・対応ゲームの記載が無いため、既存の Preset（`mcts-puct`）と同じ形で決め、仮の値には #221 を付けます。学習器の分離と Full Engine への接続は今回の範囲外で、#221 として未完了にします。

## 出典と決めた根拠

Issue #221 の本文は、目的（latent dynamics で reward / policy / value を予測し探索と組み合わせる）、完了条件（3部分の分離、Full Engine 接続、既知ルール search との比較）、対象の適性（Shougi / Chess / Othello は研究比較、Tetris は実験、Mahjong は追加設計）だけを示します。入出力・設定値・対応ゲームは「本文に記載なし」です（[ISSUES_251-203](../ai_catalog/ISSUES_251-203.md) の #221）。設計書（doc/ai の個別ページ）も未作成です。

このため、次の順で決めました。

1. 手法名と目的: Issue #221 の表題と本文の目的を使う。
2. 設計書: 該当する個別設計は無いため、既存の Preset 契約（PRESET_CONTRACT_V1）を正本とする。
3. 既存の登録例: `tools/preset_catalog/cli/preset_cli.cpp` の `builtin_catalog` にある `mcts-puct` と同じ形（manifest + 軽量 config + 重い config）で登録する。

## 登録の内容

| 項目 | 決めた値 | 理由 |
| --- | --- | --- |
| id | `muzero` | 既存の Technique ID（`alpha-beta`、`mcts-puct`）と同じく手法名の小文字・ハイフン形式にする。Named Official AI の ID（`official-` 始まり）とは分ける |
| version | `1` | 既存の登録例と同じ |
| kind | `technique` | Preset 契約で、登録できるのは technique のみ（`register_preset` の検査） |
| compatible_games | `shogi` | 対象ゲームの決定は Issue 本文に無い。現在の内蔵カタログの対応ゲーム（shogi）と同じにする。他ゲームへの拡張は #221 の追加設計で決める |
| required_capabilities | `legal_moves`、`position_encoding` | 計画（planning）は合法手の列挙を使い、representation は局面の符号化を使う。`mcts-puct` と同じ組み合わせ |
| learning | `trainable` | MuZero の representation / dynamics / prediction は学習で得る。`mcts-puct` と同じ扱い |
| config（軽量） | `{"simulations":50,"unroll_steps":3,"latent_size":64}` | 仮の値（#221）。本文に値が無い。同じ行に #221 を書く |
| heavy_config | `{"simulations":800,"unroll_steps":5,"latent_size":256}` | 仮の値（#221）。`simulations` は `mcts-puct` の `playouts` と同じ役割。同じ行に #221 を書く |

学習の注意: `preset_cli train muzero ...` は Trainer v1 の統計を保存するだけで、MuZero のネットワークを学習しません（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md) の「未実装」と同じ扱い）。

## 実装範囲

| 完了条件（#221） | 今回の状態 | 理由 |
| --- | --- | --- |
| Raw Model として representation / dynamics / prediction を分離する | 未完了（#221） | 入出力の型・学習の単位が本文に無い。推測で型を置くと後で作り直すため、今回は作らない |
| Full Engine 探索と接続する | 未完了（#221） | 接続先の契約（Engine の探索インターフェース）が未決定 |
| 既知ルール search と計算効率・強さを比較する | 未完了（#221） | 比較には学習済みモデルと対局基盤が必要。Preset 登録だけでは測れない |
| 内蔵カタログへの登録と CLI 表示 | 実装済み（#221） | 既存の登録例と同じ形で、テスト（`preset_cli_muzero_test`、`preset_cli_muzero_heavy_test`）で確認する |

## 他の手法との関係

- 他の手法の登録（#232、#229、#230、#244、#245、#241）は、この設計の対象外です。
- #226（DreamerV3 型）と #331（潜在 World Model の公式 AI）は、World Model の別の系統です。今回は扱いません。
- 「まだない世界」（#301）は公式 AI です。この Preset を使う必要はありません（PRESET_CONTRACT_V1 の「World Model は誰でも使える」に従う）。

## 未解決事項（#221）

1. 軽量・重い設定の値（上記の仮の値）。
2. representation / dynamics / prediction の入出力の型と学習の単位。
3. Full Engine 探索への接続方法。
4. 対応ゲームの追加（Chess、Othello、Tetris、Mahjong）の順序と追加設計。
5. 既知ルール search との計算効率・強さの比較方法。

## 検証

- `preset_cli show muzero` と `preset_cli show muzero --heavy` が成功すること（CTest の `preset_cli_muzero_test`、`preset_cli_muzero_heavy_test`）。
- 文書の検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/ai/MUZERO_PRESET_V1.md`。
