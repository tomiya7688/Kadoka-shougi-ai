# 炭素呼吸 v1（Issue #339）

- 目的: ダイヤモンド美濃の守備資源配分を専門にする公式AI「炭素呼吸」（Issue #339）の守備構造モデルと Engine adapter の仕様と実装状況を示す
- 状態: v1 実装（規則に基づく部分は実装。学習、外部接続、実測は未実施）
- 最終確認日: 2026-12-31

## 要約

炭素呼吸は、ダイヤモンド美濃の守備資源配分を専門にする公式AIです。この文書は、守備構造を評価する純粋なモデル（`tools/carbon_breathing`）と、それを使うCore上のEngine adapter、Registry個体、テストを説明します。

v1 では、ダイヤモンド美濃の一致度、守備結合グラフ、Carbon State、資源配分の価値式、崩れの予測、再結晶化の候補、受け方の選択を実装しました。さらに、解析（型の変形と発展距離、辺の種類、再結晶化の配置、崩れの走査、時期の判断、転換、bucket、履歴追跡、詳細 JSON）、規則に基づく Anti-Diamond の攻撃方針9種、参照個体4種、対局ベンチマークを実装しました。学習、#323 GUI の表示、#337・#338・かたいやつの接続と実測は未実施です。詳細は「完了条件の状態」を参照してください。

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
| `tools/carbon_breathing/include/kadoka/carbon/carbon_analysis.hpp` / `src/carbon_analysis.cpp` | 解析（型、辺、再結晶化、崩れ、時期、転換、bucket、追跡、JSON） |
| `tools/carbon_breathing/include/kadoka/carbon/carbon_population.hpp` / `src/carbon_population.cpp` | 攻撃方針の集団、参照個体、対局ベンチマーク |
| `tests/carbon_breathing_test.cpp` / `tests/carbon_analysis_test.cpp` | 上記の契約の検証 |
| `CMakeLists.txt` | `kadoka_shogi_carbon_breathing` と `kadoka_carbon_breathing_test` の登録 |

## 主要な仕様（v1）

- 基準の升は先手側の視点で、3八銀・4七銀（銀）と4九金・5八金（金）を置く。後手は盤を180度回転して使う。
- 守備駒は玉から Chebyshev 距離2以内の金銀。玉に近い順に最大 `kMaxDefenders`（12枚）まで採用する。
- 最小カットは、守備駒の部分集合を全て調べて求める（守備駒が12枚以下なので小さい）。
- 冗長性は、守備駒を1枚取り除いても残りが玉と繋がるか（繋がる割合）で求める。
- 崩れの危険は、未支持（隣接なし）か、攻撃されていて支持が1以下の守備駒の割合。
- Carbon State は、玉の有無、補助フラグ（破壊・放出・再構築・由来）、完成と危険、一致数の順に決める。Descendant は局面からは判定せず、呼び出し側のフラグで与える。
- 結合を続けてよいのは、玉があり、結合手数が上限未満で、完成済みで崩れの危険が無い時だけ。
- 反撃の候補（`counterattack_candidates`）は、攻撃されていない守備駒のうち、指定側が手番の局面で相手玉の隣接升へ動ける合法手を持つ駒を数える。同じ駒は1枚と数え、相手玉が無ければ0を返す。手番の違いは局面の手番の欄だけを書き換えて扱う。
- 受け方は、攻撃が無ければ結合を続けるか放出し、玉が攻撃されていれば崩れの危険で退避か攻め駒交換、崩れの危険があれば補強、資源不足なら放出、完成不能なら諦める。

## Engine adapter（v1）

- 根手ごとに、固定深さのminimaxを予算付きで評価する。葉の評価は `KingSafetyEvaluator` に、相手が玉か守備駒を攻めている時だけの守備加点を足す。
- 加点は `一致数 × bond_bias_cp` で、`bias_cap_cp` を上限にする。攻められていない時は0。これで、囲いを評価し続けて受けの手を選ぶことを防ぐ。
- 完了した根手の中から最良の手を返す。全根手が完了すれば `stop=complete`、途中で止まれば `stop=budget_exhausted`、1手も完了しなければ合法手の先頭を返して `stop=fallback`。
- 根の手には、資源配分の加減点（配分が許されない結合は減点、攻められた時の許される結合は上限つき加点）と、安全な時の転換の加点（`sublimation_cp`）を足す。詰みの評価には足さず、手は除外しない。
- `info` には state・diamond_affinity・bond_density・fracture_risk・attack_resources を付ける。
- 守備の加点は葉の評価に入る。詰みの評価（`kMateScore`）は加点より大きいので、詰みを優先する。非囲い手は hard prune しない。

