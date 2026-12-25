#!/usr/bin/env python3
"""外部 USI エンジン 2 つを対局させ、勝率と 95% Wilson 区間を出す CLI。

仕様の正本は doc/specifications/USI_MATCH_RUNNER.md。標準ライブラリだけで動く。
"""

import argparse
import concurrent.futures
import json
import math
import os
import queue
import random
import subprocess
import sys
import threading
import time

from branch_fluctuation import FluctuationProfile, choose_branch_move

# 95% 信頼区間の標準正規分布の両側 z 値
Z_95 = 1.959963984540054
# 開始局面生成で使う候補数（MultiPV）
OPENING_MULTIPV = 4
# 開始局面生成の go nodes
OPENING_NODES = 1000
# 開始局面を作り直す最大回数（途中で終局手が出た場合）
OPENING_RETRY_MAX = 20
# usi / isready の応答待ち秒数
HANDSHAKE_TIMEOUT_S = 60.0
# 標準エラーログを残す最大バイト数（末尾のみ）
STDERR_TAIL_BYTES = 20000
# 判定の表記
VERDICT_PASS = "合格"
VERDICT_FAIL = "不合格"
VERDICT_HOLD = "判定保留"


# {
#   "責務": {"ConfigError": "設定ファイルの内容が仕様に合わない時のエラー"}
# }
class ConfigError(Exception):
    pass


# {
#   "責務": {"EngineStartError": "エンジンの起動・初期化に失敗した時のエラー"}
# }
class EngineStartError(Exception):
    pass


# {
#   "責務": {"EngineTimeout": "bestmove が制限時間内に返らなかった時の通知"}
# }
class EngineTimeout(Exception):
    pass


# {
#   "責務": {"EngineCrash": "エンジンが終了・EOF した時の通知"}
# }
class EngineCrash(Exception):
    pass


# {
#   "責務": {"wilson_interval": "得点の 95% Wilson 区間を計算する"},
#   "処理": ["局数が 0 なら (0, 1) を返す", "Wilson の式で下限と上限を求める"],
#   "引数": {"score": "得点（勝ち + 0.5 * 引き分け）", "n": "局数"},
#   "戻り値": ["下限", "上限"]
# }
def wilson_interval(score, n):
    if n <= 0:
        return 0.0, 1.0
    p = score / n
    z2 = Z_95 * Z_95
    denom = 1.0 + z2 / n
    center = (p + z2 / (2.0 * n)) / denom
    half = Z_95 * math.sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denom
    return max(0.0, center - half), min(1.0, center + half)


# {
#   "責務": {"judge": "区間と閾値から合格・不合格・判定保留を決める"},
#   "処理": ["下限が閾値以上なら合格", "上限が閾値未満なら不合格", "それ以外は判定保留"],
#   "引数": {"lower": "区間の下限", "upper": "区間の上限", "threshold": "pass_threshold"},
#   "戻り値": {"verdict": "判定の文字列"}
# }
def judge(lower, upper, threshold):
    if lower >= threshold:
        return VERDICT_PASS
    if upper < threshold:
        return VERDICT_FAIL
    return VERDICT_HOLD


# {
#   "責務": {"summarize": "対局結果の一覧から集計と判定を作る"},
#   "処理": ["勝敗・引き分け・理由を数える", "得点と Wilson 区間を求める", "判定する"],
#   "引数": {"games": "対局結果の辞書のリスト", "threshold": "pass_threshold"},
#   "戻り値": {"summary": "summary.json の元になる辞書"}
# }
def summarize(games, threshold):
    a_win = sum(1 for g in games if g["result"] == "a_win")
    b_win = sum(1 for g in games if g["result"] == "b_win")
    draw = sum(1 for g in games if g["result"] == "draw")
    n = len(games)
    points = a_win + 0.5 * draw
    score = points / n if n else 0.0
    lower, upper = wilson_interval(points, n)
    reasons = {}
    for g in games:
        reasons[g["reason"]] = reasons.get(g["reason"], 0) + 1
    return {
        "games": n,
        "a_win": a_win,
        "b_win": b_win,
        "draw": draw,
        "score": score,
        "wilson_lower": lower,
        "wilson_upper": upper,
        "pass_threshold": threshold,
        "verdict": judge(lower, upper, threshold),
        "reasons": reasons,
    }

TIME_CONTROLS = ("per_move", "main_time_only")


