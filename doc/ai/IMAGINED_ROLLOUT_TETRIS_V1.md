# 想像ロールアウト（Tetris）v1

- 目的: Issue #226 の DreamerV3 型 World Model の研究枠について、Tetris を題材に、実際のシミュレータで進める real rollout と、学習した model で進める imagined rollout の費用を比べる土台を定めます。
- 状態: 一部実装（Tetris の盤面・7-bag・特徴量・real rollout の費用計測に加え、既知シミュレータを想像ロールアウトの動力学として渡す基準線（`simulator_dynamics`）を実装。想像ロールアウトの純粋な部品（割引収益・λ-return）は [世界モデルの想像ロールアウト](../training/WORLD_MODEL_IMAGINATION_V1.md) に実装済み。学習した model による想像と学習は未実装。依存: #221、#211、#208）
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連: #226（本件）、#205（手法カタログ）、#211（学習の共通 Trainer）、#221（MuZero 系の dynamics 分離）、#208（Game Adapter 契約）、#331（潜在 World Model の公式 AI）
- 実装: `tools/tetris_imagination/`（動力学の口は `tetris_dynamics.hpp`）、テスト `tests/tetris_imagination_test.cpp`（CMake の `kadoka_tetris_imagination_test`）

## 要約

> 要約: Tetris の盤面を、手（回転と列）を選んで hard drop で進める環境として作ります。実際のシミュレータで試した回数（費用）を数える real rollout を実装しました。既知のシミュレータは、想像ロールアウトの動力学の口（`(状態, 手) -> ModelTransition`）として使えます。学習した世界モデルで想像する部分は未実装です（依存: #221、#211）。Shougi など他のゲームは、この研究枠では優先度を低くします。

## Issue #226 の要求の書き移し

Issue の本文を、欠落なく書き移します（D-06）。

| Issue の要求 | 状態 | 場所・根拠 |
| --- | --- | --- |
| DreamerV3 は world model 内で未来を想像しながら policy と value を改善する（背景） | 方針として記録 | 本文の「背景」。出典は Issue に記載の arXiv:2301.04104。論文の内容は本設計では未確認のため、根拠に使いません（D-43） |
| Tetris を第一候補とする | 実装済み（環境） | `tools/tetris_imagination/`（`kadoka::tetris`） |
| 長期的な穴・高さ・将来 piece 列への価値学習を検証する | 特徴量は実装済み。学習は未実装（依存: #211） | 穴・高さ・凹凸は `extract_features`。将来 piece 列は `TetrisState::queue` |
| 既知の simulator があるため、real rollout と imagined rollout の費用対効果を比較する | real rollout の費用計測は実装済み。imagined rollout は未実装（依存: #221） | `run_real_rollout` の `real_steps` |
| 完了条件: 「real rollout vs imagined rollout の費用対効果を比較する」 | 未実装（依存: #221、#211） | 比較の実験には想像ロールアウトと学習が必要 |
| 完了条件: 「Shougi 等では優先度低めの研究枠とする」 | 本設計書に記録（対象外の明記） | 将棋への適用は本設計の対象外。優先度ラベルは Issue 側で管理します |

## 対象と範囲

- 対象: Tetris の盤面、7-bag の piece 列、手による進行、特徴量、評価式、real rollout の費用計測。
- 対象外: 想像ロールアウト、World Model の学習、価値関数の学習、将棋・他のゲームへの適用、GUI と公式 AI への登録。

## 環境の定義

- 盤面は幅10、高さ20です。行は `rows[y]` の bit `x` で表し、`y=0` が最下行です。
- piece は I・O・T・S・Z・J・L の7種です。7-bag で補充し、乱数は splitmix64 で作ります（同じ seed なら同じ piece 列）。
- 先読み（将来 piece 列）は `preview_count` で指定します。現在の piece は `queue[0]` です。
- 行動は「回転（0から3）と列」の手（`Placement`）です。左右移動と回転中の衝突は扱わず、回転後の形を上端に置いて真下へ落とします（hard drop）。
- 1手で埋まった行を消し、先読みを進めます。次の piece が出せなければ終局です。

## real rollout と費用

`run_real_rollout` は、各候補手を実際のシミュレータ（`apply_placement`）で試し、評価値が最も高い手を採用することを `depth` 回まで繰り返します。

- 費用は `real_steps` で数えます。候補の試行もシミュレータの呼び出しとして数えます。
- 同点は列挙順が先の手を選びます。同じ入力なら結果は決定的です。
- 開始盤面は変更しません。

## 特徴量と評価式

| 特徴量 | 意味 |
| --- | --- |
| aggregate_height | 各列の高さの合計 |
| max_height | 最も高い列の高さ |
| holes | 各列で、一番上の埋まったマスより下にある空マス |
| bumpiness | 隣り合う列の高さの差の絶対値の合計 |

評価値は、消した行数と特徴量の重み付き和です（既定値は `EvaluationWeights` に書きます）。

