# AI 構築キューと並列担当の手順

- 目的: 「次」の一言で、リーグに入れる AI を担当ごとに並列で作り進めるための手順を定めます。
- 状態: 現行（draft-1）
- 最終確認日: 2026-12-17

> **本ページは日本語正本（canonical document）です。** 既存の「次」の定義（[作業単位の一括実行](DELIVERY_WORKFLOW.md)）は変えません。本ページは、キューにある AI を作る場合の追加の手順です。

## 要約

1回の「次」は、次の順で処理します。

1. 共通部分（後述の「共通部分」）がすべて完了しているかを確認します。未完了なら、共通部分の中で最も優先度の高い未完了部分を進めます（既存の [作業単位の一括実行](DELIVERY_WORKFLOW.md) に従います）。
2. 共通部分が完了していれば、キューの先頭から、担当が決まっていない AI を1つ選んで担当を割り当てます。
3. 担当は、その AI の設計書を読み、欠けている部分を設計書の「欠落リスト」に書き出します。主担当（私）が設計として承認してから実装に入ります。
4. 実装は、その AI の担当だけが行います。PR は AI ごとに1本で、主担当が順にマージします。

「次」だけで続けられるように、この手順の中の判断（承認、マージ順、並列数）は、本ページの規則で決めます。規則にない判断だけを利用者に確認します。

## 共通部分

次の部分が完了してから、AI の担当を並列に始めます。

| 部分            | 完了の判定                                                        | 状態               |
| ------------- | ------------------------------------------------------------ | ---------------- |
| 採用判定（危険手率を含む） | `tools/league_learning/adoption_gate.py` と単体テストが通る           | 完了（PR #464）      |
| 学習の契機         | `tools/league_learning/learning_trigger.py` と単体テストが通る        | 完了（PR #461）      |
| 学習サイクルの記録     | `tools/league_learning/learning_cycle_record.py` と単体テストが通る   | 完了（PR #462）      |
| 学習プロファイルの検査   | `tools/league_learning/learning_profile.py` と単体テストが通る        | 完了（PR #463）      |
| 解析記録と危険判定ファイル | `analysis_record.py`、`danger_flags.py` と単体テストが通る             | 完了（PR #465、#466） |
| USI 評価コマンド    | `tools/league_learning/usi_eval_cmd.py` と単体テストが通る            | 完了（PR #468）      |
| リーグ対局の時間切れの修正 | 持ち手制の対局で、時間切れの負けが設計書の基準を満たす                                  | 作業中              |
| 駒損と玉の安全度のコマンド | 解析記録の `--material-cmd` と `--king-safety-cmd` に渡せる外部コマンドが実在する | 未着手              |

## キューに入れる AI

キューの順は、設計書の優先度と依存の順です。賢者メリースライムは他の AI の部品を使うので、最後にします。全 AI（名前付き 103 体、名前なし 59 体）を対象にします。担当が決まったら、その行に担当の名前（作業ブランチ名）を書きます。欠落リストは、担当が実装前に書きます。主担当が承認するまで実装しません。

