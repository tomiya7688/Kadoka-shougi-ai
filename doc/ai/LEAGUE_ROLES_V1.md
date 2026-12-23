# AIリーグ League Roles v1

- 目的: AI Pool の参加者に Main、Main Exploiter、League Exploiter、Historical、Specialist Exploiter の役割を割り当て、役割ごとの対局相手を対局結果から選ぶ方式を定めます。
- 状態: 一部実装（v1、テスト付き、CMake に登録済み）。Main の昇格、Historical の凍結、局面種別による Specialist の絞り込みは未実装です。
- 最終確認日: 2026-12-23
- 関連: [AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)、[AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、Issue #234（親 #205）

## 要約

`kadoka::league` の `LeagueRoleTable` が登録済みの個体へ役割を割り当てます。`MatchupMatrix` は2個体ごとの勝ち・負け・引分けを保持し、対局のたびに更新します。`plan_opponents()` は役割に従う相手候補を選び、推定勝率が低い相手ほど大きいPFSP重みで優先順を付けます。Rating は単一の強さの尺度として残し、対局成績表は苦手な相手を示す情報として別に持ちます。

## 目的と範囲

- 解決する問題: AlphaStar 型の league training では、Main が多様な相手と対局し、Exploiter が Main や Pool の弱点を狙うことで、単純な Elo だけでは見えない弱点を見つけます。Issue #234 の「役割を AI Pool へ導入する」「苦手な相手を優先して対局させる」「matchup matrix を保持する」を、Registry と Rating Store の上に作ります。
- 対象: 役割の定義と割当、役割表の保存、対局成績表の更新・保存・再構成、役割に従う相手候補、PFSP重みによる優先順。
- 対象外: 学習の実行、対局の実行、Main の昇格判定（公式モデル昇格ゲート）、Historical の checkpoint 凍結、局面種別の分類、Scheduler への組込み。

## 役割

| 役割                     | 意味                                       | 対局相手の候補                                    |
| ---------------------- | ---------------------------------------- | ------------------------------------------ |
| `main`                 | Kadoka Best 候補。Pool 内で1個体だけ                | Pool の他の全個体                                 |
| `main_exploiter`       | 現在 Main の弱点だけを狙う                          | Main のみ                                     |
| `league_exploiter`     | Pool 全体の穴を狙う                              | Pool の他の全個体                                 |
| `historical`           | 凍結済み checkpoint。学習せず、対局相手としてだけ使う          | なし（対局しない）                                  |
| `specialist_exploiter` | 特定の局面種別（opening / endgame / defense / aggression 等）の弱点を狙う | Main のみ。局面種別による絞り込みは未実装（依存: 局面種別の分類） |

Main は同時に1個体だけです。別の個体を Main にする時は、先に既存の Main の役割を変更します（例: `historical` へ変更）。役割を付けられるのは `ParticipantRegistry` に登録済みの個体だけです。

## 対局成績と勝率

`MatchupMatrix` は正規順（ID 値が小さい方を first）の組ごとに、first の勝ち数、second の勝ち数、引分け数を保持します。対局のない組は保持しません。

視点の個体が相手に勝つ確率 `p` は、1勝1敗の事前分布を加えて次の式で推定します。

```text
p = (勝ち + 引分けの半分 + 1) / (対局数 + 2)
```

未対局の組は `p = 0.5` になります。0局の時に分母が0にならず、未知の相手を有利にも不利にも見積もらないための値です。`RatingStore` の履歴から `matchup_matrix_from_history()` で同じ成績表を作れます。

## 相手の優先順（PFSP）

PFSP（Prioritized Fictitious Self-Play）の hard 重みを使います。

```text
weight = (1 - p)^2
```

推定勝率が低い相手ほど重みが大きくなります。重みの高い順に並べ、同じ重みの相手は ID 順にします。乱数を使わないため、同じ成績表と役割表からは常に同じ順になります。対局結果を追加すると `p` と重みが変わり、次の優先順に反映されます。

## 保存形式

どちらも UTF-8 のtab区切りテキストで、ヘッダーは LF で終わり、各レコードは LF で終わる必要があります。空行と末尾改行のない文書は拒否します。

- 役割表 `kadoka.league_roles.v1`: `R` 行に ParticipantId と役割名を書きます。復元時に Registry で ID を検証し、Main の重複を拒否します。
- 成績表 `kadoka.matchup_matrix.v1`: `M` 行に正規順の2個体、first の勝ち数、second の勝ち数、引分け数を書きます。非正規順、重複、対局数0の行を拒否します。

構文不正は `std::runtime_error`、ID・役割名・Main の重複など内容の不正は `std::invalid_argument` を送出します。

## C++ API

`tools/ai_league/include/kadoka/league/league_roles.hpp` に次の API を置きます。

- `LeagueRole`、`league_role_name()`、`parse_league_role()`
- `LeagueRoleTable`（`assign()`、`role_of()`、`main()`、`roles()`）と `serialize_league_roles()` / `deserialize_league_roles()`
- `MatchupMatrix`（`record_result()`、`record()`、`win_probability()`、`entries()`）、`matchup_matrix_from_history()`、`serialize_matchup_matrix()` / `deserialize_matchup_matrix()`
- `pfsp_weight()`、`candidate_opponents()`、`rank_opponents()`、`plan_opponents()`

CMake の `kadoka_shogi_league_roles` と、テスト `kadoka_league_roles_test` が対応します。

## 未実装（依存先）

- Main の昇格と旧 Main の `historical` への変更: 公式モデル昇格ゲート（CHAMPION_GATE）の決定を受けて呼び出す処理が必要です。
- Historical の frozen checkpoint の生成と参照: checkpoint 管理（CHECKPOINT_MANAGER）が必要です。
- Specialist Exploiter の局面種別による絞り込み: 局面種別の分類（specialty）が必要です。
- Scheduler への組込み: 対局カードを `plan_opponents()` の結果から作る処理は、LEAGUE_MATCH_SCHEDULER_V1 の拡張として別に扱います。
- 役割表と成績表の永続化先（ファイルの場所と更新順序）: 参加者 Registry の保存と合わせて決めます。
