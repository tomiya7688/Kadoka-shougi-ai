# Deep CFR（Neural Regret Approximation）（v1）

- 目的: CFR の後悔（regret）と平均方策を、ニューラルネットで近似する Deep CFR の部品を定めます。大規模な不完全情報ゲーム（Mahjong）で、手作業の abstraction への依存を減らすための土台です。
- 状態: 部品実装済み（regret matching、reservoir replay、1隠れ層 MLP の近似器を、テスト付きで CMake に登録済み）。学習ループ・Mahjong への接続・比較実験は未実装（依存: 下記の未実装を参照）。
- 最終確認日: 2026-12-25
- Issue: [#230](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/230)（親: #205）
- 親ページ: [学習方式の入口（Training Recipe）](TRAINING_RECIPE_V1.md)
- 関連: [Minimax Regret（v1）](MINIMAX_REGRET_V1.md)（後悔の語は別の意味。混同しない）、[Preset 契約（v1）](../ai/PRESET_CONTRACT_V1.md)（CFR / Deep CFR の Preset 登録の位置づけ）

> **この文書は日本語正本（canonical document）です。**

## 要約

Deep CFR は、CFR が各情報集合で持つ累積後悔と平均方策を、ニューラルネットで近似します。学習の経験（反復ごとの advantage と方策の教師）は reservoir 型の replay に蓄え、その時点の advantage ネットワークから regret matching で方策を作ります。本 Issue のうち、ゲームに依存しない部品（regret matching、reservoir replay、MLP 近似器）を `kadoka::deep_cfr` として実装しました。

## 構成（実装済み）

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| regret matching | `tools/deep_cfr/include/kadoka/deep_cfr/regret_matching.hpp` | advantage の正の部分を合法手の上で正規化し、混合戦略を返す。全て非正なら合法手へ一様に割り振る |
| reservoir replay | `tools/deep_cfr/include/kadoka/deep_cfr/reservoir_buffer.hpp` | 容量付きで経験を保持する（Algorithm R）。容量を超えても全件が同じ確率で残る。復元抽出で minibatch を作る |
| MLP 近似器 | `tools/deep_cfr/include/kadoka/deep_cfr/mlp_approximator.hpp`、`tools/deep_cfr/src/mlp_approximator.cpp` | 入力→ReLU 隠れ層→線形出力。重み付き二乗誤差を SGD で学習する。advantage network と strategy network の両方に使う |
| テスト | `tests/deep_cfr_test.cpp`（`kadoka_deep_cfr_test`） | 正規化・合法性・一様 fallback、reservoir の容量と再現性、MLP の近似と不正入力を検証する |

CMake の登録は `kadoka_shogi_deep_cfr`（ライブラリ）と `kadoka_deep_cfr_test`（テスト）です。標準ライブラリだけに依存します。

## 決めた値と根拠

- 重み付き学習: 各サンプルの学習率は「学習率 × 重み ÷ batch の平均重み」にします。Deep CFR の線形 CFR 重み（反復番号 t）を入れても、重みの大きさで発散しないようにするためです。
- 重みの初期化: Xavier の一様分布。隠れ層の活性化は ReLU。小さい MLP で学習が安定しやすい既定値です。
- 再現性: 乱数は seed を受け取り、同じ seed と同じ入力なら結果が一致します。学習結果の比較に必要です。
- reservoir の容量: 引数で指定します。既定値は置きません（ゲームの情報集合数と容量の関係は、Mahjong 接続の時に決めます）。

## 未実装（依存先つき）

- 反復学習の全体（traversal、advantage の収集、strategy network の学習の回し方）: 一部実装（#230）。Game Adapter に依存しない external sampling の traversal は `tools/deep_cfr/include/kadoka/deep_cfr/external_sampling.hpp` に実装し、試験用の最小ゲームで検証しました（`tests/deep_cfr_traversal_test.cpp`）。未実装: 実際の Game Adapter への接続、advantage network の更新、strategy network の学習の回し方（依存: CFR family の #229 と、Game Adapter 契約の #208）。
- Mahjong の巨大な情報集合への直接適用の検証: 未実装（依存: Mahjong の Game Adapter（#208 の契約が必要）と、その小規模ルール。現状のリポジトリに Mahjong のルール実装はありません）。
- explicit abstraction baseline との比較: 未実装（依存: 上記の Adapter と、比較対象の abstraction）。
- opponent-model 統合（別 variant）: 未実装（依存: opponent model の Issue。本 Issue の範囲では評価しない）。
- Preset 登録（`deep-cfr` の Preset と Trainer 接続）: 未登録（依存: #302 の Preset 登録と #211 の学習 family 共通 Trainer）。登録の契約（案）は下記に文書化しました。登録の実装はしません。

## Preset 登録の契約（案・未登録）

Preset の登録は #302 の内蔵カタログに従います。この節は、登録のときに必要な項目を書き出すためのもので、登録そのものではありません。

- 名前（Preset の id）: `deep-cfr`（案。英小文字とハイフンのみ。#302 の manifest の規則に従う）。
- kind: `technique`。learning: `trainable`（未学習の状態から学習し、checkpoint を保存する）。
- compatible_games: Game Adapter を持つゲームのみ（Mahjong は #208 の契約と小規模ルールが揃うまで対象外）。
- 入力（config）: reservoir の容量、学習率、反復回数、エポック数、seed。いずれも既定値は未定です（#230 の仕様不足を参照）。
- 出力（checkpoint）: advantage network と strategy network の重み。保存の形式と版は未定です（#302 の checkpoint の規則に従う想定）。
- 学習器: Trainer v1 は経路つき sample の集計だけを行うため、Deep CFR の学習は Trainer v1 では実行できません。手法固有の学習器の接続は #211 の共通 Trainer を待ちます。
- 登録の順序: #229（CFR family の Adapter 利用）と #208（Game Adapter 契約）→ #211（共通 Trainer）→ #302 の内蔵カタログへの追加。

## 仕様不足（#230）

次の項目は、既存の文書・Issue から決められないため、推測で実装していません。Adapter に接続する実装は決めるまで始めません。試験用の枠（#230）は、下記の決定に依存しない部分だけを実装しています。

- Game Adapter の型（#208）: 情報集合のキー、合法手の列挙、chance 分岐、reach probability、終端報酬の表し方が未定義です。#208 は未実装で、リポジトリに Adapter の契約がありません。試験用の枠は、この契約を仮定せず、呼び出し側が Game の型（State・Key と関数）を与える形にしています。
- traversal の方式（#229 と合わせて決める）: 試験用の枠では external sampling を実装しました（traverser の手は全展開、相手と chance は抽出）。Mahjong に採用するかと、outcome sampling や全幅との比較は未決定です。外部サンプリングでは reach probability を教師の重みに使わないため、この方式を選ぶと reach probability は traversal の必須入力になりません（Adapter 契約の決定で再確認します）。
- advantage の教師: 試験用の枠は、手ごとの後悔を「手の価値 − 方策の期待値」とし、反復番号 t を各教師に保存します。線形 CFR の重みを t とするかは未決定です（試験では t で重みづけしています）。
- strategy network の教師: 試験用の枠は、相手の手番で使った方策を t と共に保存します（平均方策は t で重みづけ）。Deep CFR の本体で何件を保持し、どう正規化するかは未決定です。
- 既定値: reservoir の容量、学習率、エポック数、反復回数の既定値が未定義です（根拠の無い値は置きません）。
- explicit abstraction baseline: どの abstraction を比較対象にするかが未定義です。
- Preset 登録: `deep-cfr` の名前と契約（#302、#211）の詳細が未定義です。上記の契約（案）は、#302 と #211 の決定を待つ案です。

## 試験の方針

小規模ルールから段階的に検証します。最初は、ゲーム依存を入れない部品のテストで、regret matching が CFR の定義どおりの戦略を返すこと、MLP が既知の線形教師を近似できることを確かめます。次に、小さい不完全情報ゲームの traversal で、既知の均衡へ近づくかを確かめます。最後に Mahjong の小規模ルールで、explicit abstraction baseline と比べます。
