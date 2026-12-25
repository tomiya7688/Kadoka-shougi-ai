# Doors へようこそ（Pure）v1 設計

- 目的: 手作りの評価を入れず、低水準の局面表現から巨大なネットワークの算術だけで方策と価値を得る公式AI（Issue #320）の v1 設計と、実装の範囲を示します。
- 状態: 一部実装（baseline）。学習・League 対局・スケーリング計測は未実装です。
- 最終確認日: 2026-12-25

## 要約

Doors v1 は、盤・持ち駒・手番だけの one-hot 入力から、方策（Policy）と価値（Value）を出す全結合ネットワークです。運用は 2 形態です。Direct Policy は順伝播 1 回で手を選びます。Policy/Value Search は、方策の上位候補の子局面を固定予算の中で価値評価して手を選びます。合法手の列挙と終局判定は Core を使い、NN に任せません。

実装したのは、入力表現、方策添字、ネットワーク（CPU の単精度、決定的な初期化）、2 つの Engine、寸法と遅延の計測、Registry への参加個体の登録です。重みは未学習です。したがって、この v1 は強さを主張する AI ではなく、学習と比較を載せる土台です。

## 対象と非対象

対象は `tools/doors/` の C++ 実装と、`tests/doors_test.cpp` の単体試験です。

非対象は次のとおりです。

- 学習（self-play、データセット学習、蒸留）。未実装（#320）。
- League の対局実行、履歴つき checkpoint、不気味な種との同条件比較。未実装（#320）。
- GPU 実装と GPU 向けの自動選択。未実装（#320）。CPU のみで動く。
- Mechanistic probe、Expert I/F（賢者メリースライム）。未実装（#320）。

## 入力（低水準）

入力は `encode_low_level_input` が作る次元 `kDoorsInputDim` = 2365 のベクトルです。

| 区間 | 次元 | 内容 |
| --- | --- | --- |
| 盤 | 81 × 29 | マスごとに空・先手駒 14 種・後手駒 14 種の one-hot。駒種・所有者・成りを 1 つの分類に含む |
| 持ち駒 | 2 × 7 | 先手・後手の歩、香、桂、銀、金、角、飛の枚数を上限（歩 18、香・桂・銀・金 4、角・飛 2）で割った値 |
| 手番 | 2 | 先手・後手の one-hot |

入力に含めないもの: 手数、千日手の履歴、棋譜、王の安全・駒得・利きなどの意味付き特徴。手数を変えても入力は変わりません（単体試験で確かめています）。

履歴（minimal repetition/history）と任意の棋譜は、v1 の探索 API が履歴を受け取らないため未対応です（#320）。

## 方策の添字

`policy_index` は合法手を次元 `kPolicyDim` = 13689 の添字へ写します。

- 通常の移動: 移動元 × 81 + 移動先（0..6560）。
- 成りの移動: 通常の添字に 6561 を加える。
- 駒打ち: 13122 + 駒種（歩 0 から飛 6）× 81 + 打つ先。

合法手の添字は重複しません（単体試験で確かめています）。

## ネットワーク

- 構造: 入力 → 隠れ層（幅 `hidden_width`、ReLU）を `trunk_depth` 回 → 方策ヘッド（線形、13689 logit）と価値ヘッド（線形 + tanh、[-1, 1]）。
- 初期化: seed から決定的に作る一様分布（範囲 sqrt(6 / 入力次元)）。同じ設定と seed なら同じ重みです。
- 価値は手番側から見た値です。
- 計算は CPU の単精度です。

### 規模（暫定値、#320）

| 規模 | 幅 | 深さ | パラメータ数 |
| --- | --- | --- | --- |
| tiny | 32 | 1 | 算出値（テストで式と一致を確認） |
| small | 64 | 2 | 算出値 |
| standard | 128 | 3 | 算出値。GTX1080 級での計測は未実施（#320） |
| large | 256 | 4 | 算出値 |
| experimental | 512 | 6 | 算出値 |

幅と深さは #320 の暫定値です。実測（遅延、同 FLOPs の比較、強さ）の結果で見直します。

## Engine

### DirectPolicyEngine（名前 `doors_direct_policy`）

1. 根が終端、または合法手が無ければ、指さずに理由を `info` へ書きます。
2. 順伝播 1 回で方策を得て、合法手のうち logit が最大の手を返します（同点は列挙順）。
3. `nodes` は 1、`score_cp` は根の価値の換算値です。

### PolicyValueSearchEngine（名前 `doors_policy_value_search`）

1. 予算は `node_limit`、無ければ既定値 16（暫定、#320）。0 は `std::invalid_argument` です。
2. 根を 1 回順伝播し、候補を方策の高い順に並べます。
3. 予算の残り（`budget - 1`）だけ候補の子局面を進めます。子が終端なら Core の判定を使い、順伝播を消費しません。子が未終端なら価値ヘッドの値を使い、順伝播を 1 回消費します。
4. 子の価値（子の手番から見た値）を反転した値が最大の候補を返します（同点は方策の順）。
5. `nodes` は使った順伝播の回数で、予算以下です。予算 1 では方策の先頭を返します。

`time_limit` と `depth_limit` は使いません。千日手は履歴を持たない探索のため判定しません（後続で扱う）。

## 計測

