# タダシサノウタ（合法性学習 v1）

- 状態: v1 実装（研究用。強さの評価ではなく、合法性の獲得を測る）
- 最終確認日: 2026-12-23
- 関連: [Issue #318](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/318)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)、[ISSUES_356-302 カタログ](../ai_catalog/ISSUES_356-302.md)

## 要約

タダシサノウタは、駒の動き・禁則・合法手生成の規則を教えずに、将棋で「何をしてよいか」を重みの内部へ獲得させる公式AIです。モデルは局面から行動（指し手）を提案し、環境（Core の合法手判定器）は合法なら +1、違法なら -1 の bit だけを返します。学習はこの bit だけで行い、勝敗・駒取り・王手・評価値は報酬に入りません。学習器は合法手の列や違法理由を受け取りません。提案は提案ヘッドの softmax からサンプルし、合法性は別の合法性ヘッドが予測します。League では、合法手で事前に mask しない Raw Legality 方式と、違法を記録して再提案し予算超過時だけ fallback する Safe Fallback 方式を分けて投入できます。

## 目的と非目標

- 目的: 合法/違法の二値フィードバックだけから、合法性を重みに獲得させ、その能力を未学習の局面で測ります。
- 非目標: 強さ（Elo）を成功条件にしません。学習器へ正解手（強いAIの手）を教師として渡しません。fallback で合法率を水増ししません。

## 境界（入力と教師）

| 区分 | 内容 | 扱い |
| --- | --- | --- |
| モデル入力（観測） | 升ごとの駒の色と駒種、持ち駒の枚数（0 から 4 で頭打ち）、手番 | Level 1 の object 表現。駒の動きは含まない |
| 行動語彙 | 始点（81升と打ち7種）、終点（81升）、成りの有無。計 14,256 語 | 行動の名前であり、意味は持たない |
| 教師（学習信号） | 環境の合法/違法の bit を ±1 にしたもの | 唯一の学習信号 |
| 環境の判定器 | Core の `generate_legal_moves` | 環境側だけが読む。学習器へは bit だけを返す |
| 禁止 | ルール記述、合法手の列、違法理由、勝敗、評価値、強い手の一致 | 学習・推論の入力に入れない |

`tadashi_official_manifest()`（`tools/tadashi/src/tadashi_engine.cpp`）が上の境界を機械可読な形で宣言します。

## 構成

コードは `tools/tadashi/` にあり、ライブラリ `kadoka_shogi_tadashi` と、テスト `tadashi_sanouta_test`、実験の `kadoka_tadashi_bench` を CMake で作ります。

| ファイル | 責務 |
| --- | --- |
| `include/kadoka/tadashi/legality_network.hpp` | 行動語彙、観測の符号化、2頭ネットワーク、チェックポイント |
| `include/kadoka/tadashi/feedback_training.hpp` | 段階の局面生成、環境の判定、報酬（合法性 bit のみ）、学習器 |
| `include/kadoka/tadashi/benchmark.hpp` | 合法性の precision・recall、手の種類別、校正（ECE）、反事実、規則被覆、棋譜の振る舞い指標 |
| `include/kadoka/tadashi/tadashi_engine.hpp` | Raw Legality と Safe Fallback の Engine、Registry 登録、公式 manifest |
| `include/kadoka/tadashi/tadashi_league.hpp` | Registry 登録と headless 対局の League 実行 |

### ネットワーク

- 特徴量: 盤面・持ち駒・手番の one-hot（2,340 個）と、行動の始点・終点・成りの one-hot（171 個）。
- 隠れ層: `h = ReLU(b1 + Σ盤面行 + Σ行動行)`。幅は既定 64（#318 既定値）。
- 2つのヘッド: 合法性 logit `zL = v_L·h + c_L`、提案の選好 logit `zP = v_P·h + c_P`。

### 学習（closed loop）

1. 局面を1つ取り、提案ヘッドの softmax から行動を1つ引きます（確率 `exploration_rate` は一様ランダムの探索。#318 既定値）。
2. 環境が合法かを判定し、報酬 `legality_reward(legal)`（+1 または -1）を返します。
3. 合法性ヘッドは二値交差エントロピー（合法と違法の重み `legal_loss_weight` と `illegal_loss_weight` を付ける）で更新します。
4. 方策由来の提案は、報酬から移動平均（`baseline_rate`。#318 既定値）を引いた値で REINFORCE により提案ヘッドを更新します。
5. 合法が出たら次の局面へ進みます。方策から引く提案は 1 局面で `policy_attempts_per_position` 回までです。違法なら、局面ごとの提案数の上限（拒否予算 `max_proposals_per_position`。#318 既定値）まで再提案します。上限を超えたら exhausted として数えます。

同じ seed と局面なら学習結果は完全に一致します（テストで確認）。

### 段階（curriculum）

段階は局面の分布だけを変えます。ルールの説明は与えません。

| 段階 | 局面の分布 |
| --- | --- |
| Sparse | 玉と少数の駒 |
| SinglePiece | 玉と1枚の駒 |
| Capture | 敵味方の駒が隣接する局面 |
| Promotion | 敵陣の手前に成れる駒がある局面 |
| Drop | 持ち駒がある局面 |
| Check | 駒が混む局面 |
| PawnRestriction | 歩が多い局面 |
| RareEdge | 端の升の成駒や持ち駒 |
| FullGame | 開始局面から Core の合法手でランダムに指した局面 |

手続き的生成では、手番でない側の玉が取られる不正局面を捨てて作り直します（最大100回）。

## 評価

| 指標 | 定義 | 実装 |
| --- | --- | --- |
| 合法性の precision | 合法と予測した手のうち実際に合法の割合 | `ConfusionCounts::precision` |
| 合法性の recall | 実際に合法な手のうち合法と予測できた割合（広く合法を認識できるか） | `ConfusionCounts::recall` |
| 違法の棄却率 | 違法な手を違法と予測できた割合 | `ConfusionCounts::illegal_rejection` |
| 手の種類別 | `board_move`、`promotion`、`drop_pawn`、`drop_pawn_nifu_file`、`drop_other`、`from_not_own` の別 | `action_category`（見た目による分類。違法の理由の証明ではない） |
| 生の提案の合法率 | 提案ヘッドからサンプルした手のうち合法の割合（フォールバックを含まない） | `EvaluationReport::proposal_legality_rate` |
| 校正 | 合法性の確率の10段階 ECE | `EvaluationReport::expected_calibration_error` |
| 反事実 | 手番側の歩を1枚足した対で、合法性が反転する手の正答率 | `counterfactual_suite` |
| 規則被覆 | 成り、歩打ち、二歩候補、行き所のない駒の打ち候補の局面数 | `rare_rule_coverage` |
| 振る舞い | 手数、取る手、成る手、打つ手、玉を動かす手、繰り返し局面 | `summarize_play`（観測専用。報酬にしない） |

分布は次のように分けます。学習に使う段階は `Sparse`、`SinglePiece`、`Capture`、`Promotion`、`Drop`、`PawnRestriction` で、学習に使わない `Check`、`RareEdge`、`FullGame` を OOD（手続き的分布）として評価します。

## League

| 方式 | 合法性の扱い | 記録 |
| --- | --- | --- |
| `RawLegality` | 提案を事前に mask しない。違法手もそのまま返し、League が違法出力として数える | 提案数 |
| `SafeFallback` | 違法なら retry_budget（#318 既定値）まで再提案し、超えたら合法手の先頭を返す | 最初の提案の合法数、違法の提案数、fallback 件数 |

fallback は `EngineTelemetry::fallbacks` に別に記録し、合法率には入れません。`pure_legality_learning_v1` の Registry ID で個体を登録します（`make_tadashi_participant`）。個体 ID は方式・予算・seed・温度・ネットワークの指紋から作ります。

## チェックポイント

`LegalityNetwork::serialize` は、ヘッダ `TADASHI_LEGALITY_V1` と次元、続けて全パラメータを `%a`（16進浮動小数）で書きます。`deserialize` は次元と個数を検査し、壊れた入力を `std::invalid_argument` で拒否します。保存と読み戻しは完全に一致します（テストで確認）。

## 完了条件の状態（Issue #318）

| 完了条件 | 状態 | 根拠・残り |
| --- | --- | --- |
| 公式AI manifest | 実装（コード内の宣言） | `tadashi_official_manifest`。JSON としての公開は未実装（依存: 公開先の決定。`official/` は制限ライセンスの領域のため置かない） |
| explicit rule feature なしの model input | 実装 | 観測は盤面・持ち駒・手番のみ。テストで特徴量の範囲を確認 |
| legal/illegal feedback training | 実装 | `FeedbackTrainer::train` |
| self-generated candidate learning | 実装 | 提案ヘッドの REINFORCE（方策由来の提案のみ更新） |
| legal precision + recall benchmark | 実装 | `evaluate_legality`。数値は下の実験結果 |
| rule 別 benchmark | 一部 | 手の種類別のみ。規則ごとの証明的な分類は未実装（依存: 違法理由を返す判定 API。Core の合法手生成は合法手の集合のみを返し、違法理由の API は確認できない） |
| counterfactual legality suite | 一部 | 歩を1枚足す編集のみ。駒の遮断除去、成り境界、玉位置の変更は未実装（依存: 局面の編集 I/F。Core の Position に編集 API は確認できず、SFEN での組み立てのみ） |
| OOD/procedural suite | 一部 | 学習に使わない段階で評価。異常な駒割の生成は未実装（依存: 駒割の分布の仕様。#318 に数値の定義が無い） |
| 探索の取消 | 未実装（依存: 停止要求を `SearchLimits` に足す I/F の決定。現在の Engine は `limits` を使わない） | 取消の試験は無し |
| 空候補・先後反転 | 実装 | `test_terminal_and_side_edge_cases`。合法手が無い局面は提案無しで記録し、手番の反転で観測が変わることを確認 |
| rare-rule coverage | 一部 | 4種（成り、歩打ち、二歩候補、行き所なし候補）のみ |
| raw legality League mode | 実装 | `LegalityMode::RawLegality`、`run_tadashi_league` |
| safe fallback mode | 実装 | `LegalityMode::SafeFallback`、fallback は別記録 |
| raw proposal telemetry | 一部 | 学習の提案は全件記録。RawLegality の合法判定は runtime の違法出力数に任せる |
| League 登録 | 実装 | Registry 登録と headless 対局。ai_league 本番の参加者一覧への追加は未実装（依存: 本番の参加者一覧と #317 の方針） |
| emergent play metrics | 一部 | `summarize_play` を実装。ダッシュボードへの接続は未実装（依存: 観測ダッシュボード） |
| win/loss を core reward へ混ぜない保証 | 実装 | `legality_reward` は bool のみを受け取る。テストで確認 |
| pure_legality_learning_v1 | 実装 | Registry ID と Engine の名前 |
| checkpoint/save/load | 実装 | テキスト形式。完全一致をテストで確認 |

## 実験結果

### 全件違法への収束の原因と是正（Issue #318）

是正前（`kadoka_tadashi_bench 32 60 "" 20 0.5` と `64 200`）は、precision と recall がともに 0、生の提案の合法率が 0.42% から 0.82% で、全件を違法と予測していました。原因を、実測で次のように切り分けました。

| 要因 | 計測 | 判定 |
| --- | --- | --- |
| 損失の重み | 合法の重みだけを 1 から 300 へ上げると、全件違法から全件合法（recall 1、precision 0.5%）へ反転するだけで区別は付かない | 単独の原因ではない |
| クラス不均衡 | 合法は全行動の約 0.4%。重み 1 では違法 bit が勾配をほぼ占める | 原因の一つ |
| 学習量 | 1段階 200 局面×4 提案では合法の例が 20 件未満。全ラベルを与える教師あり学習では同じ網で precision 0.63、recall 0.25 まで学習できた | 主因。信号の量が足りない |
| 経験の再利用 | 合法の例を再生すると、過学習して全件合法へ崩れた（重み 20 から 50、再生 1 から 4 回） | 悪化。既定は無効（`replay_capacity` = 0） |
| サンプリング | 提案を方策の softmax だけにすると 1 提案が高価で、予算が増やせない。一様探索で提案数を増やすと合法の例が増える | 原因の一つ |
| 報酬設計 | 方策提案の移動平均が -1 に張り付き、合法が稀なため advantage がほぼ 0 | 提案ヘッドが学習しにくい要因 |

是正の内容は次のとおりです。値はすべて #318 の既定値です。

| 項目 | 是正前 | 是正後 |
| --- | --- | --- |
| 合法性ヘッドの更新 | 毎提案で全パラメータを走査（密） | 関与した行だけを更新（疎。約 10 倍高速） |
| `max_proposals_per_position` | 4 | 500（#318） |
| `legal_loss_weight` | 1 | 50（#318） |
| `learning_rate` | 0.05 | 0.01（#318） |
| `exploration_rate` | 0.1 | 0.5（#318） |
| `policy_attempts_per_position`（新設） | なし | 2（#318）。方策の softmax は 1 局面で最大 2 回に抑え、残りを一様探索にする |

是正後（`kadoka_tadashi_bench 64 1000`、既定値）の結果です。

| 指標 | 是正前 | 是正後 |
| --- | --- | --- |
| 学習済み分布の未学習局面（1,506 局面）: precision / recall | 0 / 0 | 0.476 / 0.425 |
| 同: 違法の棄却率 | 1.0 | 0.998 |
| 同: 生の提案の合法率 | 0.42% から 0.82% | 8.3% |
| OOD（753 局面）: precision / recall | 0 / 0 | 0.025 / 0.002 |
| OOD: 生の提案の合法率 | 0.39% から 0.42% | 0.59% |
| 反事実（歩の追加）の正答率 | 0 | 0.004 |

是正後の残る欠陥: 盤上の手（`board_move`）と成りは学習済み分布でも recall が 0.00 から 0.001 で、学習できているのは主に打ちの手でした。OOD への汎化もほぼありませんでした。次節で盤面と行動の積の特徴量を入れて改善を計測します。

### 盤面と行動の積の特徴量（Issue #318）

原因は、盤面の特徴量と行動の one-hot を隠れ層で足すだけで、「始点の駒が何か」を行動と結び付ける項が無かったことです。盤上の手の合法性は始点の駒種と移動量・終点の占有の積で決まるため、加算だけでは表せません。`interaction_features` で次の6個の積を足しました（駒コードは色×14種と「駒なし」の29値、規則そのものは与えません）。

| 積 | 大きさ |
| --- | --- |
| 動く駒 × 終点の升 | 29×81 |
| 動く駒 × 成り | 29×2 |
| 動く駒 × 終点の駒 | 29×29 |
| 始点符号 × 終点の占有（空・手番側・相手） | 88×3 |
| 動く駒 × 移動量（筋・段の差 -8 から 8） | 29×17×17 |
| 動く駒 × 成り × 終点の段 | 29×2×9 |

打ちの動く駒は手番側の打ち駒種です。積の行の初期重みは 0（#318。未学習の出力を従来と同じに保つ）で、特徴量は 12,000 行あまり増えました（チェックポイントの特徴量数が変わるため、旧チェックポイントは読めません）。

計測（`kadoka_tadashi_bench 64 1000`、既定値、同一 seed）です。

| 指標 | 変更前 | 変更後 |
| --- | --- | --- |
| 学習済み分布: precision / recall | 0.476 / 0.425 | 0.321 / 0.683 |
| 同: 違法の棄却率 | 0.998 | 0.993 |
| 同: 生の提案の合法率 | 8.3% | 22.6% |
| 同 board_move: precision / recall / 棄却率 | 0.065 / 0.0013 / 0.999 | 0.077 / 0.392 / 0.733 |
| 同 promotion: recall | 0 | 0.0005 |
| OOD: precision / recall | 0.025 / 0.0018 | 0.071 / 0.095 |
| OOD: 生の提案の合法率 | 0.59% | 19.9% |
| OOD board_move: precision / recall | 0 / 0 | 0.061 / 0.113 |
| 反事実の正答率 | 0.004 | 0.074 |

盤上の手の recall は 0.001 から 0.39、OOD の recall は 0.002 から 0.095 に上がりました。一方で board_move の棄却率は 0.999 から 0.733 に下がり、precision は 0.08 と低いままです。成り（promotion）はほぼ改善せず、OOD の成り・二歩の筋・始点が自駒でない手は 0 のままです。成りは「終点の段 × 駒」の積だけでは足りず、成れる領域への入りと出（始点の段）の積が必要と考えられます。未解決事項に残します。

## 合法性の区別の下限（テスト）

`tadashi_sanouta_test` の `test_training_improves_legality` は、学習に使わない局面（6 段階、456 局面）で、次の下限を課します。全件違法（recall が 0）でも全件合法（棄却率が 0）でも通りません。

| 指標 | 下限 | 測定値（隠れ層 32、1,800 局面、一様探索） |
| --- | --- | --- |
| recall | 0.15 以上 | 0.53 |
| 違法の棄却率 | 0.90 以上 | 0.98 |
| precision | 合法の基準率の 10 倍以上 | 0.12（基準率 0.0045 の 27 倍） |

## 検証

- `tadashi_sanouta_test`: 語彙の往復、観測の範囲、報酬の入力、開始局面の合法手数（30）、チェックポイントの往復と拒否、学習の決定性と feedback 限定、学習後に合法と違法を区別できること（precision・recall・棄却率の下限）、反事実と被覆、Engine の方式と記録、Registry と League、manifest と振る舞い指標、空候補（合法手の無い局面）と先後反転（12 群）。
- 実行: `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`ctest -R tadashi_sanouta_test`。

## 未解決事項（主担当の判断が必要）

- 学習率、温度、探索率、拒否予算、retry_budget、隠れ層の幅は、すべて #318 の既定値です。実測後に定義します。
- 探索の取消は未実装です（依存: 停止要求を `SearchLimits` に足す I/F の決定）。同点の専用の試験も未実装です（合法手の先頭は配列順で決まります）。
- 盤面と行動の積の特徴量で盤上の手の recall（0.001 から 0.39）と OOD の recall（0.002 から 0.095）は改善しましたが、盤上の手の precision・棄却率、成り、二歩の筋、始点が自駒でない手が残ります。始点の段と終点の段の積など、成りの特徴量の検討が必要です（#318）。
- 規則別の証明的な分類（違法の理由ごとの分解）と、反事実の編集の種類の追加が必要です。
- 本番の AI Pool / League への常設投入と、Pure / Reference 方針（#317）との接続は未決です。
