# タダシサノウタ（合法性学習 v1）

- 状態: v1 実装（研究用。強さの評価ではなく、合法性の獲得を測る）
- 最終確認日: 2026-12-25
- 関連: [Issue #318](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/318)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)、[ISSUES_356-302 カタログ](../ai_catalog/ISSUES_356-302.md)

## 要約

タダシサノウタは、駒の動き・禁則・合法手生成の規則を教えずに、将棋で「何をしてよいか」を重みの内部へ獲得させる公式AIです。モデルは局面から行動（指し手）を提案し、環境（Core の合法手判定器）は合法なら +1、違法なら -1 の bit だけを返します。学習はこの bit だけで行い、勝敗・駒取り・王手・評価値は報酬に入りません。学習器は合法手の列や違法理由を受け取りません。提案は提案ヘッドの softmax からサンプルし、合法性は別の合法性ヘッドが予測します。League では、合法手で事前に mask しない Raw Legality 方式と、違法を記録して再提案し予算超過時だけ fallback する Safe Fallback 方式を分けて投入できます。

## 目的と非目標

- 目的: 合法/違法の二値フィードバックだけから、合法性を重みに獲得させ、その能力を未学習の局面で測ります。
- 非目標: 強さ（Elo）を成功条件にしません。学習器へ正解手（強いAIの手）を教師として渡しません。fallback で合法率を水増ししません。

## 境界（入力と教師）

| 区分        | 内容                                    | 扱い                            |
| --------- | ------------------------------------- | ----------------------------- |
| モデル入力（観測） | 升ごとの駒の色と駒種、持ち駒の枚数（0 から 4 で頭打ち）、手番     | Level 1 の object 表現。駒の動きは含まない |
| 行動語彙      | 始点（81升と打ち7種）、終点（81升）、成りの有無。計 14,256 語 | 行動の名前であり、意味は持たない              |
| 教師（学習信号）  | 環境の合法/違法の bit を ±1 にしたもの              | 唯一の学習信号                       |
| 環境の判定器    | Core の `generate_legal_moves`         | 環境側だけが読む。学習器へは bit だけを返す      |
| 禁止        | ルール記述、合法手の列、違法理由、勝敗、評価値、強い手の一致        | 学習・推論の入力に入れない                 |

`tadashi_official_manifest()`（`tools/tadashi/src/tadashi_engine.cpp`）が上の境界を機械可読な形で宣言します。

## 構成

コードは `tools/tadashi/` にあり、ライブラリ `kadoka_shogi_tadashi` と、テスト `tadashi_sanouta_test`、実験の `kadoka_tadashi_bench` を CMake で作ります。

| ファイル                                           | 責務                                                            |
| ---------------------------------------------- | ------------------------------------------------------------- |
| `include/kadoka/tadashi/legality_network.hpp`  | 行動語彙、観測の符号化、2頭ネットワーク、チェックポイント                                 |
| `include/kadoka/tadashi/feedback_training.hpp` | 段階の局面生成、環境の判定、報酬（合法性 bit のみ）、学習器                              |
| `include/kadoka/tadashi/benchmark.hpp`         | 合法性の precision・recall、手の種類別、校正（ECE）、反事実、規則被覆、棋譜の振る舞い指標        |
| `include/kadoka/tadashi/tadashi_engine.hpp`    | Raw Legality と Safe Fallback の Engine、Registry 登録、公式 manifest |
| `include/kadoka/tadashi/tadashi_league.hpp`    | Registry 登録と headless 対局の League 実行                           |

### ネットワーク

- 特徴量: 盤面・持ち駒・手番の one-hot（2,340 個）と、行動の始点・終点・成りの one-hot（171 個）。
- 隠れ層: `h = ReLU(b1 + Σ盤面行 + Σ行動行)`。幅は既定 64（#318 暫定値）。
- 2つのヘッド: 合法性 logit `zL = v_L·h + c_L`、提案の選好 logit `zP = v_P·h + c_P`。

### 学習（closed loop）

1. 局面を1つ取り、提案ヘッドの softmax から行動を1つ引きます（確率 `exploration_rate` は一様ランダムの探索。#318 暫定値）。
2. 環境が合法かを判定し、報酬 `legality_reward(legal)`（+1 または -1）を返します。
3. 合法性ヘッドは二値交差エントロピー（合法と違法の重み `legal_loss_weight` と `illegal_loss_weight` を付ける）で更新します。
4. 方策由来の提案は、報酬から移動平均（`baseline_rate`。#318 暫定値）を引いた値で REINFORCE により提案ヘッドを更新します。
5. 合法が出たら次の局面へ進みます。違法なら、局面ごとの提案数の上限（拒否予算 `max_proposals_per_position`。#318 暫定値）まで再提案します。上限を超えたら exhausted として数えます。

同じ seed と局面なら学習結果は完全に一致します（テストで確認）。

### 段階（curriculum）

段階は局面の分布だけを変えます。ルールの説明は与えません。

| 段階              | 局面の分布                       |
| --------------- | --------------------------- |
| Sparse          | 玉と少数の駒                      |
| SinglePiece     | 玉と1枚の駒                      |
| Capture         | 敵味方の駒が隣接する局面                |
| Promotion       | 敵陣の手前に成れる駒がある局面             |
| Drop            | 持ち駒がある局面                    |
| Check           | 駒が混む局面                      |
| PawnRestriction | 歩が多い局面                      |
| RareEdge        | 端の升の成駒や持ち駒                  |
| FullGame        | 開始局面から Core の合法手でランダムに指した局面 |

手続き的生成では、手番でない側の玉が取られる不正局面を捨てて作り直します（最大100回）。

## 評価

| 指標             | 定義                                                                                        | 実装                                                 |
| -------------- | ----------------------------------------------------------------------------------------- | -------------------------------------------------- |
| 合法性の precision | 合法と予測した手のうち実際に合法の割合                                                                       | `ConfusionCounts::precision`                       |
| 合法性の recall    | 実際に合法な手のうち合法と予測できた割合（広く合法を認識できるか）                                                         | `ConfusionCounts::recall`                          |
| 違法の棄却率         | 違法な手を違法と予測できた割合                                                                           | `ConfusionCounts::illegal_rejection`               |
| 手の種類別          | `board_move`、`promotion`、`drop_pawn`、`drop_pawn_nifu_file`、`drop_other`、`from_not_own` の別 | `action_category`（見た目による分類。違法の理由の証明ではない）           |
| 生の提案の合法率       | 提案ヘッドからサンプルした手のうち合法の割合（フォールバックを含まない）                                                      | `EvaluationReport::proposal_legality_rate`         |
| 校正             | 合法性の確率の10段階 ECE                                                                           | `EvaluationReport::expected_calibration_error`     |
| 反事実            | 手番側の歩を1枚足した対（盤上、または持ち駒）で、合法性が反転する手の正答率                                                    | `counterfactual_suite`、`counterfactual_hand_suite` |
| 規則被覆           | 成り、歩打ち、二歩候補、行き所のない駒の打ち候補の局面数                                                              | `rare_rule_coverage`                               |
| 振る舞い           | 手数、取る手、成る手、打つ手、玉を動かす手、繰り返し局面                                                              | `summarize_play`（観測専用。報酬にしない）                      |

分布は次のように分けます。学習に使う段階は `Sparse`、`SinglePiece`、`Capture`、`Promotion`、`Drop`、`PawnRestriction` で、学習に使わない `Check`、`RareEdge`、`FullGame` を OOD（手続き的分布）として評価します。

## League

| 方式             | 合法性の扱い                                          | 記録                           |
| -------------- | ----------------------------------------------- | ---------------------------- |
| `RawLegality`  | 提案を事前に mask しない。違法手もそのまま返し、League が違法出力として数える   | 提案数                          |
| `SafeFallback` | 違法なら retry_budget（#318 暫定値）まで再提案し、超えたら合法手の先頭を返す | 最初の提案の合法数、違法の提案数、fallback 件数 |

fallback は `EngineTelemetry::fallbacks` に別に記録し、合法率には入れません。`pure_legality_learning_v1` の Registry ID で個体を登録します（`make_tadashi_participant`）。個体 ID は方式・予算・seed・温度・ネットワークの指紋から作ります。

## チェックポイント

`LegalityNetwork::serialize` は、ヘッダ `TADASHI_LEGALITY_V1` と次元、続けて全パラメータを `%a`（16進浮動小数）で書きます。`deserialize` は次元と個数を検査し、壊れた入力を `std::invalid_argument` で拒否します。保存と読み戻しは完全に一致します（テストで確認）。

## 完了条件の状態（Issue #318）

| 完了条件                                  | 状態          | 根拠・残り                                                                       |
| ------------------------------------- | ----------- | --------------------------------------------------------------------------- |
| 公式AI manifest                         | 実装（コード内の宣言） | `tadashi_official_manifest`。JSON ファイルとしての公開は未実施                             |
| explicit rule feature なしの model input | 実装          | 観測は盤面・持ち駒・手番のみ。テストで特徴量の範囲を確認                                                |
| legal/illegal feedback training       | 実装          | `FeedbackTrainer::train`                                                    |
| self-generated candidate learning     | 実装          | 提案ヘッドの REINFORCE（方策由来の提案のみ更新）                                               |
| legal precision + recall benchmark    | 実装          | `evaluate_legality`。数値は下の実験結果                                               |
| rule 別 benchmark                      | 一部          | 手の種類別のみ。規則ごとの証明的な分類は未実施                                                     |
| counterfactual legality suite         | 一部          | 歩を盤上へ1枚足す編集と、持ち駒へ1枚足す編集（`counterfactual_hand_suite`）。駒の遮断除去、成り境界、玉位置の変更は未実施 |
| OOD/procedural suite                  | 一部          | 学習に使わない段階で評価。異常な駒割の生成は未実施                                                   |
| rare-rule coverage                    | 一部          | 4種（成り、歩打ち、二歩候補、行き所なし候補）のみ                                                   |
| raw legality League mode              | 実装          | `LegalityMode::RawLegality`、`run_tadashi_league`                            |
| safe fallback mode                    | 実装          | `LegalityMode::SafeFallback`、fallback は別記録                                  |
| raw proposal telemetry                | 一部          | 学習の提案は全件記録。RawLegality の合法判定は runtime の違法出力数に任せる                            |
| League 登録                             | 実装          | Registry 登録と headless 対局。ai_league の本番の参加者一覧への追加は未実施                        |
| emergent play metrics                 | 一部          | `summarize_play` を実装。ダッシュボードへの接続は未実施                                        |
| win/loss を core reward へ混ぜない保証        | 実装          | `legality_reward` は bool のみを受け取る。テストで確認                                     |
| pure_legality_learning_v1             | 実装          | Registry ID と Engine の名前                                                    |
| checkpoint/save/load                  | 実装          | テキスト形式。完全一致をテストで確認                                                          |

## 実験結果

`kadoka_tadashi_bench 32 60 "" 20 0.5`（隠れ層 32、1段階60局面、合法の損失重み 20、探索率 0.5。#318 暫定値）の結果です。

| 指標                                   | 値                                                  |
| ------------------------------------ | -------------------------------------------------- |
| 学習の提案数 / 合法 / 段階内で合法が出なかった局面数        | 1,439 / 3 / 1 段階あたり 57 から 60 件                     |
| 未学習の局面（96局面）の合法性: precision / recall | 0 / 0（合法と予測した手が無い）                                 |
| 未学習の局面の生の提案の合法率                      | 0.42%（1,920 回の提案）                                  |
| OOD（48局面）の生の提案の合法率                   | 0.42%（960 回の提案）                                    |
| 反事実（歩の追加、96対、反転 239 手）の正答率           | 0                                                  |
| 規則被覆（OOD 局面）                         | 4 種のうち 4 種に現れる（成り 21、二歩候補 8、歩打ち合法 6、行き所なし候補 12 局面） |

結論: 現在の予算（学習 360 局面）では、合法性ヘッドは「すべて違法」へ収束し、合法な手を再現できません。学習の信号は、ほぼ全件が違法の bit です。ECE が小さいのは、全件を違法と予測する結果による見かけの値です。精度と再現率を改善するには、学習局面数、探索の設計、損失重みの探索が必要です（未解決事項を参照）。`tadashi_sanouta_test` の「正答率が上がる」検査は、全件違法の予測でも満たされる弱い検査です。能力の証明には使えません。

## 検証

- `tadashi_sanouta_test`: 語彙の往復、観測の範囲、報酬の入力、開始局面の合法手数（30）、チェックポイントの往復と拒否、学習の決定性と feedback 限定、学習による正答率の向上、反事実と被覆、Engine の方式と記録、Registry と League、manifest と振る舞い指標。
- 実行: `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`ctest -R tadashi_sanouta_test`。

## 仕様不足（#318）

未実装の項目のうち、他の Issue の成果を待つ部分と、仕様が決まっていない部分を分けて残します。推測の値は置きません。

- 依存: 本番の AI Pool / League への常設投入は、League の参加者一覧を管理する Issue の完了後に行います（未特定の Issue 番号）。
- 依存: Pure / Reference 方針（#317）との接続は、#317 の決定後に行います。
- 依存: 公式 manifest の JSON 公開先は、配布場所（Registry）の Issue の決定後に行います。
- 仕様不足: 駒の遮断除去、成り境界、玉位置の変更の反事実は、編集後に不正局面となる場合（相手玉が取られる等）の扱いを決めてから実装します。現在は盤面を変えない持ち駒の編集のみ行います。
- 仕様不足: 規則別の証明的な分類（違法の理由ごとの分解）は、違法理由を Core から取り出す仕様が無いため未定です。違法理由を学習器や評価へ入れることは禁止です（#318）。
- 仕様不足: 学習の収束是正（学習局面数、経験の再利用、損失重み）の目標値は、実測の後に定義します（#318）。

## 未解決事項（主担当の判断が必要）

- 学習率、温度、探索率、拒否予算、retry_budget、隠れ層の幅は、すべて暫定値です（#318）。実測後に定義します。
- 合法性ヘッドが全件違法へ収束する問題（上の実験結果）の解決が最優先です。学習局面数の増加、合法例の再利用（経験の再生）、損失重みの探索を比べる実験が必要です（#318）。
- 規則別の証明的な分類（違法の理由ごとの分解）と、反事実の編集の種類の追加が必要です。
- 本番の AI Pool / League への常設投入と、Pure / Reference 方針（#317）との接続は未決です。
