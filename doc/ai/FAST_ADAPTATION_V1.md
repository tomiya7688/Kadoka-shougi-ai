# Fast Adaptation / Meta-learning v1（Issue #272）

## 要約

- 目的: 凍結した基礎モデルの出力に、少数の対局結果だけで更新する小さな適応器を加え、大量の再学習なしで新しい相手・ルール variant へ適応する仕組みを提供します。
- 状態: 実装中（部分実装）。適応器の内側ループ（少数 episode の適応）と、Reptile 型の外側ループ（メタ初期値の学習）を実装しました。Mahjong の opponent adaptation と Tetris の rule variant への適用は未実装です（依存: #208 Game Adapter、#209 manifest、Mahjong・Tetris の対局 Adapter）。
- 最終確認日: 2026-12-24
- 親ページ: [設計書の目次](../README.md)
- 関連: #272（本件）、#205（親）、#211（共通 Trainer）、#213（Meta-selector）

## 背景と範囲

- 解決する問題: 相手や規則が変わるたびに基礎モデルを再学習すると時間がかかり、少数の対局から得た経験を使えません。
- 対象: 特徴量ベクトルと、凍結した基礎モデルの対数オッズを入力とする二値結果（勝ち・負け・引き分け）の適応。
- 対象外: ゲーム固有の特徴量の作り方、対局ループへの組み込み、Mahjong・Tetris の Adapter、将棋・チェス・オセロでの unknown opponent の評価。これらは依存先の実装後に扱います。

## 要件

- 利用者が達成すること: 基礎モデルを変えずに、少数の episode の結果から相手への予測を改善すること。
- 機能要件:
  - 適応器は基礎モデルの対数オッズに加算され、確率を返すこと。
  - 適応は凍結された基礎モデルを更新しないこと。
  - 少数 episode の結果だけで、同じ入力から同じ結果を返すこと。
  - 複数の task（相手・規則 variant）からメタ初期値を学び、新しい task で少数 episode の適応を速くすること。
- 品質要件・制約: 外部依存なし。乱数を使わず、同じ入力から同じ結果になること。
- 前提条件: 特徴量は有限値で、適応器と同じ次元であること。結果は [0,1] であること。

## 設計

- 構成要素と責務（実装: `tools/fast_adaptation/`）:
  - `Episode`: 特徴量、凍結された基礎モデルの対数オッズ、結果を持つ1局の記録。
  - `AdaptationConfig`: 内側ループの学習率・更新回数・初期値へ戻す係数。
  - `predict`: 対数オッズ（基礎 + 適応器と特徴量の内積）をシグモイドで確率にする。
  - `mean_log_loss`: 平均交差エントロピーを数値的に安定な式で求める評価指標。
  - `adapt`: メタ初期値から勾配降下で適応器を更新する内側ループ。損失は平均交差エントロピーに、初期値へ戻す項（係数 regularization）を足したもの。
  - `meta_train_reptile`: 各 task を adapt で適応させ、適応後の重みと初期値の差の平均へ meta_rate だけ近づける外側ループ（Reptile 型）。
  - `adaptation_gain`: 未見の評価用 episode で、零の適応器（基礎モデルのみ）に対する平均損失の改善量を返す（依存なしの評価の数値）。
  - `is_adaptation_improved`: 改善量が定めた最低改善量以上かを判定する純粋関数。
  - `evaluate_unseen_task`: 未見 task について、支援 episode で meta 初期値から適応し、別の評価用 episode で改善量と判定を返す純粋な手順（結果は `UnseenTaskResult`）。対局からの episode の作成（#208 依存）とは別に、評価の手順だけを先に提供します。
- データ形式・状態: 適応器は `std::vector<double>`。基礎モデルの出力と学習済みの値は変更しません。
- 入力・出力・エラー: 不正な入力（次元違い、非有限値、結果が [0,1] の外、学習率や係数が範囲外、空の task）は `std::invalid_argument` で拒否します。
- 権限・セキュリティ: 外部入力を扱わず、ファイルや通信を行いません。
- 代替案と採用理由:
  - MAML（二階微分または一次近似）: 外側の勾配を query 集合で求める必要があり、task の分割設計が要ります。今回は Reptile を採用し、外側の更新を初期値の平均移動だけで表しました。
  - 文脈エンコーダ・recurrent adaptation・adapter の生成（#273 の Hypernetwork）: 対局の系列を入力にする設計が必要で、Game Adapter（#208）の後に扱います。

### 学習率の安定条件と既定値

- 平均交差エントロピーの滑らかさの上界を L = 正則化係数 + 0.25 × 最大の特徴量の二乗ノルム とし、学習率 × L が2以下であることを要求します（勾配降下が発散しない十分条件）。違反は拒否します。
- 既定値: 学習率 0.1、更新回数 5、正則化係数 0.01。
  - 学習率 0.1 は、特徴量の二乗ノルムが8以下（各要素を [-1,1] に収めた8次元以下）なら安定条件を満たします。
  - 更新回数 5 は、テストで少数 episode の平均損失が step ごとに下がることを確認した回数です。
  - 正則化係数 0.01 は、少数 episode のぶれを抑える弱い値です。

## 動作フロー