# {
#   "責務": {"_require_int": "設定値が条件を満たす整数か検証する"},
#   "処理": ["bool を除く整数か確認する", "下限未満ならエラー"],
#   "引数": {"obj": "辞書", "key": "キー", "minimum": "許す最小値", "label": "エラー表示名"},
#   "戻り値": {"value": "検証済みの整数"},
#   "エラー": {"ConfigError": "整数でない、または下限未満"}
# }
def _require_int(obj, key, minimum, label):
    value = obj.get(key)
    if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
        raise ConfigError(f"{label} は {minimum} 以上の整数で指定してください")
    return value


# {
#   "責務": {"_validate_go": "match.go の時間制と項目の組み合わせを検証する"},
#   "処理": ["time_control が per_move か main_time_only か確かめる", "省略時は main_time_ms の有無で決める", "per_move は nodes か byoyomi_ms の一方だけ許す", "main_time_only は main_time_ms と stop_margin_ms が必須で nodes は併用可、byoyomi_ms は不可", "stop_margin_ms は残り時間の手前で我々が stop を送る余裕（ミリ秒）"],
#   "引数": {"go": "match.go の辞書"},
#   "戻り値": [],
#   "エラー": {"ConfigError": "未知の項目・不正な組み合わせ・整数でない値"}
# }
def _validate_go(go):
    mode = go.get("time_control")
    if mode is None:
        mode = "main_time_only" if "main_time_ms" in go else "per_move"
    if mode not in TIME_CONTROLS:
        raise ConfigError("match.go.time_control は per_move か main_time_only にしてください")
    keys = set(go.keys()) - {"time_control"}
    if mode == "per_move":
        if "main_time_ms" in keys:
            raise ConfigError("match.go.time_control が per_move のとき main_time_ms は指定できません")
        if "stop_margin_ms" in keys:
            raise ConfigError("match.go.time_control が per_move のとき stop_margin_ms は指定できません")
        if keys not in ({"nodes"}, {"byoyomi_ms"}):
            raise ConfigError("match.go は nodes か byoyomi_ms のどちらか一方だけを指定してください")
    else:
        if "byoyomi_ms" in keys:
            raise ConfigError("match.go.time_control が main_time_only のとき byoyomi_ms は指定できません")
        if not {"main_time_ms", "stop_margin_ms"} <= keys or not keys <= {"main_time_ms", "stop_margin_ms", "nodes"}:
            raise ConfigError("match.go は main_time_ms（必須）、stop_margin_ms（必須）、nodes（任意）だけを指定してください")
    for key in keys:
        _require_int(go, key, 1, "match.go." + key)


# {
#   "責務": {"validate_config": "設定辞書を検証し、既定値を補って返す"},
#   "処理": ["engines の a/b を検証する", "match の各項目を検証する", "go の時間制は _validate_go で検証する", "opening_plies は max_plies より小さいか確かめる"],
#   "引数": {"cfg": "JSON から読んだ設定辞書"},
#   "戻り値": {"cfg": "検証・補完済みの設定辞書"},
#   "エラー": {"ConfigError": "仕様に合わない設定"},
#   "補足": ["engines の args（文字列のリスト）は任意で、command の後ろに渡す引数"]
# }
def validate_config(cfg):
    if not isinstance(cfg, dict):
        raise ConfigError("設定のトップレベルはオブジェクトにしてください")
    engines = cfg.get("engines")
    if not isinstance(engines, dict):
        raise ConfigError("engines がありません")
    for side in ("a", "b"):
        eng = engines.get(side)
        if not isinstance(eng, dict):
            raise ConfigError(f"engines.{side} がありません")
        if not isinstance(eng.get("name"), str) or not eng["name"]:
            raise ConfigError(f"engines.{side}.name は空でない文字列にしてください")
        if not isinstance(eng.get("command"), str) or not eng["command"]:
            raise ConfigError(f"engines.{side}.command は空でない文字列にしてください")
        opts = eng.setdefault("options", {})
        if not isinstance(opts, dict):
            raise ConfigError(f"engines.{side}.options はオブジェクトにしてください")
        args = eng.setdefault("args", [])
        if not isinstance(args, list) or not all(isinstance(x, str) for x in args):
            raise ConfigError(f"engines.{side}.args は文字列のリストにしてください")
    match = cfg.get("match")
    if not isinstance(match, dict):
        raise ConfigError("match がありません")
    games = _require_int(match, "games", 2, "match.games")
    if games % 2 != 0:
        raise ConfigError("match.games は偶数にしてください")
    match.setdefault("seed", 1)
    _require_int(match, "seed", -(2**63), "match.seed")
    match.setdefault("max_plies", 320)
    _require_int(match, "max_plies", 1, "match.max_plies")
    match.setdefault("opening_plies", 8)
    _require_int(match, "opening_plies", 0, "match.opening_plies")
    if match["opening_plies"] >= match["max_plies"]:
        raise ConfigError("match.opening_plies は match.max_plies より小さくしてください")
    match.setdefault("jobs", 1)
    _require_int(match, "jobs", 1, "match.jobs")
    match.setdefault("timeout_margin_ms", 5000)
    _require_int(match, "timeout_margin_ms", 1, "match.timeout_margin_ms")
    match.setdefault("pass_threshold", 0.55)
    thr = match["pass_threshold"]
    if isinstance(thr, bool) or not isinstance(thr, (int, float)) or not 0.0 < thr < 1.0:
        raise ConfigError("match.pass_threshold は 0 より大きく 1 より小さい数にしてください")
    go = match.get("go")
    if not isinstance(go, dict):
        raise ConfigError("match.go がありません")
    _validate_go(go)
    if "fluctuation" in match:
        try:
            FluctuationProfile.from_dict(match["fluctuation"])
        except ValueError as exc:
            raise ConfigError(f"match.fluctuation の設定が不正です: {exc}") from exc
    return cfg


