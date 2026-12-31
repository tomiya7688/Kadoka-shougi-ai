# ダイナミックマシン v1

- 目的: 合法手の中から、着手前後の盤面状態変化量（BoardDelta）が最大の手を選ぶ公式AIの v1 仕様と、現時点の実装範囲を定めます。
- 状態: v1 仕様（部分実装）。実装済みと未実装の内訳は「完了条件の状態」に書きます。
- 最終確認日: 2026-12-31

## 要約

ダイナミックマシンは、局面 `s` から合法手 `a` を指した後の局面 `s'` について、盤面の変化量 `BoardDelta(s, s')` を計算し、最大の手を選びます。変化量は、占有・材料・利き・擬似合法手数・合法手数・接触グラフ・構造・脅威・玉の安全度・成りの10成分を、それぞれ固定のスケールで割って重み付きで足したものです。成分の差は絶対値で測るため、局面が良くなるか悪くなるかは問わず、変化の大きさだけを見ます。

v1 では、1手先読みの公式Pure（`pure_dynamic_position_v1`）、強さガード変種、研究 preset（利きだけ・接触グラフだけ・潜在距離）、2手先読みの `pure_dynamic_cascade_v1`、成分を選ぶ部品、表示用の JSON を実装しています。学習済み埋め込み、強い評価器、画面、登録簿との接続は未接続です（#505、#208・#210、#323、#317）。

仮の値（成分のスケール `kComponentScales`、高遷移のしきい値 `kHighTransitionThreshold`、強さガードの許容差）は、実測後に決めます。この文書の数値は、実装時点の仮の値です。

## 対象読者と使い方

ダイナミックマシンの評価器と選択器を使う、または拡張する C++ 開発者向けの仕様です。評価器 `BoardDeltaEvaluator` は局面の特徴量を比べて `DynamicSignature`（成分内訳つきの変化量）を返します。選択器 `DynamicMachine` は `Engine` の実装として `search` を提供します。成分の追加や重みの変更は、この文書の成分表と既定値の表を同じ作業で更新してください。

## 境界

- 対象: 盤面（占有）、持駒、利き、擬似合法手数、合法手数、接触グラフ、構造、脅威、玉の安全度、成り。
- 依存: `kadoka_shogi_core`（局面・合法手・攻撃判定・`Engine`）と `kadoka_shogi_mei_core`（PromotionDelta）。
- 配置: 実装は `tools/dynamic_machine/`（`include/kadoka/dynamic_machine/` と `src/`）、テストは `tests/dynamic_machine_test.cpp`、CMake の対象は `kadoka_shogi_dynamic_machine` と `dynamic_machine_test` です。
- 対象外: 潜在空間の埋め込みモデル、UI（#323）、データセット生成の本体、勝率や棋力の比較（#428 の採用条件で別に扱います）。

## 入力（Core からの adapter）

Core の `Position` から BoardDelta の入力を作る処理は、`extract_features(const Position&)` と `BoardDeltaEvaluator::evaluate(const Position&, const Position&)` です。前者は局面から両色分の特徴量（`PositionFeatures`）を作り、後者は2局面の差を計算します。テスト `adapter_matches_feature_path` で、両者の結果が一致することを確かめます。

対局の履歴（`SearchRequest` の `history`）と、千日手や入玉宣言などの終局判定は、この評価では使いません。履歴つきの入力は #217 の完了後に接続します（#217）。

## 完了条件の状態

Issue #359 本文の完了条件（20項目）ごとの状態です。達成は、Issue の定義どおりに実装し、テストの対象にしたものです。簡略化した項目は「部分」と書きます。

