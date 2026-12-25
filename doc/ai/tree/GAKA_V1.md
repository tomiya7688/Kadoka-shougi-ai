# Gaka v1

- 目的: 将棋盤をキャンバスとして扱い、盤面を「良い絵」にする公式 AI「Gaka」（Issue #370）の第1版の仕様と実装範囲を定めます。
- 状態: v1 仕様（Gaka の第1版の完了条件のうち、描画・評価・選択・軌跡・telemetry・作品・ControlFieldArt・ガード preset・Registry 登録・benchmark の入口を実装済みです。残りは「未実装の完了条件」に書きます）
- 最終確認日: 2026-12-18

## 要約

Gaka は、盤面を `BoardArtRenderer` で決定的な 9x9 の画像表現（`ArtImage`）に変換し、`ArtEvaluator` でその絵の点数 `ArtScore` を求め、合法手の中から最も良い絵になる手を選びます。勝率や駒得は盤面評価の中心にしません。第1版では、描画契約（利きを使う ControlFieldArt を含む）、ルール基準の絵評価、Free Painting と Target Painting の 1 手選択、強さのガード（GAKA_PURE と GAKA_NEAR_EQUAL）、作品の意図、制作の進み（ArtProgress）、多手の軌跡探索、reward-hacking telemetry、作品 artifact、Registry（#317）への登録、benchmark の入口（Rating、OFF 比較、対照との比較）を実装します。GAKA_SURVIVAL、学習モデルの評価器、#323 の表示、AI Creation components、benchmark の残りは後続単位です。

## 関連

