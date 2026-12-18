# だから僕は将棋をやめた（Expert Iteration）v1

- 目的: Kadoka 公式 AI「だから僕は将棋をやめた」の、探索（Expert）と学習（Student）を反復して強める中核部品の仕様を定めます。
- 状態: v1 実装（Student 探索エンジンと実測まで。Student は基準に負けており、強化は未了。下の「未了」を参照）
- 最終確認日: 2026-12-18
- 関連: Issue #313、[Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[ユーザー指示の記録](../development/USER_DIRECTIVES.md)

## 要約

教師（探索や Expert）が返した局面の結果を、そのまま正解にせず、出所・深さ・確信度・過去精度で重み付けしてから、線形の方策・価値の Student へ圧縮します。Student は自己リーグ由来のサンプルだけで学習し、世代ごとに昇格を6段階で判定します。不合格や回帰した世代も残し、rollback で祖先へ戻せます。実装は `tools/expert_iteration`（C++17、CTest `kadoka_expert_iteration_test`）です。AVX2 の内積と axpy は実行時判定付きで、スカラー版と結果が一致することを検査しています。

## 中核ループ

```
Student（世代 g）
  -> 教師（探索・Expert）が局面ごとに候補と訪問数を返す        : ExItSample
  -> 教師品質ゲート（深さ・確信度・過去精度・矛盾の拒否）          : GateDecision
  -> 自己リーグ由来だけを残す（名簿外は拒否）                     : accept_for_own_league
  -> soft policy（訪問数の正規化）と価値で Student を学習          : run_exit_step
  -> 同一計算量の対局・held-out・リーグで昇格判定                  : decide_promotion
  -> 昇格なら次世代の prior/value へ、不合格・回帰は記録して rollback : GenerationStore
```

## 完了条件への対応

| 完了条件（Issue #313）                  | 状態  | 根拠                                                                                                                                                                                                  |
| --------------------------------- | --- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 公式AI manifest                     | 達成  | `GenerationStore::manifest_json`（種別・Issue・現行世代・各世代）                                                                                                                                                 |
| Expert Iteration training loop    | 達成  | `run_exit_step`（ゲート、学習、チェックポイント指紋を1ステップで行う）                                                                                                                                                         |
| Student Policy/Value              | 達成  | `LinearPolicyValueStudent`（方策 softmax と価値 tanh の線形モデル）                                                                                                                                              |
| improved soft-policy target       | 達成  | `dense_soft_policy`（候補の訪問数を正規化した分布を目標にする）                                                                                                                                                           |
| Teacher provenance/confidence     | 達成  | `TeacherProvenance`（教師ID、版、設定指紋、深さ、ノード、時間、確信度、不一致、強制局面）                                                                                                                                             |
| multi-teacher support             | 達成  | `route_teachers` で教師を選び、`run_exit_step` は教師ごとの精度で重みを付ける                                                                                                                                             |
| Teacher Quality Gate              | 達成  | `evaluate_teacher_sample`（浅さの重み、精度、強制結果の矛盾拒否、フラグ）                                                                                                                                                   |
| generation/version管理              | 達成  | `GenerationRecord`（親、Student 指紋、教師版、データ版、設定指紋、ノード数）                                                                                                                                                 |
| promotion + rollback              | 達成  | `decide_promotion`（6段階）、`GenerationStore::rollback`（昇格済みの祖先へ戻す）                                                                                                                                     |
| Active Expert Iteration           | 達成  | `select_active`（不確実性・不一致・後悔・リーグ敗因の重み和で選ぶ）                                                                                                                                                           |
| heterogeneous AI Pool integration | 一部  | `tools/expert_iteration/pool_ingest_pipeline.py` が usi_match の games.jsonl を出所（相手ID）ごとに TSV にして `kadoka_pool_ingest` へ流す。`pool_ingest_pipeline_test` で出所の区別と上限を検査。実測は相手1種（depth2）のみ。多種の出所は #313 の残件 |
| forgetting/plateau監視              | 達成  | `ReplayBuffer`（出所ごとの上限と FIFO、出所の均等配分、seed で再現）、`detect_plateau`（停滞と自己模倣ループ）                                                                                                                         |
| same-compute strength benchmark   | 達成  | `same_compute.py --student` が Student 探索（`kadoka_usi_engine` の StudentFile）と基準を同じ `go nodes` で対局させ、実測を下の「実測」に記載。結果は基準に負け（不合格）。                                                                      |
| Student 探索エンジン                    | 達成  | `StudentEvaluator`（葉の評価＝価値×1000）と `StudentFile` の setoption、方策 logits による根の並べ替え。`student_engine_test` で検査                                                                                           |
| checkpoint/resume                 | 達成  | `LinearPolicyValueStudent::save`/`load`（ビット単位で往復）、完了エポックから再開。中断再開と一括実行の重みが一致することをテストで確認                                                                                                             |
| 賢者メリースライム双方向I/F                   | 一部  | `encode_teacher_request`・`decode_teacher_response`（応答を検証付きで読む）、`to_teacher_option`（Student を cheap Expert として登録）。実通信は #16 に依存する                                                                     |
| 汎用Expert Iteration Presetとの分離     | 達成  | 本 AI は `kind` を `kadoka_official_ai_expert_iteration` とし、汎用 Preset は #302 の契約に従う                                                                                                                    |

