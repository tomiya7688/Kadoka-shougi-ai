# 隣の席の秋沢愛菜 v1

- 目的: 箱入り娘の玉の局所的な安全性と、逃走自由度・攻撃資源・手数の代償を分けて評価する囲いの公式AIの v1 仕様を示します。
- 状態: v1 実装（Issue #340）。完了条件の部品は実装済みで、#339 の公式AIと #323 の GUI への接続だけが未接続です。
- 最終確認日: 2026-12-31

## 要約

秋沢愛菜は、箱入り娘の玉を「硬いが動けない」状態から切り離して評価する公式AIです。v1 では、Core の合法手と攻撃判定だけから箱の状態・逃げ道の数・2手以内の安全な逃走升・相手の圧力・守備駒の固定・攻撃資源を数え、駒得に足す箱の評価を作ります。根手は固定深さの minimax で選び、予算切れや評価が1つも終わらない時は合法手を返します。

v1 は、箱の評価と状態、逃走 graph、圧力、守備駒の固定、攻撃資源、箱を出る判断、Pure 参照と Anti-Box 対抗個体群、固定条件対局、子孫データの書き出し、表示用 JSON を持ちます。学習は使いません。重みと定義はすべて仮の値です（#340）。強さの改善は未測定です。

## 対象読者と使い方

囲いの評価を比べる開発者向けです。Engine は `kadoka::akizawa::AkizawaAinaEngine` で、Registry 登録は `make_akizawa_aina_participant()` を使います。

- `extract_box_features(position, legal_moves)`: 手番側の箱の特徴量と状態を得ます。
- `box_utility(features)`: 箱の評価を得ます。絶対値は 300 以下です。
- `akizawa_evaluate(position, legal_moves)`: 駒得と箱の評価の和を得ます。
- `AkizawaAinaEngine::search(position, limits)`: 根手を得ます。説明文に `box_state`、`roots`、`unbox`、`stop` を含みます。

## 境界

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| Core（`kadoka_shogi_core`） | 合法手・局面遷移・攻撃判定・終局 | 合法手と攻撃判定のみを使う。独自の合法手生成はしない |
| `MaterialEvaluator` | 駒得 | 駒得の基準として足す |
| `extract_box_features` | 箱の特徴量と状態 | 1局面だけから決める |
| `AkizawaAinaEngine` | 根手の探索 | 固定深さ minimax、ノードと時間の予算、合法fallback |
| `ParticipantRegistry` | 競技個体の登録 | `akizawa_aina` v1 |

## 箱の定義（仮の定義）

箱の位置は、先手の玉が 6八・7八・6九・7九、後手の玉が 4二・3二・4一・3一（点対称）にある状態です。筋と段の範囲は仮の定義で、対局試験で変える余地があります（#340）。守備駒は玉の8近傍にある金・銀です。

## 状態（Box State）

| 状態 | 判定（上から順） |
| --- | --- |
| `outside` / `open_room` | 箱の位置に無い。玉が自陣の奥2段にあれば open_room、そうでなければ outside |
| `packing` | 箱の位置にあり、守備駒が2枚未満 |
| `no_exit` | 箱の位置にあり、Core の合法手で玉が1手も動けない |
| `pressured` | 箱の位置にあり、玉の8近傍の2升以上に相手の利きがある |
| `sealed` | 箱の位置にあり、玉の合法手が1手以下 |
| `boxed` | 上のどれにも当たらない |

`unboxing`・`escaped`・`reboxing`・`descendant` は履歴が必要なため、後述の `classify_box_phase` で別に決めます。

## 評価

駒得（`MaterialEvaluator`）に箱の評価を足します。箱の評価は次の和で、絶対値は 300 以下に制限します。駒得より箱を優先させないためです。

- 局所安全性: 守備駒1枚につき加点（上限2枚）、箱の位置なら加点。
- 横からの圧力: 玉の8近傍の相手の利き1升につき減点。
- 逃げ道不足: 合法手で玉が動ける数が目標（3手）に足りない分の減点。玉が動けず圧力もある時は追加で大きく減点。
- 逃走の広さ: 2手以内に届く、相手の利きの無い升の数（上限あり）に応じて加点。
- 守備駒の固定: 合法手が1つも無い守備駒につき減点。
- 攻撃資源: 自陣の奥2段より前にある飛・角・銀・竜・馬につき加点（上限あり）。

