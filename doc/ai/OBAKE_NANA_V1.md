# 夜のおばけ なな v1

- 状態: v1 実装（基本版）。Registry 登録は実装済み。対局ハーネスと固有評価は未達
- 最終確認日: 2026-12-24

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
- 試験: `tests/obake_nana_registration_test.cpp`（ターゲット `obake_nana_registration_test`）。

## 未達

- `ai_league` の対局ハーネス: 未達（#467）。`runtime::run_headless_match` と `AIBackend` は `Engine::search(position, limits)` だけを呼び、対局履歴を渡さないため、履歴つき探索の本来の昼夜判定ができません。履歴を渡す経路の追加は runtime の共通変更になるため、別途判断が必要です。
- リーグ棋譜の metadata への周期・位相の保存: 対局ハーネスの未達に従い未達（#467）。metadata の材料は `obake_nana_league_metadata` で用意済みです。
- 評価指標（夜の前進率、昼の帰宅方向率、帰宅成功率、帰宅不能率、周期遵守、合法性、fallback率、勝率）: 未達（#428 の固有目的評価に従う）。
- リーグ棋譜の metadata への周期・位相の保存: 未達（#467）。
- 千日手の履歴つき判定は Core の判定を使う後続の段階で扱う（#217）。

## 実装

- ヘッダ: `tools/obake_nana/include/kadoka/obake_nana/obake_nana.hpp`
- 実装: `tools/obake_nana/src/obake_nana.cpp`
- 試験: `tests/obake_nana_test.cpp`（ターゲット `obake_nana_test`）
- CMake ターゲット: `kadoka_shogi_obake_nana`、`kadoka_shogi_obake_nana_registration`
- 試験の範囲: 位相の周期、先後反転、帰宅、戻れない駒、捕獲、打ち、成り、住処が塞がれた時の近傍帰宅、勝利機会優先（詰み）、合法手が無い終局、王手回避、同じ seed の再現（`tests/obake_nana_test.cpp`）。千日手は #217 の履歴判定に依存するため未試験（#467）。
