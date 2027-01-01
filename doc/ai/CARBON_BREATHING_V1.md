# 炭素呼吸 v1（Issue #339）

- 目的: ダイヤモンド美濃の守備資源配分を専門にする公式AI「炭素呼吸」（Issue #339）の守備構造モデルと Engine adapter の仕様と実装状況を示す
- 状態: v1 実装（一部。完了条件の一部は未達）
- 最終確認日: 2026-12-25

## 要約

炭素呼吸は、ダイヤモンド美濃の守備資源配分を専門にする公式AIです。この文書は、守備構造を評価する純粋なモデル（`tools/carbon_breathing`）と、それを使うCore上のEngine adapter、Registry個体、テストを説明します。

v1 では、ダイヤモンド美濃の一致度、守備結合グラフ、Carbon State、資源配分の価値式、崩れの予測、再結晶化の候補、受け方の選択を実装しました。学習（Anti-Diamond population、partial/completion timing の学習）、#323 GUI 連携、#337・#338・かたいやつとのベンチマークは未実装です。詳細は「完了条件の状態」を参照してください。

合法手・終局・千日手は Core（`shogi::generate_legal_moves`、`Position::after_move`）だけを使います。時間切れや中断でも合法手を返します。囲いの加点は相手が攻めている時だけ与え、上限を設けます。

## 中心の考え方

限られた金銀（炭素）を、いつ・どこまで守備へ固定すると最終的に強いかを扱います。v1 では、その判断に使う量を純粋関数として切り出しました。

- DiamondAffinity: 基準の金銀4枚（3八銀・4七銀・4九金・5八金）との一致数。部分形成も評価する
- Defense Bond Graph: 玉と守備駒を頂点、隣接を支持の辺とする graph と、その指標
- AllocationValue: 利得の項から減点の項を引いた値。攻撃資源が足りなければ組まない
- Fracture / Recrystallization / 受け方: 崩れの予測、崩れた後の組み直し候補、攻撃圧に応じた選択

## 構成

| ファイル | 責務 |
| --- | --- |
| `tools/carbon_breathing/include/kadoka/carbon/carbon_model.hpp` / `src/carbon_model.cpp` | 守備構造モデルの純粋関数（一致度、結合グラフ、状態、価値、崩れ予測、再結晶化、受け方） |
| `tools/carbon_breathing/include/kadoka/carbon/carbon_engine.hpp` / `src/carbon_engine.cpp` | Core の Engine adapter、Registry 個体の作成 |
| `tests/carbon_breathing_test.cpp` | 上記の契約の検証 |
| `CMakeLists.txt` | `kadoka_shogi_carbon_breathing` と `kadoka_carbon_breathing_test` の登録 |

## 主要な仕様（v1）

- 基準の升は先手側の視点で、3八銀・4七銀（銀）と4九金・5八金（金）を置く。後手は盤を180度回転して使う。
- 守備駒は玉から Chebyshev 距離2以内の金銀。玉に近い順に最大 `kMaxDefenders`（12枚）まで採用する。
- 最小カットは、守備駒の部分集合を全て調べて求める（守備駒が12枚以下なので小さい）。
- 冗長性は、守備駒を1枚取り除いても残りが玉と繋がるか（繋がる割合）で求める。
- 崩れの危険は、未支持（隣接なし）か、攻撃されていて支持が1以下の守備駒の割合。
- 取り返しの近似（仮の定義 #339）: 守備駒の升に味方の利き（`is_square_attacked` で味方の駒が届くか）があれば `recapture_support` を真にする。攻撃されていて取り返せない守備駒の数を `unrecaptured_attacked_defenders` として数える。ピンや取られた後の盤面は考慮しない。崩れの危険の式は変えていない。
- Carbon State は、玉の有無、補助フラグ（破壊・放出・再構築・由来）、完成と危険、一致数の順に決める。Descendant は局面からは判定せず、呼び出し側のフラグで与える。
- 結合を続けてよいのは、玉があり、結合手数が上限未満で、完成済みで崩れの危険が無い時だけ。
- 反撃の候補（`counterattack_candidates`）は、攻撃されていない守備駒のうち、指定側が手番の局面で相手玉の隣接升へ動ける合法手を持つ駒を数える。同じ駒は1枚と数え、相手玉が無ければ0を返す。手番の違いは局面の手番の欄だけを書き換えて扱う。
- 受け方は、攻撃が無ければ結合を続けるか放出し、玉が攻撃されていれば崩れの危険で退避か攻め駒交換、崩れの危険があれば補強、資源不足なら放出、完成不能なら諦める。