- Issue: [#370 Gaka](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/370)
- 関連 Issue: #205 #302 #317 #323 #16 #359 #360 #369（シーソー。左右対称は Gaka の特徴の一つに過ぎない）
- 実装: `tools/gaka/`（ライブラリ `kadoka_shogi_gaka`）、テスト: `tests/gaka_test.cpp`（`kadoka_gaka_test`）
- Core: `engine/include/kadoka/position.hpp`（盤面の読取り）、`engine/include/kadoka/attack.hpp`（利き）、`engine/include/kadoka/movegen.hpp`（合法手）
- 競技個体: `tools/kadoka_best/include/kadoka/best/participant_registry.hpp`（#317 の ParticipantRegistry）

## 中心の式

```
Image = BoardArtRenderer(s)                 （renderer_version と preset で決まる）
ArtScore(s) = ArtEvaluator(Image)           （evaluator_version と設定で決まる）
selected = argmax_a ArtScore(Apply(s, a))   （Free Painting）
selected = argmax_a Similarity(R(Apply(s, a)), T)   （Target Painting）
selected = argmax_{a in C} ArtScore(Apply(s, a)), C = {a : shogi(a) >= max shogi - epsilon}   （GAKA_NEAR_EQUAL）
```

合法手の制約は `generate_legal_moves` が保証します。

## Core との接続（#217 の境界）

- 描画は `render_board_art(const shogi::Position&, preset)` が `Position::at` で全81マスを読みます。`ControlFieldArt` は `is_square_attacked` で利きを読みます。盤面の型変換は行いません。
- #217 の境界アダプタ経由への置き換えは、作業場の文書で #217 の仕様を確認できなかったため後続単位です（#217 の仕様を確認してから接続します）。

## BoardArtRenderer 契約（board_art_renderer.hpp）

- 同じ局面と同じ版（`kBoardArtRendererVersion = 1`）と preset なら、同じ `ArtImage` になります。
- 画像は 9x9 固定です。各マスに `ink`（濃さ、[0,1]）と `tone`（手番の色調、+1 先手・-1 後手・0 無色）を持ちます。添字は `(rank-1)*9 + (file-1)` です。
- preset:
  - `LiteralShogiBoard`: 駒の種類（PieceType 値 / 14）を ink にし、手番を tone にします（駒文字に近い表現）。
  - `AbstractGeometry`: 駒の種類ごとの抽象重み（形の大きさの代用）を ink にします。tone は 0 です。
  - `OccupancyMap`: 駒の有無を ink にします。tone は 0 です。
  - `PieceWeightMap`: 抽象重みを ink にし、手番を tone にします。
  - `OwnershipContrast`: 駒の有無を ink にし、手番を tone にします。
  - `PromotionAccent`: 成駒を 1.0、非成駒を 0.5 の ink にし、手番を tone にします。
  - `ControlFieldArt`（`control_field_art_v1`）: 先手の利きがあると 0.5、後手の利きがあると 0.5 を ink に足します（両方なら 1.0）。tone は、先手の利きだけなら +1、後手の利きだけなら -1、それ以外は 0 です。駒の有無には依らず、利きの偏りを描きます。
- 駒文字そのものを使う preset と、抽象化した preset を分けています。

## ArtEvaluator 第1版（art_evaluator.hpp）

- 特徴（各 [0,1]）: `balance`（重心が中心に近い）、`negative_space`（空の割合。目標 0.5 からの近さに写す）、`contrast`（濃さの標準偏差の 2 倍）、`symmetry`（左右対称の度合い。重みは小さい）、`focal`（3x3 窓の最大質量の割合）、`rhythm`（段ごとの質量の均等さ）、`complexity`（濃さの段階数）。
- `ArtScore` は重みつき平均です。既定の重みは balance 0.20、negative_space 0.15、contrast 0.15、symmetry 0.05、focal 0.15、rhythm 0.10、complexity 0.20 です。
- 既定値は初期値です。Issue の「閾値は実測後に定義する」に従い、ベンチマークで見直します（設定化済み。既定値は変えません）。
- 空盤は点数 0 で `empty` を立てます。

## Free Painting と Target Painting（art_selector.hpp）

- Free: 合法手の手後の `ArtScore` が最大の手を選びます。
- Target: 手後の画像と目標画像 `T` の類似度（ink と tone の二乗平均根距離を 1 から引いたもの）が最大の手を選びます。目標は描画 preset と同じ空間の `ArtImage` です。
- 同点は先に生成された手を残します（決定的）。合法手が無い時は `move` を空にし、理由 `no_legal_moves` を返します。
- `ArtworkIntent` は一局の中で変えない作品の意図です。Free は目標を持たず、Target は目標画像と `target_id` が必須です。

## 強さのガード preset（art_guard.hpp）

- 公式 identity は Art-first です。ガードは比較用の preset として分けます。
- `GAKA_PURE`（`StrengthGuard::Pure`）: 将棋の値を使わず、Free Painting と同じ手を選びます。
- `GAKA_NEAR_EQUAL`（`StrengthGuard::NearEqual`）: 将棋の値（呼び出し側が渡す `ShogiValueFn`）の最大から epsilon 以内の手を候補 C にし、C の中で ArtScore が最大の手を選びます。将棋の値関数が無い時、epsilon が負または有限でない時、将棋の値が有限でない時は `invalid_argument` にします。
- `select_guarded_painting` は選んだ手と、ガードを通った候補数（`guard_candidates`）を返します。
- `GAKA_SURVIVAL` は Issue 本文に仕様が無いため未実装です（後続単位、Issue #370）。

## Registry 登録（gaka_participant.hpp、#317）

- `make_gaka_participant(preset, config, guard, epsilon)` は、family `gaka`、系統 `experimental`、層 `raw`、model `gaka_art_v1`（version 1）の `Participant` を作ります。
- 設定（描画の版と preset、ガード、epsilon、絵評価器の版と重み、余白目標）を `compute_config_hash` で正規化して `search_config_hash` にします。`Pure` の epsilon は 0 として扱うため、Pure の個体 ID は epsilon に依りません。
- `ParticipantRegistry::register_participant` で登録できます。同じ設定の重複登録は拒否されます。

## benchmark の入口（art_benchmark.hpp）

- `estimate_rating(outcomes, opponent_rating)`: 対局結果（Win・Draw・Loss）から Elo 式で Rating を推定します。得点率は `(得点 + 0.5) / (局数 + 1)` で 0 と 1 を避けます。結果が空の時は `invalid_argument` にします。
- `compare_on_off(on_scores, off_scores)`: 同じ局面の ON（Gaka の選択）と OFF（比較手）の ArtScore を対応づけて、平均・平均の差・勝ち数・同点数を返します。件数が違う、空、有限でない値は `invalid_argument` にします。
- `evaluate_against_control(position, preset, config, selection)`: 選んだ手の ArtScore を、合法手を一様に選ぶ対照（各手の ArtScore の平均）と比べ、利得（selected - control）を返します。
- ここでは入口だけを実装します。held-out ArtScore、人間の好み、trajectory diversity、特別 match（シーソー・ダイナミック・スタティック・Gaka 同士）、ArtScore × 強さの Pareto は後続単位です。

## ArtProgress（art_selector.hpp）

- `art_progress = ArtScore(after) - ArtScore(before)`。
- Target のときは `similarity_before`、`similarity_after`、`completion = similarity_after - similarity_before` を返します。

## ArtTrajectorySearch（art_trajectory_search.hpp）

- 自分は値を最大化し、相手は値を最小化して読みます（相手は絵を壊す側として読みます）。
- 末端の値は呼び出し側が渡す関数で求めます（Free は ArtScore、Target は類似度）。
- `depth` は自分の手を含む手数です。`depth = 1` は 1 手選択と一致します（テストで確認）。
- `node_limit` は概ねの節点上限です。予算切れなら末端の値で止め、停止理由 `node_limit` を返します。
- 同点は先の根の手を残します。

## reward-hacking telemetry（reward_hacking_telemetry.hpp）

- `RewardHackingMonitor` は作品の盤面を 1 手ごとに観測します。
- 検出:
  - `concentrated`: 3x3 窓に駒の質量が閾値（既定 0.9）以上集まる（全駒の一極集中）。
  - `too_empty`: 駒数が既定 7 未満（極端な空盤）。
  - `fixed_composition`: 直近 16 観測の中で、現在の観測より前に同じ構図が 3 回以上出た（同じ構図への固定。現在の観測は数えない）。
  - `mirror_only`: 左右対称の観測が 4 回以上続いた（対称の量産）。
- 構図のハッシュは FNV-1a で、処理系に依りません。
- 閾値は既定値のまま変えていません。

## 作品 artifact（artwork_artifact.hpp）

- `ArtworkRecorder` は `start`（初期盤面）、`record`（1 手後の盤面と進み）、`finish`（作品）の順に使います。
- `GakaArtwork` は metadata（game_id、renderer_version、preset、evaluator_version、mode、target_id、final_art_score、final_position、move_count）と、`art_progress_curve` と `progress_sfens`（初期・途中・最終の SFEN の列）を持ちます。
- `artwork_to_json` は JSON 文字列にします。有限でない数値は拒否します。

## 検証

- `kadoka_gaka_test`（102 件の検査）: 描画の決定性と tone、preset の識別子（ControlFieldArt を含む）、空盤と設定の検査、Free の総当たり最大との一致、Target の類似度 1、ArtProgress の差、軌跡探索の 1 手読みと予算、reward-hacking の検出、作品 JSON の内容、ガード preset の候補と入力検査、benchmark の入口（Rating・OFF 比較・対照）、Registry 登録と ID の安定性。
- 実行: `cmake --build <build> --target kadoka_gaka_test && <build>/kadoka_gaka_test`（終了コード 0 で成功）。

## 未実装の完了条件（Issue #370 の完了条件のうち、この版では実装しないもの）

- Pure/Reference の名前付き参照（`pure_board_art_renderer_v1` などの 5 件）: Gaka の個体は Registry に登録できます（#317）。名前付き参照の 5 件は、それぞれの参照実装を別単位で作ります（後続単位）。
- AI Creation components（BoardArtRenderer・ArtEvaluator・TargetImageEvaluator・ArtworkIntent・ArtTrajectorySearch の部品化）: 作品作成ツールとしての部品化は後続単位です。
- #323 の gallery と visualization、対局後の画像 export: 表示は #323 の実装に依るため後続単位です。
- benchmark の残り（held-out ArtScore、人間の好み、trajectory diversity、特別 match、ArtScore × 強さの Pareto）: 後続単位です（入口は実装済み）。
- 学習モデルの評価器（LearnedBoardEmbedding、image model based、embedding 類似度）: Issue 本文に学習の仕様（データ・目的関数・評価）が無いため、仕様を決めてから後続単位として実装します。
- GAKA_SURVIVAL（強さのガードの生存型）: Issue 本文に仕様が無いため後続単位です（Issue #370）。
- 評価器のアンサンブル、held-out 評価器、目標画像の rotation、人間の pairwise 好みモデル: 後続単位です。
- Core の境界アダプタ（#217）経由の接続: 上の「Core との接続」を参照してください（後続単位）。

## 仕様不足（#370）

- 完了条件の状態: 10 件（BoardArtRenderer 契約・abstract renderer・第1版 ArtEvaluator・Free/Target 選択・ArtworkIntent・ArtProgress・多手の ArtTrajectorySearch・reward-hacking telemetry・作品 artifact・Registry 登録）は実装済みです。残りは次のとおりです。
- Pure/Reference の 5 件（`pure_board_art_renderer_v1` ほか）: 依存: 仕様不足。各名前の参照実装が既存関数の別名か独立実装かを、#370 と #317 の本文で確定していません。
- AI Creation components（部品化の公開境界）: 依存: 仕様不足。どの型を外部に公開するかが #370 の本文で確定していません。
- #323 の gallery・visualization・画像 export: 依存: #323 の表示仕様。
- benchmark の special match（シーソー・ダイナミック・スタティック・Gaka 同士）: 依存: #369・#359・#360 の未実装部分。
- benchmark の held-out ArtScore・人間の好み・trajectory diversity・ArtScore × 強さの Pareto: 依存: 仕様不足。held-out の分割、好みの収集方法、多様性の指標、強さの指標が #370 の本文で確定していません。
- GAKA_SURVIVAL: 依存: 仕様不足。生存の定義とガードの閾値が Issue 本文に無いため、推測で値を置きません。
- 学習モデルの評価器（LearnedBoardEmbedding・image model based）: 依存: 仕様不足。学習データ・目的関数・評価方法が Issue 本文に無いため、推測で値を置きません。
- Core の境界アダプタ（#217）: 依存: #217 の仕様。作業場の文書で #217 の仕様を確認できていません。

## 設計上の判断

- 相手の手は絵の最小化として読みます。協力者としての読み（相手が絵を良くする想定）は、第1版では入れません。
- 空盤と点数 0 の扱い、同点の扱い、余白の目標値は、テストで固定しました。
- 特徴の重みと閾値は初期値です。Issue の採用条件（同一条件の未学習評価で固有目的が改善し、既存制約を満たすこと）に沿って、実測後に定義します。既存の重みと reward-hacking の閾値は変えていません。
- Registry の系統は `experimental` にしました。Issue は公式 AI と定めますが、本版では系統の決め方を確認していないため、系統の確定は #317 の決め事に従う後続単位です。