| 完了条件 | 状態 | 根拠（実装箇所） | 理由・後続 |
| --- | --- | --- | --- |
| BoardDelta definition | 達成 | `DeltaComponent`（10成分）と `BoardDeltaEvaluator` | 重み付き L1 が公式です。L2 は比較用です。 |
| component normalization | 達成 | `kComponentScales`、`raw / scale` | 尺度は仮の値です（#359）。 |
| PiecePlacementDelta | 達成 | 占有が変わった升数 | 移動距離は使いません。 |
| MaterialStateDelta | 達成 | 盤上と持駒の駒価値の差の絶対値 | 駒価値は仮の値です（#359）。 |
| ControlMapDelta | 達成 | 81升×2色の利きの有無の変化数 | 利きの数は使いません。 |
| MobilityDelta | 達成 | 両色の擬似合法手数の差 |   |
| ContactGraphDelta | 達成 | `relations.cpp` の攻撃・防御・pin・skewer・開き・交換・玉への接触の辺の対称差 | 下の「関係の要素」を参照。 |
| StructureDelta | 達成 | 歩形・囲い・前方の歩・開いた筋と斜め・ブロックの対称差 | 守りの連結は接触グラフの防御の辺で数えます。 |
| ThreatMapDelta | 達成 | 王手・詰み・駒取り・成り・戦術目標の対称差 | 移動した脅威は消失と出現の両方を数えます。 |
| KingSafetyDelta | 達成 | 玉の危険度・守り駒数・逃げ場の数の差の絶対値 | 両色の絶対値です（自玉を危険にする手も大きくなります）。 |
| PromotionDelta reuse | 達成 | `evaluate_move` が `kadoka::mei::promotion_delta_features` を使う | PromotedActivity は使いません（下の「成りの再利用」）。 |
| DynamicSignature | 達成 | `DynamicSignature` | 成分内訳と `promotion_activity` を保存します。 |
| 1-ply official selector | 達成 | `DynamicMachine::choose` | 同点は手の鍵が小さい方です。 |
| strength-guard variant | 達成 | `strength_guard_epsilon` と `guard_evaluator` | 強い評価器の接続は未接続で、未指定なら材料差で代用します（#208・#210）。 |
| latent-distance research preset | 達成 | `pure_latent_state_delta_v1` と `latent_encoder` | 学習済み埋め込みモデルの接続は未接続です（#505・#359）。 |
| multi-ply Dynamic Cascade | 達成 | `pure_dynamic_cascade_v1` | 応手は BoardDelta 最大の手と仮定します。 |
| dataset tags | 達成 | `dataset_tags`、`transition_tags`、`DynamicChoice::tags` | データセット生成への書き出しは未接続です（#359）。 |
| Pure/Reference | 達成 | `reference_options`（6識別名） | latent は埋め込みの注入が必要です。 |
| #323 visualization | 部分 | `detail_report_json`（`detail_report.hpp`） | 表示データまでを作ります。画面の描画は未接続です（#323）。 |
| AI creation component | 達成 | `options_from_components`、`Engine` 実装 | 登録簿への登録は未接続です（#317）。 |

集計: 達成 19項目、部分 1項目（#323 の画面）、未実装 0項目です。固定条件での対局と固有目的の改善の実測は未実施です（#428）。

## Pure/Reference の識別名

Issue #359 の一覧にある6識別名を `kReferenceNames` に定めます。順序は次のとおりです。

| 定数                           | 識別名                           | 実装           |
| ---------------------------- | ----------------------------- | ------------ |
| `kPureBoardStateDeltaName`   | `pure_board_state_delta_v1`   | 実装済み         |
| `kPureControlMapDeltaName`   | `pure_control_map_delta_v1`   | 実装済み         |
| `kPureContactGraphDeltaName` | `pure_contact_graph_delta_v1` | 実装済み         |
| `kPureName`                  | `pure_dynamic_position_v1`    | 公式Pure（実装済み） |
| `kPureLatentStateDeltaName`  | `pure_latent_state_delta_v1`  | 実装済み（埋め込みは注入） |
| `kPureDynamicCascadeName`    | `pure_dynamic_cascade_v1`     | 実装済み         |

