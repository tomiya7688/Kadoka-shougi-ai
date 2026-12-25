# 迷宮の入口（#326）の設計

- 目的: 公式AI「迷宮の入口」（Issue #326）の実装範囲、設計の判断、完了条件の達成状況を記録します。
- 状態: 現行（実装の第1版。未達の項目は「未解決」に書く）
- 最終確認日: 2026-12-20
- 関連: [AI 構築キューと並列担当の手順](AI_BUILD_QUEUE.md)、[第1次 Tomiya AI リーグ 参加者名簿](FIRST_LEAGUE_ROSTER.md)、[名前なしReference AIの個別設計](PURE_REFERENCE_AI_DESIGN.md)

## 要約

迷宮の入口は、勝てる安全な根手の中から、相手にとって読みづらく自分には読みやすい局面を作る手を選ぶ探索器です。目的は駒数の増加ではありません。選択は次の順で行います。

1. 合法手（Core の `generate_legal_moves`）を列挙する。千日手は根の子局面で Core の `adjudicate_repetition` が判定する。
2. 根手ごとに固定深さの minimax で評価し、1段浅い探索と1手読みを別手法として比べる（Probe）。
3. 根手の後の相手の応手を分析し、有力応手・戦術・評価の揺れを求める（Maze Memory で分析済みを再利用する）。
4. 負けの確定・評価の下げ過ぎを除き、予算（Ahead・Equal・Behind・ProvenWin）の許容幅の中で、非対称な複雑性（相手の難しさ − 自分の難しさ）を最大にする。

実装は `tools/pure_maze_entrance`（純粋な指標とEngine）と `tools/pure_maze_entrance/src/maze_league.cpp`（Registry 登録と対局）にあります。

## 設計の判断

| 項目 | 判断 | 退けた案と理由 |
| --- | --- | --- |
| 評価器 | `alpha_beta::MaterialEvaluator` に固定する | 評価関数を増やすと対照群との比較が難しくなるため |
| 複雑性の単位 | 成分ごとの `ComplexityVector` を保持し、単一の値へは最後に潰す | 単一の値へ早期に潰すと、どの成分が効いたか分からなくなるため |
| 合法手・終局・千日手 | Core のみ使う。独自の合法手生成はしない | Issue の制約どおり |
| 安全上限 | どの予算でも最善から 300cp を超えて下がる根手は選ばない（暫定 #326） | 複雑化が安全を上書きしないようにするため |
| 予算の許容幅 | Ahead 100、Equal 200、Behind 300、ProvenWin 0（cp、暫定 #326） | 勝ちの局面では変換を優先し、劣勢では分散を許すため |
| 学習 | 学習はしない。線形モデルの重みは固定値（暫定 #326） | 学習データと学習器がまだ無いため。非学習型の採用条件に従う |
| Maze Memory | 子局面の分析結果を、手数を除いた SFEN で保存する。上限に達したら全て捨てる（暫定 #326） | 手をまたぐ共有は、同じ局面が再び現れる時だけ効くため |
| 中断・時間切れ | それまでに完了した根手の評価の最大を返す。無ければ合法手の先頭 | Issue の制約「中断でも合法手を返す」 |
| 既定のノード上限 | 200000（暫定 #326） | 深さ2で分析まで行うと、小さい上限では多くの局面が途中で止まるため |

## 変種

| 変種 | Registry ID | 選び方 |
| --- | --- | --- |
| 公式版 | `maze_entrance` | 安全帯の中で非対称な複雑性を最大にし、評価の下げ過ぎを支払いとして差し引く |
| 純粋版（複雑性の最大化） | `pure_position_complexity_maximizer_v1` | 負けの確定を除いた全手の中で、相手の合法応手が最大の手 |
| 純粋版（安全な選択） | `pure_safe_complexity_selector_v1` | 安全帯の中で、相手の有力応手が最大の手 |
| 純粋版（非対称） | `pure_asymmetric_search_complexity_v1` | 安全帯の中で、相手の有力応手から自分の負荷を引いた値が最大の手 |