## 完了条件の状態

| 完了条件 | 状態 | 内容と理由 |
| --- | --- | --- |
| Diamond Territory | 達成（規則） | 3つの型（ダイヤ・本美濃・左右反転）の一致と発展距離。手順違いの合流は駒の割り当てで扱う。学習した位置の埋め込みは未接続 |
| Carbon State | 達成 | 11状態。`CarbonTracker` が履歴から破壊・再構築・放出・由来を判定し、時系列を残す |
| Defense Bond Graph | 達成 | 既存の指標に、取り返し・退路・打ち込み補強の辺を追加 |
| Carbon Allocation | 達成（規則） | 価値式を Engine の根手へ接続。係数の学習は未実施 |
| partial/completion timing | 達成（規則） | `advise_timing` が発展距離と攻めの距離で継続・中断・中止を返す。学習は未接続 |
| Fracture Model | 達成（規則） | 相手の1手を走査して段階・切れる辺・危険点を返し、予測の的中を対局で数える。学習は未実施 |
| Recrystallization | 達成 | 4つの型の升・実現可否・費用・生存価値を求める |
| Sublimation/counterattack | 達成（規則） | 転換の手を判定し、根手の加点と対局の指標に使う |
| Anti-Diamond population | 達成（規則） | 9方針の1手読みの相手と、先後を入れ替える実行器。破壊直後の局面を返す。進化・学習は未実施 |
| Pure/Reference | 達成 | 4個体（1手読み）と Registry 登録用の情報 |
| #323 integration | 接続口のみ | `carbon_detail_json` まで。GUI の表示は #323 |
| #337/#338/かたいやつとのbenchmark | 接続口のみ | `run_benchmark_game` に相手の Engine を渡す。相手の実装が #337・#338 とかたいやつで未接続のため、実測はない |

## 設計判断（退けた案）

- 基準の升の置き方: Issue の文言（3八銀・4七銀・4九金・5八金）を先手の視点とし、後手は180度回転を採った。左右反転だけの案は、美濃の点対称を崩すので退けた。
- 守備駒の範囲: 玉から距離2以内に限った。盤上の全金銀を数える案は、遠い駒まで守備と見なすので退けた。
- 最小カット: 守備駒の部分集合の全探索を採った。頂点連結度の一般的な算法は、守備駒が少ない前提では必要ないので退けた。
- 加点の範囲: 攻撃された時だけに限った。常に加点する案は、攻められていない時の無限補強を生むので退けた。
- 結合の継続: 完成済みで崩れの危険が無い時は補強しない。完成を理由に補強し続ける案は、無限補強の禁止に反するので退けた。
- 解析の置き場所: 既存のモデルを変えず別ファイルにした。モデルへ追記する案は、確認済みの契約の差分が大きくなるので退けた。
- 発展距離: 駒の割り当ての全探索（Chebyshev 距離の和）にした。駒ごとの実際の利きで経路探索する案は、費用が大きいので退けた（近似 #339）。
- 攻撃の集団: 規則に基づく方針にした。学習した攻撃者を待つ案は、比較の土台が作れないので退けた。
- 探索は履歴を持たないため、結合手数は一致数で近似する（#339）。状態の中でも破壊などの履歴フラグは `info` に入らない。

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
| `sublimation_cp` | 30 | carbon_engine.hpp |
| 由来とみなす手数（`kDescendantPly`） | 60 | carbon_analysis.cpp |
| 攻撃方針の重み、駒を取られる損（200） | 各値 | carbon_population.cpp |
| 打ち切り手数（`max_plies`） | 256 | carbon_population.hpp |

## 検証

- `kadoka_carbon_breathing_test`（ctest）: 一致度（先後）、守備結合グラフの指標、Carbon State と崩れの予測、再結晶化、資源配分と無限補強の禁止、受け方の分岐、反撃の候補（手番の違い・相手玉の無い局面を含む）、Engine adapter（合法 fallback、完成形での全根手の評価、決定性、詰み、不正な設定）、Registry 登録
- `kadoka_carbon_analysis_test`（ctest）: 型と発展距離（先後）、辺、再結晶化、bucket、崩れの走査、時期、転換、追跡、詳細 JSON、参照個体と攻撃方針の合法手と登録、先後の対局、中断、詰み局面
- 未検証: 対局による強さの評価（ベンチマーク）と、学習による係数の調整
