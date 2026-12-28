# RandomAvoid（悪手回避付きランダム）v1

- 目的: 明らかな悪手を除いてから一様に抽選する RandomAvoid（R1）と、全合法手から一様に抽選する Uniform（R0）を、対戦データを生成する参加者の方式として定めます。
- 状態: 一部実装（R0〜R12・評価軸 variant・provenance・比較を実装。MINOR・ダッシュボード・学習器への接続は未接続）
- 最終確認日: 2026-12-28
- 親ページ: [悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)、[着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)
- 関連 Issue: #207（本体）、#206（手作りの評価器。評価軸 variant の特徴量に依存）

> **この文書は日本語正本（canonical document）です。**

## 要約

RandomAvoid は、局面の合法手ごとの悪さ（`badness`）を悪手評価器で求め、閾値以上の手を悪手として除外します。残った手から一様乱数で1手を選びます。全手が悪手なら、悪さが最小の手の集合（least-bad 集合）から一様に選びます。

- 評価器は `BadMoveEvaluator` を受け取ります。評価軸を変えるには評価器を差し替えます。
- 閾値は preset（loose・standard・strict）で選びます。
- 乱数は、参加者・対局・手数・部品の識別子から決まる seed で作ります。同じ入力なら同じ手を返します。
- 結果には、除外した手・候補・確率・seed・評価器名・乱数の版を含めます（provenance）。

## 判定の規則

- 手 `m` は、次の両方を満たすとき悪手として除外します。
  - `confidence(m) >= min_confidence`
  - `badness(m) >= unsafe_threshold`
- 信頼度が `min_confidence` 未満の手は悪さを判定できないため、除外しません。
- 候補 `C` は、合法手から悪手を除いた手を入力の順に並べたものです。
- `C` が空のとき（全手が悪手のとき）は、`C` を悪さが最小の手の集合にします。同じ悪さの手は全部候補に入ります（least-bad 集合）。
- 候補から選ぶ確率は、一様に `1 / |C|` です。

## preset（悪手回避の強度）

| preset     | unsafe_threshold | 意味                                      |
| ---------- | ---------------- | --------------------------------------- |
| `loose`    | 0.8              | 重大な悪手（悪さ 0.8 以上）だけ除く。回避は弱い              |
| `standard` | 0.5              | `SafetySelectionConfig` の既定値と同じ。回避は中くらい |
| `strict`   | 0.2              | 小さな悪さでも除く。回避は強い                         |

- `min_confidence` の既定値は 0 です。
- standard の 0.5 は既存の既定値に合わせました。loose と strict は、そこから対称に 0.3 ずつ離しています。
- 閾値の範囲は [0, 1] の有限値です。範囲外・非有限は `std::invalid_argument` にします。

## seed と再現性

- seed は次の順で混ぜて作ります。`global_seed` を混ぜ、`participant_id`・`game_id`・`ply`・`component_id` を順に加えて混ぜます。混ぜ方は splitmix64 です。
- 仕様の和（`global + participant + game + ply + component`）は、値の組み合わせで衝突します（例: participant 1・game 0 と participant 0・game 1）。そのため、各値を順に混ぜる方式にしました。
- 抽選ごとに乱数源を作るので、同じ入力なら前の呼び出しに関係なく同じ結果になります。
- 乱数の版は `mt19937_64_mod_v1` です。乱数を候補数で割った余りで添字を決めます。標準ライブラリの分布関数は実装ごとに結果が違うため使いません。

## 入出力

- 入力: 局面（変更しない）、合法手の列（重複なし）、`game_id`、`ply`、評価器、preset または閾値、`RandomSeedKey`。
- 出力: `RandomDecision`
  - `selected`: 選んだ手（合法手が無ければ `nullopt`）
  - `candidates`: 抽選の対象
  - `excluded`: 悪手として除外した手（Uniform では空）
  - `least_bad_fallback`: 全手が悪手だったかどうか
  - `probability`: 選んだ手の確率
  - `seed`、`evaluator_name`、`rng_version`
- 評価器が契約に反する結果を返したら、`validate_evaluation` の `std::invalid_argument` をそのまま返します。

## Random Family（R0〜R12）

設定は `RandomFamilyConfig`（schema は `kadoka.random_family.v1`）です。全項目を文字列の表へ保存し、表から復元できます。未知のキーと版違いは拒否します。

