# 夜のおばけ なな v1

- 状態: v1 実装（基本版）。Registry 登録は実装済み。固有評価の集計は実装済み。`ai_league` の対局ハーネスは実装済み
- 最終確認日: 2026-12-28

## 要約

夜のおばけ なな（Issue #467）は、昼夜の周期で駒を外へ出す（夜）と住処へ帰す（昼）を繰り返す公式AIです。対局内の自分の着手数で夜と昼を切り替え、自分の駒を ID と住処つきで追跡します。合法手は Core の列挙だけを使い、目的に合う手がなければ合法手から fallback して理由を記録します。周期と初期位相は暫定の設定値です（#498）。

## 昼夜

- 対局内の自分の既着手数 `own_turn` を周期 `period` で割った区間番号で位相を決めます。区間番号が偶数なら `initial_phase`、奇数なら反対の位相です。
- 既定は初期夜、周期 5（暫定、#498）です。
- 位相は履歴から毎回作り直すため、対局ごとの状態は自動的にリセットされます。
- 先後で前進方向を反転します（先手は段が減る方向、後手は段が増える方向）。

## 駒の追跡と住処

- 履歴の先頭局面にある自分の駒（玉を除く）へ ID を振り、出発升を住処にします。
- 連続する 2 局面の間の着手は、Core の合法手列挙から一致する 1 手として求めます。
- 自分の打ちは新しい ID を振り、打った升を住処にします。
- 成りは移動後の駒種へ反映し、能力は現在の駒種で判定します。
- 相手の着手で捕獲された自分の駒は `active` を false にして追跡を終えます。
- 住処が他の自駒で塞がれている場合は、住処の周囲の空き升を帰宅先とみなします。
- 歩・香・桂は、住処が後方にあると戻れないとみなし、昼の帰宅候補から外します（#467）。

## 候補の点数

| 位相 | 点数 | 意味 |
| ---- | ---- | ---- |
| 夜 | 0〜2 | 前進（+1）と住処からの距離が増える（+1）の和 |
| 昼 | 2 | 住処への距離が縮む（帰宅） |
| 昼 | 1 | 住処への距離が変わらない |
| 昼 | 0 | 住処から離れる、または戻れない駒の移動 |

- 打ちと玉などの追跡外の駒は、夜は 0、昼は 1 です。
- 最高点の候補を同点として、`seed` と局面の手数から決まる乱数で 1 手選びます。
- 夜で点数 1 以上が無い場合は `NoExcursion`、昼で 2 が無い場合は `CannotReturn`（戻れない駒が住処を離れている）または `NoReturn` として記録します。最高点が 0 の場合は合法手全体から fallback します。

## 行動ログ・台詞

- 1 手ごとに `ExcursionRecord`（自分の既着手数、位相、駒 ID、理由、台詞）を残します。
- 台詞は未確定案です。夜の外出「おそとにいくの」、昼の帰宅「おうちにかえるの」、戻れない場合「かえれない……」。
- 固有 trace は `phase`、`own_turn`、`reason`、`piece`、`pool` を含みます。

## 勝利機会優先

- `prefer_win_opportunity` は既定で無効です。有効にすると、Core の終端判定で自分の勝ちになる合法手を昼夜の行動より先に選びます。
- 基本版の昼夜行動と比較するための別設定です（#467）。

## Registry 登録

- `make_obake_nana_participant` は設定から `ParticipantRegistry` の個体を作ります。family は `obake-nana`、model_id は `obake_nana_v1`、種別は classical です。
- 周期・初期位相・seed・勝利機会優先を `search_config_hash` に入れるため、設定が変わると個体 ID も変わります。
- `register_obake_nana_participant` は個体を登録し、同じ ID の二重登録を拒否します。周期 0 は拒否します。
- `obake_nana_league_metadata` は棋譜・リーグ記録の metadata 用に `period` と `initial_phase` を返します。
- 試験: `tests/obake_nana_registration_test.cpp`（ターゲット `obake_nana_registration_test`）。2026-12-25 に Release で単体ビルドし、両試験の終了コードが 0 であることを確認しました（#467）。

## 棋譜の解析と固有評価

`analyze_game` は開始局面と着手列だけから、なな の行動ログ（`ExcursionRecord`）と件数（`ObakeNanaMetrics`）を作ります。`format_game_report` は周期・初期位相・seed・勝利機会優先の metadata、行動ログ、件数を、棋譜に添える特殊行動データの文字列にします（#467）。

解析の方式は次の 3 案を比べました。

| 案 | 内容 | 判断 |
| -- | ---- | ---- |
| Engine が内部にログを蓄積する | 対局中に 1 手ずつ記録する | 不採用。非合法手の再試行で重複し、対局ごとのリセットが必要になる |
| runtime の対局結果型へ組み込む | 共通の対局経路を変更する | 不採用。共通変更になり、他の AI に影響する（#217） |
| 棋譜から再生して解析する | 開始局面と着手列を入力にする | 採用。対局経路に依存せず、同じ入力から同じ結果になる |