強さガード変種の `pure_dynamic_position_guard_v1`（`kStrengthGuardName`）は、Issue の一覧にない別の識別子です。公式Pureと別の識別子として扱います。テスト `reference_names` は、6識別名の順序と重複の無さを確かめます。

`reference_options(識別名)` が、識別名ごとの設定を作ります。Issue は識別名だけを列挙しているため、中身は次のように定めました。

| 識別名                           | 有効な成分（重み1.0、他は0） | 手数  |
| ----------------------------- | ---------------- | --- |
| `pure_dynamic_position_v1`    | 全10成分            | 1   |
| `pure_board_state_delta_v1`   | 占有・材料・成り         | 1   |
| `pure_control_map_delta_v1`   | 利き               | 1   |
| `pure_contact_graph_delta_v1` | 接触グラフ            | 1   |
| `pure_latent_state_delta_v1`  | 順位は潜在距離          | 1   |
| `pure_dynamic_cascade_v1`     | 全10成分            | 2   |

識別名と手数が合わない設定、実装の無い識別名、公式以外の識別名への強さガードの指定は、`std::invalid_argument` で拒否します。

- `pure_board_state_delta_v1` は、利きや手数などの派生値を使わず、盤上と持駒の状態だけを測ります。公式Pureの別名にする案は、比較対象として区別できないため退けました。
- 合法手が複数あり全成分の寄与が0の場合は、同点の規則で決まります（接触グラフだけの preset で起こりえます）。

### 多手先読みの応手

`DynamicCascade = immediate + gamma * reply_1 + gamma^2 * reply_2 + …` です。`reply_k` は、その局面で手番側が BoardDelta 最大の手（同点は手の鍵が小さい方）を指したときの変化量です。合法手が無ければ打ち切ります。計算量は、候補数×応手数×（手数−1）の程度です。時間の予算は未実装です（#505）。

- 採用: 応手側も BoardDelta を最大化すると仮定します。強い評価器に依存せず、結果が決定的で、固有目的と同じ基準です。
- 退けた案: 全応手の平均は、静かな応手で変化が薄まり、深さごとの候補数が指数的に増えるため退けました。
- 退けた案: 強い評価器の最善応手は、未接続の評価器（#208・#210）に依存するため今は使いません。

## BoardDelta の成分

成分の差は絶対値で測ります（方向を問いません）。

- PiecePlacement: 占有や駒種・色が変わった升の数です。
- Material: 両色の盤上と持駒の駒価値の差の絶対値です。玉は0です。
- Control: 81升×2色の利きの有無が変わった数です。
- Mobility・LegalMoveSet: 両色の擬似合法手数・合法手数の差の絶対値です。相手玉を取れる局面の合法手数は、玉取りを除いた擬似合法手数で近似します。
- Contact・Structure・Threat: 下の「関係の要素」の対称差（増えた数と減った数の合計）です。
- KingSafety: 色ごとの、周囲の危険度（敵の利きに入る周囲の升数と王手）・守り駒数・逃げ場の数の差の絶対値の合計です。
- Promotion: 成り駒数の差と、成る手では PromotionDelta の量です。

### 関係の要素

`extract_features` が色ごとに作り、`PositionFeatures::relations` に持ちます。手番を変えても同じ集合になります。

| 分類 | 要素 |
| --- | --- |
| 接触 | 攻撃、防御、pin（奥の敵駒の価値が高い）、skewer（手前の価値が高い）、開き（手前が味方駒）、交換（利きと受けがある敵駒の升）、敵玉とその周囲への利き |
| 構造 | 歩の位置、玉の周囲の味方駒（玉からの相対位置）、玉の前方3段3筋の歩、歩の無い筋、歩の無い長さ5以上の斜め、直前を敵駒にふさがれた歩 |
| 脅威 | 王手になる合法手、詰みになる合法手、敵の利きに入る非玉駒、成れる擬似合法手、戦術目標（受けが無い、またはより安い駒に狙われる駒） |

