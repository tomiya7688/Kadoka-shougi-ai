#!/usr/bin/env python3
"""かどかを Runtime（Core の判定）へ接続し、同一手番の刺し直し・対局・baseline 対戦・games.jsonl の書き出しを行う。

Core の合法性判定は CoreOracle が受け持つ。既定の UnconnectedCore は未接続の明示的な接続点（#216）で、判定を求めると KadokaError を出す。
"""

from __future__ import annotations

import json
import random
from pathlib import Path

from dataclasses import replace
from math import sqrt

from kadoka_core import KADOKA_VERSION, KadokaConfig, KadokaError, KadokaPlayer, build_provenance, split_telemetry
from kadoka_sfen import candidate_to_usi, parse_sfen

# baseline の相手の版（比較のため固定する版）。
RANDOM_VERSION = "0.1.0"
# Maru の代用（#203 の実装が無いため仮の相手）。版は仮の値（#203）。
MARU_STANDIN_VERSION = "standin-0"  # 仮の値（#203）


# {
#   "責務": {"UnconnectedCore": "Core 判定器が未接続であることを明示する既定の接続点（#216）"},
#   "処理": ["判定を求められたら KadokaError を出す"],
#   "補足": "Runtime の CoreOracle を設定すると置き換わる。未接続のまま対局・測定を行わない（#216）"
# }
class UnconnectedCore:
    # {
    #   "責務": {"legal_moves": "未接続のため合法手を返せないことを知らせる"},
    #   "処理": ["KadokaError を出す"],
    #   "引数": {"sfen": "局面（未使用）"},
    #   "エラー": {"KadokaError": "常に"}
    # }
    def legal_moves(self, sfen: str) -> list[str]:
        raise KadokaError("Core の判定器が未接続です（#216。CoreOracle を設定してください）")

    # {
    #   "責務": {"judge": "未接続のため手の受理を判定できないことを知らせる"},
    #   "処理": ["KadokaError を出す"],
    #   "引数": {"sfen": "局面（未使用）", "usi": "手（未使用）"},
    #   "エラー": {"KadokaError": "常に"}
    # }
    def judge(self, sfen: str, usi: str) -> bool:
        raise KadokaError("Core の判定器が未接続です（#216。CoreOracle を設定してください）")

    # {
    #   "責務": {"next_sfen": "未接続のため次の局面を作れないことを知らせる"},
    #   "処理": ["KadokaError を出す"],
    #   "引数": {"sfen": "局面（未使用）", "usi": "手（未使用）"},
    #   "エラー": {"KadokaError": "常に"}
    # }
    def next_sfen(self, sfen: str, usi: str) -> str:
        raise KadokaError("Core の判定器が未接続です（#216。CoreOracle を設定してください）")

    # {
    #   "責務": {"outcome": "未接続のため終局を判定できないことを知らせる"},
    #   "処理": ["KadokaError を出す"],
    #   "引数": {"sfen": "局面（未使用）"},
    #   "エラー": {"KadokaError": "常に"}
    # }
    def outcome(self, sfen: str) -> str | None:
        raise KadokaError("Core の判定器が未接続です（#216。CoreOracle を設定してください）")