攻撃資源との両立（`attack_compatibility`）を足し、DefenderLockCost を引いてから、合計を ±300 に制限します。

すべての重みと上限は仮の値で、`#340` と同じ行に書いてあります。

## 探索

- 箱が pressured・no_exit・sealed の時は、箱から玉を出す根手に UnboxValue（±100 に制限、仮の値 #340）を足します。
- 根手ごとに、固定深さ（既定 2）の minimax で評価します。αβ剪定はしません。
- ノード上限（既定 20000、仮の値 #340）と時間上限（`time_limit` が無い時の `default_time_ms`、既定 0 は制限なし）を超えたら、その根手の評価を捨てて止めます。
- 評価が終わった根手の最良を返します。同点は先に評価した手を採ります。評価の順番は seed で回転させます。
- 1手も終わらなければ、seed で選んだ合法手を返します（合法fallback）。
- 合法手が無い時は詰みの点を返し、手を捏造しません。
- 千日手は Core の判定に従い、この Engine では独自に判定しません。

## 退けた案

- 箱の完成を勝ちより優先する案: Issue の「箱は目的ではなく手段」に反するため退けました。箱の評価は上限つきで駒得の下に置きます。
- 玉の周囲の駒数だけを安全性とする案: Issue が明示的に禁じているため退けました。逃げ道と圧力を別に数えます。
- 非箱の手を枝刈りする案: Issue が禁じているため退けました。枝刈りはしません。
- 逃げ道を消す手を無条件に高く評価する案: 逃げ道は評価に負の項として入れ、無条件の加点にはしません。
- UnboxValue を全局面の根手へ足す案: 安全な局面まで箱を出る手へ偏るため、危険な状態に限りました。

## 完了条件の状態

| 完了条件 | 状態 | 実装 |
| --- | --- | --- |
| Box Territory | 達成 | `extract_box_features`、`box_utility`（学習型の類似度は非学習型のため対象外） |
| Box State | 達成 | `BoxState`（1局面）と `BoxPhase`（履歴） |
| Escape Graph | 達成 | `build_escape_graph` と `escape_graph.hpp`、`dead_end_probability` |
| Box Pressure Model | 達成 | `analyze_box_pressure`（詰み網は確率ではなく 0..100 の目安） |
| Unboxing Decision | 達成 | `unbox_terms` と `unbox_value`、Engine の根手へ反映 |
| Defender Mobility | 達成 | `defender_lock_terms` と `defender_lock_cost` |
| attack compatibility | 達成 | `attack_profile` と `attack_compatibility`（急戦の学習はしない） |
| Anti-Box population | 達成 | `kAntiBoxPolicies` の9方策 |
| descendant dataset | 達成（生成器） | `play_game` と `descendant_records`。大量の棋譜の生成は未実施（#340） |
| Pure/Reference | 達成 | `kPurePolicies` の4方策（1手読み、同じノード予算で比較） |
| #323 integration | 接続待ち | `box_detail_json` は実装済み。GUI の読み手は #323 |
| #339 castle specialist benchmark | 接続待ち | `run_box_benchmark` は相手の Engine を引数で受ける。#339 の公式AIを渡せば比較できる |

## 逃走 graph の純粋関数（依存なしの部品）

盤面に依存しない部品として `escape_graph.hpp` を置きます。入力は呼び出し側が作る `EscapeGraph`（升の種類 `EscapeNodeKind`、隣接一覧、玉の升）です。

- 升の種類: `Safe` は今いける安全な升、`Blocked` は1手の準備で開けられる一時的に塞がった升、`Closed` は開けられず通れない升。
- `k_step_escape_volume(graph, k)`: 玉から Safe 升だけを通って k 手以内に届く升の数。開始升は数えず、Blocked 升は通らない。
- `bottleneck_width(graph, k)`: 距離 1 から k までの各層の Safe 升の数の最小値。途中に空の層があれば 0。仮の定義（#340）。
- `is_dead_end(graph, k)`: k 手以内の Safe 升が 0 なら true。
- `escape_preparation_cost(graph, k)`: k 手以内に Safe 升へ届くまでに通る Blocked 升の最小数。準備手1回で1升開けると仮定する。届かなければ `std::nullopt`。

既定の手数の上限は `kEscapeHorizonDefault = 2`（仮の値 #340）です。範囲外の開始升と k が 0 以下の時は、数えずに 0 または `std::nullopt` を返します。

