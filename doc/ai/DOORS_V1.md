# Doorsへようこそ（DOORS_V1）

- 目的: 手作り評価を使わず、低水準の盤面 token・持ち駒・手番から Policy / Value の全結合網を引いて指すAIの設計と、最初の動く実装を示します。
- 状態: 提案（承認欄は下の「承認」を参照）
- 最終確認日: 2026-12-22
- 親ページ: [設計書の目次](../README.md)
- 関連: Issue #320（Doorsへようこそ）、不気味な種 #319（対照）、Yuna #316（distillation の違い）、ヒトモドキ #315、#317（Pure / Reference）、#217（履歴つき局面）、#475（Flat Monte Carlo の参照実装）

## 要約

Doors は、人が意味を与えた評価（駒価値・王の安全・利き・定跡）を入力に入れず、盤面の各マスの駒の同一性・持ち駒の枚数・手番だけから、大きな数値演算の網で方策と価値を求めます。この版では、網の順伝播、直接方策モード（DirectPolicy）、固定予算の 1 手先読みモード（FixedBudgetSearch）、重みファイルの読み書き、2 つの名前付き preset、試験（`doors_test`）を実装します。学習（自己対局・データセット学習・リーグ結果による重みの更新）と、リーグ登録・スケーリング計測・GTX1080 向けの大型構成は、まだ実装していません（#320 の完了条件の未達分）。

## 背景と範囲

- 解決する問題: 「強さの根拠を人が書いた評価式に置く」のではなく、数値演算の中へ勝ち方を溶かす AI の最初の土台を作ります。
- 対象:
  - 低水準入力（盤面 81 マスの 29 状態 one-hot、持ち駒の枚数、手番）
  - 全結合 Policy / Value 網（隠れ層は ReLU、方策は線形、価値は tanh）
  - 合法手は Core の `generate_legal_moves` だけを使い、方策の mask に使う（評価知識ではなく正しさの基盤）
  - DirectPolicy（探索なし）と FixedBudgetSearch（1 手先読み）
  - 名前付き preset 2 つ（`pure_end_to_end_policy_value_v1`、`pure_giant_neural_evaluator_v1`）
- 対象外（この版）:
  - 学習の実行（自己対局、データセット学習、リーグ結果からの更新）。後続の実装で扱う（#320）
  - Transformer・ResNet 等の複数構成の比較、スケーリング計測、GTX1080 の Standard 構成（#320）
  - リーグ（AI Pool / League）への登録、過去の checkpoint の扱い（#320）
  - 不気味な種 #319 との同条件比較（#320）
  - 賢者メリースライム Expert I/F（#320）
  - 千日手の履歴判定（Engine の既定の履歴つき探索を使い、この版では判定しない。#320）

## 学習の扱い（Issue の意図からの判断）

- 「学習」は機械学習だけを指しません。対局や経験の結果から振る舞い・方針・数値を変える仕組みを、Issue が求めているかで判断します。
- #320 は、self-play、search target distillation、offline datasets、Expert Iteration、reanalysis、league data、RL fine-tuning を学習の候補として挙げ、「最終的な価値判断が handcrafted evaluator ではなく network weights へ入ること」を重視しています。よって Doors は学習する AI です。
- 学習の実行は、この版では実装しません（未実装 #320）。実装するときは、次の 2 点を守ります。
  - 教師はリーグ対局（自分たちの AI が自分たちのリーグで行う対局）を本線にし、外部棋譜は知識の供給源として扱います（D-46〜D-48 の方針に従う）。
  - 数値の更新はリーグ結果に基づいて行い、更新の入口は重みファイルです。
- 学習のない AI（固定の規則・探索で作る AI）には、この仕組みを入れません。Doors は学習する AI なので対象です。

## 設計

### 入力表現（encode_position）

| 区分  | 次元      | 内容                              |
| --- | ------- | ------------------------------- |
| 盤面  | 81 x 29 | 空、または（先後, 駒種 1..14）の one-hot    |
| 持ち駒 | 2 x 7   | 色と種類ごとの枚数を 18 で割った値（18 は歩の最大枚数） |
| 手番  | 2       | 先手・後手の one-hot                  |

- 合計は 2363 次元（`kInputSize`）です。
- 意味付きの特徴（駒得、王の安全、利き、駒の価値）は入れません。
- 成りの有無は駒種（ProPawn など）に含まれるため、別の入力は作りません。

### 網の構造（DoorsNetwork）

- 隠れ層は 1 層以上（既定は幅 32、#320 の Standard 構成は未決定）。
- 方策 head は `kPolicySize`（13689）個の logit。盤上の移動は `(from * 81 + to) * 2 + 成り`、駒打ちは `81 * 81 * 2 + (駒種 - 1) * 81 + 打つ先` の添字です。
- 価値 head は 1 個の値を tanh で [-1,1] にします（手番側の視点）。
- 初期化は seed から決まる一様乱数（範囲は ±1/sqrt(入力次元)）です。同じ seed なら同じ重みになります。

### 着手方式

