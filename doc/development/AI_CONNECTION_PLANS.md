# 全公式AIの接続計画（照合・Engine接続・登録・fixture・学習プロファイル）

- 目的: 名前付きAI、名前なし手法単体AI、追加の名前付き候補の接続計画を、1体ずつ定めます。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 親ページは [全公式AIの実装接続仕様と設計欠落レビュー](AI_IMPLEMENTATION_CONNECTION_REVIEW.md) です。表は `tools/ai_connection_plans/plans.tsv` から生成します。直接編集せず、TSV を直して `python3 tools/ai_connection_plans/ai_connection_plans.py --write` を実行します。

## 要約

165 体の接続計画です。内訳は、第1次リーグの名前付き103体、名前なし手法単体59体、名簿に無い名前付き候補3体です。本ページの内容は提案であり、実装・テスト完了を意味しません。承認は主担当が行います。fixture と固有指標は、各 Issue 本文の目的の節と、名前なしの着手仕様を基に定めました。本文全体との突き合わせは、各 AI の欠落リストを作る時に行います。

## 1. 照合の結果（個別設計・重複・対象外）

| 区分          | 対象                                                                                             | 扱い                                                                                                           |
| ----------- | ---------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| 名前付き（第1次）   | 103体                                                                                           | 各 Issue が個別設計です。Shougi man は #361 の1 Issue に4体、湯のみコウモリは #57 と #58 で1体です。                                     |
| 名前なし        | 59体                                                                                            | 16体は [個別設計](PURE_REFERENCE_AI_DESIGN.md)、43体は [43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md) が個別設計です。設計の無い候補は0体です。 |
| 追加の名前付き候補   | #354、#503、#504                                                                                 | 名簿に無いため、163〜165 行に追加します。名簿への反映は主担当が判断します。                                                                    |
| 重複（実装を共有）   | `pure_random_avoid` と #207、`pure_median_score_random` と #354、`pure_uniform_random` と #207 の R0 | 実装は1つにし、preset の hash で個体を分けます。別々に実装する案は、同じ抽出器が2つになるため採りません。                                                 |
| 対象外（第1次リーグ） | #550〜#559                                                                                      | 第2回リーグ候補です。第1次の接続計画には含めません。                                                                                  |
| 対象外（部品・技法）  | #208〜#214、#219〜#293、#302、#317、#328、#332、#352、#383                                              | 共通部品、技法、分類の Issue です。単独の対局個体は、名前付き各 Issue と #473 の台帳で数えます。                                                   |
| 対象外（識別子）    | `pure_annealing_engine` などの18件                                                                 | engine・test・match の名前であり、候補の識別子ではありません。                                                                      |

## 2. 接続の共通計画

- **Engine**: 「Engine 派生」は `Engine` を継承します。新規の置き場所は、表の「置き場所」が `-` の時は `tools/<family>/` です。「USI 外部 adapter」は、言語が固定された本体を外部 process にします（C++ へ移植する案は、固有目的を変えるため採りません）。「候補拒否 adapter」は、違法手の提案を拒否して再試行する既存の対局側の規約を使います（合法手へ置き換える案は、人格を変えるため採りません）。
- **状態**: 1つの Engine instance は1局だけに使い、対局の開始は instance の生成で表します。共通の開始通知を追加する案は、別 Issue の承認が要るため採りません。
- **履歴**: 「要」の AI は `search(const SearchRequest&)` を override し、`history_aware()` を true にします。千日手を判定する勝利志向の AI は「要」です。
- **予算停止**: 予算の開始前に合法な fallback を1手確保し、`SearchLimits` の超過前に最良の手を返します。
- **データ形式**: 学習データは共通の TrainingRecord schema を使い、固有の値は trace に分けます。非学習型は学習データを持ちません。
- **登録**: `family` は表の値です。`kind` は、外部 process が `external`、学習型が `experimental`、他が `classical` です。`model_id` は、非学習型が `builtin.<family>`（version は `v1`）、学習型が固定 checkpoint の ID です。`search_config_hash`、`orchestrator_config_hash`、`time_control_config_hash` は、正規化した設定の SHA-256 です。単独の AI の orchestrator 設定は `{"orchestrator":"none"}` にします。空の `model_id` は Registry が拒否するため採りません。
- **層**: `raw` は探索の無い直接出力、`integrated` は探索や部品の合成、`full` は定跡や時間管理を含む公式AIの完成形です。

## 3. 学習プロファイルの規則

学習型は、[学習プロファイル](../training/LEARNING_PROFILE_V1.md) の項目を `python3 tools/ai_connection_plans/ai_connection_plans.py --profile <family>` で出力します。比較相手は、同じ AI の未学習版と同系の基準個体です。`min_gain` 0 と `min_games` 100 は仮の値です（#498）。非学習型には学習を強制しません。固有指標を勝率に置き換える案は、固有目的を失うため採りません。固有指標は、現行の採用判定が未対応のため、N-1 の完了まで学習の更新を採用しません。

## 4. 個体の照合と置き場所

