# Neural Fictitious Self-Play（NFSP）の混合戦略学習 baseline（v1）

- 目的: 応答方策（best-response 学習）と平均戦略（historical average policy 学習）を分けて持ち、anticipatory mixing で混ぜる NFSP の中核を定めます。
- 状態: 一部実装（表形式の中核はテスト付き、CMake に登録済み。ニューラルネットワーク、ゲーム接続、強さと多様性の比較は未実装）
- 最終確認日: 2026-12-24
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)
- 関連: Issue #231（本体）、親 Issue #205、関連 Issue #211 #214
- 実装: `tools/nfsp/include/kadoka/nfsp/nfsp.hpp`、`tools/nfsp/src/nfsp.cpp`、テスト `tests/nfsp_test.cpp`（CTest 名 `nfsp_test`）

> **この文書は日本語正本（canonical document）です。**

## 要約

NFSP は、強化学習で「その時点の最善応答」に近い方策を学び、教師あり学習で「過去の行動の平均」を学びます。両者を `anticipatory mixing` で混ぜて行動します。エピソードごとに、確率 `eta` で応答方策、残りの確率で平均戦略を使います。応答方策で選んだ `(局面, 行動)` だけを教師データに入れるため、平均戦略は過去の応答方策の平均になります。

この文書のうち、ゲームに依存しない表形式の中核を実装済みです。ニューラルネットワーク（関数近似）と各ゲームの接続は、依存先があるため未実装です。

## 範囲

- 対象（実装済み）: 設定の検証、reservoir sampling の教師バッファ、表形式の Q 学習（応答方策）、表形式の平均戦略（教師あり学習）、anticipatory mixing、教師データの交差エントロピーの計算、混合分布 `mixed_policy`、方策のエントロピー `policy_entropy`、全変動距離 `total_variation_distance`（後の比較で使う純粋関数）。
- 対象（未実装）: 下の「未実装（依存）」を参照してください。
- 対象外: 学習の並列化、GPU、学習の再開（checkpoint）。checkpoint は [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md) の範囲で、後続で接続します。

## 構成

| 部品 | 役割 | 実装 |
| --- | --- | --- |
| `NfspConfig` | 行動数、容量、eta、学習率、割引率、探索率、乱数の種 | 範囲外を `invalid_argument` で拒否 |
| `ReservoirBuffer` | 教師データを固定容量で一様に保持する（reservoir sampling） | 容量未満は追加、以降は確率 `容量/件数` で置き換え |
| `BestResponseLearner` | 強化学習側。Q 学習で TD 目標へ近づけ、epsilon-greedy で選ぶ | 表形式。未学習の Q は 0 |
| `AveragePolicy` | 教師あり学習側。教師データの頻度から平均戦略を作る | 表形式。合法行動に限って正規化。未学習の局面は一様分布 |
| `NfspAgent` | 上の部品を組み合わせ、anticipatory mixing を行う | エピソードの開始で方策を決める |

## 決めた値と根拠

- `anticipatory_eta` の既定値は 0.1 です。NFSP の論文で使われた値に合わせました。eta は「応答方策を選ぶ確率」です。平均戦略の確率ではありません。
- 平均戦略は、教師データの頻度から作ります。表形式では、この頻度が交差エントロピーを最小にする解です。そのため、教師あり学習の損失は頻度から直接計算できます（`AveragePolicy::train` の戻り値）。
- 教師データは、応答方策で行動したときの `(局面, 合法行動, 行動)` だけです。平均戦略で行動したときは入れません。入れると、平均戦略が自分の出力を学習してしまうためです。
- Q 学習の割引率の既定値は 1.0 です。囲碁・将棋のような有限の終端を持つゲームでは、割り引かずに終端の報酬を使うためです。
- 未学習の Q 値は 0 です。学習の前の行動を、合法行動の先頭から決めます（同点は先に現れた行動）。
- 教師データの容量と乱数の種は設定で決めます。同じ設定と同じ入力なら、結果は同じです。
- 確率分布の合計の許容差は 1e-9 です。浮動小数点の丸め誤差を許しつつ、誤った分布を拒否するための値です。退けた案は、完全一致の比較（丸めで失敗しやすい）と、1e-6（誤差を見逃しやすい）です。
- エントロピーは自然対数（nats）で返します。退けた案は bit 単位（対数の底 2）で、比較の換算を呼び出し側に任せることになるため採りませんでした。
- 全変動距離は `0.5 * sum |p - q|` で、0 以上 1 以下に収まります。退けた案は KL 情報量で、台が一致しない分布で無限大になるため採りませんでした。

