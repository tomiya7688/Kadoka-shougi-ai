# 対局結果ストア v1

- 目的: AIリーグの対局結果を保存し、共通の GameRecord へ参照をつなぐ形式を定めます。
- 状態: 現行（v1、draft-1）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

対局結果ストアは、1局の対局の結果を1行の JSON として保存し、後から同じ内容を読み戻せるようにします。対局の実行そのものは行いません（対局実行は別の担当です）。

- 1レコードは、対局 ID、参加者（先手と後手の識別子）、先後の割当、持ち時間の設定、結果、GameRecord への参照を持ちます。
- 結果は `win_sente`、`win_gote`、`draw`、`incomplete` のいずれかです。
- 保存は UTF-8 の JSON Lines で、1行に1対局です。読み込みで形式が違う行は拒否します。
- 同じ対局 ID が2回入ったら拒否します。

GameRecord は [GAME_HISTORY_RECORD.md](GAME_HISTORY_RECORD.md) の形式で、ストアは参照（GameRecord の game_id）だけを持ちます。game_id は 26 文字の canonical ULID です。

## 項目

| 項目               | 型      | 意味                                                                           |
| ---------------- | ------ | ---------------------------------------------------------------------------- |
| match_id         | 文字列    | 対局の一意な ID（空は不可）                                                              |
| sente            | 文字列    | 先手の参加者 ID（空は不可）                                                              |
| gote             | 文字列    | 後手の参加者 ID（空は不可。sente と異なること）                                                 |
| time_config      | オブジェクト | `main_ms`（持ち時間、0以上）と `byoyomi_ms` または `per_move_ms`（0以上）のいずれか                |
| result           | 文字列    | `win_sente`、`win_gote`、`draw`、`incomplete`                                   |
| record_reference | 文字列    | GameRecord の game_id（canonical ULID）。GAME_HISTORY_RECORD.md の game_id と一致させる |
| match_rules      | 文字列    | 任意。対局規則の版と実効値（`match_limits.v1` の正規化文字列） |
| match_rules_hash | 文字列    | match_rules と対で指定する識別子。不一致や片方だけは拒否する。両方無い旧レコードは読める |

## 検証

- 必須項目が揃っていて空でないこと。
- 先手と後手が異なること。
- 持ち時間と秒読み（または一手時間）が 0 以上の有限な整数であること。
- 結果が上の4つのいずれかであること。
- record_reference は is_valid_ulid を満たす必要がある（26 文字の canonical ULID。空、パス形式、小文字の ULID は拒否する）。
- 同じストア内で match_id が重複しないこと。

違反は `invalid_argument`（書き込み時）または読み込みエラーです。

持ち時間と秒読み（または一手時間）の数値は、10 進の非負整数だけを受け付けます。小数、指数表記、負数、先頭に 0 を付けた表記（`01` など）は拒否します。

保存先の末尾が改行で終わっていないときは、追記の前に改行を補います。読み込みは、末尾に改行がない最終行も1対局として読みます。

並行書き込みは規定しません。同じ保存先へ複数の処理が同時に append することは未対応です。重複検査と追記は排他されないため、同時に実行すると同じ match_id が両方書かれたり、行が混ざったりすることがあります。

## 非対象

- 対局の実行、勝敗の判定ロジック
- レーティングの更新（`ai_league` の RatingStore の担当）

## 実装場所

- 宣言・実装: `tools/match_result_store/`
- テスト: `tests/match_result_store_test.cpp`