| No  | AI                                      | Issue   | 重複・関係                                   | 置き場所・再利用・依存                            |
| --- | --------------------------------------- | ------- | --------------------------------------- | -------------------------------------- |
| 1   | かたいやつ                                   | #200    | #15 の部品と #200 の統合                       | -                                      |
| 2   | 湯のみコウモリ                                 | #57・#58 | #57 と #58 で1体。コン(#504)と対                | -                                      |
| 3   | つめるやつ                                   | #190    | #191〜196 は部品                            | -                                      |
| 4   | 願いの大樹                                   | #197    | PureTree(pure_tree)とは別個体                | tools/pure_tree を基盤                    |
| 5   | 番犬ヌーヌー                                  | #202    | #74 OpeningProvider は部品                 | tools/banken_nunu                      |
| 6   | おばけ まる                                  | #203    | かどか(#216)と別個体                           | -                                      |
| 7   | おばけ かどか                                 | #216    | まる(#203)と別個体                            | -                                      |
| 8   | まだない世界                                  | #301    | pure_muzero と別個体                        | -                                      |
| 9   | 砂漠のおてんば姫                                | #304    | Student of Games 型 preset(#219)と別個体     | -                                      |
| 10  | 雪の村の死神ユキムラ                              | #305    | pure_nnue と別個体。League 実登録は #517         | -                                      |
| 11  | トラップネズミ                                 | #307    | #243 は部品                                | -                                      |
| 12  | 真昼のほうき星                                 | #308    | #260 は部品                                | -                                      |
| 13  | 涙のハートゴーレム                               | #309    | pure_cfr と別個体                           | -                                      |
| 14  | トレーニングセンターのライムちゃん                       | #310    | #288 #282 は部品                           | -                                      |
| 15  | エゴギターマシーン                               | #312    | #232 は部品                                | -                                      |
| 16  | だから僕は将棋をやめた                             | #313    | pure_expert_iteration と別個体              | -                                      |
| 17  | ピピ、ガガガ...ポカン                            | #314    | pure_episodic_memory と別個体               | -                                      |
| 18  | ヒトモドキ                                   | #315    | pure_decision_transformer と別個体          | -                                      |
| 19  | 神意ゼミの劣等生 ユナ                             | #316    | #279 は部品                                | -                                      |
| 20  | タダシサノウタ                                 | #318    | 愉快なヒーロー(#330)と目的が違う                     | -                                      |
| 21  | 不気味な種                                   | #319    | pure_genetic_programming_evaluator と別個体 | -                                      |
| 22  | Doorsへようこそ                              | #320    | 不気味な種(#319)の対極                          | -                                      |
| 23  | あなたはhejkrfikfですか？                       | #322    | 一括 argmax 型と別個体                         | -                                      |
| 24  | アリの巣                                    | #324    | #383 の物理基盤を共有                           | 物理backendは #383                        |
| 25  | 酒酔いアメーバ                                 | #325    | 駒得 AI と別個体                              | tools/population                       |
| 26  | 迷宮の入口                                   | #326    | 酒酔いアメーバの副次効果を分離                         | -                                      |
| 27  | 新幹線トビウオ                                 | #327    | 迷宮の入口(#326)の逆方向                         | -                                      |
| 28  | 愉快なヒーロー                                 | #330    | タダシサノウタ(#318)と目的が違う                     | -                                      |
| 29  | 危ない筋肉                                   | #331    | まだない世界(#301)と別個体                        | -                                      |
| 30  | 司法裁判所                                   | #333    | #332 は共通技法                              | -                                      |
| 31  | 探索者                                     | #335    | 単なる random AI と別                        | -                                      |
| 32  | たつまき                                    | #337    | 番犬ヌーヌー(#202)の具体個体                       | 番犬ヌーヌーの部品を再利用                          |
| 33  | 地下鉄言霊線                                  | #338    | 定跡特化の別戦型                                | 番犬ヌーヌーの部品を再利用                          |
| 34  | 炭素呼吸                                    | #339    | 定跡特化の別戦型                                | 番犬ヌーヌーの部品を再利用                          |
| 35  | 隣の席の秋沢愛菜                                | #340    | 定跡特化の別戦型                                | 番犬ヌーヌーの部品を再利用                          |
| 36  | 夕焼けガニ                                   | #341    | 定跡特化の別戦型                                | 番犬ヌーヌーの部品を再利用                          |
| 37  | フンコロガシ                                  | #342    | 定跡特化の別戦型                                | 番犬ヌーヌーの部品を再利用                          |
| 38  | 特急レモン号                                  | #343    | カタツムリ(#344)の鏡像                          | -                                      |
| 39  | ゆっくりこっくりカタツムリ                           | #344    | 特急レモン号(#343)の鏡像                         | -                                      |
| 40  | リーグデータベースゴー                             | #345    | INDEX MINER と DB を共有する別個体               | -                                      |
| 41  | リーグデータベースインデックス                         | #346    | GO MINER と同じ snapshot                   | DB基盤は #345                             |
| 42  | 今年は不作だなあ                                | #347    | 定跡特化の Oddball                           | -                                      |
| 43  | ハイパーアルコール                               | #348    | 定跡特化の Oddball                           | 番犬ヌーヌーの部品を再利用                          |
| 44  | 空中庭園ロールランド                              | #349    | 定跡特化の正統派                                | 番犬ヌーヌーの部品を再利用                          |
| 45  | 最後の生娘                                   | #350    | DB系と違い全棋譜を読まない                          | -                                      |
| 46  | リーグデータベースマイナー                           | #351    | 最後の生娘(#350)と別個体                         | DB基盤は #345                             |
| 47  | 猫の手                                     | #353    | pure_topk_random と乱数の位置が逆               | -                                      |
| 48  | 一揆千日                                    | #356    | 先後で目的を切替                                | -                                      |
| 49  | 鳴                                       | #357    | 実装あり。接続のみ                               | tools/mei_promotion                    |
| 50  | ノットマイナス                                 | #358    | 実装あり。接続のみ                               | tools/not_minus                        |
| 51  | ダイナミックマシン                               | #359    | スタティック(#360)と距離定義を共有                    | tools/dynamic_machine                  |
| 52  | スタティックマシン                               | #360    | ダイナミック(#359)の鏡像                         | tools/dynamic_machine の BoardDelta を共有 |
| 53  | Shougi man Lv1                          | #361    | 1 Issue 4体。データを分離                       | #361 の Lv1 dataset                     |
| 54  | Shougi man Lv2                          | #361    | 1 Issue 4体。データを分離                       | #361 の Lv2 dataset                     |
| 55  | Shougi man Lv3                          | #361    | 1 Issue 4体。データを分離                       | #361 の Lv3 dataset                     |
| 56  | Shougi man Lv4                          | #361    | 1 Issue 4体。データを分離                       | #361 の Lv4 dataset                     |
| 57  | 音楽AI                                    | #362    | Gaka とは別の目的                             | -                                      |
| 58  | シーソー                                    | #369    | 実装あり。接続のみ                               | tools/specialty                        |
| 59  | Gaka                                    | #370    | 音楽AI(#362)とは別の目的                        | -                                      |
| 60  | 未来人                                     | #371    | 探索の深さだけの AI と別                          | -                                      |
| 61  | 流砂の番人                                   | #372    | 真昼のほうき星(#308)と別                         | -                                      |
| 62  | 若者よ、前だけ向いて歩け                            | #374    | 実装あり。接続のみ                               | tools/minimax_regret                   |
| 63  | 諸葛亮二世                                   | #375    | 毎手ゼロから考える AI と別                         | -                                      |
| 64  | 逃げるは恥だが役に立つ                             | #376    | 実装あり。接続のみ                               | tools/fear_lab                         |
| 65  | 大工の血税                                   | #377    | 詰み専用と別                                  | -                                      |
| 66  | 運命の案内人                                  | #387    | 通常の受けと別                                 | -                                      |
| 67  | 十字架のロザリオ                                | #388    | 危険回避一辺倒の AI と別                          | -                                      |
| 68  | エッグラ銀行                                  | #389    | 特急レモン号と別                                | -                                      |
| 69  | 震度レーダー                                  | #390    | 戦術探索と別                                  | -                                      |
| 70  | 命絆                                      | #391    | 固定の ensemble と別                         | -                                      |
| 71  | あの日見た灯火はもうここにはない                        | #392    | 単なる dropout と別                          | -                                      |
| 72  | Who is your father？                     | #393    | 命絆(#391)と違い対局中は進化しない                    | -                                      |
| 73  | ボウケンシャA                                 | #394    | 探索者(#335)と別                             | -                                      |
| 74  | メタルスライムのロム                              | #395    | 実装あり。接続のみ                               | tools/rom                              |
| 75  | 泉のクリスタルスライム                             | #397    | ResNet の基準点                             | -                                      |
| 76  | ウィードスライム                                | #398    | ConvNeXt 系                              | -                                      |
| 77  | 山の上のプロペラスライム                            | #399    | EfficientNet 系                          | -                                      |
| 78  | リリカルスライム                                | #400    | MobileNet 系                             | -                                      |
| 79  | おばけのゆゆる君                                | #401    | GhostNet 系                              | -                                      |
| 80  | 魔女ヒヒル                                   | #402    | CNN+Attention                           | -                                      |
| 81  | 熊のリン                                    | #403    | 純 GNN                                   | -                                      |
| 82  | 案山子のユキナ                                 | #404    | CNN と GNN の融合。GraphSchema はリンと共有        | -                                      |
| 83  | ブザービーター                                 | #405    | 特急レモン号(#343)と目的が違う                      | -                                      |
| 84  | 図書委員のリンネ                                | #406    | DB系(#345)と違い自分で生成する                     | -                                      |
| 85  | 私だけの王子様                                 | #410    | 守備系の別目的                                 | -                                      |
| 86  | 将棋打ちのJS                                 | #412    | browser 単独。C++ へ移植しない                   | JavaScript 本体は USI 外部 process          |
| 87  | ちょっといい頭脳                                | #414    | history を使わない present-only              | -                                      |
| 88  | トレンド-マシン                                | #415    | 頻度学習でも相手予測でもない                          | -                                      |
| 89  | 地底探索機                                   | #416    | 地下探索系の速度特化                              | Rust 本体は USI 外部 process                |
| 90  | どこか物憂げな少女                               | #418    | 愉快なヒーロー(#330)と別                         | -                                      |
| 91  | 松本陽菜生徒会長                                | #419    | #406 などと別                               | -                                      |
| 92  | 永遠に伸びるじゃがいもの芽                           | #433    | 不気味な種(#319)と別                           | UCT/PUCT は tools/tree_strategy         |
| 93  | 龍門の三姉妹                                  | #435    | 3モデル平均と別                                | -                                      |
| 94  | 数学者エレメンダール                              | #436    | 詰み専用と別                                  | tools/tree_strategy                    |
| 95  | 桐川南                                     | #439    | Bonanza Method                          | -                                      |
| 96  | 長老ピヨル                                   | #440    | NN を使わない                                | -                                      |
| 97  | 誰かのメモ帳                                  | #441    | pure_novelty_search と別                  | -                                      |
| 98  | 誰も知らないせかい                               | #444    | 明示の木探索をしない                              | -                                      |
| 99  | 言霊の毒の沼                                  | #445    | 説明は実行論理そのもの                             | -                                      |
| 100 | 夜のおばけ なな                                | #467    | 棋力より行動原理                                | -                                      |
| 101 | 川のおばけ きらりちゃん                            | #469    | ゆゆる君の探索型と別                              | -                                      |
| 102 | おばけのヒイラギ                                | #470    | まる かどかと別の誤解                             | -                                      |
| 103 | Tomiya continual learning AI            | #473    | #557 発展型は第2回で別個体                        | -                                      |
| 104 | Tomiya decision transformer AI          | #473    | #246 は部品                                | -                                      |
| 105 | Tomiya trajectory transformer AI        | #473    | #247 は部品                                | -                                      |
| 106 | Tomiya episodic memory AI               | #473    | #269 は部品                                | -                                      |
| 107 | Tomiya information gain search AI       | #473    | #555 発展型は第2回で別個体                        | -                                      |
| 108 | Tomiya meta learning AI                 | #473    | #558 発展型は第2回で別個体                        | -                                      |
| 109 | Tomiya novelty search AI                | #473    | #250 は部品                                | -                                      |
| 110 | Tomiya quality diversity AI             | #473    | #556 発展型は第2回で別個体                        | -                                      |
| 111 | Tomiya successor features gpi AI        | #473    | #552 第2回の個体は別                           | -                                      |
| 112 | Tomiya uniform random AI                | #473    | RandomAvoid の R0 と統合                    | -                                      |
| 113 | Tomiya softmax move sampling AI         | #473    | 独立                                      | -                                      |
| 114 | Tomiya epsilon greedy AI                | #473    | 独立                                      | -                                      |
| 115 | Tomiya genetic programming evaluator AI | #473    | 不気味な種(#319)と別                           | -                                      |
| 116 | Tomiya minimax AI                       | #473    | Negamax を統合                             | -                                      |
| 117 | Tomiya alpha beta AI                    | #473    | PVS NegaScout は preset                  | tools/alpha_beta                       |
| 118 | Tomiya mcts uct AI                      | #473    | 独立                                      | tools/tree_strategy                    |
| 119 | Tomiya mcts puct AI                     | #473    | 固定 PV model                             | tools/tree_strategy                    |
| 120 | Tomiya proof number search AI           | #473    | 数学者(#436)の PN-MCTS と別                   | -                                      |
| 121 | Tomiya evaluation AI                    | #473    | 独立                                      | -                                      |
| 122 | Tomiya policy AI                        | #473    | supervised_policy と同じ学習。比較のため別ID        | -                                      |
| 123 | Tomiya value AI                         | #473    | 独立                                      | -                                      |
| 124 | Tomiya policy value AI                  | #473    | 固定 PV model                             | -                                      |
| 125 | Tomiya tree AI                          | #473    | 願いの大樹(#197)と別                           | tools/pure_tree                        |
| 126 | Tomiya random avoid AI                  | #473    | #207 と統合し同一実装の preset                   | -                                      |
| 127 | Tomiya td lambda AI                     | #473    | 独立                                      | -                                      |
| 128 | Tomiya q learning AI                    | #473    | 独立                                      | -                                      |
| 129 | Tomiya sarsa AI                         | #473    | 独立                                      | -                                      |
| 130 | Tomiya dqn AI                           | #473    | 独立                                      | -                                      |
| 131 | Tomiya reinforce AI                     | #473    | 独立                                      | -                                      |
| 132 | Tomiya actor critic AI                  | #473    | 独立                                      | -                                      |
| 133 | Tomiya ppo AI                           | #473    | 独立                                      | -                                      |
| 134 | Tomiya supervised policy AI             | #473    | pure_policy との差は指標が top-k               | -                                      |
| 135 | Tomiya cfr AI                           | #473    | 涙のハートゴーレム(#309)と別                       | -                                      |
| 136 | Tomiya muzero AI                        | #473    | まだない世界(#301)と別                          | -                                      |
| 137 | Tomiya alphazero AI                     | #473    | Doors(#320)と別                           | -                                      |
| 138 | Tomiya expert iteration AI              | #473    | やめた(#313)と別                             | -                                      |
| 139 | Tomiya nnue AI                          | #473    | ユキムラ(#305)と別                            | -                                      |
| 140 | Tomiya median rank random AI            | #473    | 第7次                                     | -                                      |
| 141 | Tomiya median score random AI           | #473    | #354 と同一実装の別 preset                     | -                                      |
| 142 | Tomiya topk random AI                   | #473    | 猫の手(#353)と乱数の位置が逆                       | -                                      |
| 143 | Tomiya rank sampling AI                 | #473    | 独立                                      | -                                      |
| 144 | Tomiya uncertainty random AI            | #473    | 独立                                      | -                                      |
| 145 | Tomiya random branch point AI           | #473    | 独立                                      | -                                      |
| 146 | Tomiya beam search AI                   | #473    | 独立                                      | -                                      |
| 147 | Tomiya flat monte carlo AI              | #473    | 実装あり                                    | tools/pure_flat_monte_carlo            |
| 148 | Tomiya decision tree AI                 | #473    | 願いの大樹の木と別                               | -                                      |
| 149 | Tomiya random forest AI                 | #473    | 独立                                      | -                                      |
| 150 | Tomiya gradient boosting AI             | #473    | #559 発展型は第2回で別個体                        | -                                      |
| 151 | Tomiya svm AI                           | #473    | 独立                                      | -                                      |
| 152 | Tomiya knn AI                           | #473    | 独立                                      | -                                      |
| 153 | Tomiya naive bayes AI                   | #473    | 独立                                      | -                                      |
| 154 | Tomiya best first search AI             | #473    | 実装あり                                    | tools/pure_best_first_search           |
| 155 | Tomiya ssstar AI                        | #473    | 独立                                      | -                                      |
| 156 | Tomiya simulated annealing AI           | #473    | 実装あり                                    | tools/pure_simulated_annealing         |
| 157 | Tomiya tabu search AI                   | #473    | 実装あり                                    | tools/pure_tabu_search                 |
| 158 | Tomiya cma es AI                        | #473    | 実装あり                                    | tools/pure_cma_es                      |
| 159 | Tomiya cross entropy method AI          | #473    | 独立                                      | -                                      |
| 160 | Tomiya thompson sampling AI             | #473    | 実装あり                                    | tools/pure_thompson                    |
| 161 | Tomiya exp3 AI                          | #473    | 独立                                      | -                                      |
| 162 | 賢者メリースライム                               | #443    | 各専門 AI の部品を選択的に使う                       | -                                      |
| 163 | Median-Band Random AI                   | #354    | #354。pure_median_score_random の別 preset | pure_median_score_random の実装を共有        |
| 164 | Hyper Fast                              | #503    | #503。評価関数型(#206)と別の目的                   | C 高速コアと Engine wrapper                 |
| 165 | 一人ぼっちのキツネ コン                            | #504    | #504。湯のみコウモリ(#57)の比較基準                  | -                                      |