- 採用: 個数の差ではなく対称差にします。同じ数のまま移った関係も変化として数えるためです。個数の差は、入れ替わりが0になるため退けました。
- 開きの辺は「味方駒が1枚どけば届く」位置関係です。実際に開き王手が可能かは判定しません。
- 王手と詰みは、相手玉が既に王手の局面では数えません（手番として成立しないためです）。
- 尺度（Contact=80, Structure=40, Threat=40, KingSafety=36）は仮の値です（#359）。

### 成りの再利用

`evaluate_move` は、成る手で鳴（#357）の `promotion_delta_features` を求め、6項目の絶対値の合計を `kPromotionActivityScale`（40、仮の値 #359）で割って成り成分に足します。符号付きの `promotion_delta` は、利得と失う動きが打ち消すため退けました（方向を問わない方針）。`PromotedActivity` は入力の5項目を作る Core 側の関数が無いため使いません。2局面だけを渡す `evaluate` は手が分からないため、成り駒数の差だけです。

### 距離・部品・表示データ

- `DeltaDistance::WeightedL2` は `sqrt(Σ w·n²)` です。コサイン変化は差分ではなく2つの特徴量ベクトルが必要なため、`dynamic_distance.hpp` の関数だけです。
- `options_from_components(成分名, 距離)` は Issue の `BoardDeltaEvaluator` 部品です。識別名は `custom_dynamic_position_v1` です。
- `pure_latent_state_delta_v1` は、順位の値を `||z(s') − z(s)||` にします。`latent_encoder` が無いと構築できません。内訳の記録は BoardDelta のままです。
- `detail_report_json` は、候補の順位、成分内訳、着手前後の利き・接触・構造・脅威、玉の危険度、合法手数、潜在距離、Cascade の値を JSON にします。

## 既定値

仮の値は、実測後に決めます。実測の条件は、同一条件の未学習評価で固有目的が改善することです（Issue #428 の採用条件）。

- `kComponentScales`（PiecePlacement=81, Material=40, Control=162, Mobility=100, LegalMoveSet=100, Contact=80, Structure=40, Threat=40, KingSafety=36, Promotion=4）: 仮の値です。実測後に決めます（#359）。
- `BoardDeltaEvaluator` の既定の重み（`default_weights`）: 全成分1.0です。実測後に決めます（#359）。
- `kHighTransitionThreshold` = 1.0: 高遷移とみなす BoardDelta の仮のしきい値です。実測後に決めます（#359）。
- `dataset_tags` の支配的成分の閾値: 重み付き合計の0.5（コード内の定数で、設定にしていません）。
- 駒価値（`piece_value`）: 歩1、香3、桂3、銀5、金6、角8、飛10、成り駒（と・成香・成桂・成銀）6、馬10、竜12、玉0です。仮の値です（#359）。
- 多手先読みの割引率 `kDefaultCascadeGamma` = 0.5: 0以上1以下の仮の値です。Issue に値が無いため、`0.5` を選びました（#359）。割引和は `immediate + γ·r1 + γ²·r2 + …` で、γ が大きいほど先の応手を重く見ます。実測後に決めます。
- 距離の既定: 特徴量の距離は重み付き L1 を既定にします（Issue の「解釈可能な weighted L1 系を優先」に従います）。L2 とコサイン変化は比較候補として関数を用意します。
- コサイン変化量の端の扱い: 両方がゼロベクトルなら 0、片方だけがゼロベクトルなら 1（直交と同じ扱い）です（#359）。
- `DynamicMachineOptions::strength_guard_epsilon`: 既定は空（公式Pure）です。値を指定すると、0以上の有限値であることを検証します。許容差の値は実測後に決めます（#359）。
- 探索の既定: 深さ1です（`pure_dynamic_cascade_v1` は `kDefaultCascadeDepth` = 2、仮の値です #359）。`nodes` は変化量を計算した着手後局面の数（1手先読みでは候補数と同じ）で、根の特徴量は数えません。
- `score_cp` は着手後の材料差に100を掛けた値で、探索の評価値ではなく材料差ベースの値です（1駒を100cpとする換算は仮の値です）。USI の info へ接続する前に、値の意味と尺度を確認します（#359）。
- 合法手が無い局面: `search` は例外を送出せず、最善手を空にし `EngineAction::Resign` を返します（AlphaBeta が空の最善手を返し、USI で投了にするのと同じ扱いです）。`choose` は `std::invalid_argument` を送出します。
- 同点の処理: 手の鍵（移動元の有無・筋・段・行先・打つ駒・成り）が小さい方を選びます。手の鍵は正規化せず、移動元の有無・移動元の筋・段・行先の筋・段・打つ駒・成りの生の値を、この順に比べます。
- 重みの検証: 負または非有限の重みは `std::invalid_argument` で拒否します。

