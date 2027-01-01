# リーグデータベースインデックス v1（Issue #346）

- 目的: 全 eligible リーグ棋譜の統計から、リーグ全体の平均的な着手を決める公式AIの仕様を定める
- 状態: 実装済み（v1）。CMake に `kadoka_shogi_league_database_index` と `league_database_index_test` を登録済み
- 最終確認日: 2026-12-25

## 要約

`kadoka::shogi::league_index` は、強さで絞らない全 eligible 棋譜を `LeagueDBSnapshot` として凍結し、完全一致局面の手の頻度と、文脈ごとの手型の頻度から 1 手を決めます。既知局面では最頻手を選び、未知局面では細かい文脈から大域の手型へ順に戻ります。選択は決定的で、同じ棋譜列・局面・設定なら同じ手になります。

合法手、終局、千日手は Core だけを使います。棋譜は Core で再生し、illegal や終局後の手を含む棋譜は取り込みません。

## 目的と GO との違い

| 観点 | リーグデータベースゴー（#345） | リーグデータベースインデックス（#346） |
| --- | --- | --- |
| 既知局面 | 経験勝率最大の手 | 最も多く指された手（頻度） |
| 未知局面 | 類似局面の検索で引き寄せる | 文脈の平均へ戻る（backoff） |
| 役割 | retrieval | aggregate（平均的な policy） |

勝率は既定の選択に使いません。`select_by_win_rate` は比較用の参照で、公式の選択には使いません。

## 棋譜の扱い

- 入力は `LeagueGameRecord` です。開始局面（SFEN）、指し手列（USI）、結果、系統、開始時刻を持ちます。
- 結果は `black_win`・`white_win`・`draw` のいずれかだけを eligible とします。
- 再生中に合法でない手、終局後の手、読めない局面が見つかった棋譜は不正として取り込みません。取り込みは全手の検証後にまとめて行い、途中の不正で統計が部分的に変わることはありません。
- 強さ・系統による除外や重み付けはしません（`kEligibleFilter = all_eligible_no_strength_filter`）。系統の内訳は人口として記録します。

## 凍結と増分更新

- `freeze_league_snapshot` は、開始時刻より前（`timestamp < game_start_timestamp`）の棋譜だけを `game_seq` の昇順で取り込みます。開始後の棋譜は参照しません。
- `LeagueDatabaseIndex::add_game` は、1 局ずつ統計へ増分に反映します。同じ順序で入れた場合、一括の凍結と同じ `checksum` になります。
- `LeagueDBSnapshot` は `snapshot_id`、`max_game_id`、`max_timestamp`、`schema_version`、`eligible_filter`、`game_count`、`position_count`、`checksum` を持ちます。`checksum` は取り込んだ棋譜の正規化文字列の FNV-1a 64 ビットです。

## 統計の構造

- 完全一致局面: 盤面・手番・持ち駒の 3 項目を鍵にします。手数は比べません。鍵ごとに手の回数と、指した側の勝ち・引き分けを数えます。
- 文脈の段階（細かい順）:
  1. `fine`: 手番・手数区分・素材差・両玉の区分・持ち駒区分
  2. `structural`: 手番・手数区分・素材差・両玉の区分
  3. `phase_material_king`: 手番・手数区分・素材差・手番側の玉の区分
  4. `coarse`: 手番・手数区分
- 大域: 全着手の手型の頻度。
- 手型（move pattern）: 打ちは駒の種類と王手の有無。盤上の手は駒の種類、向き（手番から見た前・横・後・桂）、距離（3 以上は 3）、取り、成り、王手、相手玉への接近。絶対座標は含めません。

## 選択

1. `IndexPolicyMode::HierarchicalBackoff`（既定）: 完全一致局面の最頻手を使います（標本数が `min_samples` 以上で、合法手に観測のある手がある場合）。使えなければ `fine`、`structural`、`phase_material_king`、`coarse` の順に試し、最後に大域を使います。
2. 未観測の手は確率 0 として扱い、合法手の中で再正規化します。再正規化は argmax を変えないため、比較は回数で行います。合法手に観測が 1 つも無い段階は使わず、次の粗い段階へ戻ります。
3. 同点は USI の辞書順で最小の手にします。
4. どの段階も使えなければ、合法手の USI 最小を返します（Engine の `stop=fallback`）。

参照名は次のとおりです。

| 方針 | 参照名 |
| --- | --- |
| 既知局面の頻度のみ（未知局面は大域へ） | `pure_league_frequency_policy_v1` |
| 階層 backoff（既定） | `pure_hierarchical_index_backoff_v1` |
| 大域の手型のみ | `pure_global_move_pattern_v1` |

## Engine

- `LeagueIndexEngine` は凍結済みの索引を共有して使います。探索はしないため `nodes` は 0 で、`score_cp` は 0 です。
- 根が終端なら指しません。合法手が無ければ指しません。
- 中断要求（`request_cancel`）が立っている場合は統計を使わず、合法手の USI 最小を返します。
- 時間上限は本 Engine の判断が即時のため使いません。

## Registry

- ID は `league_database_index`、種別は classical、層は raw です。
- `make_league_index_participant` は `snapshot_id`、`checksum`、方針、`min_samples`、データ方針を設定 hash に入れます。同じ棋譜と設定なら同じ個体 ID になります。

## 人口（系統の内訳）