```mermaid
flowchart LR
    Tasks["task 群（相手・規則 variant ごとの episode）"] --> Meta["meta_train_reptile（外側ループ）"]
    Meta -->|"task ごとに適応"| Adapt["adapt（内側ループ）"]
    Adapt -->|"適応後の重み"| Meta
    Meta -->|"学習したメタ初期値"| Init["新しい task の初期値"]
    Init --> Adapt2["adapt（少数 episode）"]
    Adapt2 --> Predict["predict（基礎の対数オッズ + 適応器）"]
```

- 図の意味: 矢印はデータの受け渡しです。外側ループは内側ループの結果だけを使い、基礎モデルには触れません。

## インターフェース

- 呼び出し元 / 呼び出し先: 呼び出し元は今後の対局・学習の Adapter です。呼び出し先はありません（標準ライブラリのみ）。
- API・イベント・永続化: `kadoka::adaptation::predict`、`mean_log_loss`、`adapt`、`meta_train_reptile`、構造体 `Episode`、`AdaptationConfig`。永続化は行いません（メタ初期値の保存は未実装。依存: #211 共通 Trainer）。
- 互換性: 新規の独立ライブラリ `kadoka_fast_adaptation` で、既存の API を変えません。

## 失敗時・運用

- 失敗パターン: 学習率が大きすぎると発散します。安定条件の検査で拒否し、学習率を下げる必要があると報告します。episode が無い場合は初期値をそのまま返します。
- ログ・監視: 本モジュールは出力を持ちません。呼び出し元が `mean_log_loss` を記録します。
- 移行・ロールバック: 既存の経路から呼ばれていないため、ライブラリを外すだけで戻せます。

## 検証

- 正常系: 零の適応器で確率0.5になること、寄与が対数オッズに加わること、ln2 の既知値、step を増やすと平均損失が下がること、同じ入力で同じ結果になること。
- 異常系: 空の episode 群、次元違い、結果が [0,1] の外、学習率0、負の正則化、安定条件違反、空の初期値、空の task、更新率の範囲外を拒否すること。
- 性能・セキュリティ: 外部入力を扱わないため、対象外です。
- 完了条件:
  - [x] 少数 episode の適応（`adapt`）で、平均損失が step ごとに下がる（テスト: `tests/kadoka_fast_adaptation_test.cpp` の `test_adapt_reduces_loss`）。
  - [x] 再学習なしの適応として、基礎モデルを変えずに適応器だけを更新する（設計: 基礎スコアは入力の値で、`adapt` は適応器だけを返す。テスト: `test_adapt_reduces_loss`）。
  - [x] 外側ループで学んだ初期値が、新しい task の少数 episode で零初期値より良く適応する（テスト: `test_reptile`）。
  - [ ] 未見 opponent・variant の評価への適用（判定の純粋関数 `adaptation_gain`・`is_adaptation_improved` と、評価手順 `evaluate_unseen_task` は実装済み（テスト: `test_unseen_task_evaluation`）。対局からの評価データの作成は未実装。依存: #208 Game Adapter）。
  - [ ] Mahjong の opponent adaptation への適用（未実装。依存: #208 Game Adapter、Mahjong の対局 Adapter）。
  - [ ] Tetris の rule または piece distribution variant への適用（未実装。依存: #208 Game Adapter、Tetris の Adapter）。
  - [ ] 将棋・チェス・オセロの unknown opponent への評価（未実装。依存: 対局の評価基盤と Game Adapter）。

## 仕様不足（#272）

- 未決の項目（推測で決めず、依存先の設計で決める）:
  - 最低改善量 `min_gain` の既定値: 未見の相手・規則 variant で「改善」と認める量が決まっていません。既定値は置かず、呼び出し元が指定します（依存: 評価基盤の設計、#272）。
  - 評価用 episode の作り方: 対局から support と query を分ける手順が未定です（依存: #208 Game Adapter、#272）。
  - メタ初期値の `meta_rate` と `outer_steps` の既定値: 学習の規模を決める情報がないため未定です（依存: #211 共通 Trainer、#272）。
  - メタ初期値の保存・読込: 形式と保存先が未定です（依存: #211 共通 Trainer、#209 manifest、#272）。
  - 引き分けの扱い: 結果を 0.5 とする案は採用しましたが、Mahjong の順位点や Tetris の得点を結果にする場合の変換規則が未定です（依存: #208、Mahjong・Tetris の Adapter、#272）。
  - 文脈エンコーダ・recurrent adaptation・hypernetwork: 系列入力の形式が未定です（依存: #208、#273、#272）。
- 対応: 上記が決まるまで、対応する完了条件は未チェックのままにします。

## 関連資料

- 実装: [`tools/fast_adaptation/include/kadoka/adaptation/fast_adaptation.hpp`](../../tools/fast_adaptation/include/kadoka/adaptation/fast_adaptation.hpp)、[`tools/fast_adaptation/src/fast_adaptation.cpp`](../../tools/fast_adaptation/src/fast_adaptation.cpp)
- テスト: [`tests/kadoka_fast_adaptation_test.cpp`](../../tests/kadoka_fast_adaptation_test.cpp)（CMake の `kadoka_fast_adaptation_test`）
- 関連: [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、[Issue カタログ（301〜252）](../ai_catalog/ISSUES_301-252.md)
