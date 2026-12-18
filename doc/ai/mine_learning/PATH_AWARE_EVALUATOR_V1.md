# 経路つき候補評価 v1

- 目的: 湯のみコウモリ（Issue #57）の評価器について、入力・情報源の順・空モデルの退避・評価値・USI への接続・採用条件の測定と閾値を定めます。
- 状態: v1 実装（USI エンジンに接続済み。採用条件は未達）
- 最終確認日: 2026-12-18
- 関連: [経路履歴 v1](PATH_HISTORY_V1.md)、[Training Sample v1](../../training/TRAINING_SAMPLE_V1.md)、[TrainerV1](../../training/TRAINER_V1.md)、[湯のみコウモリ v1](YUNOMI_KOBATO_V1.md)

## 要約

現在局面と経路履歴（PathHistory）を入力に、合法な候補手を評価値の降順に並べます。評価値は、学習器（TrainerV1）の統計から求めた平滑化した選択頻度です。経路つきの統計があればそれを使い、無ければ局面のみの統計、どちらも無ければ空モデルとして退避します。USI エンジン `kadoka_yunomi_kobato` は、学習済みモデルの統計があればその手を指し、無ければ αβ 探索で指します。採用条件は、同一条件の未学習版との対局で測り、今回は満たしませんでした。

## 入力

- 現在局面と経路: `kadoka::shogi::ai_package::PathHistory`。現在局面は `current_position_sfen()`、保持着手列は `moves_usi()` を使います。同じ局面でも経路が違えば、経路つきの統計は別のものになります。
- 候補手: USI 表記の列。現在局面で合法な手だけを受け付けます。

## 情報源と退避の順

評価器は `PathFeatureSource` の列を先頭から順に引きます。これが履歴特徴の差し込み口です。最初に記録が見つかった情報源で評価し、その名前を結果の `source` に書きます。

| 順 | 情報源の名前 | 記録の作り方 | 使う条件 |
| - | --- | --- | --- |
| 1 | `trainer_history` | 経路つき（position_sfen と moves_usi）の TrainerV1 | 現在局面と保持着手列の統計が件数1以上あるとき |
| 2 | `trainer_position` | 局面のみの TrainerV1 | 1 が無く、現在局面の統計が件数1以上あるとき |
| - | `empty` | なし | どちらも無いとき。全候補の評価値は 0 |

`TrainerModelSource` は TrainerV1 の `make_key` で学習時と同じ key を作ってから統計を引きます。

## 評価値

記録が見つかったとき、候補 m の評価値は次の式です。

```text
score(m) = (c(m) + s) / (n + s * k)
```

- `n`: その局面の取り込み件数。`c(m)`: 候補 m が選ばれた件数。`k`: 候補数。
- `s`: 平滑化の係数。既定値は 1.0 です（仮の値。#57）。

評価値は降順に並べます。同点は入力の並び順を保ちます（安定ソート）。空モデルでは全候補が 0 になり、入力順のまま残ります。

### 平滑化の係数 s の決め方（#57）

同じ局面の中では `n` と `k` が全候補で同じなので、順位は `c(m)` だけで決まり、`s` の値に依存しません。`s` が効くのは評価値の大きさだけです。したがって、今の指し手の選択では `s` を実測で決める必要はありません。`s` を実測で決めるのは、評価値を αβ 探索の点数など他の評価と混ぜる時で、その混ぜる重みを対局で測って決めます（#57）。それまで `s` は 1.0 のままにします（仮の値。#57）。

## 検証規則

`evaluate` は次を検査し、違反したら `std::invalid_argument` を送出します。

1. 候補手が空文字でないこと。
2. 候補手に重複が無いこと。
3. 候補手が現在局面で合法であること（`move_from_usi` で解決できること）。
4. 評価器の平滑化の係数が有限かつ正であること。
5. 情報源に空の要素（null）が無いこと。

候補が空のときは、順位が空で `source` が `empty` の結果を返します（例外にしません）。

## USI エンジンへの接続

`kadoka_yunomi_kobato`（`tools/yunomi_kobato/main.cpp`）は USI で動きます。対応するコマンドは次のとおりです。

- `setoption name SampleFile value <path>`: 経路つき sample の JSON Lines からモデルを作る。失敗時は `info string SampleFile error` を返し、前のモデルを保ちます。
- `setoption name Depth value N`: αβ 探索の深さ（既定 3）。
- `setoption name MultiPV value K`: K が 2 以上なら、go の時に合法手を `info multipv` で列挙します（開始局面の多様化用。手の良し悪しは見ません）。
- `position`: 平手または sfen から、moves を合法性つきで適用し、経路を記録します。不正なら前の局面と経路を保ちます。
- `go`: 学習済みモデルの統計があれば評価値の最も高い手、無ければ αβ 探索の手を指します。`info string source <名前>` の後に `bestmove` を返します。

ロジックは `kadoka_shogi_yunomi_kobato`（`tools/yunomi_kobato/src/yunomi_kobato.cpp`）にあり、テストは `tests/yunomi_kobato_test.cpp`（ctest `yunomi_kobato_test`）と `tests/yunomi_kobato_protocol_test.py`（ctest `yunomi_kobato_protocol_test`、実エンジンの対話）です。

## 学習sampleの生成

`kadoka_yunomi_sample_builder`（`tools/yunomi_kobato/sample_builder.cpp`）は対局記録から経路つき sample を作ります。手順は、`usi_match` の `games.jsonl` を `tools/yunomi_kobato/games_to_lines.py` で行に直し、builder に渡すことです。

## 採用条件の測定（#57）

### 方法