退けた案:
- 層の幅を「最も狭い層」ではなく「全層の合計」で定義する案: 合計は逃走の出口が途切れたことを表せないため退けました。最小の層なら途切れが 0 として出ます。
- Blocked 升を通れる Safe 升として数える案: 準備前に玉が動けない升を逃走升として数えると、硬いが詰みやすい局面を過大評価するため退けました。
- 1手で複数升を開ける準備の費用: 手の組み合わせが増え、仕様も無いため退けました。1手1升の仮定にします（#340）。
- dead-end の確率を対局や学習の結果から推定する案: 学習データが無いため退け、局面の構造から割合を求めます（後述）。

## 判断の式（純粋関数）

依存する局面や探索が無い部品として、次の式を `decision_terms.hpp` に実装します。

- `unbox_value(UnboxTerms)`: UnboxValue = SurvivalGain + EscapeVolumeGain + DefenderActivation + CounterattackGain - ImmediateSafetyLoss - TempoCost。項の値は呼び出し側が与えます。
- `defender_lock_cost(DefenderLockTerms)`: DefenderLockCost = lost_attack_options + lost_redeployment + congestion + future_escape_obstruction。負の入力は0として数えます。

## 局面からの解析（`box_analysis.hpp`）

Issue が定義していない項目は、次の仮の定義にします（#340）。

- 相手番の局面で自分の手を数える方法: SFEN の手番を置き換え、疑似合法手から玉を取る手と自玉が王手になる手を除きます。打ち歩詰めは区別しません。退けた案は、合法手生成をそのまま使う案（王手の局面で玉を取る手が出て例外になる）と、履歴の1手前を使う案（直後の局面を評価できない）です。
- 逃走 graph: 利きが無く自駒の無い升が Safe、利きが無く合法手でどける自駒の升が Blocked、他は Closed です。玉を盤に残して利きを調べるため、飛び駒の王手の背後の升は Safe になる近似です。
- dead-end の割合: 玉の隣の Safe 升のうち、その先に玉の隣でない Safe 升が無いものの割合です。
- 圧力: 玉の隣の利きを前・横・後ろに分け、隣へ動ける相手の駒数、守備駒を取る手と持ち駒の数、守備の過負荷を数えます。詰み網は重み和の目安で、攻めが無ければ 0 です。
- DefenderLockCost の4項: 前へ動けない金銀、手が1以下の金銀、玉の隣の自駒の2枚超、玉の隣の利きの無い金銀の数です。
- UnboxValue の6項: 指す前後の詰み網の目安、逃走升、動けない守備駒、攻撃資源、利き、守備駒の差と、1手分の固定費です。
- 履歴の状態: 箱に入った後に外へ出て箱の位置の隣なら unboxing、2升以上離れたら escaped、戻れば reboxing です。守備駒2枚を作った後に位置は箱のまま守備が崩れれば descendant です。

## 参照、対抗個体群、対局（`box_policies.hpp`、`box_match.hpp`）

- Pure 参照は、手順（7六歩・6八玉・7八玉・5八金・6八金）だけ、逃走 graph だけ、箱の位置と守備駒だけ、BoxUtility だけの4つです。
- Anti-Box は、逃げ道封鎖、詰み網、捨て駒、横攻め、玉頭・斜め、守備駒の固定、陽動、完成前の急襲、渋滞の9方策です。すべて1手読みで、詰ます手を優先します。探索型や学習型の対抗個体にする案は、同じ予算で比べにくく学習データも必要なため退けました。
- 対局は同一局面4回と手数上限を引き分けにします。連続王手の反則は区別しません（#340）。
- 子孫データは実際に指した手と結果を1行1局面の JSON にし、正解の手とは扱いません。区分は12種類で、履歴の状態を優先します。
- 接続部分: #339 は `run_box_benchmark` の `opponent` 引数、#323 は `box_detail_json` の戻り値です。

## 検証

- 単体テスト `kadoka_akizawa_aina_test` は、箱の状態（boxed・packing・open_room・outside）、守備駒の数、評価の上限、探索の合法性・決定性・予算切れの fallback・seed、詰みの局面、不正な設定、Registry 登録、判断の式（UnboxValue・DefenderLockCost）、逃走 graph の数え方（k手の升の数・層の幅・dead-end・準備数・範囲外の開始升）、局面からの解析、履歴の状態、全方策の合法性と登録、短い対局の指標とデータ、JSON を確認します。
- 仮の値は `#340` を同じ行に書いています。