# {
#   "責務": {"play_turn": "1 手番ぶん、Kadoka に提案させ Core の判定を受けて、受理された手まで刺し直す"},
#   "処理": ["SFEN を盤・持ち駒・手番に変える", "手番を begin_turn で渡す", "propose の手を USI にして判定する", "受理なら report(True) で終わる", "拒否なら report(False) して次の提案を出す", "提案が無くなったら停止理由を返す"],
#   "引数": {"player": "KadokaPlayer", "sfen": "局面の SFEN", "turn_no": "手番の番号", "oracle": "CoreOracle（judge を持つ）"},
#   "戻り値": {"result": "usi（受理された手。無ければ None）・attempts（提案の回数）・stop_reason（停止理由。無ければ None）を持つ辞書"},
#   "副作用": {"player": "提案・判定の記録と一局限定の記憶が変わる"},
#   "エラー": {"KadokaError": "Core が未接続（UnconnectedCore）のとき、または手の変換に失敗したとき"},
#   "補足": "盤面は Core だけが変える。拒否時は同じ手番で再計算する（Runtime の同一手番再試行と同じ契約）"
# }
def play_turn(player: KadokaPlayer, sfen: str, turn_no: int, oracle) -> dict:
    parsed = parse_sfen(sfen)
    player.begin_turn({"board": parsed["board"], "hand": parsed["hand"]}, turn_no)
    while True:
        action = player.propose()
        if action is None:
            return {"usi": None, "attempts": player.trace[-1]["attempt"], "stop_reason": player.trace[-1]["stop_reason"]}
        usi = candidate_to_usi(player.trace[-1]["candidate"], parsed["side"])
        if oracle.judge(sfen, usi):
            player.report(True)
            return {"usi": usi, "attempts": player.trace[-1]["attempt"] + 1, "stop_reason": None}
        player.report(False)


# {
#   "責務": {"RandomOpponent": "Core の合法手から一様乱数で選ぶ baseline（完全ランダム）"},
#   "処理": ["seed から乱数生成器を作る", "合法手を並べ替えずに一様に 1 つ選ぶ"],
#   "フィールド": {"_rng": "seed から作った乱数生成器", "version": "baseline の版"},
#   "副作用": {"_rng": "乱数の状態が進む"},
#   "補足": "合法手は Core から受け取る（Kadoka の候補生成は使わない）"
# }
class RandomOpponent:
    # {
    #   "責務": {"__init__": "seed から乱数生成器を作る"},
    #   "処理": ["乱数生成器を作る"],
    #   "引数": {"seed": "整数の seed"},
    #   "副作用": {}
    # }
    def __init__(self, seed: int) -> None:
        self._rng = random.Random(f"random|{seed}")
        self.version = RANDOM_VERSION

    # {
    #   "責務": {"choose": "局面の合法手から 1 つを選ぶ"},
    #   "処理": ["Core に合法手を聞く", "空なら None を返す", "一様乱数で 1 つ選ぶ"],
    #   "引数": {"sfen": "局面", "oracle": "CoreOracle"},
    #   "戻り値": {"usi": "選んだ手。合法手が無ければ None"},
    #   "副作用": {"_rng": "乱数の状態が進む"}
    # }
    def choose(self, sfen: str, oracle) -> str | None:
        moves = oracle.legal_moves(sfen)
        if not moves:
            return None
        return moves[self._rng.randrange(len(moves))]


# {
#   "責務": {"MaruStandIn": "まるの代用となる仮の相手（#203 の実装が無いため、同じ行に #203 を書いた仮の対戦相手）"},
#   "処理": ["Core の合法手の中から、USI 文字列の先頭を選ぶ決定的な手を返す"],
#   "フィールド": {"version": "仮の版（#203）"},
#   "補足": "#203 の実装後に差し替える。この仮の相手での勝ち越しは Maru の基準の代わりにならない（#203）"
# }
class MaruStandIn:
    # {
    #   "責務": {"__init__": "仮の相手（#203）の版を保持する"},
    #   "処理": ["版を入れる"],
    #   "副作用": {}
    # }
    def __init__(self) -> None:
        self.version = MARU_STANDIN_VERSION

    # {
    #   "責務": {"choose": "合法手の先頭（並べ替えた順）を選ぶ"},
    #   "処理": ["Core に合法手を聞く", "空なら None を返す", "並べ替えて先頭を返す"],
    #   "引数": {"sfen": "局面", "oracle": "CoreOracle"},
    #   "戻り値": {"usi": "選んだ手。合法手が無ければ None"},
    #   "副作用": {}
    # }
    def choose(self, sfen: str, oracle) -> str | None:
        moves = sorted(oracle.legal_moves(sfen))
        return moves[0] if moves else None


