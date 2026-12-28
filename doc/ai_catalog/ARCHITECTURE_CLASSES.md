# AI の primary architecture class

- 目的: Issue #382 の分類に基づき、公式 AI（構想を含む）の主分類を1つずつ記録します。
- 状態: 現行
- 最終確認日: 2026-12-28
- 関連: [過去公式AI実装アーキテクチャ監査](../ai/OFFICIAL_AI_ARCHITECTURE_AUDIT_V1.md)、[共有契約 v1](../ai/SHARED_AI_CONTRACTS_V1.md)

## 要約

- A Objective / B Stateful / C Search / D Learning / E System のうち、identity がある場所を primary にします。
- Issue #382 が複数の分類を挙げる AI は、先に作らないと AI の区別が失われる部分を primary にし、残りを副分類にします。
- 新しい AI を追加する時は、この表へ1行足します。

## 表

| Issue     | AI                          | primary | 副   |
| --------- | --------------------------- | ------- | --- |
| #15       | かたいやつ                       | D       | C   |
| #16       | 賢者メリースライム                   | E       | -   |
| #17       | 湯のみコウモリ（#57 #58 #75）        | B       | D   |
| #190-#196 | つめるやつ                       | C       | D   |
| #197      | 願いの大樹                       | D       | C   |
| #202      | 番犬ヌーヌー                      | D       | C   |
| #203      | まる                          | E       | -   |
| #204 #206 | 評価関数（+学習）                   | C       | D   |
| #207 #352 | RandomAvoid / Random Family | A       | -   |
| #216      | かどか                         | E       | -   |
| #301      | まだない世界                      | D       | C   |
| #304      | 砂漠のおてんば姫                    | C       | D E |
| #305      | ユキムラ                        | C       | D   |
| #307      | トラップネズミ                     | B       | C   |
| #308      | 真昼のほうき星                     | D       | A C |
| #309      | 涙のハートゴーレム                   | D       | -   |
| #310      | ライムちゃん                      | D       | E   |
| #312      | エゴギターマシーン                   | C       | D   |
| #313      | だから僕は将棋をやめた                 | D       | -   |
| #314      | ピピ、ガガガ...ポカン                | E       | C D |
| #315      | ヒトモドキ                       | D       | B   |
| #316      | ユナ                          | D       | -   |
| #318      | タダシサノウタ                     | E       | D   |
| #319      | 不気味な種                       | D       | -   |
| #320      | Doors へようこそ                 | D       | C   |
| #322      | hejkrfikf                   | A       | -   |
| #324      | アリの巣                        | E       | -   |
| #325      | 酒酔いアメーバ                     | A       | -   |
| #326      | 迷宮の入口                       | A       | C   |
| #327      | 新幹線トビウオ                     | A       | C   |
| #333      | 司法裁判所                       | E       | -   |
| #335      | 探索者                         | E       | B   |
| #343      | 特急レモン号                      | A       | C   |
| #344      | カタツムリ                       | A       | B   |
| #345 #346 | DB GO / INDEX               | E       | -   |
| #351      | DB MINOR                    | E       | -   |
| #350      | 最後の生娘                       | A       | -   |
| #353      | 猫の手                         | A       | -   |
| #354      | Median-Band                 | A       | -   |
| #356      | 一揆千日                        | B       | A   |
| #357      | 鳴                           | A       | -   |
| #358      | ノットマイナス                     | A       | -   |
| #359 #360 | Dynamic / Static Machine    | A       | -   |
| #361      | Shougi man                  | D       | -   |
| #362      | 音楽 AI                       | B       | A   |

## 代表実装

| 分類  | 実装                          | 所在                             |
| --- | --------------------------- | ------------------------------ |
| A   | `RomEngine`                 | `tools/rom`                    |
| B   | `FlowEpisodeEngine`         | `tools/representative_ai`      |
| C   | `PureBestFirstSearchEngine` | `tools/pure_best_first_search` |
| D   | `PureCmaEsEngine`           | `tools/pure_cma_es`            |
| E   | `LeagueFrequencyEngine`     | `tools/representative_ai`      |
