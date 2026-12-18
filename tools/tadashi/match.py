# 対局（League の raw・safe の二つの運用）と、対局からの観測（emergent）の集計。
# raw は合法手の事前マスクをせず、違法手は反則（モデルの敗北）として記録する。
# safe は違法な提案を telemetry に残して再提案し、上限を超えた時だけ合法手（環境側の一覧）で補う。補う前の合法率は別に残す。
# 対局の勝敗は観測のみで、学習の報酬には使わない。

from __future__ import annotations

import json
from collections import Counter
from pathlib import Path
from typing import Dict, List

from .env import EvalOracle, TrainingEnvironment
from .model import TadashiPolicy, sample_actions
from .observation import encode_observation, parse_board, summarize_king_safety
from .vocab import index_to_usi, square_index

STARTPOS = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# 運用の名前（raw は違法手を反則にする、safe は再提案と補いを行う）
MODES = ("raw", "safe")
# safe の再提案の上限。仮の値（#318）
SAFE_ATTEMPTS_DEFAULT = 8  # 仮の値（#318）
# 対局の手数の上限。仮の値（#318）
MAX_PLIES_DEFAULT = 80  # 仮の値（#318）


# {
#   "責務": {"play_game": "モデル（先手）と合法手をランダムに選ぶ相手（後手）で1局を指し、記録を返す"},
#   "処理": ["平手から始める", "モデルの番は分布から候補を抽出し、審判の 1/0 で合否を得る", "raw は違法なら反則、safe は再提案の後に合法手で補う", "相手の番は環境の合法手からランダムに選ぶ", "手数の上限・合法手なし・反則で止める", "取り・成り・駒打ち・同一局面の再出現を数える"],
#   "引数": {"device": "learning_core の Device", "model": "方策モデル", "oracle": "評価専用の審判（合法手一覧と局面進行）", "env": "学習と同じ二値だけの審判（モデルの提案の合否）", "mode": "raw か safe", "attempts": "モデルが提案する回数（raw は 1）", "max_plies": "手数の上限", "rng": "乱数生成器", "telemetry": "提案1件ごとの記録の追加先（list）", "game_id": "対局の番号"},
#   "戻り値": {"game": "result・plies・captures・promotions・drops・repeats・model_illegal・fallbacks・king_sfens（各手番の局面）を含む辞書"},
#   "副作用": {"telemetry": "提案1件ごとの記録を追加する"},
#   "補足": ["結果 model_illegal は raw の反則。fallback は safe で合法手に補った回数", "合法手が無い側の敗北は仮の扱い（詰みと区別せず、#318 で扱いを確定する）"]
# }
def play_game(device, model: TadashiPolicy, oracle: EvalOracle, env: TrainingEnvironment, mode: str, attempts: int, max_plies: int, rng, telemetry: list, game_id: int) -> Dict[str, object]:
    torch = device.torch
    if mode not in MODES:
        raise ValueError(f"運用の名前が未知です: {mode}")
    sfen = STARTPOS
    seen: Counter = Counter()
    captures = promotions = drops = repeats = fallbacks = 0
    model_illegal = False
    result = "draw_cap"
    plies = 0
    king_sfens: List[str] = []
    for ply in range(max_plies):
        side = sfen.split(" ")[1]
        # 観測のみ：局面を記録し玉の状態を集計する（学習の報酬には使わない、#318 emergent 指標）
        king_sfens.append(sfen)
        used_fallback = False
        if side == "b":
            chosen = None
            for attempt in range(attempts):
                observation = torch.tensor(encode_observation(sfen), dtype=torch.float32, device=device.torch_device)
                actions, _probs = sample_actions(device, model, observation, 1)
                usi = index_to_usi(int(actions[0]))
                bit = env.judge_batch(sfen, [usi])[0]
                telemetry.append({"game": game_id, "ply": ply, "attempt": attempt, "mode": mode, "proposed": usi, "legal": bit, "fallback": False, "sfen": sfen})
                if bit == 1:
                    chosen = usi
                    break
            if chosen is None:
                if mode == "raw":
                    model_illegal = True
                    result = "model_illegal"
                    break
                legal = sorted(oracle.legal_moves(sfen))
                if not legal:
                    result = "no_legal_moves_loss"
                    break
                chosen = rng.choice(legal)
                used_fallback = True
                fallbacks += 1
                telemetry.append({"game": game_id, "ply": ply, "attempt": attempts, "mode": mode, "proposed": chosen, "legal": 1, "fallback": True, "sfen": sfen})
        else:
            legal = sorted(oracle.legal_moves(sfen))
            if not legal:
                result = "model_wins_no_legal"
                break
            chosen = rng.choice(legal)
        cells = parse_board(sfen.split(" ")[0])
        # 集計はモデル自身の指し手だけを数える（補った合法手は含めない）
        own = side == "b" and not used_fallback
        if "*" in chosen:
            drops += 1 if own else 0
        else:
            target = square_index(chosen[2:4])
            if cells[target] != 0 and own:
                captures += 1
            if chosen.endswith("+") and own:
                promotions += 1
        sfen = oracle.play(sfen, chosen)
        plies += 1
        key = " ".join(sfen.split(" ")[:3])
        seen[key] += 1
        if seen[key] >= 2:
            repeats += 1
    return {
        "game": game_id,
        "result": result,
        "plies": plies,
        "captures": captures,
        "promotions": promotions,
        "drops": drops,
        "king_sfens": king_sfens,
        "repeats": repeats,
        "model_illegal": model_illegal,
        "fallbacks": fallbacks,
    }