## テストと検証

テストは `tests/dynamic_machine_test.cpp` の30関数です。関係の要素は `relation_kinds` と `reachable_squares_match_attack`（Core の攻撃判定との一致）、成りの再利用は `promotion_reuse_and_tags`、部品・潜在距離・表示データは `components_latent_and_report` で確かめます。

1. `cmake --build build --target dynamic_machine_test`
2. `ctest --test-dir build -R dynamic_machine_test --output-on-failure`

## 退けた案

- `material_after` の視点を手番側（着手後の手番）に変える案は退けました。候補の比較とガードは着手した側の材料差で行うため、説明を着手した側（mover）に揃えました（#359）。
- 同点の鍵を正規化した手の順序（盤上の座標を変換した値）で比べる案は退けました。実装の鍵は生の値のままで、結果を変えないため説明を実装に合わせました（#359）。
- `search` で合法手の空判定だけを行い、`choose` で合法手を再生成する案は退けました。`search` で1回生成し、`choose_among` に渡して二重生成を避けます（#359）。
- 候補ごとの着手後特徴量を使い回す案は退けました。合法手数の成分は候補ごとの着手後局面で定まるため、結果が変わります（#359）。
- `with_side_to_move` の SFEN 往復をやめる案は、`board_delta.cpp` の別の関数の変更になるため今回の範囲外として退けました（#359）。
- 距離の既定を重み付き L2 にする案は退けました。Issue は解釈しやすい重み付き L1 系を優先するため、L1 を既定にします（#359）。
- 割引率を 1.0 にする案は退けました。1.0 では先の応手が即時と同じ重みになり、深さの増加で値が発散しやすいためです。0.5 は仮の値です（#359）。
- コサイン変化で片方だけゼロのときに例外にする案は退けました。ゼロ成分の成分値は起こりうるため、直交と同じ 1 として扱う方が比較を止めずに済みます（#359）。

## 未解決事項

- 接続: 学習済み埋め込み `z`（#505・#359）、強い評価器（#208・#210）、データセットへのタグの書き出し（#359）、画面の描画（#323）、登録簿（#317）、履歴と終局判定（#217）。
- 仮の値（尺度、しきい値、許容差、駒価値、割引率、深さ）は実測後に決めます（#359、#428）。
- 時間の予算は未実装です。関係の抽出は候補ごとに王手の確認を行うため、1手の計算量が増えます（#505）。
- 固定条件の対局と、固有目的の改善の実測は未実施です（#428）。

## 関連

- [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md): 評価関数を差し替える探索の仕様です（同じ `tree` 系の仕様）。
- [Pure Tree v1 永続形式](PURE_TREE_V1.md): 探索木の保存形式です。
- 目次: [doc/README.md](../../README.md)
- Issue #359（ダイナミックマシン）、#323（GUI）、#357（鳴）、#428（改善判定）、#217（Core）、#317（Registry）。