`measure_forward_latency` は開始局面の入力で順伝播の平均と最短の時間（ミリ秒）、パラメータ数、重みのバイト数（単精度 4 バイト）、演算量（積和 2 回と数える）を返します。CPU のため VRAM の代わりにバイト数を記録します。GPU の VRAM と GPU 時間は未計測です（#320）。

`scaling_table` は 5 規模のパラメータ数・バイト数・演算量を Tiny から Experimental の順に返します。時間は測りません。同じ設定なら同じ値になるため、規模間の比較の基準に使います。

## League 登録

`make_doors_participant` は次の個体を作ります。

- 種別: `experimental`（学習が未実装で、未学習の重みを使うため）。
- family: `doors_direct_policy` または `doors_policy_value_search`。
- model_id: family と規模名を `_` でつないだ名前。
- search_config_hash: 規模、幅、深さ、seed、入力と方策の次元、予算（Search のみ）を入れる。Direct Policy は予算を入れない。

対局の実行（`run_*_league`）は未実装です。個体の登録までです（#320）。

## 検証

`tests/doors_test.cpp`（CTest 名 `doors_test`）は次を確かめます。

- 入力の次元、盤上の one-hot、1i の先手香と 5a の後手玉の位置、持ち駒の正規化、手番。
- 先後と成りで分類が変わること。手数だけが違う局面の入力が同じこと。
- 方策添字が範囲内で重複しないこと。駒打ちの範囲と、持ち駒にならない駒種の拒否。
- パラメータ数が式と一致すること。同じ seed で同じ出力、違う seed で別の出力になること。
- 直接の価値計算と順伝播の価値が一致すること。不正な入力次元と設定の拒否。
- 計測の寸法の整合と、0 回の計測の拒否。
- Direct Policy が合法手を返し、順伝播が 1 回であること。
- 予算 1 と予算 8 の探索が予算以下で合法手を返すこと。予算 0 の拒否。
- Registry への登録、ID の決定性、規模・運用形態による ID の違い、重複登録の拒否。

未検証: 終端局面（詰み）の扱いは、Core の判定に従う実装ですが、試験の局面を用意していないため直接の試験はありません。

## 完了条件の状態（Issue #320）

| 完了条件 | 状態 |
| --- | --- |
| 公式AI manifest | 一部。`tools/doors/manifest/doors_v1.json` に種別と構成を記録。公式登録は未了 |
| low-level input representation | 実装済み（盤・持ち駒・手番） |
| handcrafted evaluatorなしのPure構成 | 実装済み（入力と方策は学習の重みだけ。意味付き特徴を含まない） |
| Direct Policy Mode | 実装済み |
| Policy/Value network | 実装済み（未学習） |
| multiple architecture benchmark | 未実装（ResNet・Transformer 等の比較。v1 は全結合のみ） |
| fixed-budget search mode | 実装済み（1 手先の子評価） |
| self-play / dataset training | 未実装 |
| scaling benchmark | 一部（`scaling_table` で規模ごとのパラメータ・バイト数・演算量を出す。時間の計測と規模間の強さの比較は未実施） |
| compute/latency/VRAM計測 | 一部（CPU の時間・パラメータ・バイト・演算量。VRAM は未計測） |
| GTX1080 Standard | 未実装（規模の定義は暫定。GPU の計測と GPU 実装は未了） |
| AI Pool / League登録 | 一部（参加個体の登録まで。対局は未実装） |
| historical checkpoints | 未実装 |
| 不気味な種との同条件比較 | 未実装 |
| pure_end_to_end_policy_value_v1 | 未実装（Reference の名前は割り当て未定） |
| pure_giant_neural_evaluator_v1 | 未実装（同上） |
| 賢者メリースライムExpert I/F | 未実装 |

## 仕様不足（#320）

次の項目は、この実装だけでは完了できません。推測の値は置かず、依存先を書いて残します。

- 学習の仕組み（教師データ、自己対局、損失、CPU と GPU の選択）。依存: #320 の学習パイプライン（別作業）。
- self-play / dataset training と historical checkpoints。依存: 学習の仕組みの決定。
- multiple architecture benchmark（ResNet・Transformer 等）。依存: #320 の別構成の実装。
- GPU 実装、GPU の VRAM と GPU 時間の計測、GTX1080 Standard の実測。依存: #320 の GPU 実装（別作業）。
- League の対局実行（`run_*_league`）と AI Pool 登録の完了。依存: 対局実行の基盤（#320 の別作業）。
- 履歴つき入力と千日手判定。依存: #217 の履歴付き局面の API。
- Reference 名（`pure_end_to_end_policy_value_v1`、`pure_giant_neural_evaluator_v1`）。依存: #317 の Reference 登録。
- 賢者メリースライムExpert I/F。依存: #16 の Neural Policy/Value Expert の I/F。
- 不気味な種との同条件比較と mechanistic probe。依存: 学習済みの重みと対局実行の基盤。

## 未解決事項

- 学習の仕組み（教師データ、自己対局、損失、CPU と GPU の選択）。#320 の別作業で決める。
- Reference 名（`pure_end_to_end_policy_value_v1`、`pure_giant_neural_evaluator_v1`）と、Doors 本体の名前の対応。
- 規模と予算の既定値（暫定値）。実測後に決める。
- 履歴つき入力と千日手判定。