割合は `ratio(分子, 分母)` で別々に求めます。分母が 0 の場合は空です。

| 指標 | 分子 / 分母 |
| ---- | ----------- |
| 夜の前進率 | `night_forward_moves` / `night_turns`（打ちは前進に数えない） |
| 昼の帰宅方向率 | `day_return_moves` / `day_turns` |
| 帰宅成功率 | `outings_returned` / `outings_started` |
| 帰宅不能率 | `cannot_return_turns` / `day_turns` |
| 周期遵守 | `compliant_turns` / `objective_turns`（目的の手があった着手のうち、最高点の手を指した割合） |
| 合法性 | `own_turns` / (`own_turns` + `illegal_outputs`) |
| fallback 率 | `fallback_turns` / `own_turns` |
| 勝率 | `wins` / (`wins` + `losses` + `draws`)（未決着は入れない） |

- 帰宅不能率は、歩 1 枚ごとではなく昼の着手単位で数えます。行動ログの理由と一致させるためです。
- 帰宅成功は、自分の着手で住処（塞がれていれば近傍）へ着いた場合に数えます。捕獲された駒と、対局終了時に外にいる駒は未帰宅です。
- 目的の手があるのに別の手を指した着手は `OffPurpose` とし、台詞を付けません。表示と実際の行動を一致させるためです。Engine はこの理由を選びません。

## リーグ対局

`run_obake_nana_league` は、なな と相手を `ParticipantRegistry` へ登録し、`ai_league` の `create_schedule` のうち なな が参加する対局を `runtime::run_headless_match` で行います。各局の記録は、`period` と `initial_phase` の metadata、棋譜（開始局面・着手列・色・結果）、行動ログと件数、`format_game_report` の特殊行動データです（#467）。指し直しは引き分けに数えます。

`run_headless_match` は局面だけを渡すため、履歴の渡し方を次の 3 案で比べました。

| 案 | 内容 | 判断 |
| -- | ---- | ---- |
| runtime が履歴を渡す | 共通の対局経路を変更する | 不採用。他の AI に影響する（#217） |
| 連続する局面から履歴を組み立てる | `ObakeNanaHistoryEngine` が直前の手と相手の合法手でつなぐ | 採用。変更が なな の中で閉じる |
| 履歴なしで対局する | 常に 0 手目として扱う | 不採用。昼が来ないため行動原理を再現できない |

- 同じ局面の再要求では履歴を変えません。
- つながらない局面は新しい対局とみなします。ハーネスは各局の前に `reset` します。
- 1 個体を同時に複数の対局へ使いません。

## 未接続と未定

- リーグ記録のファイル保存: 未接続（#467）。`ObakeNanaLeagueRun` はメモリ上の記録を返します。固有目的評価の共通の保存先は #428 に依存します。
- 千日手の履歴つき判定（Core の `adjudicate_repetition`）: 探索は千日手を避けず、合法手を候補から外しません（#217）。期待手（避ける・選ぶ）は Issue に指定がないため、基本版では昼夜の行動を優先します。

## 実装

- ヘッダ: `tools/obake_nana/include/kadoka/obake_nana/obake_nana.hpp`
- 実装: `tools/obake_nana/src/obake_nana.cpp`
- 試験: `tests/obake_nana_test.cpp`（ターゲット `obake_nana_test`）
- リーグ対局: `tools/obake_nana/include/kadoka/obake_nana/obake_nana_league.hpp`、`tools/obake_nana/src/obake_nana_league.cpp`、試験 `tests/obake_nana_league_test.cpp`
- CMake ターゲット: `kadoka_shogi_obake_nana`、`kadoka_shogi_obake_nana_registration`、`kadoka_shogi_obake_nana_league`
- 試験の範囲: 位相の周期、先後反転、帰宅、戻れない駒、捕獲、打ち、成り、住処が塞がれた時の近傍帰宅、勝利機会優先（詰み）、合法手が無い終局、王手回避、千日手の履歴で合法手を返すこと、同じ seed の再現、同じ Engine で新しい対局を渡した時の昼夜と ID の初期化（対局リセット）、棋譜の解析（外出と帰宅、目的外の手、非合法手の拒否、捕獲と先後反転、複数局の加算、Engine の行動ログとの一致）（`tests/obake_nana_test.cpp`）。2026-12-28 に Release で単体ビルドし、`obake_nana_test` と `obake_nana_registration_test` の終了コードが 0 であることを確認しました（#467）。千日手での行動の選好は仕様不足のため試験していません（#467）。
- リーグ対局の試験 `obake_nana_league_test` は、局面の連結（再要求・リセット・結べない局面・後手番）、先後 2 局の metadata・特殊行動データ・目的外の手が無いこと、相手の不備の拒否を確かめます。2026-12-28 に Release で単体ビルドし、3 試験の終了コードが 0 であることを確認しました（#467）。