## 再監査（#505）: 固有目的に基づく理想完成形

- 対象: AI構築キュー 51 番「ダイナミックマシン」（[Issue #359](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/359)）。親は #205、関連は #206 #302 #317 #323 #325 #326 #16 です。
- 基準: 実装の容易さは設計の基準から外します。固有目的（盤面状態の変化量を最大にすること）に従う完成形を書き、実装順序は後の節に別記します。
- 状態: 監査の記録であり、実装や棋力の検証の完了を意味しません。全件監査は #505 で未完了です。

### 固有目的と非目標

- 目的関数: `selected = argmax_a BoardDelta(s, s')`。局面 `s` から手 `a` を指した後の `s'` について、変化量が最大の手を選びます。
- 変化は方向を問いません（`|x_after - x_before|`）。相手を悪くする変化も、自分を悪くする変化も、同じく大きな変化として扱います。
- 非目標: 最善手、最大駒得、最大攻撃、勝率の最大化。勝率は採用条件の判定にだけ使い、目的には入れません（#428）。

### 情報境界

- 入力: 局面（盤面、持駒、手番）と合法手。完成形では、履歴と終局判定（#217）も入力に含めます。
- 相手応手のモデルは、多手先読み（Dynamic Cascade）でだけ使います。モデルの定義は #505 で決めるまで未定です。1手先の公式 Pure は相手応手を使いません。
- 学習の情報は持たない公式 Pure と、学習済みの埋め込みを使う研究 preset を分けます。埋め込みの教師は、リーグ対局の自己データに限ります（D-46〜D-48）。

### 状態表現

局面の特徴量 `phi(s)` を、次の10成分で持ちます（Issue の定義に合わせます）。

- 駒の配置（盤上の占有、駒種、色、持駒）
- 材料（盤上と持駒の駒価値。駒価値の表は仮の値で、実測後に決めます）
- 利き（81升×2色）
- 機動力（両色の擬似合法手数の差）
- 合法手集合（両色の合法手数。手番の交代を、片側の正規化された比較で扱います）
- 接触のグラフ（攻撃、防御、pin、skewer、開き王手、交換関係、玉への接触）
- 構造（歩形、玉囲い、守りの連結、開いた筋、斜めの筋、ブロック）
- 脅威（王手、取られる脅威、詰みの脅威、成りの脅威、戦術目標）
- 玉の安全度（後述）
- 成り（#357 の PromotionDelta と PromotedActivity を再利用）

### BoardDelta と正規化（完成形）

- `BoardDelta = Σ_i w_i · |phi_i(s') − phi_i(s)| / scale_i`。各成分は、差の絶対値を固定の尺度で割ってから重みを掛けて足します。
- 尺度と重みは、実測で決めるまで仮の値です（#359）。仮の値は、この文書の既定値の表に限ります。
- 単一の成分（とくに材料）が全体を支配しないように、成分ごとの寄与を記録します（DynamicSignature）。
- 距離は、解釈しやすい重み付きの L1 を既定にします。L2、cosine、学習済み埋め込みの距離は比較の候補です。

### 成分の完成形の定義

成分の定義は、上の「BoardDelta の成分」と「関係の要素」で実装しました。監査時点の簡略版との差は解消しています。開き王手の成立判定、合法手集合の形の比較（現在は手数の差）、玉囲いの強さの点数化は、完成形の候補として #505 に残します。

### 選択と同点（完成形）

- 公式 Pure は1手先読みの argmax です。同点は、手の鍵（移動元・行先・打つ駒・成り）の順で決めます（決定的な規則）。
- 強さガード変種は、`argmax BoardDelta` を `Eval(a) >= BestEval − epsilon` の範囲で行います。ここでの `Eval` は強い評価器（#305 系）を使います。材料差で代用する現在の方式は、完成形ではありません（#505）。
- ガード変種は、公式 Pure と別の識別子で扱います（identity を分けます）。

### 多手先読み（Dynamic Cascade）と潜在距離

- 多手先読み: `DynamicCascade = immediate + γ·expected_reply + γ²·…`。相手応手のモデル、割引率 γ、深さ k は、#505 で決めるまで未定です。
- 潜在距離（研究 preset）: `LatentDelta = ||z(s') − z(s)||`。埋め込み `z` のモデルは、リーグ対局の自己データで学習する研究の項目です（#359、学習は #505 で定義）。

### 学習と教師

- 公式 Pure は学習しません。
- 研究 preset の埋め込みは、学習の対象として学習プロファイルを持ちます（学習の詳細は学習の設計書に従います。#505）。
- データ生成では、変化量の大きい局面（高遷移、構造の破れ、珍しい交換、急な機動力の変化、珍しい打ち、成り）をタグ付けして残します。外部棋譜を正解にしません（D-46、D-48）。

### 長期改善

- 本 AI は非学習型として、成分の定義と尺度の改善で強化します。改善の判定は #428 の採用条件に従い、同一条件の未学習評価で固有目的が改善することを確かめます。
- 変化量が大きいだけの手に偏らないように、成分ごとの寄与と、材料だけの支配を検査します（anti-trivialization）。

### 時間資源（D-52 に従う）

- 1手10秒、持ち時間5分の対局で、必ず合法手を返します。
- 1手先読みでは、候補ごとの着手後の特徴量（両色の合法手生成を含む）を作るため、候補数×合法手生成の計算量になります。完成形では、この計算に予算（時間・ノード）を設け、期限に達したら途中の最大の候補を返します（#505）。
- 多手先読みは予算を超えやすいため、期限内に終わらない場合は1手先読みの結果を使います。

### 失敗モード

- 材料への退化: 駒取りだけで変化量が大きくなる。成分の正規化と寄与の記録で検出します。
- 変化だけを追う: 自玉を危険にする手まで選ぶ。方向を問わない identity の一部であるため、玉の安全度の成分で大きさを記録し、評価で監視します。
- 静かな手の排除: 盤面が変わらない最善手を選ばない。これは固有目的どおりです。
- 計算量の爆発: 候補数×合法手生成が大きい。予算で止めます。

### 比較実験

- 比較対象: Uniform、Mobility-max、Material-max、強い評価器による最善手、強さガード変種。
- 指標: BoardDelta の分布、成分ごとの寄与、高遷移の割合、棋譜の多様性、計算時間、#428 の採用条件（同一条件の未学習評価）。

### 固有能力の採用条件

- 成分の寄与が1つに偏らないこと（材料が全体を支配しないこと）。
- 同じ局面の手番反転で変化量が増えないこと（テストで確かめます）。
- 高遷移の局面を、通常の選択より多く生成できること（データ生成としての価値）。
- 採用の閾値は、実測後に定めます（#359、#428）。

### Pure / Reference の扱い

- 公式 Pure: `pure_dynamic_position_v1`。
- 研究の識別名: `pure_board_state_delta_v1`、`pure_control_map_delta_v1`、`pure_contact_graph_delta_v1`、`pure_latent_state_delta_v1`、`pure_dynamic_cascade_v1`。`pure_latent_state_delta_v1` 以外は v1 で実装しました（上の「Pure/Reference の識別名」）。完成形の定義は #505 の後続です。
- 強さガード変種 `pure_dynamic_position_guard_v1` は、Issue の一覧にない別の識別子です。

### 未完了（#505 付き）

- 強い評価器との接続（ガード変種）: #208・#210、#505
- 潜在埋め込みの学習、相手応手モデルと割引率の実測: #505
- 時間の予算と期限: #505（TIME_CONTROL_V1 と照合）
- 合法手集合の形の比較: #505
- 履歴と終局判定: #217
- 登録簿と対局での比較: #317、#428
- 画面表示: #323