| 方式                   | 分布の作り方                                                                    |
| -------------------- | ------------------------------------------------------------------------- |
| uniform（R0）          | 全合法手に一様                                                                   |
| filtered_uniform（R1） | 悪さが threshold 未満の手に一様。全部が以上なら least-bad 集合                                |
| softmax（R2）          | `exp(eval / T)`。T が 0 なら最善手                                               |
| top_k（R3）            | 評価上位 k 手に一様。adaptive な k は未実装（#207）                                       |
| epsilon_greedy（R4）   | 確率 epsilon で一様、残りは最善手。対局数で指数減衰できる                                         |
| rank（R5）             | `exp(-lambda * 順位)`                                                       |
| confidence（R6）       | epsilon を `max(1 - confidence, 1 - 上位2手の差 / gap_scale, disagreement)` にする |
| phase（R7）            | 序盤・中盤・終盤で別の epsilon。逆の preset も設定で作れる                                     |
| search_budget（R8）    | 着手は最善手。思考量だけを下限と上限の間で抽選し、探索側が使う                                           |
| evaluator_mix（R9）    | 手ごとに Dirichlet(alpha) で評価軸の重みを抽選して softmax                                |
| persona（R10）         | 対局ごとに9つの棋風から1つを選んで softmax                                                |
| opening（R11）         | 抽選した手数未満は softmax、以後は最善手                                                  |
| branch（R12）          | 抽選した1手数だけ softmax、他は最善手                                                   |

- 強い方策の評価値は呼び出し側が `Candidate.eval` で与えます。無い場合は `default_candidates`（悪さの符号反転）を使います。filtered_uniform は、この規約（評価値は悪さの符号反転）を前提にします。
- 珍しさ（`rarity`）は棋譜の履歴を持つ呼び出し側が与えます。与えなければ rare_move は差が出ません。
- 数値の既定値と persona の重みは仮の値です（#207）。

## 評価軸 variant

| variant     | 悪さの定義                              |
| ----------- | ---------------------------------- |
| material    | 相手の1回の取りで失う駒の最大価値 / 10             |
| king_safety | 相手に1手詰めがあれば1、王手があれば0.5             |
| tactical    | 同じマスの取り返しと自分の取りを差し引いた損 / 10        |
| mobility    | 自分の擬似合法手が減った割合                     |
| balanced    | 上の順に重み 0.35・0.35・0.2・0.1（仮の値 #207） |

- balanced は重み付き平均を使います。案として「最大値」も比べましたが、Issue が固定重みの混合を求めるため平均にしました。ただし平均では詰まされる手が薄まるため、king の重みがある場合は1手詰めを許す手を1にします。
- 任意の重みは `WeightedVariantEvaluator` で作れます（RandomAvoid-Mix の拡張口）。重みそのものを保存し、hash だけにはしません。
- 特徴量の版は `random_avoid_features_v1` です。

## RandomnessBudget と provenance

- `RandomnessBudget` は、着手数、確率が割れた回数、最善手以外の回数、評価値の損の累積、エントロピー、greedy 方策からの KL（`-log p(最善手)`）を集計します。KL の向きを逆にすると無限大になるため、この向きにしました。
- `provenance_json` は1手を1行にします。設定、重みと hash、seed、候補と確率、抽選した付随値、指した手を保存します。指した手は教師ラベルではないため、`teacher_label` は null にして後の再解析に分けます。
- データ側は `source_family=random_exploration` で family の上限や重みを掛けます。生の棋譜は削除しません。

## 参加者と比較

- `register_variant_population` は、material・king_safety・tactical・balanced と3つの preset の12個体を `ParticipantRegistry` に登録します。family は `random_exploration` で、設定の hash が個体を区別します。
- `run_comparison` は、同じ相手・seed group・先手後手の条件で対局します。局面・手・序盤の多様性、相手の応手の多様性、早期崩壊、破局の手、所要時間を返します。
- `pareto_front` は、得点率と平均エントロピーの両方で他に劣らない個体を返します。Rating との接続はありません。
- `run_ablation` は、1個体を除いた棋譜との指標の差を返します。学習と評価は呼び出し側の関数が行います。
- コマンドは `kadoka_random_family_bench <seed数> <手数上限> [provenance の出力先]` です。

## 未接続（依存先）

- MINOR との比較: #351 の方策を `Policy` に渡す接続が未了です。
- ダッシュボード: #323 が `reports_json` を表示する接続が未了です。
- 学習 ablation: `run_ablation` に渡す学習器と、教師ラベルの再解析の接続が未了です。
- 対局基盤の実行系と Rating への組み込みは未接続です。

## 実装の場所

- `tools/random_avoid/include/kadoka/random_avoid/`（`random_avoid.hpp`・`variants.hpp`・`family.hpp`・`benchmark.hpp`）
- `tools/random_avoid/src/`、`tools/random_avoid/bench_main.cpp`
- `tests/random_avoid_test.cpp`、`tests/random_family_test.cpp`

## テスト

- `random_avoid_test` は次を確かめます。
  - preset の閾値と名前
  - seed が決定的で、各要素で変わること
  - Uniform の候補が全合法手で、同じ seed で同じ手になること
  - 閾値以上の手が除外され、確率が `1 / |C|` になること
  - 全手が悪手のとき least-bad 集合から選ぶこと（同点は全部候補）
  - 信頼度が足りない手は除外されないこと
  - 合法手が空のとき `nullopt` になること
  - 不正な設定と空の評価器が拒否されること
  - 駒損の参照評価器で平手の初形は悪手が無いこと
- `random_family_test` は、全方式の分布の合計と再現性、schema の往復と拒否、詰みの検出、12個体の登録、比較の再現性、provenance の項目、ablation を確かめます。