# {
#   "責務": {"load_config": "設定 JSON を読んで検証する"},
#   "処理": ["ファイルを読む", "JSON を解析する", "validate_config で検証する"],
#   "引数": {"path": "設定ファイルのパス"},
#   "戻り値": {"cfg": "検証済みの設定辞書"},
#   "エラー": {"ConfigError": "読めない、または内容が不正"}
# }
def load_config(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            cfg = json.load(f)
    except (OSError, ValueError) as exc:
        raise ConfigError(f"設定ファイルを読めません: {exc}") from exc
    return validate_config(cfg)


# {
#   "責務": {"UsiEngine": "外部 USI エンジン 1 プロセスとの入出力を扱う"},
#   "フィールド": {"proc": "子プロセス", "lines": "標準出力の行キュー", "stderr_path": "標準エラーの保存先"},
#   "処理": ["起動する", "読み取りスレッドで行をキューへ入れる", "期限付きで行を読む", "終了する"]
# }
class UsiEngine:
    # {
    #   "責務": {"__init__": "エンジンプロセスを起動し読み取りスレッドを始める"},
    #   "処理": ["Popen で起動する", "stdout 読み取りスレッドを開始する"],
    #   "引数": {"spec": "engines.a/b の設定", "stderr_path": "標準エラーの保存先"},
    #   "戻り値": [],
    #   "エラー": {"EngineStartError": "起動できない"}
    # }
    def __init__(self, spec, stderr_path):
        self.name = spec["name"]
        self.stderr_path = stderr_path
        self.lines = queue.Queue()
        # 直近の go で我々が stop を送ったか
        self.last_stopped = False
        try:
            self._err = open(stderr_path, "wb")
            self.proc = subprocess.Popen(
                [spec["command"]] + list(spec.get("args", [])),
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=self._err,
            )
        except OSError as exc:
            # 起動に失敗したら開いたログファイルを閉じる
            if getattr(self, "_err", None):
                self._err.close()
            raise EngineStartError(f"{self.name} を起動できません: {exc}") from exc
        threading.Thread(target=self._pump, daemon=True).start()

    # {
    #   "責務": {"_pump": "標準出力を行ごとにキューへ入れ、EOF で None を入れる"},
    #   "処理": ["行を読む", "デコードしてキューへ", "EOF で None"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def _pump(self):
        for raw in self.proc.stdout:
            self.lines.put(raw.decode("utf-8", errors="replace").rstrip("\r\n"))
        self.lines.put(None)

    # {
    #   "責務": {"send": "1 行をエンジンへ送る"},
    #   "処理": ["改行付きで書く", "flush する"],
    #   "引数": {"text": "送るコマンド"},
    #   "戻り値": [],
    #   "エラー": {"EngineCrash": "パイプが閉じている"}
    # }
    def send(self, text):
        try:
            self.proc.stdin.write((text + "\n").encode("utf-8"))
            self.proc.stdin.flush()
        except (OSError, ValueError) as exc:
            raise EngineCrash(f"{self.name} へ送信できません") from exc

    # {
    #   "責務": {"read_line": "期限までに 1 行を読む"},
    #   "処理": ["キューから待つ", "None なら EOF として crash", "時間切れなら timeout"],
    #   "引数": {"deadline": "time.monotonic の期限"},
    #   "戻り値": {"line": "読んだ行"},
    #   "エラー": {"EngineCrash": "EOF", "EngineTimeout": "期限超過"}
    # }
    def read_line(self, deadline):
        remaining = deadline - time.monotonic()
        try:
            line = self.lines.get(timeout=max(remaining, 0.0))
        except queue.Empty:
            raise EngineTimeout(self.name) from None
        if line is None:
            self.lines.put(None)
            raise EngineCrash(f"{self.name} が終了しました")
        return line

    # {
    #   "責務": {"wait_for": "指定の行が来るまで読み捨てる"},
    #   "処理": ["行を読む", "一致したら返す"],
    #   "引数": {"token": "期待する行", "timeout_s": "待ち秒数"},
    #   "戻り値": [],
    #   "エラー": {"EngineStartError": "時間切れ・終了"}
    # }
    def wait_for(self, token, timeout_s):
        deadline = time.monotonic() + timeout_s
        try:
            while self.read_line(deadline).strip() != token:
                pass
        except (EngineTimeout, EngineCrash) as exc:
            raise EngineStartError(f"{self.name} が {token} を返しませんでした") from exc

    # {
    #   "責務": {"handshake": "usi / setoption / isready の初期化を行う"},
    #   "処理": ["usi を送り usiok を待つ", "options を setoption する", "isready を送り readyok を待つ"],
    #   "引数": {"options": "setoption の辞書"},
    #   "戻り値": [],
    #   "エラー": {"EngineStartError": "初期化に失敗"}
    # }
    def handshake(self, options):
        try:
            self.send("usi")
            self.wait_for("usiok", HANDSHAKE_TIMEOUT_S)
            for key, value in options.items():
                self.send(f"setoption name {key} value {value}")
            self.send("isready")
            self.wait_for("readyok", HANDSHAKE_TIMEOUT_S)
            self.send("usinewgame")
        except EngineCrash as exc:
            raise EngineStartError(str(exc)) from exc

    # {
    #   "責務": {"go": "局面を送って go し、info と bestmove を集める。必要なら期限前に stop を送る"},
    #   "処理": ["position を送る", "go を送る", "stop_after_s を過ぎても bestmove が無ければ stop を 1 回だけ送る", "bestmove まで読む", "multipv ごとの pv 先頭手を集める"],
    #   "引数": {"moves": "開始局面からの指し手列", "go_args": "go の引数文字列", "wait_s": "待ち秒数", "stop_after_s": "この秒数（position 送信前から数える）で stop を送る。None なら送らない。0 以下なら go の直後に送る"},
    #   "戻り値": ["bestmove の手", "multipv 順の候補手リスト"],
    #   "副作用": {"last_stopped": "今回の go で stop を送ったら True"},
    #   "エラー": {"EngineTimeout": "期限超過", "EngineCrash": "終了"}
    # }
    def go(self, moves, go_args, wait_s, stop_after_s=None):
        begin = time.monotonic()
        self.last_stopped = False
        pos = "position startpos"
        if moves:
            pos += " moves " + " ".join(moves)
        self.send(pos)
        self.send("go " + go_args)
        deadline = time.monotonic() + wait_s
        stop_at = None if stop_after_s is None else begin + max(stop_after_s, 0.0)
        cands = {}
        while True:
            # stop 送信前は stop 時刻まで待ち、時刻に来たら stop を送って待ち続ける
            if stop_at is not None and not self.last_stopped:
                try:
                    line = self.read_line(min(stop_at, deadline))
                except EngineTimeout:
                    if time.monotonic() >= deadline:
                        raise
                    self.send("stop")
                    self.last_stopped = True
                    continue
            else:
                line = self.read_line(deadline)
            tokens = line.split()
            if not tokens:
                continue
            if tokens[0] == "info" and "pv" in tokens:
                i = tokens.index("pv")
                if i + 1 < len(tokens):
                    k = 1
                    if "multipv" in tokens:
                        j = tokens.index("multipv")
                        if j + 1 < len(tokens) and tokens[j + 1].isdigit():
                            k = int(tokens[j + 1])
                    cands[k] = tokens[i + 1]
            elif tokens[0] == "bestmove" and len(tokens) >= 2:
                return tokens[1], [cands[k] for k in sorted(cands)]

    # {
    #   "責務": {"close": "エンジンを終了し標準エラーを末尾だけに切り詰める"},
    #   "処理": ["quit を送る", "待って kill する", "ログを末尾だけ残す"],
    #   "引数": {},
    #   "戻り値": [],
    #   "副作用": {"stderr_path": "長い場合は末尾だけにする"}
    # }
    def close(self):
        try:
            self.send("quit")
        except EngineCrash:
            pass
        try:
            self.proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
        for stream in (self.proc.stdin, self.proc.stdout, self._err):
            try:
                stream.close()
            except OSError:
                pass
        try:
            size = os.path.getsize(self.stderr_path)
            if size > STDERR_TAIL_BYTES:
                with open(self.stderr_path, "rb") as f:
                    f.seek(size - STDERR_TAIL_BYTES)
                    tail = f.read()
                with open(self.stderr_path, "wb") as f:
                    f.write(tail)
        except OSError:
            pass


# {
#   "責務": {"_go_args": "go の引数文字列と待ち秒数を作る"},
#   "処理": ["per_move は nodes か byoyomi を選ぶ", "main_time_only は clocks から wtime btime を作り nodes があれば併記する", "待ち時間は上限（main_time_only は手番側の残り）+ timeout_margin_ms"],
#   "引数": {"match": "match 設定", "clocks": "main_time_only のときの {\"black\": 残りms, \"white\": 残りms}。per_move では None", "mover_color": "手番の色（black か white）。per_move では未使用"},
#   "戻り値": ["go の引数文字列", "待ち秒数"]
# }
def _go_args(match, clocks=None, mover_color="black"):
    go = match["go"]
    margin = match["timeout_margin_ms"]
    if "main_time_ms" in go:
        text = f"wtime {clocks['white']} btime {clocks['black']}"
        if "nodes" in go:
            text = f"nodes {go['nodes']} " + text
        return text, (max(clocks[mover_color], 0) + margin) / 1000.0
    if "nodes" in go:
        return f"nodes {go['nodes']}", margin / 1000.0
    return f"byoyomi {go['byoyomi_ms']}", (go["byoyomi_ms"] + margin) / 1000.0


# {
#   "責務": {"_consume_clock": "手番側の残り時間から実測の経過を引き、切れたか判定する"},
#   "処理": ["clocks の手番の色から elapsed_ms を引く", "0 以下なら切れとみなす"],
#   "引数": {"clocks": "色ごとの残りms（破壊的に更新する）", "color": "手番の色", "elapsed_ms": "経過ミリ秒（整数）"},
#   "戻り値": {"forfeit": "残りが 0 以下になったら True"},
#   "副作用": {"clocks": "手番側の残りを更新する"}
# }
def _consume_clock(clocks, color, elapsed_ms):
    clocks[color] -= int(elapsed_ms)
    return clocks[color] <= 0


# {
#   "責務": {"play_game": "1 局を指して結果の辞書を返す"},
#   "処理": ["エンジン 2 つを起動・初期化する", "開始局面が無ければ乱数で作る", "設定があれば分岐の手数の間だけ MultiPV を top_k にして揺らぎの手を選ぶ", "手番のエンジンへ go し（main_time_only は残り - stop_margin_ms で stop を送る）、手ごとの消費時間を move_times に記録する（main_time_only は手番ごとの残りを減らし time_forfeit を判定。切れた手も記録する）", "エンジンを閉じる"],
#   "引数": {"cfg": "検証済み設定", "game_no": "局番号", "opening_idx": "開始局面の番号", "a_is_black": "a が先手か", "opening": "開始局面の手列か None", "rng": "開始局面用の乱数", "out_dir": "出力先", "abort": "中断イベント"},
#   "戻り値": ["結果の辞書（moves・move_times を含む。moves は開始局面の手から始まる全手列、move_times の各要素は ply・color・elapsed_ms・budget_ms・remaining_after_ms・stopped。stopped は我々が stop を送った手）", "開始局面の手列"],
#   "エラー": {"EngineStartError": "起動・初期化・開始局面生成の失敗"}
# }
def play_game(cfg, game_no, opening_idx, a_is_black, opening, rng, out_dir, abort):
    match = cfg["match"]
    go_args, wait_s = _go_args(match, {"black": 0, "white": 0})
    clocks = None
    if "main_time_ms" in match["go"]:
        clocks = {"black": match["go"]["main_time_ms"], "white": match["go"]["main_time_ms"]}
    sides = {}
    engines = {}
    # 揺らぎは設定があり、かつ開始局面の後の手数が branch_depth 未満の手だけに入れる（無ければ決定的に指す）
    profile = FluctuationProfile.from_dict(match["fluctuation"]) if "fluctuation" in match else None
    branch_rng = random.Random(f"{match['seed']}:fluctuation:{game_no}")
    # 各エンジンの現在の MultiPV（揺らぎの候補取得に合わせて切り替える）
    multipv = {"a": 1, "b": 1}
    try:
        for side in ("a", "b"):
            path = os.path.join(out_dir, f"engine_stderr_g{game_no}_{side}.log")
            spec = cfg["engines"][side]
            engines[side] = UsiEngine(spec, path)
            engines[side].handshake(spec["options"])
        sides = {"black": "a" if a_is_black else "b", "white": "b" if a_is_black else "a"}
        if opening is None:
            opening = _make_opening(engines, sides, match, rng)
        moves = list(opening)
        # 揺らぎの手数（branch_depth）は開始局面の後から数える
        start_len = len(moves)
        # 送信時の EngineCrash は起動失敗として扱い、中断処理に乗せる
        try:
            for e in engines.values():
                e.send("setoption name MultiPV value 1")
        except EngineCrash as exc:
            raise EngineStartError(str(exc)) from exc
        result, reason = "draw", "max_plies"
        # 手ごとの消費時間の記録（ply・color・elapsed_ms・budget_ms・remaining_after_ms・stopped）
        move_times = []
        while len(moves) < match["max_plies"]:
            if abort.is_set():
                raise EngineStartError("他の対局の失敗により中断しました")
            mover = sides["black"] if len(moves) % 2 == 0 else sides["white"]
            other = "b" if mover == "a" else "a"
            color = "black" if len(moves) % 2 == 0 else "white"
            if clocks is not None:
                go_args, wait_s = _go_args(match, clocks, color)
            # 思考の上限: main_time_only は go 前の手番側の残り、per_move は byoyomi（取れなければ None）
            budget_ms = clocks[color] if clocks is not None else match["go"].get("byoyomi_ms")
            # main_time_only は、残りから stop_margin_ms を引いた時点で stop を送り、エンジンの超過を防ぐ
            stop_after_s = None
            if clocks is not None:
                stop_after_s = (clocks[color] - match["go"]["stop_margin_ms"]) / 1000.0
            # 揺らぎの手だけ MultiPV を top_k にして上位候補を取る。それ以外は 1 に戻す
            branch_ply = len(moves) - start_len
            want = profile.top_k if profile is not None and branch_ply < profile.branch_depth else 1
            started = time.monotonic()
            try:
                if multipv[mover] != want:
                    engines[mover].send(f"setoption name MultiPV value {want}")
                    multipv[mover] = want
                best, cands = engines[mover].go(moves, go_args, wait_s, stop_after_s)
            except EngineTimeout:
                result, reason = f"{other}_win", "timeout"
                break
            except EngineCrash:
                result, reason = f"{other}_win", "crash"
                break
            # 実測の経過ms（整数）。切れた手も記録に残すため、時間切れ判定より前に記録する
            elapsed_ms = int((time.monotonic() - started) * 1000.0)
            forfeit = False
            remaining_after_ms = None
            if clocks is not None:
                forfeit = _consume_clock(clocks, color, elapsed_ms)
                remaining_after_ms = clocks[color]
            move_times.append({
                "ply": len(moves) + 1,
                "color": color,
                "elapsed_ms": elapsed_ms,
                "budget_ms": budget_ms,
                "remaining_after_ms": remaining_after_ms,
                "stopped": bool(clocks is not None and engines[mover].last_stopped),
            })
            if forfeit:
                result, reason = f"{other}_win", "time_forfeit"
                break
            if best == "resign":
                result, reason = f"{other}_win", "resign"
                break
            if best == "win":
                result, reason = f"{mover}_win", "win"
                break
            if best == "none":
                result, reason = f"{other}_win", "none"
                break
            if profile is not None and branch_ply < profile.branch_depth:
                # 最善手を先頭にした候補から揺らぎを入れて 1 手を選ぶ
                ordered = [best] + [c for c in cands if c != best]
                best = choose_branch_move(ordered, branch_rng, profile, branch_ply)
            moves.append(best)
        record = {
            "game": game_no,
            "opening": opening_idx,
            "a_is_black": a_is_black,
            "result": result,
            "reason": reason,
            "plies": len(moves),
            "opening_moves": list(opening),
            # 開始局面の手から対局中に指した全手（終局手は含めない。len は plies と一致する）
            "moves": list(moves),
            "move_times": move_times,
        }
        return record, list(opening)
    finally:
        for e in engines.values():
            e.close()


# {
#   "責務": {"_make_opening": "エンジンの上位候補から乱数で開始局面を作る"},
#   "処理": ["MultiPV を設定する", "手番エンジンへ go nodes 1000 する", "候補から乱数で 1 手選ぶ", "opening_plies 手まで繰り返す", "終局手が出たら開始局面を作り直す（最大 OPENING_RETRY_MAX 回）"],
#   "引数": {"engines": "a/b のエンジン", "sides": "先手・後手の担当", "match": "match 設定", "rng": "乱数（作り直しでも同じものを使う）"},
#   "戻り値": {"moves": "開始局面の手列"},
#   "エラー": {"EngineStartError": "候補が得られない・応答がない・終了・作り直しても終局手しか出ない"}
# }
def _make_opening(engines, sides, match, rng):
    # MultiPV の設定送信中に終了したエンジンは起動失敗として扱う
    try:
        for e in engines.values():
            e.send(f"setoption name MultiPV value {OPENING_MULTIPV}")
    except EngineCrash as exc:
        raise EngineStartError(str(exc)) from exc
    wait_s = match["timeout_margin_ms"] / 1000.0 + 30.0
    # 終局手が出た開始局面は捨てて、最大 OPENING_RETRY_MAX 回まで作り直す
    for _ in range(OPENING_RETRY_MAX):
        moves = []
        valid = True
        for _ in range(match["opening_plies"]):
            mover = sides["black"] if len(moves) % 2 == 0 else sides["white"]
            try:
                best, cands = engines[mover].go(moves, f"nodes {OPENING_NODES}", wait_s)
            except (EngineTimeout, EngineCrash) as exc:
                raise EngineStartError(f"開始局面の生成中に {mover} が応答しません") from exc
            if not cands:
                cands = [best]
            pick = rng.choice(cands)
            if pick in ("resign", "win", "none"):
                valid = False
                break
            moves.append(pick)
        if valid:
            return moves
    raise EngineStartError("開始局面の生成中に指し手が得られませんでした")


# {
#   "責務": {"run_pair": "同じ開始局面を先後入れ替えて 2 局指す"},
#   "処理": ["seed と番号から乱数を作る", "fixed_opening があればそれを 1 局目の開始局面にし、無ければ 1 局目（a 先手）で開始局面を作る", "2 局目（a 後手）で同じ開始局面を使う", "各局の結果を書き込み関数へ渡す"],
#   "引数": {"cfg": "設定", "pair_idx": "開始局面の番号", "out_dir": "出力先", "emit": "結果を保存する関数", "abort": "中断イベント", "fixed_opening": "外部から与える開始局面の手列か None（None なら乱数で作る）"},
#   "戻り値": {"records": "2 局分の結果"}
# }
def run_pair(cfg, pair_idx, out_dir, emit, abort, fixed_opening=None):
    seed = cfg["match"]["seed"]
    rng = random.Random(f"{seed}:{pair_idx}")
    records = []
    # 外部の開始局面（openings）が与えられた時は、その手列を 2 局とも使う（乱数で作らない）
    opening = None if fixed_opening is None else list(fixed_opening)
    for k, a_is_black in enumerate((True, False)):
        rec, opening = play_game(cfg, pair_idx * 2 + k, pair_idx, a_is_black, opening, rng, out_dir, abort)
        emit(rec)
        records.append(rec)
    return records


# {
#   "責務": {"_validate_openings": "外部から与えた開始局面の列の件数と形式を検査する（開始局面の生成計画は呼び出し側の責務）"},
#   "処理": ["列であることと件数（ペア数と一致）を確かめる", "各開始局面が文字列の列（USI の手）であることを確かめる"],
#   "引数": {"openings": "ペアごとの開始局面の手列の列", "pairs": "ペア数（match.games / 2）"},
#   "戻り値": {"None": "検査に通れば何も返さない"},
#   "エラー": {"ConfigError": "件数が一致しない、または手列の形式が不正"}
# }
def _validate_openings(openings, pairs):
    if not isinstance(openings, list):
        raise ConfigError("openings は開始局面の手列のリストにしてください")
    if len(openings) != pairs:
        raise ConfigError(f"openings の件数（{len(openings)}）は match.games / 2（{pairs}）と一致させてください")
    for i, moves in enumerate(openings):
        if not isinstance(moves, list) or not all(isinstance(m, str) for m in moves):
            raise ConfigError(f"openings[{i}] は USI の手（文字列）のリストにしてください")


# {
#   "責務": {"run_match": "設定どおりに全対局を並列実行して集計を書き出す"},
#   "処理": ["openings があれば件数（ペア数）と手列の形式を検証する", "出力先を作る", "ペアを jobs 並列で実行する（openings の i 番目を i 番目のペアの開始局面にする）", "games.jsonl に追記する", "summary.json を書く"],
#   "引数": {"cfg": "検証済み設定", "out_dir": "出力先", "jobs": "並列数", "openings": "ペアごとの開始局面の手列の列か None（None なら従来どおり乱数で作る。件数は match.games / 2 と一致する必要がある）"},
#   "戻り値": {"summary": "集計辞書"},
#   "エラー": {"ConfigError": "openings の件数や形式が不正", "EngineStartError": "いずれかの対局でエンジン起動などに失敗", "その他の例外": "想定外の失敗も中断して最初の例外をそのまま再送出する"},
#   "副作用": {"out_dir": "games.jsonl・summary.json・エンジンの標準エラーを作る"}
# }
def run_match(cfg, out_dir, jobs, openings=None):
    pairs = cfg["match"]["games"] // 2
    if openings is not None:
        _validate_openings(openings, pairs)
    os.makedirs(out_dir, exist_ok=True)
    games_path = os.path.join(out_dir, "games.jsonl")
    lock = threading.Lock()
    abort = threading.Event()
    results = []
    with open(games_path, "w", encoding="utf-8") as fp:

        # 結果を排他しつつ 1 行追記する
        def emit(rec):
            with lock:
                fp.write(json.dumps(rec, ensure_ascii=False) + "\n")
                fp.flush()
                results.append(rec)

        error = None
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            # openings が無い時は従来どおり各ペアが乱数で開始局面を作る（fixed_opening=None）
            futures = [
                pool.submit(run_pair, cfg, i, out_dir, emit, abort, None if openings is None else openings[i])
                for i in range(pairs)
            ]
            for fut in futures:
                try:
                    fut.result()
                except Exception as exc:
                    # 想定外の例外も含め、他の対局を中断してから最初の例外を伝える
                    if error is None:
                        error = exc
                    abort.set()
        if error is not None:
            raise error
    results.sort(key=lambda r: r["game"])
    summary = summarize(results, cfg["match"]["pass_threshold"])
    summary["engines"] = {s: cfg["engines"][s]["name"] for s in ("a", "b")}
    summary["seed"] = cfg["match"]["seed"]
    summary["openings"] = {}
    for r in results:
        summary["openings"][str(r["opening"])] = r["opening_moves"]
    with open(os.path.join(out_dir, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)
    return summary


# {
#   "責務": {"main": "引数を解析して対局を実行し終了コードを返す"},
#   "処理": ["引数を解析する", "設定を読む", "対局を実行する", "終了コードを決める"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "0 完走 / 1 設定・起動の失敗 / 3 --require-pass で合格以外"}
# }
# {
#   "責務": {"_use_utf8_output": "標準出力と標準エラーを UTF-8 にし、日本語の表示で文字コードの例外を起こさない"},
#   "処理": ["reconfigure が使えるストリームだけ encoding=utf-8 に切り替える", "変換できない文字は ? にする"],
#   "引数": {},
#   "戻り値": {},
#   "副作用": "sys.stdout と sys.stderr の文字コードを変更する",
#   "補足": "Windows の既定コードページ（cp1252 など）で日本語の出力が失敗するのを防ぐ"
# }
def _use_utf8_output():
    # 標準出力と標準エラーを UTF-8 にする（reconfigure が無い環境では何もしない）
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")


# {
#   "責務": {"_load_openings": "--openings の JSON（ペアごとの開始局面の手列の列）を読む"},
#   "処理": ["ファイルを UTF-8 の JSON として読む", "読めない・JSON として不正なら ConfigError にする", "形式と件数の検査は run_match の _validate_openings に任せる"],
#   "引数": {"path": "開始局面の列の JSON のパス"},
#   "戻り値": {"openings": "読んだ開始局面の列（JSON の値そのまま）"},
#   "副作用": ["ファイルを読む"],
#   "エラー": {"ConfigError": "ファイルが読めない・JSON として不正な時"}
# }
def _load_openings(path):
    try:
        with open(path, encoding="utf-8") as fp:
            return json.load(fp)
    except (OSError, json.JSONDecodeError) as exc:
        raise ConfigError(f"--openings を読めません: {exc}") from exc


def main(argv=None):
    parser = argparse.ArgumentParser(description="USI エンジン対局ランナー")
    parser.add_argument("--config", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--jobs", type=int, default=None)
    parser.add_argument("--require-pass", action="store_true")
    parser.add_argument("--openings", default=None, help="ペアごとの開始局面の手列の JSON（省略時は乱数で作る）")
    args = parser.parse_args(argv)
    _use_utf8_output()
    try:
        cfg = load_config(args.config)
        jobs = args.jobs if args.jobs is not None else cfg["match"]["jobs"]
        if jobs < 1:
            raise ConfigError("--jobs は 1 以上にしてください")
        openings = None if args.openings is None else _load_openings(args.openings)
        summary = run_match(cfg, args.out, jobs, openings=openings)
    except (ConfigError, EngineStartError) as exc:
        print(f"エラー: {exc}", file=sys.stderr)
        return 1
    print(
        f"games={summary['games']} W/L/D={summary['a_win']}/{summary['b_win']}/{summary['draw']} "
        f"score={summary['score']:.4f} "
        f"CI95=[{summary['wilson_lower']:.4f}, {summary['wilson_upper']:.4f}] 判定={summary['verdict']}"
    )
    if args.require_pass and summary["verdict"] != VERDICT_PASS:
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())