## 5. Engine 接続と participant 登録

| No  | family                               | 接続             | kind         | layer      | 履歴  |
| --- | ------------------------------------ | -------------- | ------------ | ---------- | --- |
| 1   | `katai`                              | Engine 派生      | experimental | full       | 要   |
| 2   | `yunomi_bat`                         | Engine 派生      | experimental | integrated | 要   |
| 3   | `tsumeru`                            | Engine 派生      | experimental | full       | 要   |
| 4   | `negai`                              | Engine 派生      | experimental | full       | 要   |
| 5   | `banken_nunu`                        | Engine 派生      | experimental | full       | 要   |
| 6   | `obake_maru`                         | 候補拒否 adapter   | classical    | full       | 要   |
| 7   | `obake_kadoka`                       | 候補拒否 adapter   | classical    | integrated | 要   |
| 8   | `mada_nai`                           | Engine 派生      | experimental | full       | 要   |
| 9   | `sabaku`                             | Engine 派生      | experimental | full       | 要   |
| 10  | `yukimura`                           | Engine 派生      | experimental | full       | 要   |
| 11  | `trap_nezumi`                        | Engine 派生      | experimental | full       | 要   |
| 12  | `mahiru_houkiboshi`                  | Engine 派生      | experimental | full       | 要   |
| 13  | `heart_golem`                        | Engine 派生      | experimental | full       | 要   |
| 14  | `lime_chan`                          | Engine 派生      | experimental | full       | 要   |
| 15  | `egoguitar`                          | Engine 派生      | experimental | full       | 要   |
| 16  | `yameta`                             | Engine 派生      | experimental | full       | 要   |
| 17  | `pipi_gagaga`                        | Engine 派生      | experimental | full       | 要   |
| 18  | `hitomodoki`                         | Engine 派生      | experimental | full       | 要   |
| 19  | `yuna`                               | Engine 派生      | experimental | full       | 要   |
| 20  | `tadashisa`                          | 候補拒否 adapter   | experimental | raw        | 不要  |
| 21  | `bukimi_tane`                        | Engine 派生      | experimental | full       | 要   |
| 22  | `doors`                              | Engine 派生      | experimental | full       | 要   |
| 23  | `hejkrfikf`                          | Engine 派生      | experimental | raw        | 不要  |
| 24  | `ari_no_su`                          | Engine 派生      | experimental | integrated | 不要  |
| 25  | `sakeyoi_ameba`                      | Engine 派生      | classical    | integrated | 要   |
| 26  | `meikyu`                             | Engine 派生      | experimental | full       | 要   |
| 27  | `tobiuo`                             | Engine 派生      | experimental | full       | 要   |
| 28  | `yukai_hero`                         | Engine 派生      | experimental | full       | 要   |
| 29  | `abunai_kinniku`                     | Engine 派生      | experimental | full       | 要   |
| 30  | `shiho_saibansho`                    | Engine 派生      | experimental | full       | 要   |
| 31  | `tansakusha`                         | Engine 派生      | experimental | integrated | 要   |
| 32  | `tatsumaki`                          | Engine 派生      | experimental | full       | 要   |
| 33  | `chikatetsu`                         | Engine 派生      | experimental | full       | 要   |
| 34  | `tanso_kokyu`                        | Engine 派生      | experimental | full       | 要   |
| 35  | `aizawa_aina`                        | Engine 派生      | experimental | full       | 要   |
| 36  | `yuyake_gani`                        | Engine 派生      | experimental | full       | 要   |
| 37  | `funkorogashi`                       | Engine 派生      | experimental | full       | 要   |
| 38  | `lemon`                              | Engine 派生      | experimental | full       | 要   |
| 39  | `katatsumuri`                        | Engine 派生      | experimental | full       | 要   |
| 40  | `db_go`                              | Engine 派生      | classical    | integrated | 要   |
| 41  | `db_index`                           | Engine 派生      | classical    | integrated | 要   |
| 42  | `fusaku`                             | Engine 派生      | experimental | full       | 要   |
| 43  | `hyper_alcohol`                      | Engine 派生      | experimental | full       | 要   |
| 44  | `rollland`                           | Engine 派生      | experimental | full       | 要   |
| 45  | `kimusume`                           | Engine 派生      | experimental | full       | 要   |
| 46  | `db_miner`                           | Engine 派生      | classical    | integrated | 要   |
| 47  | `neko_no_te`                         | Engine 派生      | classical    | integrated | 不要  |
| 48  | `ikki_sennichi`                      | Engine 派生      | experimental | full       | 要   |
| 49  | `nari`                               | Engine 派生      | experimental | full       | 要   |
| 50  | `not_minus`                          | Engine 派生      | classical    | integrated | 要   |
| 51  | `dynamic_machine`                    | Engine 派生      | classical    | integrated | 不要  |
| 52  | `static_machine`                     | Engine 派生      | classical    | integrated | 不要  |
| 53  | `shougi_man_lv1`                     | Engine 派生      | experimental | raw        | 不要  |
| 54  | `shougi_man_lv2`                     | Engine 派生      | experimental | raw        | 不要  |
| 55  | `shougi_man_lv3`                     | Engine 派生      | experimental | raw        | 不要  |
| 56  | `shougi_man_lv4`                     | Engine 派生      | experimental | raw        | 不要  |
| 57  | `music`                              | Engine 派生      | experimental | full       | 要   |
| 58  | `seesaw`                             | Engine 派生      | classical    | integrated | 不要  |
| 59  | `gaka`                               | Engine 派生      | experimental | full       | 要   |
| 60  | `miraijin`                           | Engine 派生      | experimental | full       | 要   |
| 61  | `ryusa`                              | Engine 派生      | experimental | full       | 要   |
| 62  | `wakamono`                           | Engine 派生      | experimental | integrated | 要   |
| 63  | `shokatsu`                           | Engine 派生      | experimental | full       | 要   |
| 64  | `nigehaji`                           | Engine 派生      | experimental | integrated | 要   |
| 65  | `daiku`                              | Engine 派生      | classical    | integrated | 不要  |
| 66  | `annainin`                           | Engine 派生      | experimental | full       | 要   |
| 67  | `rosario`                            | Engine 派生      | experimental | full       | 要   |
| 68  | `egg_ginko`                          | Engine 派生      | experimental | full       | 要   |
| 69  | `shindo_radar`                       | Engine 派生      | experimental | integrated | 不要  |
| 70  | `inochi_kizuna`                      | Engine 派生      | experimental | integrated | 要   |
| 71  | `tomoshibi`                          | Engine 派生      | experimental | integrated | 要   |
| 72  | `your_father`                        | Engine 派生      | experimental | integrated | 不要  |
| 73  | `boukensha_a`                        | Engine 派生      | experimental | full       | 要   |
| 74  | `metal_rom`                          | Engine 派生      | classical    | integrated | 不要  |
| 75  | `crystal_slime`                      | Engine 派生      | experimental | raw        | 不要  |
| 76  | `weed_slime`                         | Engine 派生      | experimental | raw        | 不要  |
| 77  | `propeller_slime`                    | Engine 派生      | experimental | raw        | 不要  |
| 78  | `lyrical_slime`                      | Engine 派生      | experimental | integrated | 不要  |
| 79  | `yuyuru`                             | Engine 派生      | experimental | raw        | 不要  |
| 80  | `hihiru`                             | Engine 派生      | experimental | raw        | 不要  |
| 81  | `kuma_no_rin`                        | Engine 派生      | experimental | raw        | 不要  |
| 82  | `yukina`                             | Engine 派生      | experimental | raw        | 不要  |
| 83  | `buzzer`                             | Engine 派生      | classical    | integrated | 要   |
| 84  | `rinne`                              | Engine 派生      | experimental | full       | 要   |
| 85  | `oujisama`                           | Engine 派生      | experimental | integrated | 要   |
| 86  | `js_shogi`                           | USI 外部 adapter | external     | integrated | 要   |
| 87  | `chotto_zunou`                       | Engine 派生      | experimental | raw        | 不要  |
| 88  | `trend_machine`                      | Engine 派生      | classical    | integrated | 要   |
| 89  | `chitei`                             | USI 外部 adapter | external     | integrated | 要   |
| 90  | `monouge`                            | Engine 派生      | classical    | integrated | 要   |
| 91  | `hina_kaicho`                        | Engine 派生      | experimental | integrated | 要   |
| 92  | `jagaimo`                            | Engine 派生      | experimental | integrated | 要   |
| 93  | `sanshimai`                          | Engine 派生      | experimental | full       | 要   |
| 94  | `elemendar`                          | Engine 派生      | experimental | full       | 要   |
| 95  | `kirikawa`                           | Engine 派生      | experimental | full       | 要   |
| 96  | `piyoru`                             | Engine 派生      | experimental | integrated | 不要  |
| 97  | `memo_cho`                           | Engine 派生      | experimental | full       | 要   |
| 98  | `daremo_shiranai`                    | Engine 派生      | experimental | full       | 要   |
| 99  | `kotodama_numa`                      | Engine 派生      | experimental | integrated | 要   |
| 100 | `obake_nana`                         | Engine 派生      | classical    | integrated | 要   |
| 101 | `kirari`                             | Engine 派生      | experimental | raw        | 要   |
| 102 | `obake_hiiragi`                      | 候補拒否 adapter   | classical    | integrated | 要   |
| 103 | `pure_continual_learning`            | Engine 派生      | experimental | raw        | 不要  |
| 104 | `pure_decision_transformer`          | Engine 派生      | experimental | raw        | 要   |
| 105 | `pure_trajectory_transformer`        | Engine 派生      | experimental | integrated | 要   |
| 106 | `pure_episodic_memory`               | Engine 派生      | classical    | integrated | 要   |
| 107 | `pure_information_gain_search`       | Engine 派生      | experimental | integrated | 不要  |
| 108 | `pure_meta_learning`                 | Engine 派生      | experimental | raw        | 不要  |
| 109 | `pure_novelty_search`                | Engine 派生      | experimental | integrated | 不要  |
| 110 | `pure_quality_diversity`             | Engine 派生      | experimental | integrated | 不要  |
| 111 | `pure_successor_features_gpi`        | Engine 派生      | experimental | raw        | 不要  |
| 112 | `pure_uniform_random`                | Engine 派生      | classical    | raw        | 不要  |
| 113 | `pure_softmax_move_sampling`         | Engine 派生      | classical    | raw        | 不要  |
| 114 | `pure_epsilon_greedy`                | Engine 派生      | classical    | raw        | 不要  |
| 115 | `pure_genetic_programming_evaluator` | Engine 派生      | experimental | raw        | 不要  |
| 116 | `pure_minimax`                       | Engine 派生      | classical    | integrated | 不要  |
| 117 | `pure_alpha_beta`                    | Engine 派生      | classical    | integrated | 要   |
| 118 | `pure_mcts_uct`                      | Engine 派生      | classical    | integrated | 要   |
| 119 | `pure_mcts_puct`                     | Engine 派生      | experimental | integrated | 要   |
| 120 | `pure_proof_number_search`           | Engine 派生      | classical    | integrated | 要   |
| 121 | `pure_evaluation`                    | Engine 派生      | classical    | raw        | 不要  |
| 122 | `pure_policy`                        | Engine 派生      | experimental | raw        | 不要  |
| 123 | `pure_value`                         | Engine 派生      | experimental | raw        | 不要  |
| 124 | `pure_policy_value`                  | Engine 派生      | experimental | raw        | 不要  |
| 125 | `pure_tree`                          | Engine 派生      | experimental | integrated | 要   |
| 126 | `pure_random_avoid`                  | Engine 派生      | classical    | raw        | 不要  |
| 127 | `pure_td_lambda`                     | Engine 派生      | experimental | raw        | 不要  |
| 128 | `pure_q_learning`                    | Engine 派生      | experimental | raw        | 不要  |
| 129 | `pure_sarsa`                         | Engine 派生      | experimental | raw        | 不要  |
| 130 | `pure_dqn`                           | Engine 派生      | experimental | raw        | 不要  |
| 131 | `pure_reinforce`                     | Engine 派生      | experimental | raw        | 不要  |
| 132 | `pure_actor_critic`                  | Engine 派生      | experimental | raw        | 不要  |
| 133 | `pure_ppo`                           | Engine 派生      | experimental | raw        | 不要  |
| 134 | `pure_supervised_policy`             | Engine 派生      | experimental | raw        | 不要  |
| 135 | `pure_cfr`                           | Engine 派生      | experimental | raw        | 不要  |
| 136 | `pure_muzero`                        | Engine 派生      | experimental | integrated | 不要  |
| 137 | `pure_alphazero`                     | Engine 派生      | experimental | integrated | 要   |
| 138 | `pure_expert_iteration`              | Engine 派生      | experimental | raw        | 不要  |
| 139 | `pure_nnue`                          | Engine 派生      | experimental | integrated | 要   |
| 140 | `pure_median_rank_random`            | Engine 派生      | classical    | raw        | 不要  |
| 141 | `pure_median_score_random`           | Engine 派生      | classical    | raw        | 不要  |
| 142 | `pure_topk_random`                   | Engine 派生      | classical    | raw        | 不要  |
| 143 | `pure_rank_sampling`                 | Engine 派生      | classical    | raw        | 不要  |
| 144 | `pure_uncertainty_random`            | Engine 派生      | experimental | raw        | 不要  |
| 145 | `pure_random_branch_point`           | Engine 派生      | classical    | integrated | 不要  |
| 146 | `pure_beam_search`                   | Engine 派生      | classical    | integrated | 不要  |
| 147 | `pure_flat_monte_carlo`              | Engine 派生      | classical    | integrated | 要   |
| 148 | `pure_decision_tree`                 | Engine 派生      | experimental | raw        | 不要  |
| 149 | `pure_random_forest`                 | Engine 派生      | experimental | raw        | 不要  |
| 150 | `pure_gradient_boosting`             | Engine 派生      | experimental | raw        | 不要  |
| 151 | `pure_svm`                           | Engine 派生      | experimental | raw        | 不要  |
| 152 | `pure_knn`                           | Engine 派生      | experimental | raw        | 不要  |
| 153 | `pure_naive_bayes`                   | Engine 派生      | experimental | raw        | 不要  |
| 154 | `pure_best_first_search`             | Engine 派生      | classical    | integrated | 要   |
| 155 | `pure_ssstar`                        | Engine 派生      | classical    | integrated | 不要  |
| 156 | `pure_simulated_annealing`           | Engine 派生      | classical    | integrated | 要   |
| 157 | `pure_tabu_search`                   | Engine 派生      | classical    | integrated | 要   |
| 158 | `pure_cma_es`                        | Engine 派生      | experimental | raw        | 不要  |
| 159 | `pure_cross_entropy_method`          | Engine 派生      | experimental | raw        | 不要  |
| 160 | `pure_thompson_sampling`             | Engine 派生      | classical    | integrated | 要   |
| 161 | `pure_exp3`                          | Engine 派生      | classical    | integrated | 不要  |
| 162 | `merry_slime`                        | Engine 派生      | experimental | full       | 要   |
| 163 | `median_band`                        | Engine 派生      | classical    | integrated | 要   |
| 164 | `hyper_fast`                         | Engine 派生      | classical    | full       | 要   |
| 165 | `kon`                                | Engine 派生      | experimental | integrated | 不要  |

