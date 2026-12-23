# AIリーグ役割 League Roles v1

- 状態: v1 仕様（純粋規則のみ。リーグの実行・学習の実行とは未接続）
- 最終確認日: 2026-12-23

## 目的

AlphaStar型のリーグで、個体を Main、Main Exploiter、League Exploiter の3役割に分けるための純粋な規則を定めます。対戦相手の選び方、役割の割り当て、Exploiter の作り直し判定は、対局を実行せずに値だけで決まります。対局の実行、学習の実行、Main の昇格は本仕様の対象外で、後続の作業が口を接続します。

## 役割

| 役割 | ID文字列 | 対戦相手の選び方 |
| --- | --- | --- |
| Main | `main` | 自分以外の個体から PFSP（苦手な相手を優先）で選ぶ |
| Main Exploiter | `main_exploiter` | 現在の Main だけを狙う（相手は Main 固定） |
| League Exploiter | `league_exploiter` | 自分以外のリーグ全体から PFSP で選ぶ |

Historical（凍結個体）と Specialist Exploiter は本仕様の対象外です。

## 対局成績（MatchupMatrix）

個体の組ごとに勝ち・引き分け・負けを保持します。`record()` は対象個体の行と相手の行を同時に更新し、相手の行には結果を反転して加算します。自己対局は拒否します。Rating とは別に、どの相手に弱いかを判定する入力になります。

得点率は `expected_score()` で求めます。引き分けは0.5点とし、事前の事前対局数 `prior_games` で平滑化します。対局が無く事前値も0なら0.5を返します。

## PFSP の重み

相手に対する得点率を `x` とすると、重みは `(1 - x)^p` です。`p` が0なら一様、大きいほど苦手な相手を強く選びます。`x = 1`（一度も負けていない相手）は重み0になります。全候補の重みが0の場合は一様に選びます。

抽選は `mt19937_64` の出力を 2^64 で割った値を、累積重みの上で使います。処理系依存の分布関数を使わないため、同じ入力と seed から同じ相手を返します。

## 役割の割り当て

`assign_roles()` は、個体を rating の降順（同点はID昇順）に並べ、先頭から Main、Main Exploiter、League Exploiter の順に、`RoleQuota` の人数だけ割り当てます。候補数が人数の合計に満たない場合と、IDが重複する場合は拒否します。上限を超えた個体は割り当てません。

## Exploiter の作り直し

`should_reset_exploiter()` は、Exploiter の現在の Main に対する成績から判定します。対局数が `min_games` 以上で、得点率が `reset_threshold` 未満のときだけ作り直します。判定の閾値と最小対局数は仮の値で、後続の実験で調整します（Issue #234）。

## C++ API

`tools/ai_league/include/kadoka/league/league_roles.hpp` が次を提供します。

- `LeagueRole`、`Outcome`、`MatchupRecord`、`MatchupMatrix`
- `pfsp_weight()`、`select_pfsp_opponent()`、`select_opponent_for_role()`
- `RoleQuota`、`RatedParticipant`、`RoleAssignment`、`assign_roles()`
- `ExploiterResetPolicy`、`should_reset_exploiter()`、`to_string()`

## 未接続（後続が待つ前提）

| 待つ対象 | 必要な口 | 状況 |
| --- | --- | --- |
| リーグの対局実行 | 対局結果を `MatchupMatrix::record()` へ渡す | 既存の `tools/usi_match` と本仕様を結ぶ接続は未実装 |
| 学習の実行 | Exploiter を作り直した後に学習する | 学習の実行は本Issueの対象外 |
| 成績の保存 | `MatchupMatrix` の永続化 | 未実装 |
| Main の昇格 | 候補が現在の Main に勝つかの判定 | 既存の champion gate との接続を後続で決める |