# {
#   "責務": {"play_game": "かどかと相手を交互に指させ、終局まで 1 局を進める"},
#   "処理": ["対局を始め記憶を空にする", "手番がかどかなら play_turn で刺し直しを含めて指す", "相手なら choose で指す", "Core の終局判定（詰み・千日手・連続王手・持将棋）で止まるか、手数上限で止める", "提出回数の上限に達した側は Runtime と同じく未決着（draw・engine_attempt_limit）にする", "勝敗をかどかの視点で end_game に渡す"],
#   "引数": {
#     "player": "KadokaPlayer",
#     "opponent": "RandomOpponent・MaruOpponent・MaruStandIn（choose を持つ）",
#     "oracle": "CoreOracle",
#     "start_sfen": "開始局面の SFEN",
#     "kadoka_is_black": "かどかが先手なら True",
#     "game_id": "対局の識別子",
#     "max_plies": "手数の上限"
#   },
#   "戻り値": {"game": "moves・plies・result（black_win・white_win・draw）・reason・kadoka_result・illegal_reports・memory_hits・distraction_events・rejected（rejected telemetry）・legal（受理された手の記録）を持つ辞書"},
#   "補足（outcome）": "CoreOracle.outcome は None（続行）・black_win・white_win・draw のいずれかを返す。last_reason があれば終局の理由に使う",
#   "副作用": {"player": "一局の記録と記憶が変わり、終局で記憶は空に戻る"},
#   "エラー": {"KadokaError": "Core が未接続のとき、または結果が不正なとき"},
#   "補足": "提出回数の上限に達した対局は勝敗に数えない（Runtime の EngineAttemptLimit と同じ未決着）。投了ではない"
# }
def play_game(player: KadokaPlayer, opponent, oracle, start_sfen: str, kadoka_is_black: bool, game_id: str, max_plies: int) -> dict:
    player.new_game(game_id)
    if hasattr(opponent, "begin_game"):
        opponent.begin_game(game_id)
    sfen = start_sfen
    moves: list[str] = []
    result, reason = "draw", "max_plies"
    while len(moves) < max_plies:
        winner = oracle.outcome(sfen)
        if winner is not None:
            result, reason = winner, getattr(oracle, "last_reason", None) or "terminal"
            break
        side = parse_sfen(sfen)["side"]
        kadoka_to_move = (side == "b") == kadoka_is_black
        if kadoka_to_move:
            usi = play_turn(player, sfen, len(moves), oracle)["usi"]
            if usi is None:
                result, reason = "draw", "engine_attempt_limit:kadoka"
                break
        else:
            usi = opponent.choose(sfen, oracle)
            if usi is None:
                result, reason = "draw", "engine_attempt_limit:opponent"
                break
        moves.append(usi)
        sfen = oracle.next_sfen(sfen, usi)
    if result == "draw":
        kadoka_result = "draw"
        player.end_draw()
    else:
        kadoka_result = "win" if (result == "black_win") == kadoka_is_black else "lose"
        player.end_game(kadoka_result)
    split = split_telemetry(player.trace)
    return {
        "game": {
            "game_id": game_id,
            "moves": moves,
            "plies": len(moves),
            "result": result,
            "reason": reason,
            "kadoka_result": kadoka_result,
            "kadoka_is_black": kadoka_is_black,
            "illegal_reports": len(split["rejected"]),
            "kadoka_turns": len(split["legal"]),
            "memory_hits": sum(1 for e in player.trace if e.get("memory_hits")),
            "distraction_events": sum(1 for e in player.trace if e.get("distraction")),
            "rejected": split["rejected"],
            "legal": split["legal"],
        }
    }