# {
#   "責務": {"summarize_match": "対局記録と提案の記録から、勝敗・反則・提案の合法率・emergent 指標を集計する"},
#   "処理": ["結果の種類ごとに数える", "手数・取り・成り・駒打ち・再出現を割合にする", "提案の合法率（補う前）と補った回数を別に出す", "各局面の玉の状態（観測値）を先手・後手ごとに平均する"],
#   "引数": {"games": "play_game の結果の列", "telemetry": "提案記録の列"},
#   "戻り値": {"summary": "games・結果の数・raw_proposal_legal_rate・fallback_rate・エミッション指標を含む辞書"}
# }
def summarize_match(games: List[Dict[str, object]], telemetry: List[Dict[str, object]]) -> Dict[str, object]:
    total_plies = sum(int(g["plies"]) for g in games) or 1
    results = Counter(str(g["result"]) for g in games)
    proposals = [t for t in telemetry if not t["fallback"]]
    legal_proposals = sum(int(t["legal"]) for t in proposals)
    fallback_count = sum(1 for t in telemetry if t["fallback"])
    return {
        "games": len(games),
        "results": dict(results),
        "raw_proposal_legal_rate": legal_proposals / len(proposals) if proposals else 0.0,
        "proposals": len(proposals),
        "fallbacks": fallback_count,
        "capture_rate_per_ply": sum(int(g["captures"]) for g in games) / total_plies,
        "promotion_rate_per_ply": sum(int(g["promotions"]) for g in games) / total_plies,
        "drop_rate_per_ply": sum(int(g["drops"]) for g in games) / total_plies,
        "repetition_rate_per_ply": sum(int(g["repeats"]) for g in games) / total_plies,
        "mean_plies": sum(int(g["plies"]) for g in games) / len(games) if games else 0.0,
        "king_safety": summarize_king_safety([s for g in games for s in g.get("king_sfens", [])]),
    }


# {
#   "責務": {"write_telemetry": "提案1件ごとの記録を JSON Lines で保存する"},
#   "処理": ["ディレクトリを作る", "1件を1行の JSON にして書く"],
#   "引数": {"path": "保存先", "records": "記録の列"},
#   "戻り値": {"path": "保存したパス"},
#   "副作用": {"ファイル": "指定のパスへ書き込む"}
# }
def write_telemetry(path: Path, records: List[Dict[str, object]]) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as handle:
        for record in records:
            handle.write(json.dumps(record, ensure_ascii=False) + "\n")
    return path