## 6. 固有 fixture と学習プロファイル

| No  | 固有目的の fixture（期待する結果）                                   | 学習器        | 目的指標                          |
| --- | ------------------------------------------------------- | ---------- | ----------------------------- |
| 1   | 全合法手が危険な局面でも投了せず、badness が最小の手を返す                       | supervised | dangerous_move_rate           |
| 2   | 同一局面で経路が違う2履歴に異なる候補順位を返し、空モデルは fallback する              | supervised | path_contribution             |
| 3   | 1手詰と3手詰の局面で詰み手を返し、打ち歩詰と連続王手千日手を手順に含めない                  | supervised | mate_solve_rate               |
| 4   | 空の木と蓄積済みの木で着手が変わり、PureTreeModel の出力は変化しない               | selfplay   | win_rate                      |
| 5   | 縄張り内の局面は専門評価を使い、縄張り外への逸脱を記録して fallback する               | supervised | territory_win_rate            |
| 6   | 拒否された違法手を除いて再提案し、合法手一覧へ置き換えない                           | なし         | -                             |
| 7   | 拒否後に canonical 局面が不変で、同じ手番に別の手を提案する                     | なし         | -                             |
| 8   | 学習済み world model を1手 unroll し、合法手だけを根候補にする              | selfplay   | win_rate                      |
| 9   | 小ゲーム木で guided search の平均戦略が固定基準より搾取されにくい                | selfplay   | win_rate                      |
| 10  | 差分更新した評価値が全再計算と一致し、同じ時間で深さが基準以上になる                      | supervised | win_rate                      |
| 11  | 相手情報が無い時は base と同じ手を返し、高信頼の時だけ搾取補正が働く                   | supervised | win_rate                      |
| 12  | 平均が同じで分散が違う2手から、劣勢時と優勢時で選択が切り替わる                        | selfplay   | win_rate                      |
| 13  | 小ゲーム木の regret matching が平均戦略の解に収束し、未選択手にも regret が付く    | rl         | exploitability                |
| 14  | 失敗局面を1件登録すると練習集に入り、別の未使用局面集でも悪化しない                      | selfplay   | hard_set_solve_rate           |
| 15  | simulation 16 の時、Sequential Halving の予算配分の合計が16で候補が半減する | selfplay   | low_sim_win_rate              |
| 16  | expert の方策分布で student を更新すると held-out の一致度が下がらない        | selfplay   | win_rate                      |
| 17  | 関連しない記憶しか無い時は記憶を信用せず base の手を返す                         | supervised | win_rate                      |
| 18  | 同じ局面で異なる履歴を与えると sequence 入力が変わる                         | supervised | win_rate                      |
| 19  | student の入力に対局時に観測できない情報が含まれないことを schema で拒否する          | supervised | win_rate                      |
| 20  | 規則を入力に含めず、合法・違法の結果だけで提案の合法率が上がる                         | rl         | legal_proposal_rate           |
| 21  | 保存した評価プログラムを再読込すると同じ評価値になり、巨大な重みを持たない                   | evolution  | win_rate                      |
| 22  | 入力が低水準の盤面表現だけで、手作り評価特徴を含まない                             | selfplay   | win_rate                      |
| 23  | 順序付き合法手で最初の YES を返し、全て NO なら2周目に入る                      | supervised | win_rate                      |
| 24  | 固定 seed の物理模擬でアリが最も集まった餌の合法手を返す                         | evolution  | win_rate                      |
| 25  | 価値の低い駒を複数取る手を、価値の高い駒1枚の交換より個数で高く評価する                    | なし         | -                             |
| 26  | 勝率の下限を満たす候補の中で、相手の分岐数の推定が大きい手を選ぶ                        | supervised | opponent_cost                 |
| 27  | 同価値の2手から、次の自分の手番の候補数が少ない手を選ぶ                            | supervised | self_search_cost              |
| 28  | 反例の観測で仮説を reopen し、修正後の遷移予測が一致する                        | online     | rule_belief_accuracy          |
| 29  | symbolic な規則を使わず、latent の遷移予測誤差が実遷移で下がる                 | selfplay   | transition_prediction_error   |
| 30  | critic が反証した候補を差し戻し、反証されない候補を採る                         | selfplay   | dangerous_move_rate           |
| 31  | 固定 seed で技能判定が失敗した探索機能はその手で使われない                        | rl         | win_rate                      |
| 32  | かまいたちの局面系列では専門評価、相手の逸脱後も専門 bucket を使う                   | supervised | territory_win_rate            |
| 33  | 飛車を最下段へ引き横へ転線する手順を専門 bucket で評価する                       | supervised | territory_win_rate            |
| 34  | 金銀の結合が増える手と攻撃資源を残す手を、局面で切り替える                           | supervised | territory_win_rate            |
| 35  | 局所安全性と逃走自由度を別の値として出し、逃げ道を塞ぐだけの手に罰を与える                   | supervised | territory_win_rate            |
| 36  | カニカニ銀の専門局面で、同じ予算の base より良い手の一致度が高い                     | supervised | territory_win_rate            |
| 37  | 玉が三段目を経由する入玉経路を持つ手を優先し、宣言可能なら DeclareEnteringKing を返す   | supervised | territory_win_rate            |
| 38  | 勝率が同じ2手では詰みが短い手を選び、勝率が下がる短い手は選ばない                       | supervised | moves_to_win                  |
| 39  | 勝率を保つ長い手順を選び、長さの bonus が勝敗の差を逆転しない                      | supervised | game_length_in_wins           |
| 40  | 既知局面は経験勝率最大の手、未知局面は類似度の重みで選ぶ                            | なし         | -                             |
| 41  | 既知局面は全リーグの着手頻度の分布どおりに抽出する                               | なし         | -                             |
| 42  | 低い陣形を保ち打開せず、千日手の手順を履歴で判定する                              | supervised | sennichite_or_win_rate        |
| 43  | 対策を知る相手の受けに対して、撤退先の派生を選ぶ                                | supervised | territory_win_rate            |
| 44  | 角換わり腰掛け銀の局面で、専門評価が base より良い手を返す                        | supervised | territory_win_rate            |
| 45  | 評価が近い候補の中だけで希少な手を選び、差が大きい手は選ばない                         | selfplay   | win_rate                      |
| 46  | 出現頻度が最も低い合法手を選ぶ                                         | なし         | -                             |
| 47  | K=1 は一様ランダム、K が全手数なら通常探索と一致する                           | なし         | -                             |
| 48  | 後手では千日手の手順を選び、連続王手の反則になる手順は選ばない                         | selfplay   | side_conditional_score        |
| 49  | 成りと不成の同価値の局面で成りを選び、即詰みを逃す成りは選ばない                        | supervised | promotion_utility             |
| 50  | 固定 seed の順で最初の0以上の手を返し、全手が負なら最善の手を返す                    | なし         | -                             |
| 51  | 盤面変化量が最大の手を返す                                           | なし         | -                             |
| 52  | 盤面変化量が最小の手を返す                                           | なし         | -                             |
| 53  | Lv1 の棋譜だけで作った分布を使い、他 Lv の棋譜の混入を拒否する                     | imitation  | human_move_match_rate         |
| 54  | Lv2 の棋譜だけで作った分布を使い、他 Lv の棋譜の混入を拒否する                     | imitation  | human_move_match_rate         |
| 55  | Lv3 の棋譜だけで作った分布を使い、他 Lv の棋譜の混入を拒否する                     | imitation  | human_move_match_rate         |
| 56  | Lv4 の棋譜だけで作った分布を使い、他 Lv の棋譜の混入を拒否する                     | imitation  | human_move_match_rate         |
| 57  | 同じ棋譜と同じ Sonifier version で同じ音楽になり、MusicScore 最大の手を返す    | supervised | music_score                   |
| 58  | 左右対称を崩す手と保つ手から保つ手を返す                                    | なし         | -                             |
| 59  | 同じ盤面の描画が決定的で、ArtScore 最大の合法手を返す                         | supervised | art_score                     |
| 60  | 後に効いた過去の手に credit が割り当たり、直近の手へ偏らない                      | selfplay   | foreshadow_score              |
| 61  | 同じ局面で履歴が違うと選択が変わる                                       | supervised | win_rate                      |
| 62  | 最悪値が最大の手と最大後悔が最小の手が違う表で、後者を返す                           | supervised | max_regret                    |
| 63  | plan を保った手を次の手番も選び、plan が崩れた時だけ作り直す                     | supervised | plan_consistency              |
| 64  | 確率の低い怖い反撃がある手を避ける                                       | supervised | dangerous_move_rate           |
| 65  | 障害物の工事費が小さい経路の手を返し、経路が無ければ fallback する                  | なし         | -                             |
| 66  | 相手の目標の前提条件を1つ消す手を、直接の受けより優先できる                          | supervised | opponent_plan_break_rate      |
| 67  | 回復手段がある危険な良手は選び、回復できない手は避ける                             | supervised | recovery_rate                 |
| 68  | 借金を帳簿に記録し、返済の見込みが無い手を拒否する                               | supervised | win_rate                      |
| 69  | 人工の脆弱局面で、揺れに弱い地点を最上位にし違法盤面を作らない                         | supervised | vulnerability_detection_rate  |
| 70  | 固定 seed で個体の繁殖と減衰が再現し、population が空にならない                | evolution  | win_rate                      |
| 71  | 忘却した view でも canonical Position の合法手生成は変化しない            | supervised | forgetting_robustness         |
| 72  | 勾配を使わず固定 Genome を対局に使い、系譜を記録する                          | evolution  | win_rate                      |
| 73  | MP を使い切ると追加 skill を使わず、時間切れにならない                        | supervised | time_forfeit_rate             |
| 74  | 接触を避けて攻められる手を、駒をぶつける手より優先する                             | なし         | -                             |
| 75  | 固定入力の推論が再現し、合法手マスク後の確率の和が1になる                           | selfplay   | win_rate                      |
| 76  | 固定入力の推論が再現し、泉と同じ入力 schema を使う                           | selfplay   | win_rate                      |
| 77  | 同じ時間予算で推論遅延と勝率を記録する                                     | selfplay   | win_rate_per_latency          |
| 78  | 推論1回の遅延が小さいほど展開数が増える                                    | selfplay   | win_rate                      |
| 79  | ghost feature の出力形が基準畳み込みと一致する                          | selfplay   | win_rate                      |
| 80  | 81升の attention の行和が1になり、合法手だけ出力する                       | selfplay   | win_rate                      |
| 81  | 升番号の並べ替えで node 対応を保ち、利き edge が合法手生成と一致する                | selfplay   | win_rate                      |
| 82  | 片方の branch を無効にすると出力が変わり、ensemble 平均ではない                | selfplay   | win_rate                      |
| 83  | 勝敗が同等なら終局が近い手を選ぶ                                        | なし         | -                             |
| 84  | 探索結果を蔵書に保存し、再訪時に再利用して品質情報を保持する                          | selfplay   | library_reuse_rate            |
| 85  | 王手を受ける未来を持つ手を避ける                                        | supervised | check_received_rate           |
| 86  | 同じ局面で Node とブラウザの評価値が一致する                               | supervised | win_rate                      |
| 87  | 履歴を与えても出力が変わらない                                         | supervised | win_rate                      |
| 88  | 同じ局面で最後に観測した相手の手を返し、未知局面は合法手から乱択する                      | なし         | -                             |
| 89  | 置換表を再利用しても再利用なしと同じ最善手になる                                | なし         | -                             |
| 90  | 反証された仮説を棄却し、次の仮説で着手する                                   | なし         | -                             |
| 91  | 反論が通った項目だけを再評価する                                        | supervised | dangerous_move_rate           |
| 92  | 生成した式の型と有限性を検査し、同じ予算で UCT と比べる                          | evolution  | win_rate                      |
| 93  | 各展開局面で router が1専門家を選び、合法手だけで正規化する                      | selfplay   | win_rate                      |
| 94  | 部分展開の AND node を証明済みにしない                                | selfplay   | win_rate                      |
| 95  | 教師手と代替手の順位差が更新後に改善し、差分更新が全再計算と一致する                      | supervised | win_rate                      |
| 96  | membership の境界値と先後反転が一致し、欠損と0を区別する                      | supervised | win_rate                      |
| 97  | 粗い cell の一致を同一局面として扱わず、復元した履歴から探索する                     | selfplay   | win_rate                      |
| 98  | 生成した未来系列が Core の再生で違法なら棄却する                             | supervised | win_rate                      |
| 99  | 説明に現れる規則だけで同じ着手を再現でき、未確認を偽にしない                          | supervised | explanation_reproduction_rate |
| 100 | 夜の手番は前進、昼の手番は帰宅を優先し、対局ごとに状態を戻す                          | なし         | -                             |
| 101 | 直近数手の差分を入力し、対局をまたいで履歴を混ぜない                              | selfplay   | win_rate                      |
| 102 | 飛車の2マス移動を候補にせず、拒否後は正しい規則を合法手一覧から学ばない                    | なし         | -                             |
| 103 | 時系列の batch を追加した後、旧 heldout の指標を記録する                    | supervised | old_heldout_retention         |
| 104 | 固定の目標 return と因果 mask を使い、合法手だけを返す                      | supervised | win_rate                      |
| 105 | 生成した未来を Core で再生し、違法な系列を捨てる                             | supervised | win_rate                      |
| 106 | 既知の key は集計結果、未知は fallback を返す                          | なし         | -                             |
| 107 | 不確実性の減少が大きい枝を先に調べ、根は基準 value で選ぶ                        | supervised | win_rate                      |
| 108 | support で適応し query が評価に漏れない                             | meta       | win_rate                      |
| 109 | archive との距離を fitness にし、勝敗と別に記録する                      | evolution  | novelty_coverage              |
| 110 | 記述子の bin ごとに elite を1つ保つ                                | evolution  | archive_coverage              |
| 111 | 複数 policy の ψ と w の内積の max で選ぶ                          | rl         | win_rate                      |
| 112 | 固定 seed で再現し、頻度の χ² 検定を通る                               | なし         | -                             |
| 113 | T が小さい極限は argmax、大きい極限は一様に近づく                           | なし         | -                             |
| 114 | ε=0 は argmax、ε=1 は一様になる                                 | なし         | -                             |
| 115 | 型付き AST の保護演算で例外が出ず、Champion を固定する                      | evolution  | win_rate                      |
| 116 | 小木の既知の minimax 値と一致する                                   | なし         | -                             |
| 117 | minimax と同じ手で、node 数が減る                                 | なし         | -                             |
| 118 | 未訪問を先に選び、根は訪問最大を返す                                      | なし         | -                             |
| 119 | 合法手の prior を再正規化し、訪問最大を返す                               | supervised | win_rate                      |
| 120 | 証明済み局面を checker が検査し、未確定は fallback する                   | なし         | -                             |
| 121 | 固定重みで後継の負評価が最大の手を返す                                     | なし         | -                             |
| 122 | 合法 mask 後の argmax を返し、同点は seed で決まる                     | supervised | win_rate                      |
| 123 | 後継の value の負値が最大の手を返す                                   | supervised | win_rate                      |
| 124 | 探索せず policy で順序、value で選択する                             | supervised | win_rate                      |
| 125 | 空の木は fallback、保存は atomic                                | selfplay   | win_rate                      |
| 126 | 閾値内の手がなければ最小 badness の手を返す                              | なし         | -                             |
| 127 | eligibility trace が終局で0に戻る                              | rl         | win_rate                      |
| 128 | 相手手番の負の max Q で更新する                                     | rl         | win_rate                      |
| 129 | 実際の次手の Q を target にする                                   | rl         | win_rate                      |
| 130 | terminal の bootstrap を0にし、合法手を mask する                  | rl         | win_rate                      |
| 131 | return の符号と log policy の勾配の向きが一致する                      | rl         | win_rate                      |
| 132 | advantage が0なら policy 勾配が0                              | rl         | win_rate                      |
| 133 | 比率が clip 範囲外なら目的が飽和する                                   | rl         | win_rate                      |
| 134 | 対局単位 split で同じ対局が両側に無い                                  | supervised | top_k_accuracy                |
| 135 | 小木で平均戦略が均衡に近づく                                          | rl         | exploitability                |
| 136 | unroll の reward value policy の損失が減る                     | selfplay   | win_rate                      |
| 137 | MCTS 訪問分布と終局結果が教師になる                                    | selfplay   | win_rate                      |
| 138 | 固定 expert の探索結果を student の教師にする                         | selfplay   | win_rate                      |
| 139 | 差分 accumulator が全再計算と一致する                               | supervised | win_rate                      |
| 140 | 順位中央の K 手から一様に抽出する                                      | なし         | -                             |
| 141 | 固定尺度で中央値に近い K 手から抽出する                                   | なし         | -                             |
| 142 | K=1 は argmax、全手なら一様                                     | なし         | -                             |
| 143 | 重み 1/r を正規化し、同順位は同じ重み                                   | なし         | -                             |
| 144 | 不確実性が全て0なら一様になる                                         | supervised | calibration_error             |
| 145 | 指定 ply の分岐だけを抽出し、根の選択と区別する                              | なし         | -                             |
| 146 | beam 幅が全手なら minimax と一致する                               | なし         | -                             |
| 147 | playout の平均が最大の手を返し seed で再現する                          | なし         | -                             |
| 148 | 同じ学習データで同じ木になる                                          | supervised | win_rate                      |
| 149 | tree の平均が個別の tree の集計と一致する                              | supervised | win_rate                      |
| 150 | 段階を増やすと学習損失が増えない                                        | supervised | win_rate                      |
| 151 | 線形分離データで margin の符号が正しい                                 | supervised | win_rate                      |
| 152 | k=1 で学習点の label を返す                                     | supervised | win_rate                      |
| 153 | 手計算の事後確率と一致する                                           | supervised | win_rate                      |
| 154 | 固定予算で展開順が再現する                                           | なし         | -                             |
| 155 | minimax と同じ値になる                                         | なし         | -                             |
| 156 | 固定 seed で受理列が再現する                                       | なし         | -                             |
| 157 | tabu 中の候補を選ばない                                          | なし         | -                             |
| 158 | 固定 seed で世代の平均が再現する                                     | evolution  | win_rate                      |
| 159 | elite の平均と分散が手計算と一致する                                   | evolution  | win_rate                      |
| 160 | 固定 seed で腕の選択が再現する                                      | なし         | -                             |
| 161 | 確率の和が1で、重みが overflow しない                                | なし         | -                             |
| 162 | zero mode で randomizer と定跡を使わず、近似候補だけを乱択する              | supervised | win_rate                      |
| 163 | 強い評価の順位中央付近の K 手から抽出する                                  | なし         | -                             |
| 164 | 任意の node 予算で停止しても合法手を返し、予算増で候補が改善する                     | なし         | -                             |
| 165 | 経路が違う同一局面に同じ出力を返す                                       | selfplay   | win_rate                      |