# {
#   "責務": {"wilson_lower": "勝ちの割合の Wilson 下側 95% 信頼限界を返す"},
#   "処理": ["試行が 0 なら 0 を返す", "Wilson の式で下限を計算する"],
#   "引数": {"successes": "成功数", "trials": "試行数"},
#   "戻り値": {"lower": "下限（0 以上 1 以下）"}
# }
def wilson_lower(successes: int, trials: int) -> float:
    if trials <= 0:
        return 0.0
    z = 1.96
    p = successes / trials
    denom = 1 + z * z / trials
    centre = p + z * z / (2 * trials)
    margin = z * sqrt(p * (1 - p) / trials + z * z / (4 * trials * trials))
    return max(0.0, (centre - margin) / denom)


# {
#   "責務": {"make_opponents": "測定に使う相手の作り方の一覧を作る"},
#   "処理": ["完全ランダムを入れる", "まるの実装が見つかれば入れる（見つからなければ入れず、代用品も使わない）", "include_standin が真なら仮の相手（#203）も入れる"],
#   "引数": {"config": "KadokaConfig", "include_standin": "仮の相手（MaruStandIn。#203）も加えるか", "maru_dir": "まるの実装ディレクトリ"},
#   "戻り値": {"opponents": "名前から、相手を作る関数への辞書"},
#   "副作用": {}
# }
def make_opponents(config: KadokaConfig, include_standin: bool = False, maru_dir: str | None = None) -> dict:
    from kadoka_maru_adapter import MaruOpponent, load_maru_modules

    opponents = {"random": lambda: RandomOpponent(config.seed)}
    if load_maru_modules(maru_dir) is not None:
        opponents["maru"] = lambda: MaruOpponent(config.seed, config.retry_limit, maru_dir)
    if include_standin:
        opponents["maru_standin"] = MaruStandIn
    return opponents


# {
#   "責務": {"run_baseline": "相手ごと・seed ごとに先後を入れ替えて対局し、勝敗と観測率を集める"},
#   "処理": ["seeds の各 seed で config の seed を差し替える", "各相手について、先手と後手を交互にした対局を games 局指す", "勝ち・負け・引き分け・未決着を数える", "拒否（IllegalMove）・記憶の参照・distraction の発生を数える", "決着した対局での勝ち割合と Wilson 下限を出す"],
#   "引数": {
#     "config": "KadokaConfig（seed は seeds で差し替える）",
#     "oracle": "CoreOracle",
#     "start_sfen": "開始局面",
#     "games": "相手・seed ごとの対局数（偶数推奨。先後を半分ずつにする）",
#     "max_plies": "手数の上限",
#     "seeds": "seed の一覧。省略時は config.seed だけ",
#     "include_standin": "仮の相手 MaruStandIn（#203）も測るか（既定は測らない）",
#     "maru_dir": "まるの実装ディレクトリ（省略時は環境変数・リポジトリ内を探す）",
#     "only": "測る相手の名前の一覧（省略時は見つかった全て）"
#   },
#   "戻り値": {"summary": "相手ごとに win・lose・draw・unresolved・illegal_reports・kadoka_turns・memory_hit_turns・distraction_events・games・decisive_win_rate・wilson_lower・black_games / white_games の勝ち・records を持つ辞書。ほか kadoka_version・opponent_versions・config・seeds"},
#   "副作用": {},
#   "エラー": {"KadokaError": "Core が未接続のとき、または games が 1 未満のとき"},
#   "補足": "勝ち越しの閾値は実測後に決める（#216）。ここでは勝ち割合と下限を記録するだけで、合否は決めない"
# }
def run_baseline(config: KadokaConfig, oracle, start_sfen: str, games: int, max_plies: int, seeds: list[int] | None = None, include_standin: bool = False, maru_dir: str | None = None, only: list[str] | None = None) -> dict:
    if not isinstance(games, int) or isinstance(games, bool) or games < 1:
        raise KadokaError("games は 1 以上の整数で指定してください")
    seed_list = list(seeds) if seeds else [config.seed]
    names = [name for name in make_opponents(config, include_standin, maru_dir) if only is None or name in only]
    summary: dict = {}
    opponent_versions: dict = {}
    for name in names:
        stats: dict = {
            "win": 0, "lose": 0, "draw": 0, "unresolved": 0, "illegal_reports": 0, "kadoka_turns": 0,
            "memory_hit_turns": 0, "distraction_events": 0, "games": 0,
            "as_black": {"win": 0, "lose": 0, "draw": 0}, "as_white": {"win": 0, "lose": 0, "draw": 0}, "records": [],
        }
        for seed in seed_list:
            seeded = replace(config, seed=seed)
            opponent = make_opponents(seeded, include_standin, maru_dir)[name]()
            opponent_versions[name] = opponent.version
            for index in range(games):
                player = KadokaPlayer(seeded)
                kadoka_is_black = index % 2 == 0
                game = play_game(player, opponent, oracle, start_sfen, kadoka_is_black, f"{name}-{seed}-{index}", max_plies)["game"]
                outcome = game["kadoka_result"]
                stats[outcome] += 1
                stats["as_black" if kadoka_is_black else "as_white"][outcome] += 1
                stats["unresolved"] += 1 if game["reason"].startswith("engine_attempt_limit") else 0
                stats["games"] += 1
                stats["illegal_reports"] += game["illegal_reports"]
                stats["kadoka_turns"] += game["kadoka_turns"]
                stats["memory_hit_turns"] += game["memory_hits"]
                stats["distraction_events"] += game["distraction_events"]
                stats["records"].append({**game, "seed": seed, "provenance": build_provenance(seeded)})
        decisive = stats["win"] + stats["lose"]
        stats["decisive_win_rate"] = round(stats["win"] / decisive, 4) if decisive else None
        stats["wilson_lower"] = round(wilson_lower(stats["win"], decisive), 4)
        summary[name] = stats
    return {
        "summary": summary,
        "kadoka_version": KADOKA_VERSION,
        "opponent_versions": opponent_versions,
        "seeds": seed_list,
        "games_per_seed": games,
        "max_plies": max_plies,
        "config": build_provenance(config)["config"],
    }