| 重み | 既定値 | 根拠 |
| --- | --- | --- |
| lines | 1.0 | 1行消去を基準の加点にする |
| aggregate_height | -0.5 | 高さは罰するが、穴より軽くする |
| holes | -1.0 | 穴を最も重く罰する |
| bumpiness | -0.2 | 凹凸は最も軽く罰する |

既定値は、罰の大小の順序だけを根拠に決めました。値の大きさは実験で確かめていません。学習で置き換える対象です（依存: #211）。

## 未実装（依存）

| 項目 | 依存先 | 理由 |
| --- | --- | --- |
| 学習した model による imagined rollout の Tetris への接続 | #221（representation・dynamics の分離） | 既知シミュレータの動力学（`simulator_dynamics`）と `imagine_rollout` は実装済み。学習した model の入出力と Tetris の状態表現の対応が未定 |
| 価値・方策の学習（穴・高さ・将来 piece 列を使う） | #211（共通 Trainer） | 学習の共通の仕組みが未実装 |
| real と imagined の費用対効果の比較実験 | 上の2つ | 比較には両方の rollout が必要 |
| 公式 AI・Preset への接続 | #208（Game Adapter）、#205（manifest） | Tetris を Preset として選べるようにする契約が未実装 |

## 仕様不足（#226）

Issue #226 の本文には次の点が書かれていません。推測では決めず、ここに残します。後続の Issue で決めてから、この節を更新します。

| 項目 | 不足している内容 | 現在の扱い |
| --- | --- | --- |
| 費用の単位 | 「費用対効果」の費用が、シミュレータ呼び出し回数・実時間・計算量のどれかが書かれていません | 暫定として `real_steps`（シミュレータ呼び出し回数）だけを数えます。実時間は測りません |
| 効果の指標 | 効果（消去行数・生存手数・評価値のどれか）と、差を有意とみなす基準がありません | 指標は未定です。比較の実験はしません |
| 環境の仕様 | 回転・左右移動・先読み数・終局条件・報酬が書かれていません | 回転後の形を上端に置いて hard drop する簡略化を採用し、先読みは `preview_count` で指定します |
| 評価式の重み | 穴・高さ・凹凸の重みの根拠がありません | 罰の大小の順序だけを根拠にした既定値です（値の大きさは未確認） |
| 学習の対象 | 価値学習の損失、データ量、学習の終了条件がありません | 未実装です（依存: #211） |
| 学習する model の入力 | 盤面と piece 列をどう符号化するかがありません | 未定です（依存: #221） |
| 比較対象の方策 | imagined rollout を使う方策（探索の深さ、候補手の数）がありません | real rollout の既定の方策（1手ずつの貪欲な選択）だけを実装しています |
| 論文の内容 | arXiv:2301.04104 の内容を、本設計では確認していません | 方針の出典として記録するだけで、根拠には使いません（D-43） |
| 優先度の範囲 | 「Shougi 等では優先度低め」の具体的な範囲がありません | 将棋への適用は対象外とします。優先度のラベルは Issue 側で管理します |

## 動力学の口（既知シミュレータ）

`simulator_dynamics` は、既知の Tetris シミュレータを `imagine_rollout` の動力学として渡す関数です（`kadoka::tetris`、`tetris_dynamics.hpp`）。学習した世界モデルと同じ口で比べられるように、基準線として使います。

| 項目 | 既定値 | 根拠・退けた案 |
| --- | --- | --- |
| 報酬 | 消した行数（1手の `lines_cleared`） | 環境の報酬をそのまま使う。退けた案: `EvaluationWeights` の加点を報酬にする。評価式は方策側の heuristic で、環境の報酬ではないため退けた |
| 継続確率 | 終局していなければ 1、終局したら 0 | 割引収益と λ-return は継続 0 で末端を切るため、終端を表す値として使える。退けた案: 終局に罰の報酬を与える。罰の大きさは環境の定義にないため退けた |
| 終局後の呼び出し | 報酬 0・継続 0・盤面不変の吸収状態 | `apply_placement` は終局後に拒否するため、`imagine_rollout` が終局後も呼んでも落ちないようにした。`imagine_rollout` は継続 0 で打ち切らない（既存の契約を変えない） |
| 合法でない手 | `apply_placement` の `std::invalid_argument` をそのまま送出 | 黙って無視すると、方策の誤りが費用や報酬に隠れるため |

## 検証

- 単体テスト: `kadoka_tetris_imagination_test` が、回転と置き方の数、落下先、行消去、特徴量、7-bag の決定性、終局、拒否される手、real rollout の決定性と費用を検証します。
- 単体テスト（動力学の口）: `test_simulator_dynamics` が、空盤面の報酬と継続、行消去の報酬、合法でない手の拒否、終局後の吸収、`imagine_rollout` への組込みを検証します。
- 実行: `cmake --build <build> --target kadoka_tetris_imagination_test` の後、テストバイナリを実行します。

## 関連資料

- 手法カタログと実装状況: [Issue カタログ（#226）](../ai_catalog/ISSUES_251-203.md)
- 実装: `tools/tetris_imagination/include/kadoka/tetris/tetris_state.hpp`、`tools/tetris_imagination/include/kadoka/tetris/tetris_rollout.hpp`