## 構成

| ファイル                                                                      | 役割                        |
| ------------------------------------------------------------------------- | ------------------------- |
| `tools/expert_iteration/include/kadoka/expert_iteration/sample.hpp`       | サンプル、教師の出所、名簿、検証          |
| `tools/expert_iteration/include/kadoka/expert_iteration/gate.hpp`         | 教師品質ゲート、教師ルーター、アクティブ選択、配分 |
| `tools/expert_iteration/include/kadoka/expert_iteration/student.hpp`      | SIMD、線形 Student、学習ステップ    |
| `tools/expert_iteration/include/kadoka/expert_iteration/generation.hpp`   | 世代管理、昇格、停滞、同一計算量          |
| `tools/expert_iteration/include/kadoka/expert_iteration/merry_bridge.hpp` | メリースライムとの符号化              |
| `tests/kadoka_expert_iteration_test.cpp`                                  | 上記すべての CTest              |

## 判断（精度を優先した選択）

- 教師の出力は正解にせず、深さ・確信度・過去精度の積で重みを付ける。退けた案: 最終着手だけを教師にする（Played move != truth に反するため）。
- 強制局面で最終結果と符号が逆なら拒否する。退けた案: 重みだけ下げる（矛盾したサンプルが残るため）。
- 昇格は6段階すべての通過を要求し、未測定の指標は通過扱いにしない。退けた案: 平均点で判定（1段階の欠落を隠すため）。
- 教師の過去精度が無い教師は拒否する。退けた案: 既定値 1.0 で通す（校正されていない教師が重みを得るため）。
- 同一計算量でない対局は無効とする。退けた案: 時間で揃える（計算機の負荷で結果が変わるため）。
- Student の学習順序は SplitMix64 で epoch ごとに決める。退けた案: 標準ライブラリの shuffle（処理系により順序が変わり、再開の一致が保てないため）。

## 仮の値