## 7. 別 Issue に分離する共通機能（起票案）

GitHub への起票は主担当が行います。番号が付いたら、この表を更新します。

| 番号  | 起票する題名案                             | 範囲と完了条件                                                     | 依存する AI                                                      |
| --- | ----------------------------------- | ----------------------------------------------------------- | ------------------------------------------------------------ |
| N-1 | 採用判定に AI 固有の指標を追加する                 | `adoption_gate.METRICS` に指標の定義・向き・計測入力を追加し、未定義の指標は拒否を維持します。 | 表6で指標が win_rate、dangerous_move_rate、time_forfeit_rate 以外の AI |
| N-2 | 違法手の拒否と再試行の Player 境界を定める           | 拒否の通知と再試行の契約、試行回数の扱い（#548）、canonical 局面が不変である試験を定めます。       | 6、7、20、102                                                   |
| N-3 | 探索の中断と実行 context（seed）の共通口を定める      | `SearchResult` を変えずに、中断と seed の渡し方を定めます（K-04）。              | 予算停止を持つ全 AI                                                  |
| N-4 | 予算前の合法 fallback の共通関数を用意する          | 合法手があれば必ず1手を返し、無ければ終局の action を返す試験を付けます（K-05）。             | 全 AI                                                         |
| N-5 | 接続計画から Participant を作る登録 helper を作る | 第2章の登録規則で Participant を作り、ID が再現する試験を付けます（K-07）。            | 全 AI                                                         |

K-01（リーグ対局の時間切れ修正、駒損と玉の安全度のコマンド）は、[AI 構築キュー](AI_BUILD_QUEUE.md) の共通部分で管理します。
