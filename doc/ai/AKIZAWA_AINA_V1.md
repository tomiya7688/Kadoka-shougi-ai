# 隣の席の秋沢愛菜 v1

- 目的: 箱入り娘の玉の局所的な安全性と、逃走自由度・攻撃資源・手数の代償を分けて評価する囲いの公式AIの v1 仕様を示します。
- 状態: v1 実装（Issue #340）。完了条件は一部が達成、一部が未達です（後述の状態表）。
- 最終確認日: 2026-12-24

## 要約

秋沢愛菜は、箱入り娘の玉を「硬いが動けない」状態から切り離して評価する公式AIです。v1 では、Core の合法手と攻撃判定だけから箱の状態・逃げ道の数・2手以内の安全な逃走升・相手の圧力・守備駒の固定・攻撃資源を数え、駒得に足す箱の評価を作ります。根手は固定深さの minimax で選び、予算切れや評価が1つも終わらない時は合法手を返します。

v1 は次の範囲を実装します。

- 箱の評価（Box Territory）と箱の状態（Box State）。
- 逃走の数え方（Escape Graph の近似）。
- 圧力・守備駒の固定・攻撃資源の評価（Box Pressure、Defender Mobility、attack compatibility の一部）。
- 根手探索、合法fallback、Registry 個体の登録、単体テスト。

v1 は次を実装しません（後述の状態表の未達）。学習データ、子孫の棋譜、#323 の GUI 連携、#339 との比較。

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

v1 では `unboxing`・`escaped`・`reboxing`・`descendant` は作りません。これらは履歴が必要で、`search(position, limits)` は履歴を受け取らないためです（未達）。

## 評価

駒得（`MaterialEvaluator`）に箱の評価を足します。箱の評価は次の和で、絶対値は 300 以下に制限します。駒得より箱を優先させないためです。

- 局所安全性: 守備駒1枚につき加点（上限2枚）、箱の位置なら加点。
- 横からの圧力: 玉の8近傍の相手の利き1升につき減点。
- 逃げ道不足: 合法手で玉が動ける数が目標（3手）に足りない分の減点。玉が動けず圧力もある時は追加で大きく減点。
- 逃走の広さ: 2手以内に届く、相手の利きの無い升の数（上限あり）に応じて加点。
- 守備駒の固定: 合法手が1つも無い守備駒につき減点。
- 攻撃資源: 自陣の奥2段より前にある飛・角・銀・竜・馬につき加点（上限あり）。

すべての重みと上限は仮の値で、`#340` と同じ行に書いてあります。

## 探索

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
- 履歴を使う `UnboxValue` の完全な式: 2つの局面の特徴量を比べるには、相手番の局面で自分の合法手を数える必要があります。v1 では式を実装せず、箱の中の玉を動かす手かどうかを `unbox=1` として説明に出すだけにしました。

## 完了条件の状態

| 完了条件 | 状態 | 理由 |
| --- | --- | --- |
| Box Territory | 達成（v1） | 箱の位置・守備駒・攻撃資源の数え方を実装。学習型の類似度は未実装 |
| Box State | 達成（v1） | 1局面だけで決まる6状態を実装。履歴の状態は未実装 |
| Escape Graph | 部分 | 合法手の玉の手数と2手以内の安全升の数。graph 上の k手の安全升の数・bottleneck width・dead-end の判定・escape preparation cost は `escape_graph.hpp` の純粋関数として実装（盤面から graph を作る部分は #217 待ち）。dead-end 確率は未実装 |
| Box Pressure Model | 部分 | 玉の8近傍の利きと2升以内の相手駒。攻撃方向・犠牲の推定・詰みの確率は未実装 |
| Unboxing Decision | 部分 | 探索の評価で選ぶ。箱の中の玉を動かす手は説明に出す。UnboxValue の式は `unbox_value` として実装（項の値の求め方は仕様不足で未実装） |
| Defender Mobility | 部分 | 合法手が無い守備駒の数。DefenderLockCost の式は `defender_lock_cost` として実装（4つの項の求め方は仕様不足で未実装） |
| attack compatibility | 部分 | 自陣の奥2段より前の攻撃資源の数。急戦との組み合わせの学習は未実装 |
| Anti-Box population | 未達 | 対抗個体群（学習・探索の対戦）が必要。本リポジトリに該当の仕組みが無い（外部依存） |
| descendant dataset | 未達 | 棋譜の生成とデータセットの作成が必要。外部依存（学習データ方針） |
| Pure/Reference | 未達 | 4つの pure 参照（`pure_hakoiri_musume_book_v1` 等）は未作成。同じ予算の参照比較は未実施 |
| #323 integration | 未達 | GUI（#323）が無いため表示の連携は未実装（外部依存） |
| #339 castle specialist benchmark | 未達 | #339（炭素呼吸）の公式AIが本リポジトリに無いため比較できない（外部依存） |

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
- dead-end の確率: 対局や学習の結果が必要なため、この部品では決定的な判定だけにします（#340 の未達）。

## 判断の式（純粋関数）

依存する局面や探索が無い部品として、次の式を `decision_terms.hpp` に実装します。

- `unbox_value(UnboxTerms)`: UnboxValue = SurvivalGain + EscapeVolumeGain + DefenderActivation + CounterattackGain - ImmediateSafetyLoss - TempoCost。項の値は呼び出し側が与えます。
- `defender_lock_cost(DefenderLockTerms)`: DefenderLockCost = lost_attack_options + lost_redeployment + congestion + future_escape_obstruction。負の入力は0として数えます。

仕様不足（#340）のため、次は未実装です。

- 各項の値を局面から求める方法（2つの局面の比較、相手番の合法手の数え方）。
- `unboxing`・`escaped`・`reboxing`・`descendant` の状態遷移（履歴の入力の形と判定条件）。
- bottleneck width・dead-end 確率・escape preparation cost の定義。
- Pure/Reference の4つの参照（内容と比較条件）。

## 検証

- 単体テスト `kadoka_akizawa_aina_test` は、箱の状態（boxed・packing・open_room・outside）、守備駒の数、評価の上限、探索の合法性・決定性・予算切れの fallback・seed、詰みの局面、不正な設定、Registry 登録、判断の式（UnboxValue・DefenderLockCost）、逃走 graph の数え方（k手の升の数・層の幅・dead-end・準備数・範囲外の開始升）を確認します。
- 仮の値は `#340` を同じ行に書いています。