| 項目                                                                                     | 値                        | 理由           |
| -------------------------------------------------------------------------------------- | ------------------------ | ------------ |
| 重み1になる探索深さ `full_depth`                                                                | 8                        | 実測前の仮の値 #313 |
| 最低重み `min_weight`                                                                      | 0.05                     | 実測前の仮の値 #313 |
| 不一致フラグ `disagreement_flag`                                                             | 0.3                      | 実測前の仮の値 #313 |
| 強制結果の矛盾の余裕 `contradiction_margin`                                                      | 0.5                      | 実測前の仮の値 #313 |
| 教師選択の情報利得の重み                                                                           | 0.5・0.3・0.2・0.2（戦術 +0.2） | 実測前の仮の値 #313 |
| 学習率 `learning_rate`                                                                    | 0.05                     | 実測前の仮の値 #313 |
| 価値の損失の重み `value_weight`                                                                | 1.0                      | 実測前の仮の値 #313 |
| アクティブ選択の重み                                                                             | 0.4・0.3・0.2・0.1          | 実測前の仮の値 #313 |
| 昇格の閾値（KL 1.0 以下、戦術 0.5 以上、旧世代勝率 0.55 以上、Rating 増分 0 以上、held-out 相手 0.5 以上、持ち時間 0.5 以上） | 上記                       | 実測前の仮の値 #313 |
| 停滞の窓 `window`・Elo 増分 10・KL 減少 0.01・不一致 0.05・多様性 0.2                                    | 上記                       | 実測前の仮の値 #313 |
| 同一計算量の対局数 100・勝率 0.55                                                                  | 上記                       | 実測前の仮の値 #313 |

## 実測（同一計算量の対照実験）

- 学習データ: `kadoka_usi_engine` 同士（自分は既定、相手は Depth 2）を `go nodes 2000` で 120 局。全局が 320 手の上限に達し、結果は全て引き分け（W/L/D = 0/0/120）。価値の目標は全て 0 のため、学習信号は方策の目標（探索の訪問数）が中心。
- 学習: `pool_ingest_pipeline.py`（出所 depth2、取り込み 5000 件）→ `kadoka_exit_gate`（教師 game_outcome=1.0、通過 5000 件）→ `exit_learning.py export`（軽量と公式、各 2 シャード）→ `exit_learning.py train`（residual_mlp、seed 1、各 8 エポック、CPU）→ `export_student_net.py`（width 256、depth 4）。
- 対局: `same_compute.py --candidate <kadoka_usi_engine> --student <重み> --baseline <kadoka_usi_engine> --nodes 2000 --games 40`。
- 結果: 40 局、W/L/D = 0/39/1、スコア 0.0125、Wilson 95% 区間 [0.0013, 0.1091]、判定は不合格。
- 解釈: Student 探索は同じ計算量で基準に大きく負けました。原因は未検証です。候補として考えられるのは、(a) 葉の評価を駒の評価から Student の価値に置き換えたこと（駒得の情報が落ちる）、(b) 価値の目標が全て引き分け（0）のため価値が学習されていないこと、(c) 学習データが 1 種の相手（depth2）に限られること、です。対策の判断は #313 の残件とします。
- 退けた案: 判定を「保留」に寄せて勝率を良く見せること（計測の結果を隠すため退けた）。
- 同一エンジン同士の対照（`go nodes 800`、40 局、W/L/D = 20/20/0）は、判定の配線の検査として前回の実行で得ています。

## 未了（次の作業）

- 学習の正本は learning_core です。`kadoka_exit_gate`（名簿・教師精度・品質ゲート）→ `exit_learning.py export`（npz の x/pi/v、軽量と公式は別ディレクトリ）→ `exit_learning.py train`（learning_core の段階学習 CLI）の順に流し、`exit_learning_pipeline_test` で検査します。learning_core のサンプル重みは未対応のため、ゲートの重みは反映せず、通過の可否だけを使います（#313 の残件、#428 に依存）。
- C++ の `run_exit_step` と `LinearPolicyValueStudent` は、AVX2 の検査とゲートの参照実装です。学習の正本にはしません。
- Student 探索の価値が基準に負ける原因の切り分け（駒の評価との併用、価値の目標の設計、データの多様化）は #313 の残件です。
- メリースライムとの実通信は #16 に依存します。
- GPU の実測は、この検証環境に GPU が無いため、未検証です（#313 の依存。CPU の経路は検査済み）。
- MSVC の経路（`_MSC_VER` の AVX2 検出）は、この検証環境に MSVC が無いため、未検証です（#313 の依存）。GCC と Clang では `-Wall -Wextra -Wpedantic -Werror` で通ることを確認しました。
