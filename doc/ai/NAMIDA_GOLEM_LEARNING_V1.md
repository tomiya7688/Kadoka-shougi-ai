# 涙のハートゴーレム v1 続編（ニューラル近似・反実仮想学習・League・他ゲーム検証）

- 目的: 涙のハートゴーレム（#309）の、ニューラル近似・完全情報の反実仮想学習・League 登録・他ゲームでの DCFR 検証を、実測つきで記録します。
- 状態: v1 実装（Issue #309 の一部。欠落リストは未承認）
- 最終確認日: 2026-12-18
- 関連: [涙のハートゴーレム v1 設計](NAMIDA_GOLEM_V1.md)、[欠落リスト](../development/gap_lists/namida-golem.md)、共通学習基盤（別ブランチ `claude/learning-core` の `doc/training/LEARNING_CORE_V1.md`）、[Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

涙のハートゴーレム（#309）の続編として、次を実装し、実測しました。(1) Deep CFR（ニューラル近似）を Python と PyTorch で作り、Kuhn poker と Leduc poker で学習しました。精度は、同じ標本数の表（ニューラル無し）より低く、全ノードを訪れる CFR+ よりさらに低いという結果です。(2) 完全情報ゲーム向けの反実仮想学習を、ゲームの Adapter 無しで作りました。三目並べの標本で、観測した手の模倣より最善手の一致率が上がりました。(3) AI Pool（固定方策・古い checkpoint）と League（個体 Registry・Rating・厳密な対戦表）を C++ で作りました。(4) DCFR の割引指数は固定の既定値にせず、学習するゲームでの自己計測（搾取可能性）で実行時に選ぶ仕組みを作りました。(5) Preset レジストリと Expert の抽象を作りました。GPU 実機での実行は、この環境に GPU が無いため未検証です。公式 AI manifest（承認待ち）と、メリースライムの Engine への接続（Engine が無い）は未達です。

## 構成

| 部品           | 場所                                                | 役割                                                                                           |
| ------------ | ------------------------------------------------- | -------------------------------------------------------------------------------------------- |
| 追加ゲーム        | `tools/namida_golem/src/extra_games.cpp`          | Kuhn（4・5階級）、Goofspiel（4枚）、Liar's dice（3面・4面）の `GameRules`                                    |
| 計測ツール        | `tools/namida_golem/bench/`                       | `game_tool`（game tree の JSON 書き出しと外部戦略の搾取可能性） |
| ニューラル近似      | `tools/namida_learn/`                             | `deep_cfr.py`、`counterfactual.py`、`game_tree.py`、`features.py`、`tictactoe.py`（検証用の標本）        |
| League       | `tools/namida_golem/src/league_pool.cpp`          | AI Pool の参加者、個体 Registry への登録、Rating、対戦表                                                     |
| Expert       | `tools/namida_golem/src/expert_interface.cpp`     | 抽象 `Expert`、`RegretExpert`、報告の直列化                                                            |
| Preset レジストリ | `tools/preset_checkpoint/src/preset_registry.cpp` | 登録・検索・保存先の規則                                                                                 |

- ニューラルのモデルは `tools/learning_core`（別ブランチ `claude/learning-core` の成果物。この枝には含めない）の `residual_mlp` を PyTorch で使います。デバイスは `learning_core.device.resolve_device` が決め、資源は `ResourceBudget` で適用します。環境変数 `KADOKA_LEARNING_CORE_DIR` に、`learning_core` を含む dir を指定します（見つからなければ、導入手順を示して失敗します。自前の計算へは落としません）。
- 自前の数値計算は書いていません（PyTorch を使うため、「自前の実装を認める 3 条件」の対象外です）。

## DCFR の割引指数の自動選択

- 方針: 割引指数（alpha, beta, gamma）はプロジェクトの固定の既定値にしません。AI が学習するゲーム自身で、候補の割引指数を同じノード訪問数だけ実行し、平均戦略の搾取可能性が最小の候補を実行時に選びます（`select_discount_params`、`generic_cfr.hpp`）。
- 候補: 既定の一覧は `default_discount_candidates` です。先頭は初期候補 (3.0, -0.5, 2.0)、続いて Brown and Sandholm 2019 の (1.5, 0, 2)、gamma と alpha を変えた 4 件です。呼び出し側は別の一覧を渡せます。
- 選び方: 候補ごとに新しい `GenericCfrSolver`（discounted）を作り、予算（ノード訪問数）まで実行し、搾取可能性を測ります。最小の候補を採り、同値なら先の候補（決定的）です。
- 記録: `discount_selection_json` が、ゲーム名・予算・選んだ値・全候補の搾取可能性とノード訪問数を JSON にします。学習記録にはこの JSON を残します。個体の設定（`make_solver_entry`）には、選んだ値がそのまま入ります。
- 検証: `namida_golem_generic_test` の `check_discount_selection`（Leduc poker、候補ごと 30 万ノード訪問）で、最小の候補が選ばれること、決定的であること、候補 1 件の扱い、予算 0 の拒否、記録の内容を確かめます。
- 退けた案: 全ゲームの幾何平均で 1 つの値を固定する案（比較が割れ、ゲーム 1 つ除外の検証でも根拠が弱かったため）。複数ゲームの比較表（35 設定の計測ツールと記録）は開発時の調査であり、不要のため削除しました。
- 補足: 追加ゲーム（Kuhn 4・5 階級、Goofspiel 4 枚、Liar's dice 3・4 面）は、収束の確認用の小さなテスト台として残します（`namida_golem_integration_test`）。
- 接続済み: `run_learning`（`regret_pipeline.hpp`）が、学習の前に自分のゲームで `select_discount_params` を呼び、選んだ値で DCFR を学習します。`discount_selection_json` は全ての反実仮想記録（`discount_selection`）、ソルバー、`make_solver_entry` の個体設定（hash）に入ります。Deep CFR の実行口（`run_deep_cfr.py`）は `namida_golem_game_tool select` で同じ選択を行い、結果 JSON の `discount_selection` に残します。
- 標本の重みへの反映（#309）: Deep CFR の後悔ネットの標本の重みは t^alpha、平均戦略ネットは t^gamma にします（`DeepCfrConfig.alpha`・`gamma`、`DeepCfr._weights`）。`run_deep_cfr` は自動選択の chosen の alpha・gamma を写します（`weight_powers`、既定の `--weight selected`）。選択が無い時、または `--weight linear` の時は線形（1, 1）で、既存の挙動と同じです。設定と選択の値は結果 JSON の `config` と `discount_selection` に残ります。
- 注意: DCFR の割引は累積和に掛かる割引で、標本の重み t^p への写しは近似です（DCFR の厳密な重みではありません）。線形との比較は下の「標本の重みの A/B」で実測します。

## 標本の重みの A/B（#309）

Kuhn poker、Deep CFR（ニューラル、CPU・1 スレッド、100 反復・走査 200・後悔更新 100・戦略更新 1500、seed 0〜2）。指標は平均戦略の搾取可能性（小さいほど良い）です。

| 重み | 自動選択の値 | seed 0 | seed 1 | seed 2 | 平均 | 標準偏差 |
| --- | --- | --- | --- | --- | --- | --- |
| selected（t^alpha・t^gamma） | alpha=5, gamma=2 | 0.0360 | 0.0291 | 0.0507 | 0.0386 | 0.011 |
| linear（t、線形 CFR） | - | 0.0406 | 0.0376 | 0.0252 | 0.0345 | 0.008 |

- 読み取り: 3 seed では、自動選択の重みが線形より良いとは言えません（平均は線形が低いが、差は標準偏差の内側）。Kuhn は小さいゲームで、選ばれた alpha=5 は標本の重みを最後の数反復に偏らせるため、効果が出にくい可能性があります。Leduc での比較は未実施です（1 回の学習が長い）。
- 未決: 既定の `--weight selected` は、#309 の「自動選択の重みへの適用」の完了条件に合わせて残しています。精度の判定は、Leduc 以上の規模で seed を増やして行い、線形が明確に良ければ既定を線形へ変えます（#309）。
- 再現: `namida_golem_game_tool tree kuhn` で game tree を作り、`python3 -m namida_learn.run_deep_cfr --tree kuhn.json --weight selected|linear --game-tool <tool> --game-name kuhn --iterations 100 --traversals 200 --regret-steps 100 --strategy-steps 1500 --seed N` を実行し、結果 JSON の `history` の最後の `exploitability_average` を読みます。

## Deep CFR（ニューラル近似）

### 構成

- 外部サンプリングで game tree を走査します。走査プレイヤーの節点は全行動を訪れ、瞬間的後悔（行動の値 − 戦略の期待値）を後悔の貯水池へ、相手の節点は現在の戦略を戦略の貯水池へ入れ、行動を 1 つ標本して進みます。
- 後悔ネット（プレイヤーごと）は、貯水池の標本を反復番号 t で重み付けした二乗誤差で学習します（線形 CFR の重み）。現在の戦略は、ネットの予測の正の部分を比例配分する後悔マッチングです。
- 平均戦略ネット（共有）は、戦略の貯水池から、重み t のソフトラベル交差エントロピーで学習します。
- 特徴量は、情報集合キー（欄を `:` で区切り、最後の欄が履歴）から機械的に作ります。最後以外の欄は種類ごとの one-hot、履歴は位置ごとの文字の one-hot です。語彙は game tree の全キーから作ります。
- ネットは `residual_mlp`（幅 32×4、残差ブロック 2）です。後悔ネットは反復ごとに作り直さず前の重みから続けます（既定。論文の方式は `reinit`）。
- artifact は分離します: `regret_net_p0.pt`・`regret_net_p1.pt`（後悔モデル）、`strategy_net.pt`（平均戦略モデル）、`reservoirs.npz`（貯水池の状態）、`meta.json`（版・game の指紋・Adapter の版・設定・反復数・乱数の状態・評価履歴）。
- 読込は、版・game の指紋・設定の一致を検査し、違えば拒否します。再開した結果は、止めない実行と SHA-256 が一致します（CPU、テストで確認）。
- game tree は C++ の `GameRules` を展開した JSON（`namida_golem_game_tool tree`）を読みます。搾取可能性は Python の最良応答で測り、C++ の `namida_golem_game_tool eval` と独立に照合します（Kuhn・Leduc の学習結果で 1e-13 以内で一致）。

### 実測（1 スレッド、メモリ上限 3072 MiB、CPU、PyTorch 2.16.0+cpu、最大常駐 430 MB）

| ゲーム   | 反復 / 走査数  | 方式                                         | 搾取可能性                          | ノード訪問数     |
| ----- | --------- | ------------------------------------------ | ------------------------------ | ---------- |
| Kuhn  | 一様戦略（学習前） | -                                          | 0.4583                         | -          |
| Kuhn  | 150 / 200 | Deep CFR（ニューラル）                            | 0.0225                         | 37.7 万（走査） |
| Kuhn  | 150 / 200 | 同じ標本の表（ニューラル無し）                            | 0.0055                         | 37.8 万     |
| Kuhn  | 6860 反復   | 全走査の CFR+                                  | 0.0014                         | 37.7 万     |
| Leduc | 一様戦略（学習前） | -                                          | 2.3833                         | -          |
| Leduc | 60 / 1500 | Deep CFR（幅 32・深さ 2・後悔 100 更新）              | 0.3646                         | 361 万（走査）  |
| Leduc | 60 / 1500 | Deep CFR（後悔 400 更新・戦略 4000 更新）             | 0.3057                         | 361 万      |
| Leduc | 30 / 1500 | Deep CFR（幅 64・深さ 3・lr 1e-3・後悔 400・戦略 4000） | 未完了（1 スレッドの CPU で 14 分以上かかり中断） | -          |
| Leduc | 60 / 1500 | 同じ標本の表（ニューラル無し）                            | 0.1144                         | 361 万      |
| Leduc | 1863 反復   | 全走査の CFR+                                  | 0.0042                         | 361 万      |

- 読み取り: 学習前（一様）から、Kuhn は 0.458 → 0.0225、Leduc は 2.38 → 0.31〜0.36 まで下がりました（学習は効いている）。しかし、(a) 同じ標本の表より 4 倍（Kuhn）から 3 倍（Leduc）悪く、近似誤差が出ています。(b) 全走査の CFR+ とは 2 桁近く離れます。小さなゲームでは、表で厳密に解ける方が良いという、論文どおりの結果です。Deep CFR は、表が持てない大きなゲーム（麻雀など）のための手段で、その規模ではまだ試していません。
- 改善の効果: Leduc で、更新数を増やすと 0.3646 → 0.3057 に下がりました。幅 64・深さ 3 に増やした設定は、1 スレッドの CPU では 30 反復に 14 分以上かかり中断したため、効果は未測定です（GPU 向けの設定です）。反復数・走査数・更新数を増やす余地は残っています（暫定値、#309）。
- 現在の戦略（平均を取らない）の搾取可能性は 0.9〜1.7 と大きく揺れます。平均戦略ネットを使う理由はここにあります。

### GPU

- ネットの作成・学習・推論は、すべて `device.torch_device` に置きます。貯水池は CPU 側の numpy で持ち、ミニバッチだけを移します。
- この環境には GPU が無く、`--device gpu` を要求すると、`fallback_reason` に「CUDA が使えません」を記録して CPU で完了します（テストで確認）。GPU 実機での実行は未検証です。GPU がある環境では、テスト `test_gpu_request_falls_back` が、ネットの置き場所が `cuda` であることを確認します。実行例: `python -m namida_learn.run_deep_cfr --device gpu --tree ... --out ...`

## 完全情報の反実仮想学習（Game Adapter 無し）

- `CounterfactualDataset` は、局面の特徴・合法手・実際に選んだ手・各候補の評価値（未評価は NaN）・信頼度・出所・探索の深さ・対局結果を配列で持ちます。情報集合と到達確率は完全情報では意味を持たないため置きません（捏造しない）。npz に保存・読込できます。
- 後悔は `max(0, Q_alt − Q_chosen)` です。実際の手の値も `actual_value` も無い行は NaN にし、0 にしません。
- 学習器 `CounterfactualLearner` は、同じネット・同じ更新数で 4 つのモードを比べます。`imitation`（観測した手を正解にする、OFF）、`outcome_imitation`（観測した手を対局結果で重み付け、OFF）、`regret_policy`（後悔に比例する方策を目標にする、ON）、`q_regression`（信頼度付きで評価値を回帰する、ON）。`prioritize` は後悔の大きい行を多く引く後悔優先の再生です。
- 標本は三目並べ（検証用の固定の例。Game Adapter ではありません）から作ります。弱い行動方策（確率 ε でランダム）の自己対局で、各局面の実際の手は常に、他の候補は確率 0.6 で評価します。評価は厳密な minimax（信頼度 1）か、雑音付きの浅い評価（信頼度 0.5）です。
- 評価: 全 4520 局面での最善手一致率と、ランダム相手・完全な相手への得点率（両席、各 200 局）。seed 5 つの平均±標準偏差です。

| モード                                  | 最善手一致率      | ランダム相手の得点率  | 完全な相手の得点率   |
| ------------------------------------ | ----------- | ----------- | ----------- |
| 行動方策（標本の作り手、ε=0.6。学習前の基準）            | -           | 0.641       | 0.175       |
| `imitation`（OFF、観測した手を模倣）            | 0.708±0.011 | 0.737±0.018 | 0.231±0.132 |
| `outcome_imitation`（OFF、結果で重み付けした模倣） | 0.780±0.010 | 0.855±0.023 | 0.136±0.118 |
| `regret_policy`（ON、後悔に比例する方策）        | 0.838±0.009 | 0.873±0.012 | 0.360±0.115 |
| `q_regression`（ON、信頼度付きの評価値の回帰）      | 0.950±0.003 | 0.921±0.015 | 0.453±0.030 |
| `regret_policy` + 後悔優先の再生            | 0.806±0.010 | 0.790±0.040 | 0.345±0.038 |

- 完全な相手には引き分けが最良（得点率 0.5）です。行動方策の最善手一致率は、確率を混ぜた方策のため意味が無く、載せていません。

再解析の優先（全評価を雑音付きの浅い評価にしたデータで、後悔の大きい上位 20% の行を厳密値に置き換え、`regret_policy` で学習）:

| 置き換える行           | 最善手一致率      | ランダム相手の得点率  |
| ---------------- | ----------- | ----------- |
| なし               | 0.813±0.008 | 0.823±0.030 |
| 後悔の大きい上位 20%（優先） | 0.824±0.008 | 0.843±0.025 |
| ランダムな 20%（同数）    | 0.834±0.008 | 0.871±0.018 |

- 読み取り: 未選択手の評価を使う ON は、観測した手だけを使う OFF より、同じ計算量で最善手の一致率が高い（`regret_policy` は `imitation` より +0.130、結果重み付けの模倣より +0.058。`q_regression` は +0.242）。対局の得点率も、完全な相手に対して `regret_policy` 0.360、`q_regression` 0.453 が、`imitation` 0.231、`outcome_imitation` 0.136 より高い（標準偏差が大きく、完全な相手との差は参考値）。
- 後悔優先の再生と、再解析の優先（後悔の大きい行の評価を厳密値に置き換える）の効果は、出ませんでした。後悔優先の再生は一致率を下げ（0.806 対 0.838）、再解析の優先は、同数のランダムな再解析（0.834）より低い（0.824）。どちらも標準偏差（約 0.008）と同程度の差で、後悔の大きい行を優先する利点は、この標本では確認できませんでした（雑音で後悔が大きく見えた行に再解析が偏った可能性があります。未検証）。
- 限界: 評価値は厳密な minimax で、実戦の Engine の探索値ではありません。将棋・チェスの実データ・Adapter は未接続で、実戦の勝率での OFF/ON の比較は未実施です。

## AI Pool と League 登録

- `make_solver_entry`（学習した戦略・古い checkpoint）と `make_fixed_entry`（一様・常に先頭・常に末尾）が、個体 Registry の参加者を作ります。kind は学習した戦略が `experimental`、固定方策が `classical`、family は `namida-golem` と `fixed-policy`、層は `raw` です。設定の hash には、更新規則・割引指数・反復数・game の指紋を含めます。
- `run_league` は、全参加者を `ParticipantRegistry` に登録し、総当たり（両席）で標本対局を行って `RatingStore` を更新し、厳密な期待利得の対戦表（行が P0、列が P1）も返します。
- 測定（Kuhn、CFR+ 2000 反復の戦略、3 反復の古い checkpoint、固定方策 3 種、組み合わせ・席ごと 3000 局）:
  - 厳密な対戦表の席平均で、学習した戦略は固定方策 3 種に勝ち越し、古い checkpoint を含めて搾取可能性の 2 倍を超えて負けない（テストで確認）。
  - 勝敗数の Rating は、学習した戦略 1453.7、古い checkpoint 1525.7、一様 1461.6、常に先頭 1583.2、常に末尾 1573.7 でした。Rating は勝ち数だけで更新されるため、チップの期待値を最大にする戦略が、必ずしも勝ち数で上位になりません（Kuhn で実測）。チップの期待値で測るゲームでは、厳密な対戦表を主な指標にします。
- 未達: 公式 AI の ID（涙のハートゴーレム）での登録と `FIRST_LEAGUE_ROSTER` への記載は、承認が要るため行っていません。他の公式 AI（まだない世界など）を相手にした対局は、それらの AI が未実装のため行っていません。

## Preset レジストリと Expert 抽象

- Preset レジストリは [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md) の「Preset レジストリ」に書きました。
- 抽象 `Expert`（`expert_id`・`query(state_ref)`）と `RegretExpert` を `expert_interface.hpp` に追加し、報告を行形式（`kadoka.regret_expert_report.v1`）で直列化・読込できます。全情報集合（Kuhn の 12）の往復と、確率の和が 1 でない報告の拒否をテストで確かめます。
- 未達: メリースライムの Engine（#16）がこのリポジトリに無いため、Engine からの呼び出しは未接続です。

## 検証

- C++: `tests/namida_golem_integration_test.cpp`（追加ゲームの整合と収束、League、Preset レジストリ、Expert）。`namida_golem_cfr_test`、`namida_golem_generic_test`、`preset_checkpoint_test` も通ります。
- Python: `tests/namida_learn/namida_learn_test.py`（最良応答の理論値と C++ との一致、特徴量、Deep CFR の収束・再開の一致・checkpoint の拒否・GPU 要求の扱い・表の比較、後悔の意味、データの保存、三目並べの minimax、反実仮想学習が模倣を上回ること）。
- 実行例: `KADOKA_LEARNING_CORE_DIR=<learning_core を含む dir> KADOKA_GAME_TOOL=<namida_golem_game_tool> python tests/namida_learn/namida_learn_test.py`

## 採択と退けた案（D-52）

- ニューラルの基盤: 採択は learning_core の PyTorch モデル。退けた案は自前のニューラル実装（3 条件を満たす根拠が無く、GPU 実機での検証もできない）。
- Deep CFR の特徴量: 採択は情報集合キーから機械的に作る one-hot。退けた案はゲームごとの手作りの特徴（Adapter ごとの作業が増え、比較の公平性が下がる）。
- 近似誤差の切り分け: 採択は同じ標本で表（ニューラル無し）を作り比べる。退けた案はニューラルだけの報告（標本の雑音と近似誤差が混ざる）。
- 完全情報の学習: 採択は「選ばなかった手の評価を使う」ON と、観測した手だけの OFF（結果重み付きを含む）の同一計算量の比較。
- DCFR の割引指数: 採択は実行時の自動選択（自己計測の搾取可能性が最小）。退けた案は固定の既定値（ゲームごとに最良が違うため）。#309
- League の主指標: 採択はチップの期待値の厳密な対戦表。退けた案は Rating のみ（Kuhn で勝ち数が期待値と順位を違えたため）。

## 未達と今後

- 未達: 公式 AI manifest（承認待ち）、公式 AI の ID での League 登録（承認待ち）、メリースライムの Engine への接続（Engine が無い）、麻雀の情報集合 Adapter、将棋・チェスの実データでの反実仮想学習、GPU 実機での実行。
- 部分: Deep CFR は Kuhn・Leduc で動作し、近似誤差を測りました。麻雀規模での検証と、表に届く精度は未達です（反復・走査・更新数を増やす余地があり、暫定値は #309）。