## Engine adapter（v1）

- 根手ごとに、固定深さのminimaxを予算付きで評価する。葉の評価は `KingSafetyEvaluator` に、相手が玉か守備駒を攻めている時だけの守備加点を足す。
- 加点は `一致数 × bond_bias_cp` で、`bias_cap_cp` を上限にする。攻められていない時は0。これで、囲いを評価し続けて受けの手を選ぶことを防ぐ。
- 完了した根手の中から最良の手を返す。全根手が完了すれば `stop=complete`、途中で止まれば `stop=budget_exhausted`、1手も完了しなければ合法手の先頭を返して `stop=fallback`。
- 加点は葉の評価にだけ入る。詰みの評価（`kMateScore`）は加点より大きいので、詰みを優先する。非囲い手は hard prune しない。

## 完了条件の状態

| 完了条件 | 状態 | 内容と理由 |
| --- | --- | --- |
| Diamond Territory | 一部 | 基準4升の一致と部分形成は実装。変形形や別配置からの transposition は未実装 |
| Carbon State | 一部 | 11状態を分類。Descendant は呼び出し側フラグのみ |
| Defense Bond Graph | 一部 | 密度・最小カット・冗長性・過負荷・未支持・崩れの危険を実装。脱出路の保護（escape: 玉の隣の空き升を守る側の利きが守る数）を実装。recapture は味方の利きによる仮の近似（取り返せない攻撃された守備駒の数）を実装。tactical の辺は定義が無く仕様不足のため未実装 |
| Carbon Allocation | 一部 | AllocationValue の式と結合の判定は実装。各項の推定は簡易式（初期値 #339）。Engine からは未接続 |
| partial/completion timing | 一部 | 結合の継続（上限・完成・危険）の判定は実装。学習による時期の最適化は未実装 |
| Fracture Model | 一部 | 次の崩れ点、崩壊までの手数、必要資源、脱出路、反撃の窓を簡易式で予測。学習による予測は未実装 |
| Recrystallization | 一部 | 4候補の組み直し費用と生存価値を計算。候補の形（alternate Mino など）の実際の配置は未実装 |
| Sublimation/counterattack | 一部 | 放出してよい条件の判定と、攻撃されていない守備駒が相手玉の隣接升へ合法手で動ける数（`counterattack_candidates`）を実装。攻撃への変換の評価は未実装（依存: 対局評価による重み付け #339） |
| Anti-Diamond population | 未達 | 攻撃者の探索と学習の仕組みが必要。v1 の範囲外 |
| Pure/Reference | 未達 | `pure_diamond_mino_book_v1` など4つの参照個体は未作成。個体は `carbon_breathing` の1つだけ登録 |
| #323 integration | 未達 | #323（GUI）が外部依存のため未実装 |
| #337/#338/かたいやつとのbenchmark | 未達 | 対局の基盤と相手の個体が必要。v1 では実施していない |

## 仕様不足（#339）

Issue 本文だけでは決まらず、推測で実装していない項目です。決まるまで、対応する完了条件は「一部」か「未達」のままにします。