## 既存との関係

- `Trainer` 共通 I/F（[REFERENCE_TRAINER_V1](REFERENCE_TRAINER_V1.md)）は、特徴量から数値を予測する学習器（`train_epoch` と `predict`）の型です。NFSP の学習器は、局面と行動の表で動く別の型のため、`Trainer` を継承していません。
- 乱数は `std::mt19937_64` を使い、種から再現します。reference trainer の Fisher–Yates 法と同じく、処理系の差で結果が変わらないことを目指します。

## 未実装（依存）

- ニューラルネットワークによる関数近似（依存: 学習器のモデル基盤、既存の Trainer 系の学習 I/F）。表形式の代わりに使う予定です。
- Mahjong への接続（依存: Mahjong の engine adapter。Issue #231 の第一候補）。
- Shougi / Chess / Othello への接続（依存: 各ゲームの engine adapter。局面の識別子を `state_key` として渡す）。
- 平均戦略化の効果（強さと多様性）の比較（依存: 対局ランナーと評価指標）。Issue #231 の完了条件の「比較」はこの段階で行います。
- 学習の checkpoint への保存と再開（依存: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)）。

## 仕様不足（#231）

Issue #231 の本文には次の項目がなく、この文書では推測で決めていません。後続で決める必要があります。

- 完了条件（受け入れ基準）が本文にありません。「強さと多様性の比較」の指標（対局の勝率、exploitability、行動分布の距離など）と合格の基準が未定です。
- Mahjong の engine adapter の仕様（状態の表現、合法手、報酬の定義、終端の扱い）が未定です。
- 第一候補の Mahjong と、Shougi / Chess / Othello の着手順と優先度が未定です。
- 学習の予算（エピソード数、時間、使うコア数）と、比較に使う平均戦略の評価局面が未定です。
- anticipatory mixing の既定値 eta=0.1 は NFSP の文献の値を参考にしました。本リポジトリでの採用は未確定です。
- 同じ Issue #231 の別の枝（`claude/ai-issue-231-nw26-1798002040`）に、環境・学習器の抽象インターフェース（口のみ）と、補助記憶・平均戦略の別実装があります。本枝には取り込んでいません。どちらを正本にするか、または統合するかは未定です。

## 完了条件との対応

| Issue #231 の要求 | 状態 |
| --- | --- |
| reinforcement learner（current best-response 寄り）と supervised learner（historical average policy）を分ける | 実装済み（`BestResponseLearner` と `AveragePolicy` を別の型にした） |
| anticipatory mixing | 実装済み（`NfspAgent::begin_episode` が確率 eta で方策を選ぶ） |
| Mahjong を第一候補とし、Shougi / Chess / Othello では平均戦略化の効果を比較する | 未実装（依存: engine adapter と対局ランナー） |

## 検証

- `nfsp_test`: 設定の範囲外の拒否、reservoir の容量と件数、平均戦略の頻度と一様分布、Q 学習の更新量とブートストラップ、不正な合法行動と遷移の拒否、anticipatory mixing の頻度（20000 エピソードで eta=0.3 に対し ±0.02 以内）、応答方策の行動だけが教師データになること、混合分布・エントロピー・全変動距離の値と不正入力の拒否。