- 学習データ: 未学習の `kadoka_yunomi_kobato`（αβ 深さ3、`go nodes 2000`）の自己対局 60 局（`usi_match`、seed 7、開始局面は 8 手の乱数）。結果は先手勝ち 8・後手勝ち 8・引き分け 44 でした。これを sample にすると 15,490 件（手番視点の結果: 勝ち 710・負け 700・引き分け 14,080）になり、TrainerV1 の統計を作りました。
- 設定: `tools/yunomi_kobato/configs/` の例（`<ENGINE_DIR>` と `<SAMPLE_FILE>` は仮の値。実行時に実際のパスへ置き換える）。
- 測定: 学習済み（`SampleFile` を設定した版を `a`）と未学習（`b`）を、`usi_match` で 100 局（seed 1、先後入れ替えの 50 組、開始局面 8 手、`go nodes 2000`、`max_plies` 320、同一の設定）。
- 経路寄与: 測定対局の全局面（26,714 局面）で、経路つき統計が使えた割合と、局面のみの統計だけが使えた割合を数えました（`kadoka_yunomi_sample_builder --model`）。

### 結果

| 項目 | 結果 |
| --- | --- |
| 棋力（学習済み a 対 未学習 b） | 12 勝・12 敗・76 引き分け。スコア 0.5000、95% Wilson 区間 [0.4038, 0.5962]。判定は保留 |
| 経路寄与（経路つき統計が使えた局面） | 338 局面（1.3%） |
| 経路寄与（局面のみの統計だけが使えた局面） | 704 局面（2.6%） |

### 閾値（事前登録）

- 棋力: 95% 区間の下限が 0.55 以上なら合格、上限が 0.55 未満なら不合格、その間は保留（`usi_match` の既存の判定）。値 0.55 は `tools/usi_match/configs/main_time_only.example.json` の `pass_threshold` で、測定より前（コミット 6bc0580）に置かれていた既存の値を使う。理由: 既存の判定基準をそのまま使い、測定後に値を動かさないため。退けた案: 下限 0.5 や勝率だけの判定（測定の後に決めた値になるため退けた）。
- 経路寄与: 事前登録の閾値は無い（#57）。この測定では判定しない。測定値（経路つき統計が使えた局面の割合）は報告のみに使う。退けた案: 測定の後に閾値を決める（合否を測定結果から決めることになるため退けた）。

### 判定

- 棋力: 保留（95% 区間 [0.4038, 0.5962] が 0.55 をまたぐ。学習の差は測れていない）。
- 経路寄与: 判定しない（事前登録の閾値が無い。測定値は 1.3%）。
- 採用条件（同一条件の未学習評価で固有目的が改善し、既存制約を満たす）は、今回は満たしていません。学習データの量が少なく（60 局、経路が一致する局面が少ない）、学習器（[#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)）による本格的な学習は依存として残しています。

## 実装の場所

| 部品 | 場所 |
| --- | --- |
| 評価器・情報源・結果の型 | `tools/path_evaluator/include/kadoka/path_evaluator/path_evaluator.hpp`（`PathAwareEvaluator`、`PathFeatureSource`、`TrainerModelSource`） |
| 評価器の実装 | `tools/path_evaluator/src/path_evaluator.cpp` |
| 評価の CLI | `tools/path_evaluator/main.cpp`（ターゲット `kadoka_path_evaluator`） |
| USI エンジンの対局ロジック | `tools/yunomi_kobato/include/kadoka/yunomi_kobato/yunomi_kobato.hpp`、`tools/yunomi_kobato/src/yunomi_kobato.cpp` |
| USI エンジン | `tools/yunomi_kobato/main.cpp`（ターゲット `kadoka_yunomi_kobato`） |
| 学習sampleの生成 | `tools/yunomi_kobato/sample_builder.cpp`（ターゲット `kadoka_yunomi_sample_builder`）、`tools/yunomi_kobato/games_to_lines.py` |
| CMake | `kadoka_shogi_path_evaluator`、`kadoka_shogi_yunomi_kobato`（依存: `kadoka_shogi_ai_package`、`kadoka_shogi_trainer_v1`、`kadoka_shogi_alpha_beta`） |
| テスト | `tests/path_evaluator_test.cpp`、`tests/yunomi_kobato_test.cpp`、`tests/yunomi_kobato_protocol_test.py` |

## テスト観点

`tests/path_evaluator_test.cpp` は次を確認します。

- 空モデルでは情報源が `empty`、評価値が全て 0、順が入力順であること。
- 経路つきで学習した手が、同じ経路の評価で先頭になり、評価値が式どおり（件数1・候補2・係数1 のとき 2/3 と 1/3）であること。
- 同じ局面でも経路が違えば経路つきの統計は使われず、局面のみの統計へ退くこと（`trainer_position`）。
- 学習していない局面では `empty` になること。
- 空文字・重複・非合法な候補、0・負・NaN の係数を拒否すること。
- 候補が空のとき、空の順位と `empty` を返すこと。
- 同点の候補が入力順を保つこと。

`tests/yunomi_kobato_test.cpp` と `tests/yunomi_kobato_protocol_test.py` は、未学習時の αβ 退避、経路つきモデルでの学習手、経路が違う時の退避、不正な手で状態を保つこと、存在しないモデルの報告を確認します。

## 残件

- #57 採用条件: 未達（棋力は保留。経路寄与は事前登録の閾値が無いため判定できない）。学習データを増やすことと、学習器（#428）による本格的な学習が必要です。
- #57 閾値: 棋力 0.55 は既存の値を事前登録として使いました。経路寄与は閾値を置いていません（#57）。経路寄与の閾値は、学習器（#428）の測定の前に事前登録します（#57）。
- 学習の入口（学習データの選び方、N局ごとの学習、リーグからの学習）は、学習器（#428）の範囲で、この v1 の範囲外です。