| 項目 | 不足している内容 | 現状の扱い |
| --- | --- | --- |
| Pure/Reference（4個体） | `pure_diamond_mino_book_v1`・`pure_defense_bond_graph_v1`・`pure_diamond_mino_territory_v1`・`pure_defensive_resource_allocation_v1` が、それぞれどの探索・評価で動くか（入力、評価式、設定、Registry の family・model） | 未作成。名前だけで振る舞いを決めていない |
| Diamond Territory の一致 | 「変形形」「別配置からの transposition」を、どの升の一致で一致とみなすか | 基準4升の一致と部分形成のみ |
| Defense Bond Graph の辺 | tactical reinforcement の辺の定義（どの利き・駒の組を辺とするか） | 未実装 |
| 取り返しの判定 | ピンや取られた後の盤面を含めた厳密な判定の基準 | 味方の利きの有無による近似（#339） |
| Descendant | 系譜（由来の局面・個体）の情報源と、フラグを立てる条件 | 呼び出し側のフラグのみ |
| Anti-Diamond population | 攻撃者の集合の定義、硬い局面の抽出方法、hard dataset への追加の手順 | 未実装。v1 の範囲外 |
| seed・version の扱い | 実装着手仕様 v2 の入力にある seed の使い道（探索は決定的で seed を使わない） | 入力に無いまま。seed の扱いを決める必要がある |
| #323 integration | GUI が読む metadata（diamond_affinity など）の出力形式と取得方法 | 未実装 |
| ベンチマーク | #337・#338・かたいやつとの対局条件、相手個体の指定方法、固定条件の定義 | 未実施 |
| 係数の学習 | AllocationValue の係数（初期値 #339）を、対局結果からどう調整するか | 初期値のみ。学習は未実装 |

## 設計判断（退けた案）

- 取り返しの判定: 取られた後の盤面を作り直して、味方の合法手で取り返せるかを調べる案は、局面の複製と着手の仮定が必要で予算に合わないので退けた。味方の利きの有無（近似）を採り、ピンは未考慮として残す。

- 基準の升の置き方: Issue の文言（3八銀・4七銀・4九金・5八金）を先手の視点とし、後手は180度回転を採った。左右反転だけの案は、美濃の点対称を崩すので退けた。
- 守備駒の範囲: 玉から距離2以内に限った。盤上の全金銀を数える案は、遠い駒まで守備と見なすので退けた。
- 最小カット: 守備駒の部分集合の全探索を採った。頂点連結度の一般的な算法は、守備駒が少ない前提では必要ないので退けた。
- 加点の範囲: 攻撃された時だけに限った。常に加点する案は、攻められていない時の無限補強を生むので退けた。
- 結合の継続: 完成済みで崩れの危険が無い時は補強しない。完成を理由に補強し続ける案は、無限補強の禁止に反するので退けた。

## 初期値（#339）

| 名前 | 値 | 場所 |
| --- | --- | --- |
| `kMaxDefenders` | 12 | carbon_model.hpp |
| `kMinAttackResources` | 2 | carbon_model.hpp |
| `kCompletionTempoCap` | 6 | carbon_model.hpp |
| 再結晶化の目標の駒数（3・4・2・5） | 各値 | carbon_model.hpp |
| AllocationValue の各係数（40・60・15・10・60・5・10・10） | 各値 | carbon_model.cpp の `estimate_allocation_terms` |
| 脱出後の反撃の窓（2） | 2 | carbon_model.cpp の `predict_fracture` |
| `default_node_limit` | 20000 | carbon_engine.hpp |
| `bond_bias_cp` | 40 | carbon_engine.hpp |
| `bias_cap_cp` | 150 | carbon_engine.hpp |

## 検証

- `kadoka_carbon_breathing_test`（ctest）: 一致度（先後）、守備結合グラフの指標、Carbon State と崩れの予測、再結晶化、資源配分と無限補強の禁止、受け方の分岐、反撃の候補（手番の違い・相手玉の無い局面を含む）、Engine adapter（合法 fallback、完成形での全根手の評価、決定性、詰み、不正な設定、予算の途中停止 budget_exhausted での合法手、後手の完成形での完了と決定性）、Registry 登録
- `unrecaptured_attacked_defenders` の試験: 玉に隣接して攻撃された金は取り返せる（0）、玉の利きの届かない攻撃された金は取り返せない（1）
- 未検証: 対局による強さの評価（ベンチマーク）と、学習による係数の調整
