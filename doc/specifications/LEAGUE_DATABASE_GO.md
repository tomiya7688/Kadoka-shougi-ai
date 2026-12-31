# リーグデータベースゴー（公式AI）

- 目的: リーグ内の全 eligible 棋譜を時点固定の snapshot にし、同一局面では経験勝率が最も高い合法手を、未知局面では全棋譜の重み付き一般化で手を決める公式AIの設計と実装範囲を示します。
- 状態: 実装中（Issue #345）。完了条件のうち未完了の項目は末尾に書きます。
- 最終確認日: 2026-12-31

## 要約

リーグデータベースゴーは、dataset split の対象外（DataAccessPolicy = FULL_LEAGUE_SNAPSHOT）で全 eligible 棋譜を使います。棋譜は `build_league_db_snapshot` で不変な snapshot にし、完全一致の集計と手ごとの観測を持ちます。決定は純粋関数 `decide_move` が行い、合法手は Core の `generate_legal_moves` だけで決めます。同じ snapshot・局面・設定なら同じ手を返し、乱数を使いません。

## 範囲

- 対象: `tools/league_database_go/`（Engine・snapshot・Registry・対局ハーネス）、`ui/league_db_explorer/`（静的な閲覧画面）、`tests/league_database_go_test.cpp`、CMake の登録。
- 対象外: 埋め込みモデルの学習、#323 の League GUI 本体への組み込み、#16 の Merry Slime への組み込み、再解析データの生成。

## 構成

- `build_league_db_snapshot`: 棋譜を時刻と ID の順に並べ、カットオフより後・除外 ID・重複 trajectory を除きます。残す棋譜は削除せず、異常な手は直前までを残して anomaly にします。
- `LeagueDBSnapshot`: 観測（`PlyObservation`）と完全一致の索引（局面キー → 手 → `MoveStats`）を持ちます。`checksum` は棋譜列の FNV-1a 64 bit です。
- `decide_move`: 完全一致（`exact`）→ 重み付き一般化（`unknown`）→ 合法手の先頭（`fallback`）の順に決めます。類似 1 件の `similar_record` は Pure 構成要素だけが使います。
- `LeagueDatabaseGoEngine`: Frozen は `begin_game` で pin した snapshot、Live は最新の snapshot を使います。中断・時間切れでも合法手の先頭を返します。
- 世代タグ: `LeagueGameRecord::generation`（0 は世代不明）を snapshot の `generation_game_counts` に数えます。重みと checksum に入るのは、自己系統の棋譜で世代が 1 以上のものだけです（下の表）。
- `snapshot_metrics`: 完全一致索引の局面数・手の組数・最大件数・件数 1 の組・件数 1 で勝ちも 1 の組（1/1 の 100% 問題）・系統数・世代数を数える純粋関数です。判定には使わず、補正もしません（telemetry）。

## 決定規則

1. 完全一致: 候補手のうち件数が 1 以上の手について、勝率 = 勝ち / 件数 が最大の手を選びます。同率は件数、勝ち数、USI 文字列の昇順で決めます。勝率は補正しません。
2. 未知局面: 手番が一致する全観測について、類似度 × 重み を候補手ごとに積みます。再解析の寄与は別の和にし、再解析の重みを掛けて加えます。
3. 千日手: 履歴が 13 局面以上のとき、Core の `adjudicate_repetition` で指した側が反則になる手は、他に手があれば候補から外します。
4. 合法性: DB の手が現局面の合法手に無ければ捨て、件数を provenance に書きます。

## 追加の接続口

- 再解析: `SnapshotBuildOptions::reanalysis` に `ReanalysisEntry`（局面・手・cp・深さ・ノード・評価個体・時刻）を渡します。relabeler の記録は `reanalysis_entries_from_relabel` で変換します。観測の件数と勝率には混ぜず、未知局面の再解析の和だけに使います。カットオフより後と除外対局は入れません。
- 埋め込み層: `PositionEmbedder` を `LeagueDatabaseGoConfig::embedder` に渡すと、類似度の 4 層目になります。学習済みモデルは接続していません（依存: 学習基盤）。
- DB explorer: `explorer_json` が局面の詳細を JSON にし、`ui/league_db_explorer/index.html` がそのファイルを表示します。League GUI への組み込みと Rating と snapshot 規模の関係は未接続です（依存: #323）。
- League Memory Expert: `league_memory_expert` が事前分布・件数・信頼度・意見の割れ・稀少さを返します。Merry Slime 側への接続は未実装です（依存: #16）。

