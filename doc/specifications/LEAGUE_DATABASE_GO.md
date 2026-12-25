# リーグデータベースゴー（公式AI）

- 目的: リーグ内の全 eligible 棋譜を時点固定の snapshot にし、同一局面では経験勝率が最も高い合法手を、未知局面では全棋譜の重み付き一般化で手を決める公式AIの設計と実装範囲を示します。
- 状態: 実装中（Issue #345）。完了条件のうち未完了の項目は末尾に書きます。
- 最終確認日: 2026-12-23

## 要約

リーグデータベースゴーは、dataset split の対象外（DataAccessPolicy = FULL_LEAGUE_SNAPSHOT）で全 eligible 棋譜を使います。棋譜は `build_league_db_snapshot` で不変な snapshot にし、完全一致の集計と手ごとの観測を持ちます。決定は純粋関数 `decide_move` が行い、合法手は Core の `generate_legal_moves` だけで決めます。同じ snapshot・局面・設定なら同じ手を返し、乱数を使いません。

## 範囲

- 対象: `tools/league_database_go/`（Engine・snapshot・Registry・対局ハーネス）、`tests/league_database_go_test.cpp`、CMake の登録。
- 対象外: 学習・埋め込み（Learned 層）、GUI（#323）の描画、#16 の Merry Slime への組み込み、#36 の再解析データの生成。

## 構成

- `build_league_db_snapshot`: 棋譜を時刻と ID の順に並べ、カットオフより後・除外 ID・重複 trajectory を除きます。残す棋譜は削除せず、異常な手は直前までを残して anomaly にします。
- `LeagueDBSnapshot`: 観測（`PlyObservation`）と完全一致の索引（局面キー → 手 → `MoveStats`）を持ちます。`checksum` は棋譜列の FNV-1a 64 bit です。
- `decide_move`: 完全一致（`exact`）→ 重み付き一般化（`unknown`）→ 合法手の先頭（`fallback`）の順に決めます。類似 1 件の `similar_record` は Pure 構成要素だけが使います。
- `LeagueDatabaseGoEngine`: Frozen は `begin_game` で pin した snapshot、Live は最新の snapshot を使います。中断・時間切れでも合法手の先頭を返します。
- 世代タグ: `LeagueGameRecord::generation`（0 は世代不明）を snapshot の `generation_game_counts` に数えます。世代タグは重みと checksum に入れません。世代ごとの重み方針は未実装です（依存: 世代ごとの重み方針の決定 #345）。
- `snapshot_metrics`: 完全一致索引の局面数・手の組数・最大件数・件数 1 の組・件数 1 で勝ちも 1 の組（1/1 の 100% 問題）・系統数・世代数を数える純粋関数です。判定には使わず、補正もしません（telemetry）。

## 決定規則

1. 完全一致: 候補手のうち件数が 1 以上の手について、勝率 = 勝ち / 件数 が最大の手を選びます。同率は件数、勝ち数、USI 文字列の昇順で決めます。勝率は補正しません。
2. 未知局面: 手番が一致する全観測について、類似度 × 重み を候補手ごとに積みます。再解析の寄与は別の和にし、再解析の重みを掛けて加えます。
3. 千日手: 履歴が 13 局面以上のとき、Core の `adjudicate_repetition` で指した側が反則になる手は、他に手があれば候補から外します。
4. 合法性: DB の手が現局面の合法手に無ければ捨て、件数を provenance に書きます。

## 重みと補正（暫定値 #345）

| 項目 | 規則 | 値（暫定 #345） |
| ---- | ---- | ---- |
| 系統の逆頻度 | 系統ごとの重み和を 1 に揃える（1 / 系統の件数） | 規則のため値なし |
| 自己の上限 | 自己系統（`self_family` または自己生成）に掛ける係数 | 0.5 |
| 異常棋譜 | 異常フラグ付きの棋譜に掛ける係数 | 0.5 |
| 結果信号 | 負け手の下限。勝ち 1、引分と未確定 0.5 | 0.25 |
| 類似度 | 構造 0.4、局所 0.3、戦略 0.3 の重み（埋め込みは未実装） | 0.4 / 0.3 / 0.3 |
| 再解析 | 再解析の重み。cp は sigmoid(cp / 400) で写す | 0.25 |
| 信頼度 | n / (n + k) の k | 5.0 |

## 検証

- `league_database_go_test`（ctest）: 完全一致の経験勝率（70%・75%・100% の 3 手から 100% を選ぶ）、同率の tie-break、再解析が完全一致を上書きしないこと、不正棋譜の保持と合法手、Frozen と Live の差、カットオフと除外、自己の上限と系統の逆頻度、未知局面の一般化、Pure 構成要素、中断と時間切れ、決定の再現、Registry、2 局の対局ハーネス、世代タグの件数と snapshot_metrics の標本量を確かめます。

## 完了条件の状態（Issue #345）

- 完了: FULL_LEAGUE_SNAPSHOT（`DataAccessPolicy`）、temporal immutable snapshot、exact position lookup、deterministic exact move、weighted unknown-position inference、similarity layers（埋め込みを除く）、source diversity correction、confidence、legality guard、frozen/live mode、self-influence correction（自己の上限と重複除去。世代タグは件数の記録まで）、bad population robustness、provenance、temporal benchmark integrity、Pure/Reference components（4 種の名前に対応する構成要素）、標本量の telemetry（`snapshot_metrics`）。
- 一部完了: reanalysis integration（再解析の観測を別の和として持つが、#36 の再解析データの取り込みは未実装）。
- 未実装（依存: 先に挙げたもの）:
  - #323 DB explorer の GUI（依存: #323 の GUI 基盤。データ層の `explore_position` は実装済み）
  - #16 League Memory Expert の組み込み（依存: #16 Merry Slime 側の統合。`league_memory_prior` の API は実装済み）
  - 埋め込み層（Learned）（依存: 学習基盤。類似度の embedding 項と重み `w_embedding` を追加する）
  - 索引による高速化（依存: 性能計測の基準。現状は全観測の直接走査で意味論は一致）
  - #36 の再解析データの取り込み（依存: #36 の再解析データの生成）
  - 世代ごとの重み方針（依存: 世代タグを持つ棋譜データの生成。#345）
  - 棋譜データの生成と評価用の時系列 snapshot の運用（依存: 対局データの生成基盤）

## 仕様不足（#345）

次の項目は本文に決定がなく、実装では推測で決めていません。決定までは未実装のままとします。

- 世代ごとの重み方針: 世代タグは件数の記録までです。世代による重みの差をどう付けるかは未定です（#345）。
- 埋め込み層: 位置埋め込みの生成方法と類似度の重みは未定です。現状は構造・局所・戦略の 3 層のみです（#345）。
- #36 の再解析の寄与量: 観測と分けた和の尺度（重み・上限）は未定です（#345）。
- 時系列 snapshot の切り出し基準: 評価用の時点（`max_timestamp` の決め方と評価対局の除外規則の運用）は未定です（#345）。

## 関連

- [データセット割当の仕様](DATASET_RECIPE_RESOLVER.md)
- [AI 候補の一覧（#345 の状態）](../ai_catalog/ISSUES_356-302.md)
