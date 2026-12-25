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

- 反復学習の全体（traversal、advantage の収集、strategy network の学習の回し方）: 未実装（依存: CFR family の #229 と、Mahjong の Game Adapter。情報集合、chance、合法手、reach probability を Adapter から受けるため）。
- Mahjong の巨大な情報集合への直接適用の検証: 未実装（依存: Mahjong の Game Adapter と、その小規模ルール）。
- explicit abstraction baseline との比較: 未実装（依存: 上記の Adapter と、比較対象の abstraction）。
- opponent-model 統合（別 variant）: 未実装（依存: opponent model の Issue。本 Issue の範囲では評価しない）。
- Preset 登録（`deep-cfr` の Preset と Trainer 接続）: 未実装（依存: #302 の Preset 登録と #211 の学習 family 共通 Trainer）。

## 仕様不足（#230）

次の項目は、既存の文書・Issue から決められないため、推測で実装していません。決めるまで反復学習の実装は始めません。

- Game Adapter の型: 情報集合のキー、合法手の列挙、chance 分岐、reach probability、終端報酬の表し方が未定義です。
- traversal の方式: external sampling か outcome sampling か、または全幅の traversal かが未定義です。
- advantage の教師: counterfactual value の定義と、反復ごとの重み（線形 CFR の t）の扱いが未定義です。
- strategy network の教師: どの反復の平均方策を集めるか、教師の正規化の方法が未定義です。
- 既定値: reservoir の容量、学習率、エポック数、反復回数の既定値が未定義です（根拠の無い値は置きません）。
- explicit abstraction baseline: どの abstraction を比較対象にするかが未定義です。
- Preset 登録: `deep-cfr` の名前と契約（#302、#211）の詳細が未定義です。

## 試験の方針

小規模ルールから段階的に検証します。最初は、ゲーム依存を入れない部品のテストで、regret matching が CFR の定義どおりの戦略を返すこと、MLP が既知の線形教師を近似できることを確かめます。次に、小さい不完全情報ゲームの traversal で、既知の均衡へ近づくかを確かめます。最後に Mahjong の小規模ルールで、explicit abstraction baseline と比べます。