## 仕様の選択

- 再解析の手は、実際に指された手と同じとは限りません。案は (a) 指された手の cp にだけ付ける、(b) 別の列で持つ、の 2 つです。(a) は後から強いと判定された手を失うため、(b) にしました。
- 同じ局面に再解析が集中する偏りは、局面ごとの件数の逆数で抑えます。
- 世代の重みは、案 (a) 使わない、(b) 全棋譜を古いほど下げる、(c) 自己系統だけ下げる、を比べました。(b) は全件を集合記憶にする方針と合わず、(a) は自己模倣の抑制に世代タグを使えないため、(c) にしました。完全一致の勝率は変えません。

## 重みと補正（暫定値 #345）

| 項目 | 規則 | 値（暫定 #345） |
| ---- | ---- | ---- |
| 系統の逆頻度 | 系統ごとの重み和を 1 に揃える（1 / 系統の件数） | 規則のため値なし |
| 自己の上限 | 自己系統（`self_family` または自己生成）に掛ける係数 | 0.5 |
| 異常棋譜 | 異常フラグ付きの棋譜に掛ける係数 | 0.5 |
| 結果信号 | 負け手の下限。勝ち 1、引分と未確定 0.5 | 0.25 |
| 類似度 | 構造 0.4、局所 0.3、戦略 0.3 の重み（埋め込みモデルは未接続） | 0.4 / 0.3 / 0.3 |
| 自己の世代 | 最新の自己世代から 1 世代古いごとに掛ける係数 | 0.8 |
| 埋め込み | 埋め込み層がある時の重み | 0.25 |
| 稀少 | 完全一致の件数がこの値未満 | 3 |
| 再解析 | 再解析の重み。cp は sigmoid(cp / 400) で写す | 0.25 |
| 信頼度 | n / (n + k) の k | 5.0 |

## 検証

- `league_database_go_test`（ctest）: 完全一致の経験勝率（70%・75%・100% の 3 手から 100% を選ぶ）、同率の tie-break、再解析が完全一致を上書きしないこと、不正棋譜の保持と合法手、Frozen と Live の差、カットオフと除外、自己の上限と系統の逆頻度、未知局面の一般化、Pure 構成要素、中断と時間切れ、決定の再現、Registry、2 局の対局ハーネス、世代タグの件数と snapshot_metrics の標本量、再解析の取り込みと除外、世代の重み、埋め込みの接続口、Expert の要約、explorer の JSON を確かめます。閲覧画面は `node --check ui/league_db_explorer/app.js` で構文を確かめます。

## 完了条件の状態（Issue #345）

- 完了: FULL_LEAGUE_SNAPSHOT（`DataAccessPolicy`）、temporal immutable snapshot、exact position lookup、deterministic exact move、weighted unknown-position inference、similarity layers（埋め込みは接続口まで）、source diversity correction、confidence、legality guard、frozen/live mode、self-influence correction、bad population robustness、reanalysis integration、provenance、temporal benchmark integrity、Pure/Reference components、#323 DB explorer（単体の閲覧画面）。
- 接続部分だけ未接続:
  - #323: League GUI への組み込みと Rating との関係
  - #16: Merry Slime の Expert 境界への組み込み（完了条件は未達）
  - 埋め込みモデル（依存: 学習基盤）
- 運用で残るもの: 棋譜と再解析データの生成、評価用の時系列 snapshot の運用（依存: 対局データの生成基盤）。全件走査の高速化は性能計測の後に判断します。

## 関連

- [データセット割当の仕様](DATASET_RECIPE_RESOLVER.md)
- [AI 候補の一覧（#345 の状態）](../ai_catalog/ISSUES_356-302.md)