- DirectPolicy: 合法手の事前確率（方策 logit の softmax、合法手だけに正規化）が最大の手を指します。探索はしません（Position -> Giant NN -> Policy -> Move）。
- FixedBudgetSearch: 事前確率の高い順に、予算（`limits.node_limit`、無ければ `node_budget`）の数だけ子局面を評価します。子局面の価値は手番側の視点なので、根の視点では符号を反転します。終局の子局面は Core の終端判定で決め、勝ちなら +1、負けなら -1 とします。最も良い手を選びます。同点は事前確率の高い手を優先します。
- 時間上限は、最低 1 手を評価した後に確かめます。
- 両方式とも、`SearchResult` の `nodes`・`depth`・`info`（方式・preset・評価数・パラメータ数・演算数）を返します。

### 重みファイル（人が差し替える入口）

- 形式は text です。見出し `DOORS_WEIGHTS_V1` と層数、各層の `in out`、重み、バイアスの順に書きます。
- `DoorsConfig::weights_path` が空でなければ、その重みファイルを読みます（形状が違えば拒否します）。
- この型は重みを自動で変えません。リーグ結果から更新する仕組みは、学習の実装と同じ作業で作ります（#320）。

### preset

| 名前                                | 方式                | 隠れ層 | 予算  | 備考                                                      |
| --------------------------------- | ----------------- | --- | --- | ------------------------------------------------------- |
| `pure_end_to_end_policy_value_v1` | DirectPolicy      | 32  | 未使用 | 本文の Direct Policy Mode の参照（#320）                        |
| `pure_giant_neural_evaluator_v1`  | FixedBudgetSearch | 32  | 32  | 幅 32 と予算 32 は #320 の本文に具体値が無いための暫定値。決め直すまで 32 を使う（#320） |

- 名前は Issue の完了条件の表記に合わせます。網の幅は「giant」と呼ぶには小さいため、大型化は #320 で扱います。
- 未知の preset 名は拒否します。

## 仕様の判断（承認欄）

本文に書かれていない点は、Issue の意図に沿う最も妥当な案を選びました。

1. 入力は盤面の one-hot と持ち駒の枚数だけにします（Issue の「低水準・lossless 寄り」に沿う。履歴 token は後続）。
2. 網は全結合だけにします（ResNet・Transformer 等は完了条件の「multiple architecture benchmark」で後続）。
3. 探索は 1 手先読みだけにします（「fixed-budget search mode」の最小形。PUCT や Gumbel は後続）。
4. 予算 32 と幅 32 は暫定値です（#320）。
5. 学習は、この版では実装しません（#320）。学習の入口は重みファイルです。

承認: 主担当 / 承認日: 2026-12-22

## インターフェース

- 呼び出し元 / 呼び出し先: `kadoka::shogi::Engine` を継承します。`search(position, limits)` で着手を返します。網は `kadoka_shogi_doors` ライブラリ（`tools/doors`）にあり、Core（`kadoka_shogi_core`）だけに依存します。
- API: `make_preset_config`、`build_network`、`DoorsEngine`、`DoorsNetwork`（`seeded` / `load` / `save` / `forward`）、`encode_position`、`move_index`。
- 互換性: 既存の Engine と同じ形です。ID や登録（Registry）は、リーグ登録の実装（#320）で追加します。

## 失敗時・運用

- 重みファイルが無い、見出しが違う、形状が違う、数値が欠けている: `std::runtime_error` を投げます。
- 合法手が無い局面: 指さずに終え、`info` に `doors stop=no_legal_moves` を書きます。
- 予算 0 や無効な入力: `std::invalid_argument` を投げます。
- 計測: 評価数・パラメータ数・演算数を `info` に書きます。遅延と VRAM の計測は後続（#320）。

## 検証

- 正常系: 平手の入力の 1 の数（盤面 81 + 手番 1）、持ち駒の正規化、合法手の添字の範囲と重複なし、seed の再現、保存と読込の往復、直接方策が合法手を返すこと、予算どおりに評価すること。
- 異常系: 未知の preset、予算 0、壊れた重みファイル。
- 性能: この版では測らない（#320）。
- 完了条件: `ctest --test-dir build -R doors_test` が通ること。

## 未実装（#320 の完了条件のうち残り）

- 学習（自己対局・データセット学習・リーグ結果による重みの更新）
- 複数の網の構造（ResNet・Transformer 等）の比較と、同一計算量での比較
- スケーリング計測、遅延・VRAM の計測、GTX1080 向けの Standard 構成
- AI Pool / League への登録、過去の checkpoint
- 不気味な種 #319 との同条件比較
- 千日手の履歴判定
- 賢者メリースライム Expert I/F

## 関連資料

- 実装: `tools/doors/include/kadoka/doors/doors_network.hpp`、`tools/doors/include/kadoka/doors/doors_engine.hpp`、`tools/doors/src/doors_network.cpp`、`tools/doors/src/doors_engine.cpp`
- 試験: `tests/doors_test.cpp`（CMake 登録は `doors_test`）
- 参照実装: `tools/pure_flat_monte_carlo`（#475。履歴の扱いと終局の判定の例）