| 順   | AI                                      | 種別   | 参照                                                                                                                              | 担当  | 状態  |
| --- | --------------------------------------- | ---- | ------------------------------------------------------------------------------------------------------------------------------- | --- | --- |
| 1   | かたいやつ                                   | 名前付き | [#200](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200)                                                               | 未割当 | 未着手 |
| 2   | 湯のみコウモリ                                 | 名前付き | [#57](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57)・[#58](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/58) | 未割当 | 未着手 |
| 3   | つめるやつ                                   | 名前付き | [#190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190)                                                               | 未割当 | 未着手 |
| 4   | 願いの大樹                                   | 名前付き | [#197](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/197)                                                               | 未割当 | 未着手 |
| 5   | 番犬ヌーヌー                                  | 名前付き | [#202](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)                                                               | 未割当 | 未着手 |
| 6   | おばけ まる                                  | 名前付き | [#203](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/203)                                                               | 未割当 | 未着手 |
| 7   | おばけ かどか                                 | 名前付き | [#216](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/216)                                                               | 未割当 | 未着手 |
| 8   | まだない世界                                  | 名前付き | [#301](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/301)                                                               | 未割当 | 未着手 |
| 9   | 砂漠のおてんば姫                                | 名前付き | [#304](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/304)                                                               | 未割当 | 未着手 |
| 10  | 雪の村の死神ユキムラ                              | 名前付き | [#305](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/305)                                                               | 未割当 | 未着手 |
| 11  | トラップネズミ                                 | 名前付き | [#307](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/307)                                                               | 未割当 | 未着手 |
| 12  | 真昼のほうき星                                 | 名前付き | [#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308)                                                               | 未割当 | 未着手 |
| 13  | 涙のハートゴーレム                               | 名前付き | [#309](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/309)                                                               | 未割当 | 未着手 |
| 14  | トレーニングセンターのライムちゃん                       | 名前付き | [#310](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/310)                                                               | 未割当 | 未着手 |
| 15  | エゴギターマシーン                               | 名前付き | [#312](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/312)                                                               | 未割当 | 未着手 |
| 16  | だから僕は将棋をやめた                             | 名前付き | [#313](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/313)                                                               | 未割当 | 未着手 |
| 17  | ピピ、ガガガ...ポカン                            | 名前付き | [#314](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/314)                                                               | 未割当 | 未着手 |
| 18  | ヒトモドキ                                   | 名前付き | [#315](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/315)                                                               | 未割当 | 未着手 |
| 19  | 神意ゼミの劣等生 ユナ                             | 名前付き | [#316](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/316)                                                               | 未割当 | 未着手 |
| 20  | タダシサノウタ                                 | 名前付き | [#318](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/318)                                                               | 未割当 | 未着手 |
| 21  | 不気味な種                                   | 名前付き | [#319](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/319)                                                               | 未割当 | 未着手 |
| 22  | Doorsへようこそ                              | 名前付き | [#320](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/320)                                                               | 未割当 | 未着手 |
| 23  | あなたはhejkrfikfですか？                       | 名前付き | [#322](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/322)                                                               | 未割当 | 未着手 |
| 24  | アリの巣                                    | 名前付き | [#324](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/324)                                                               | 未割当 | 未着手 |
| 25  | 酒酔いアメーバ                                 | 名前付き | [#325](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/325)                                                               | 未割当 | 未着手 |
| 26  | 迷宮の入口                                   | 名前付き | [#326](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/326)                                                               | 未割当 | 未着手 |
| 27  | 新幹線トビウオ                                 | 名前付き | [#327](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/327)                                                               | 未割当 | 未着手 |
| 28  | 愉快なヒーロー                                 | 名前付き | [#330](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/330)                                                               | 未割当 | 未着手 |
| 29  | 危ない筋肉                                   | 名前付き | [#331](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/331)                                                               | 未割当 | 未着手 |
| 30  | 司法裁判所                                   | 名前付き | [#333](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/333)                                                               | 未割当 | 未着手 |
| 31  | 探索者                                     | 名前付き | [#335](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/335)                                                               | 未割当 | 未着手 |
| 32  | たつまき                                    | 名前付き | [#337](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/337)                                                               | 未割当 | 未着手 |
| 33  | 地下鉄言霊線                                  | 名前付き | [#338](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/338)                                                               | 未割当 | 未着手 |
| 34  | 炭素呼吸                                    | 名前付き | [#339](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/339)                                                               | 未割当 | 未着手 |
| 35  | 隣の席の秋沢愛菜                                | 名前付き | [#340](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/340)                                                               | 未割当 | 未着手 |
| 36  | 夕焼けガニ                                   | 名前付き | [#341](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/341)                                                               | 未割当 | 未着手 |
| 37  | フンコロガシ                                  | 名前付き | [#342](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/342)                                                               | 未割当 | 未着手 |
| 38  | 特急レモン号                                  | 名前付き | [#343](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/343)                                                               | 未割当 | 未着手 |
| 39  | ゆっくりこっくりカタツムリ                           | 名前付き | [#344](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/344)                                                               | 未割当 | 未着手 |
| 40  | リーグデータベースゴー                             | 名前付き | [#345](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/345)                                                               | 未割当 | 未着手 |
| 41  | リーグデータベースインデックス                         | 名前付き | [#346](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/346)                                                               | 未割当 | 未着手 |
| 42  | 今年は不作だなあ                                | 名前付き | [#347](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/347)                                                               | 未割当 | 未着手 |
| 43  | ハイパーアルコール                               | 名前付き | [#348](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/348)                                                               | 未割当 | 未着手 |
| 44  | 空中庭園ロールランド                              | 名前付き | [#349](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/349)                                                               | 未割当 | 未着手 |
| 45  | 最後の生娘                                   | 名前付き | [#350](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/350)                                                               | 未割当 | 未着手 |
| 46  | リーグデータベースマイナー                           | 名前付き | [#351](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/351)                                                               | 未割当 | 未着手 |
| 47  | 猫の手                                     | 名前付き | [#353](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/353)                                                               | 未割当 | 未着手 |
| 48  | 一揆千日                                    | 名前付き | [#356](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/356)                                                               | 未割当 | 未着手 |
| 49  | 鳴                                       | 名前付き | [#357](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/357)                                                               | 未割当 | 未着手 |
| 50  | ノットマイナス                                 | 名前付き | [#358](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/358)                                                               | 未割当 | 未着手 |
| 51  | ダイナミックマシン                               | 名前付き | [#359](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/359)                                                               | 未割当 | 未着手 |
| 52  | スタティックマシン                               | 名前付き | [#360](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/360)                                                               | 未割当 | 未着手 |
| 53  | Shougi man Lv1                          | 名前付き | [#361]                                                                                                                          | 未割当 | 未着手 |
| 54  | Shougi man Lv2                          | 名前付き | [#361]                                                                                                                          | 未割当 | 未着手 |
| 55  | Shougi man Lv3                          | 名前付き | [#361]                                                                                                                          | 未割当 | 未着手 |
| 56  | Shougi man Lv4                          | 名前付き | [#361]                                                                                                                          | 未割当 | 未着手 |
| 57  | 音楽AI                                    | 名前付き | [#362](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/362)                                                               | 未割当 | 未着手 |
| 58  | シーソー                                    | 名前付き | [#369](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/369)                                                               | 未割当 | 未着手 |
| 59  | Gaka                                    | 名前付き | [#370](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/370)                                                               | 未割当 | 未着手 |
| 60  | 未来人                                     | 名前付き | [#371](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/371)                                                               | 未割当 | 未着手 |
| 61  | 流砂の番人                                   | 名前付き | [#372](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/372)                                                               | 未割当 | 未着手 |
| 62  | 若者よ、前だけ向いて歩け                            | 名前付き | [#374](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/374)                                                               | 未割当 | 未着手 |
| 63  | 諸葛亮二世                                   | 名前付き | [#375](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/375)                                                               | 未割当 | 未着手 |
| 64  | 逃げるは恥だが役に立つ                             | 名前付き | [#376](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/376)                                                               | 未割当 | 未着手 |
| 65  | 大工の血税                                   | 名前付き | [#377](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/377)                                                               | 未割当 | 未着手 |
| 66  | 運命の案内人                                  | 名前付き | [#387](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/387)                                                               | 未割当 | 未着手 |
| 67  | 十字架のロザリオ                                | 名前付き | [#388](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/388)                                                               | 未割当 | 未着手 |
| 68  | エッグラ銀行                                  | 名前付き | [#389](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/389)                                                               | 未割当 | 未着手 |
| 69  | 震度レーダー                                  | 名前付き | [#390](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/390)                                                               | 未割当 | 未着手 |
| 70  | 命絆                                      | 名前付き | [#391](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/391)                                                               | 未割当 | 未着手 |
| 71  | あの日見た灯火はもうここにはない                        | 名前付き | [#392](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/392)                                                               | 未割当 | 未着手 |
| 72  | Who is your father？                     | 名前付き | [#393](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/393)                                                               | 未割当 | 未着手 |
| 73  | ボウケンシャA                                 | 名前付き | [#394](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/394)                                                               | 未割当 | 未着手 |
| 74  | メタルスライムのロム                              | 名前付き | [#395](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/395)                                                               | 未割当 | 未着手 |
| 75  | 泉のクリスタルスライム                             | 名前付き | [#397](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/397)                                                               | 未割当 | 未着手 |
| 76  | ウィードスライム                                | 名前付き | [#398](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/398)                                                               | 未割当 | 未着手 |
| 77  | 山の上のプロペラスライム                            | 名前付き | [#399](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/399)                                                               | 未割当 | 未着手 |
| 78  | リリカルスライム                                | 名前付き | [#400](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/400)                                                               | 未割当 | 未着手 |
| 79  | おばけのゆゆる君                                | 名前付き | [#401](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/401)                                                               | 未割当 | 未着手 |
| 80  | 魔女ヒヒル                                   | 名前付き | [#402](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/402)                                                               | 未割当 | 未着手 |
| 81  | 熊のリン                                    | 名前付き | [#403](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/403)                                                               | 未割当 | 未着手 |
| 82  | 案山子のユキナ                                 | 名前付き | [#404](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/404)                                                               | 未割当 | 未着手 |
| 83  | ブザービーター                                 | 名前付き | [#405](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/405)                                                               | 未割当 | 未着手 |
| 84  | 図書委員のリンネ                                | 名前付き | [#406](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/406)                                                               | 未割当 | 未着手 |
| 85  | 私だけの王子様                                 | 名前付き | [#410](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/410)                                                               | 未割当 | 未着手 |
| 86  | 将棋打ちのJS                                 | 名前付き | [#412](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/412)                                                               | 未割当 | 未着手 |
| 87  | ちょっといい頭脳                                | 名前付き | [#414](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/414)                                                               | 未割当 | 未着手 |
| 88  | トレンド-マシン                                | 名前付き | [#415](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/415)                                                               | 未割当 | 未着手 |
| 89  | 地底探索機                                   | 名前付き | [#416](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/416)                                                               | 未割当 | 未着手 |
| 90  | どこか物憂げな少女                               | 名前付き | [#418](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/418)                                                               | 未割当 | 未着手 |
| 91  | 松本陽菜生徒会長                                | 名前付き | [#419](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/419)                                                               | 未割当 | 未着手 |
| 92  | 永遠に伸びるじゃがいもの芽                           | 名前付き | [#433](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/433)                                                               | 未割当 | 未着手 |
| 93  | 龍門の三姉妹                                  | 名前付き | [#435](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/435)                                                               | 未割当 | 未着手 |
| 94  | 数学者エレメンダール                              | 名前付き | [#436](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/436)                                                               | 未割当 | 未着手 |
| 95  | 桐川南                                     | 名前付き | [#439](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/439)                                                               | 未割当 | 未着手 |
| 96  | 長老ピヨル                                   | 名前付き | [#440](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/440)                                                               | 未割当 | 未着手 |
| 97  | 誰かのメモ帳                                  | 名前付き | [#441](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/441)                                                               | 未割当 | 未着手 |
| 98  | 誰も知らないせかい                               | 名前付き | [#444](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/444)                                                               | 未割当 | 未着手 |
| 99  | 言霊の毒の沼                                  | 名前付き | [#445](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/445)                                                               | 未割当 | 未着手 |
| 100 | 夜のおばけ なな                                | 名前付き | [#467](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/467)                                                               | 未割当 | 未着手 |
| 101 | 川のおばけ きらりちゃん                            | 名前付き | [#469](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/469)                                                               | 未割当 | 未着手 |
| 102 | おばけのヒイラギ                                | 名前付き | [#470](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/470)                                                               | 未割当 | 未着手 |
| 103 | Tomiya continual learning AI            | 手法単体 | pure_continual_learning                                                                                                         | 未割当 | 未着手 |
| 104 | Tomiya decision transformer AI          | 手法単体 | pure_decision_transformer                                                                                                       | 未割当 | 未着手 |
| 105 | Tomiya trajectory transformer AI        | 手法単体 | pure_trajectory_transformer                                                                                                     | 未割当 | 未着手 |
| 106 | Tomiya episodic memory AI               | 手法単体 | pure_episodic_memory                                                                                                            | 未割当 | 未着手 |
| 107 | Tomiya information gain search AI       | 手法単体 | pure_information_gain_search                                                                                                    | 未割当 | 未着手 |
| 108 | Tomiya meta learning AI                 | 手法単体 | pure_meta_learning                                                                                                              | 未割当 | 未着手 |
| 109 | Tomiya novelty search AI                | 手法単体 | pure_novelty_search                                                                                                             | 未割当 | 未着手 |
| 110 | Tomiya quality diversity AI             | 手法単体 | pure_quality_diversity                                                                                                          | 未割当 | 未着手 |
| 111 | Tomiya successor features gpi AI        | 手法単体 | pure_successor_features_gpi                                                                                                     | 未割当 | 未着手 |
| 112 | Tomiya uniform random AI                | 手法単体 | pure_uniform_random                                                                                                             | 未割当 | 未着手 |
| 113 | Tomiya softmax move sampling AI         | 手法単体 | pure_softmax_move_sampling                                                                                                      | 未割当 | 未着手 |
| 114 | Tomiya epsilon greedy AI                | 手法単体 | pure_epsilon_greedy                                                                                                             | 未割当 | 未着手 |
| 115 | Tomiya genetic programming evaluator AI | 手法単体 | pure_genetic_programming_evaluator                                                                                              | 未割当 | 未着手 |
| 116 | Tomiya minimax AI                       | 手法単体 | pure_minimax                                                                                                                    | 未割当 | 未着手 |
| 117 | Tomiya alpha beta AI                    | 手法単体 | pure_alpha_beta                                                                                                                 | 未割当 | 未着手 |
| 118 | Tomiya mcts uct AI                      | 手法単体 | pure_mcts_uct                                                                                                                   | 未割当 | 未着手 |
| 119 | Tomiya mcts puct AI                     | 手法単体 | pure_mcts_puct                                                                                                                  | 未割当 | 未着手 |
| 120 | Tomiya proof number search AI           | 手法単体 | pure_proof_number_search                                                                                                        | 未割当 | 未着手 |
| 121 | Tomiya evaluation AI                    | 手法単体 | pure_evaluation                                                                                                                 | 未割当 | 未着手 |
| 122 | Tomiya policy AI                        | 手法単体 | pure_policy                                                                                                                     | 未割当 | 未着手 |
| 123 | Tomiya value AI                         | 手法単体 | pure_value                                                                                                                      | 未割当 | 未着手 |
| 124 | Tomiya policy value AI                  | 手法単体 | pure_policy_value                                                                                                               | 未割当 | 未着手 |
| 125 | Tomiya tree AI                          | 手法単体 | pure_tree                                                                                                                       | 未割当 | 未着手 |
| 126 | Tomiya random avoid AI                  | 手法単体 | pure_random_avoid                                                                                                               | 未割当 | 未着手 |
| 127 | Tomiya td lambda AI                     | 手法単体 | pure_td_lambda                                                                                                                  | 未割当 | 未着手 |
| 128 | Tomiya q learning AI                    | 手法単体 | pure_q_learning                                                                                                                 | 未割当 | 未着手 |
| 129 | Tomiya sarsa AI                         | 手法単体 | pure_sarsa                                                                                                                      | 未割当 | 未着手 |
| 130 | Tomiya dqn AI                           | 手法単体 | pure_dqn                                                                                                                        | 未割当 | 未着手 |
| 131 | Tomiya reinforce AI                     | 手法単体 | pure_reinforce                                                                                                                  | 未割当 | 未着手 |
| 132 | Tomiya actor critic AI                  | 手法単体 | pure_actor_critic                                                                                                               | 未割当 | 未着手 |
| 133 | Tomiya ppo AI                           | 手法単体 | pure_ppo                                                                                                                        | 未割当 | 未着手 |
| 134 | Tomiya supervised policy AI             | 手法単体 | pure_supervised_policy                                                                                                          | 未割当 | 未着手 |
| 135 | Tomiya cfr AI                           | 手法単体 | pure_cfr                                                                                                                        | 未割当 | 未着手 |
| 136 | Tomiya muzero AI                        | 手法単体 | pure_muzero                                                                                                                     | 未割当 | 未着手 |
| 137 | Tomiya alphazero AI                     | 手法単体 | pure_alphazero                                                                                                                  | 未割当 | 未着手 |
| 138 | Tomiya expert iteration AI              | 手法単体 | pure_expert_iteration                                                                                                           | 未割当 | 未着手 |
| 139 | Tomiya nnue AI                          | 手法単体 | pure_nnue                                                                                                                       | 未割当 | 未着手 |
| 140 | Tomiya median rank random AI            | 手法単体 | pure_median_rank_random                                                                                                         | 未割当 | 未着手 |
| 141 | Tomiya median score random AI           | 手法単体 | pure_median_score_random                                                                                                        | 未割当 | 未着手 |
| 142 | Tomiya topk random AI                   | 手法単体 | pure_topk_random                                                                                                                | 未割当 | 未着手 |
| 143 | Tomiya rank sampling AI                 | 手法単体 | pure_rank_sampling                                                                                                              | 未割当 | 未着手 |
| 144 | Tomiya uncertainty random AI            | 手法単体 | pure_uncertainty_random                                                                                                         | 未割当 | 未着手 |
| 145 | Tomiya random branch point AI           | 手法単体 | pure_random_branch_point                                                                                                        | 未割当 | 未着手 |
| 146 | Tomiya beam search AI                   | 手法単体 | pure_beam_search                                                                                                                | 未割当 | 未着手 |
| 147 | Tomiya flat monte carlo AI              | 手法単体 | pure_flat_monte_carlo                                                                                                           | 未割当 | 未着手 |
| 148 | Tomiya decision tree AI                 | 手法単体 | pure_decision_tree                                                                                                              | 未割当 | 未着手 |
| 149 | Tomiya random forest AI                 | 手法単体 | pure_random_forest                                                                                                              | 未割当 | 未着手 |
| 150 | Tomiya gradient boosting AI             | 手法単体 | pure_gradient_boosting                                                                                                          | 未割当 | 未着手 |
| 151 | Tomiya svm AI                           | 手法単体 | pure_svm                                                                                                                        | 未割当 | 未着手 |
| 152 | Tomiya knn AI                           | 手法単体 | pure_knn                                                                                                                        | 未割当 | 未着手 |
| 153 | Tomiya naive bayes AI                   | 手法単体 | pure_naive_bayes                                                                                                                | 未割当 | 未着手 |
| 154 | Tomiya best first search AI             | 手法単体 | pure_best_first_search                                                                                                          | 未割当 | 未着手 |
| 155 | Tomiya ssstar AI                        | 手法単体 | pure_ssstar                                                                                                                     | 未割当 | 未着手 |
| 156 | Tomiya simulated annealing AI           | 手法単体 | pure_simulated_annealing                                                                                                        | 未割当 | 未着手 |
| 157 | Tomiya tabu search AI                   | 手法単体 | pure_tabu_search                                                                                                                | 未割当 | 未着手 |
| 158 | Tomiya cma es AI                        | 手法単体 | pure_cma_es                                                                                                                     | 未割当 | 未着手 |
| 159 | Tomiya cross entropy method AI          | 手法単体 | pure_cross_entropy_method                                                                                                       | 未割当 | 未着手 |
| 160 | Tomiya thompson sampling AI             | 手法単体 | pure_thompson_sampling                                                                                                          | 未割当 | 未着手 |
| 161 | Tomiya exp3 AI                          | 手法単体 | pure_exp3                                                                                                                       | 未割当 | 未着手 |
| 162 | 賢者メリースライム                               | 名前付き | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)                                                               | 未割当 | 未着手 |

## 担当の手順

1. 担当は、作業用の git worktree を作ります（同じ作業ツリーで並列に作業しません）。
2. 担当は、その AI の設計書（親ページ）と、参照の Issue 本文を読みます。
3. 担当は、欠けている部分を「欠落リスト」として設計書に書きます。欠落リストの各行は、Issue 番号か設計書の節を指します。
4. 主担当が欠落リストを承認します。承認は設計書の「承認」欄に日付を書いて行います。承認されるまで実装しません。
5. 担当は、承認された欠落だけを実装します。承認された欠落は、コストを理由に省略しません（[設計の妥協を禁止する規則](#%E8%A8%AD%E8%A8%88%E3%81%AE%E5%A6%A5%E5%8D%94%E3%82%92%E7%A6%81%E6%AD%A2%E3%81%99%E3%82%8B%E8%A6%8F%E5%89%87) に従います）。設計の変更は、主担当の承認を必要とします。
6. 担当は、1PR で出します（PR の本文は [PR ワークフロー](PR_WORKFLOW.md) に従います）。

## 設計の妥協を禁止する規則

- 設計書に書かれた項目は、実装コストが高くても省略・縮小・後回しにしません。省略してよいのは、主担当が「対象外」と理由を付けて承認した行だけです。
- 実装が難しい、または重いと判断したら、担当は実装を止めて Issue を立てるか、設計を深めます。黙って軽い代替実装に置き換えません。
- 設計に対して改善した方がよい点は、Issue を立てるか設計書を深めて、主担当の承認を得てから実装します。実装の中で設計を変えることはしません。
- この規則は並列の担当すべてに同じように適用します。担当は、欠落リストの各行を実装するか、承認された「対象外」として残すかのどちらかにします。

## 並列と衝突の規則

- 同時に動く担当の数は固定しません（D-50）。1件終わったら次を流し、主担当が報告を照合して続きを振ります。上限を置く場合は、主担当が実行環境の負荷で判断して、その時点の数を報告に書きます。
- 担当は、自分の AI の編集範囲だけを変えます。共通部分（`tools/league_learning/` など）を変える必要がある時は、主担当に依頼して、共通部分の担当が直します。
- `doc/README.md` と `CMakeLists.txt` の変更は衝突しやすいので、主担当が、マージの直前に最新の `origin/main` を取り込んで解消します。
- 他の担当が作業中の未コミット変更は、捨てません（[作業の規則](DELIVERY_WORKFLOW.md) に従います）。

## 作成中の Issue 更新

- AI を作っている途中で、設計側の Issue が更新されることがあります。担当は、実装の前と、PR を出す前に、対象の Issue 本文の更新日時を確認します。
- 更新があった Issue に関係する欠落リストの行は、承認が取り消されたものとして扱います。欠落リストを直し、主担当が承認し直すまで、その行の実装は止めます。
- 更新で増えた項目は、欠落リストに新しい行として追加します。コストを理由に省略しません（[設計の妥協を禁止する規則](#%E8%A8%AD%E8%A8%88%E3%81%AE%E5%A6%A5%E5%8D%94%E3%82%92%E7%A6%81%E6%AD%A2%E3%81%99%E3%82%8B%E8%A6%8F%E5%89%87)）。
- 更新で消えた項目は、消した理由と Issue 番号を欠落リストに残します。

## 完了の定義

AI ごとに次をすべて満たしたら完了です。

- 欠落リストの行がすべて実装済み、または「対象外」と理由付きで承認されている。
- 単体テストと、設計書の検査（`tools/check_docs.py`、`tools/check_links.py`）が通る。
- 学習のある AI は、学習プロファイルが検査（`learning_profile.py`）を通る。
- リーグに入れるための設定（外部エンジンならマニフェストの項目）が書かれている。

リーグの実行（全 AI をまとめて回し、結果を見て調整すること）は、キューのすべての AI が完了してから、主担当が行います。

## 関連

- [作業単位の一括実行（設計から評価まで）](DELIVERY_WORKFLOW.md)
- [実装からPRマージまで](PR_WORKFLOW.md)
- [学習プロファイル](../training/LEARNING_PROFILE_V1.md)
- [採用判定](../training/LEAGUE_LEARNING_ADOPTION_V1.md)

## 担当の完了と引き継ぎ（D-51）

- 担当が未完了で報告したら、完了扱いにしません。主担当が完了条件を一つずつ照合し、未達の行の続きを、新しい担当に振ります。前の担当へ続きを送っても受け取られないことがあるため、そうしません。
- ソースの作成・変更は、必ず implementer 系の担当に渡します。担当が自分で書いた場合は、報告に明記させ、主担当が implementer に渡し直します。
- 解釈の余地があるときは、安全側ではなく、精度が高くなる方を選びます（D-52）。矛盾や未確定の値も同じです。選んだ理由と退けた案を、設計書の該当箇所に1行で書きます。