# {
#   "責務": {"write_games_jsonl": "対局の記録を games.jsonl（usi_match と同じ行の形）へ書く"},
#   "処理": ["各対局を moves・result・reason・plies の 1 行にする", "UTF-8 の行として書く"],
#   "引数": {"games": "play_game の game の一覧", "path": "出力先のパス"},
#   "戻り値": {"written": "書いた行数"},
#   "副作用": {"path": "ファイルを作るか上書きする"},
#   "補足": "書き出した games.jsonl は tools/league_dataset/export_games.py で Dataset Registry の形に変える（provenance は --generator-id に obake_kadoka と版を指定する）。拒否の記録はここへ入れない（write_rejected_jsonl が別に書く）"
# }
def write_games_jsonl(games: list[dict], path: Path) -> int:
    with Path(path).open("w", encoding="utf-8") as handle:
        for game in games:
            row = {key: game[key] for key in ("moves", "result", "reason", "plies")}
            handle.write(json.dumps(row, ensure_ascii=False) + "\n")
    return len(games)


# {
#   "責務": {"write_rejected_jsonl": "拒否された提案（rejected telemetry）を、対局の棋譜とは別のファイルへ書く"},
#   "処理": ["各対局の rejected を 1 件 1 行にする", "対局の識別子・かどかの版・seed を各行へ付ける"],
#   "引数": {"games": "run_baseline の records（rejected と provenance を持つ）", "path": "出力先のパス"},
#   "戻り値": {"written": "書いた行数"},
#   "副作用": {"path": "ファイルを作るか上書きする"},
#   "補足": "棋譜（games.jsonl）には混ぜない（#6 の分離）。教師の正解としても使わない"
# }
def write_rejected_jsonl(games: list[dict], path: Path) -> int:
    written = 0
    with Path(path).open("w", encoding="utf-8") as handle:
        for game in games:
            for entry in game.get("rejected", []):
                row = {"game_id": game["game_id"], "provenance": game.get("provenance"), "entry": entry}
                handle.write(json.dumps(row, ensure_ascii=False) + "\n")
                written += 1
    return written