## 完了条件の達成状況

| 完了条件 | 状態 | 内容 |
| --- | --- | --- |
| 公式AI manifest「迷宮の入口」 | 部分 | Registry の個体 `maze_entrance` を登録する。公式 manifest への追記は未実施 |
| Complexity Vector | 達成 | `complexity_of` が分岐・評価の揺れ・別手法・戦術・自分の負荷を成分ごとに返す |
| plausible branching estimator | 達成 | `plausible_count` と相手の有力応手数、`effective_branching` |
| Safety Envelope | 達成 | 負けの確定・詰み点・千日手の負けを除き、安全上限を超えて下げる手を除く |
| Winning Envelope | 達成 | 勝ちの局面では許容幅を狭め、決着済みの勝ちでは許容幅を0にする |
| Asymmetric Complexity | 達成 | 相手の難しさから自分の難しさを引く |
| Probe Committee | 部分 | 主探索に加え、1段浅い探索と1手読みの2つのプローブを使う。AB・MCTS・policy の外部プローブは無い |
| learned Complexity Predictor | 未達 | 固定重みの線形モデルのみ。学習データと学習器は無い |
| Maze Memory | 部分 | 子局面の分析の再利用。対局をまたぐ共有は無い |
| opponent/self compute telemetry | 部分 | ノード数に基づく推定（相手の余計な計算と自分の余計な計算の比）。自分の実時間は `self_elapsed_ms` で計測する（手の選択には使わない）。相手の実測ノードは未計測（依存: 相手探索の統計を対局記録へ渡す仕組み） |
| time-control benchmark | 部分 | 4つの時間設定（ultra_fast 50ms、fast 200ms、normal 1000ms、long 5000ms。暫定 #326）と、同じ条件のリーグ実行。勝率の比較実験は未実施 |
| complexity-to-win conversion | 部分 | `conversion_rate` の関数のみ。対局記録への接続は未実施 |
| failure taxonomy | 達成 | `classify_failure` が11分類（失敗なしを除く）を判定する（実対局への適用は未実施） |
| AI Pool / League登録 | 達成 | 4変種を `register_maze_participants` で登録し、`run_maze_league` で対局する |
| #323統合 | 未達 | League GUI の表示は変更していない |
| Pure/Reference variants | 達成 | 3つの純粋版を Registry に登録する |

## 仕様不足（#326）

次の項目は、他の Issue の未実装部分を待つため、この版では実装しません。

- 相手の実測ノード・相手の実時間: 依存: 対局記録に相手探索の統計を渡す仕組み（#323 の League 側の記録）。
- 対局記録への接続（complexity-to-win conversion、failure taxonomy の実対局への適用）: 依存: 対局記録の形式（#323）。
- #323 の League GUI への統合: 依存: #323。
- clock-aware（相手の残り時間）: 依存: 探索の入力に相手の時計を渡す仕様（SearchLimits に無い）。
- 公式 manifest への追記: 依存: 公式 manifest の所有 Issue の指定（本文に記載なし）。
- learned Complexity Predictor: 依存: 学習データの生成（Counterfactual Complexity）と学習型の承認。

## 未解決

- learned Complexity Predictor の学習と、学習データの生成（Counterfactual Complexity）は未着手です。学習型は別途の承認を要します。
- clock-aware（相手の残り時間）は、探索の入力に相手の時計が無いため未対応です。
- #323 の League GUI への統合は未着手です。
- 公式 manifest への追記は未実施です。
- 既定値（既定ノード上限、許容幅、安全上限、重み、時間設定の時間）はすべて暫定値（#326）です。対局試験の結果を見て調整します。

## 検証

- 単体テスト: `maze_entrance_test`（安全帯・予算・指標・選択・失敗分類・変換率・探索の合法性と中断・千日手の履歴・Maze Memory・4変種・Registry・リーグの決定性）。
- JSON 風コメントの検査: `python3 tools/check_json_comments.py --files <変更したC++ファイル>`。