- `family_counts()` は系統ごとの取り込み棋譜数を返します。`family_shares()` は総数で割った割合を返します。
- 強さで重みを変えません。人口比そのものが平均へ入ります（既定の population weighting）。系統別の内訳は観測用の値として公開します。

## League Zeitgeist（棋風の比較）

- `style_drift(lhs, rhs)` は 2 つの凍結索引の大域の手型分布の総変動距離を返します。同じ分布なら 0、完全に異なれば 1 です。
- `zeitgeist_record_row(lhs, rhs, distance)` は、2 つの snapshot_id と距離を設計書へ貼る Markdown の表の 1 行にします。
- 時系列の snapshot を並べた実測は未実施です（依存: 複数の凍結 snapshot の運用と定期的な再構築）。

## GO との一致（局面単位）

- `compare_with_go(index, sfens)` は、既知局面について INDEX（完全一致段階の最頻手）と GO 型（`select_by_win_rate` の勝率最大手）の一致を数えます。
- `known` は GO 型が選べた局面の数です。`agreed` は INDEX が完全一致段階で GO 型と同じ手を選んだ数です。`agreement_rate` は `agreed / known` で、known が 0 なら 0 です。
- 比較の参照だけを行い、公式の選択は変えません。読めない SFEN は例外にします。

## 中位収束の評価

- 検証項目 H1 は「索引個体の順位がリーグの中央付近に来る」です。実測の結果は、リーグ対局で得た評価値から次の関数で判定します。
  - `evaluate_middle_rank(index_rating, league_ratings, band_half_width)`: リーグ評価の中央値と、リーグ内の位置（パーセンタイル）を求め、位置が `0.5 ± band_half_width` に入れば中位とします。
  - `middle_rank_record_row(snapshot, evaluation)`: 実測結果を、設計書へ貼る Markdown の表の 1 行にします。
- 評価値の取得（リーグ対局の実行）は本関数の外で行います。本版は判定と記録の形だけを提供し、実測の結果はまだ記録していません（#346 の残件）。
- 空のリーグ評価や範囲外の帯の幅は例外にします。評価値を推測で補うことはしません。

## 暫定値

| 項目 | 値 | 根拠 |
| --- | --- | --- |
| `min_samples` | 1 | #346 暫定。段階の採用に必要な標本数。実測後に見直す |
| 中位の帯の半幅 | 0.25 | #346 暫定。25〜75 パーセンタイルを中位とする。実測後に見直す |
| 手数区分の境界 | 40、100 | #346 暫定。opening・middle・endgame の区切り |
| 素材差の区分 | ±6 | #346 暫定。粗い区分の境界 |
| 持ち駒区分の境界 | 0・1〜4・5 以上 | #346 暫定 |

## 未実装（#346 の残件）

- `pure_league_population_policy_v1`: Issue 本文に定義が無いため未実装です。
- 確率の混合（blend）: 本版は硬い backoff のみです。
- 中位収束の実測: 判定と記録の関数までを提供します。リーグ対局の評価値はまだ得ていないため、結果は未記録です。
- GO との比較ベンチ（対局）: 同一 snapshot での対局による勝率比較は未実施です（依存: Core の対局評価と #345 の GO 対局結果）。局面単位の一致率は `compare_with_go` で求めます。
- #16 Expert 統合: Registry 登録（`register_league_index_participant`）までを提供します。#16 の Expert I/F の正本が未確定のため、それ以上の接続は未実装です。
- #323 ダッシュボード: 依存先の GUI と #323 の実装が本リポジトリに無いため未実装です。

## 仕様不足（#346）

Issue 本文だけでは決められず、推測で実装しなかった項目です。判断は次の作業で行います。

| 項目 | 不足している仕様 | 現状 |
| --- | --- | --- |
| `pure_league_population_policy_v1` | 人口比だけで手を決める具体的な規則（どの単位の人口を、どの段階と混ぜるか）が Issue に無い | 未実装 |
| 確率の混合（blend） | λ_exact 等の重みを sample count からどう決めるかが無い（Issue 19 は「決定可能」とのみ書く） | 硬い backoff のみ |
| #16 Expert 統合 | #16 の Expert I/F の正本が未確定 | Registry 登録まで |
| #323 INDEX dashboard | 依存先の GUI と #323 の実装が本リポジトリに無い | 未実装 |
| 中位収束の実測（H1） | リーグ対局の評価値が未取得。対局の実行は本作業の範囲外 | 判定関数のみ |
| GO との対局ベンチ | 同一 snapshot の対局による勝率比較が未実施。対局の実行は本作業の範囲外 | 局面単位の一致率のみ |

## テスト

`tests/league_database_index_test.cpp` は次を確かめます。

- 既知局面で最頻手が選ばれ、勝率最大の手（GO 型）と区別されること。
- 同点が USI の辞書順で決まること。
- 未知局面が fine、structural、大域の順に戻ること。
- 不正な棋譜だけが除外され、強さによる絞り込みがないこと。
- 凍結が未来の棋譜を参照せず、増分と一括で `checksum` が一致すること。
- 中断と閾値未満のときに合法手を返すこと。
- Registry の ID が設定から決まり、二重登録が拒否されること。
- 系統別の人口（棋譜数と割合）が棋譜数の比どおりに出ること。
- 中位収束の判定（中央値・位置・帯の内外）と記録行の形、不正な入力の拒否。
- League Zeitgeist の記録行の形（2 つの snapshot_id と距離）。
- GO との一致（既知局面の一致数・未知局面の除外・空入力・不正な SFEN の拒否）。
