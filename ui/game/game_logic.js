/*
 * 対局画面の純粋な計算（DOM に触れない）。
 *
 * 盤面の添字・USI の升目・合法手からの行き先・成りの選択・表示文言を扱う。
 * 対局の進行と合法手の判定は、対局プロセス（C++）が行う。ここでは表示と入力の組み立てだけをする。
 * node で単体テストできるように、module.exports も出す（ブラウザでは window.GameLogic になる）。
 */
(function (root) {
  "use strict";

  // 盤面の駒記号（SFEN の文字）を、画面の日本語の名前にする
  var PIECE_NAMES = {
    P: "歩", L: "香", N: "桂", S: "銀", G: "金", B: "角", R: "飛", K: "玉",
    "+P": "と", "+L": "成香", "+N": "成桂", "+S": "成銀", "+B": "馬", "+R": "龍"
  };

  // 持ち駒の並び（画面に出す順）
  var HAND_ORDER = ["P", "L", "N", "S", "G", "B", "R"];

  // 段の英字（USI の段）。1 は a、9 は i
  var RANK_LETTERS = "abcdefghi";

  /*
{
  "責務": { "pieceName": "駒記号を画面の日本語の名前にする" },
  "処理": ["既知の記号なら対応する名前を返す", "未知や空なら空文字を返す"],
  "引数": { "letter": "SFEN の駒記号（成りは + 付き）" },
  "戻り値": { "name": "日本語の駒名。空なら空文字" },
  "副作用": [],
  "エラー": {}
}
  */
  function pieceName(letter) {
    return Object.prototype.hasOwnProperty.call(PIECE_NAMES, letter) ? PIECE_NAMES[letter] : "";
  }

  /*
{
  "責務": { "parseCell": "盤面の1マスの駒記号から、手番の色と駒の記号を取り出す" },
  "処理": ["空なら color と letter を null にする", "大文字は先手、小文字は後手とする", "成りの + は記号に残す"],
  "引数": { "cell": "盤面の1マスの文字（空は空文字）" },
  "戻り値": { "piece": "color（black・white・null）と letter（駒の記号・null）を持つ" },
  "副作用": [],
  "エラー": {}
}
  */
  function parseCell(cell) {
    if (!cell) {
      return { color: null, letter: null };
    }
    var plain = cell.replace("+", "");
    var color = plain === plain.toUpperCase() ? "black" : "white";
    return { color: color, letter: cell.charAt(0) === "+" ? "+" + plain.toUpperCase() : plain.toUpperCase() };
  }

  /*
{
  "責務": { "indexToSquare": "盤面の添字を USI の升目（例: 7g）にする" },
  "処理": ["添字から筋と段を求める（添字 0 は 9一）", "筋は数字、段は英字にする"],
  "引数": { "index": "盤面の添字（0 から 80）" },
  "戻り値": { "square": "USI の升目（例: 9a）" },
  "副作用": [],
  "エラー": {}
}
  */
  function indexToSquare(index) {
    var file = 9 - (index % 9);
    var rank = Math.floor(index / 9) + 1;
    return String(file) + RANK_LETTERS.charAt(rank - 1);
  }

  /*
{
  "責務": { "squareToIndex": "USI の升目（例: 7g）を盤面の添字にする" },
  "処理": ["筋と段を読む", "形が不正なら -1 を返す", "添字に直す"],
  "引数": { "square": "USI の升目" },
  "戻り値": { "index": "盤面の添字。不正なら -1" },
  "副作用": [],
  "エラー": {}
}
  */
  function squareToIndex(square) {
    if (typeof square !== "string" || square.length !== 2) {
      return -1;
    }
    var file = Number(square.charAt(0));
    var rank = RANK_LETTERS.indexOf(square.charAt(1)) + 1;
    if (!(file >= 1 && file <= 9) || rank < 1) {
      return -1;
    }
    return (rank - 1) * 9 + (9 - file);
  }

  /*
{
  "責務": { "parseMove": "USI の指し手を、移動か打ちかの形に分ける" },
  "処理": ["打ち（P*5e）なら drop を持つ形にする", "通常手（7g7f・2c2b+）なら from・to・promote を持つ形にする", "形が合わなければ null を返す"],
  "引数": { "usi": "USI の指し手" },
  "戻り値": { "move": "drop・from・to・promote を持つ。不正なら null" },
  "副作用": [],
  "エラー": {}
}
  */
  function parseMove(usi) {
    if (typeof usi !== "string") {
      return null;
    }
    if (usi.length === 4 && usi.charAt(1) === "*") {
      return { drop: usi.charAt(0), from: null, to: usi.slice(2, 4), promote: false };
    }
    if (usi.length === 4 || usi.length === 5) {
      var promote = usi.length === 5;
      if (promote && usi.charAt(4) !== "+") {
        return null;
      }
      return { drop: null, from: usi.slice(0, 2), to: usi.slice(2, 4), promote: promote };
    }
    return null;
  }

  /*
{
  "責務": { "destinationsFrom": "選んだ駒の升から行ける升を、合法手から集める" },
  "処理": ["合法手を1つずつ読む", "移動の from が一致するものを集める", "同じ升は1つにまとめる"],
  "引数": {
    "legalMoves": "合法手の USI の並び",
    "from": "選んだ升の USI"
  },
  "戻り値": { "squares": "行ける升の USI の並び（重複なし）" },
  "副作用": [],
  "エラー": {}
}
  */
  function destinationsFrom(legalMoves, from) {
    var seen = {};
    var squares = [];
    (legalMoves || []).forEach(function (usi) {
      var move = parseMove(usi);
      if (!move || move.drop !== null || move.from !== from || seen[move.to]) {
        return;
      }
      seen[move.to] = true;
      squares.push(move.to);
    });
    return squares;
  }

  /*
{
  "責務": { "dropDestinations": "選んだ持ち駒を打てる升を、合法手から集める" },
  "処理": ["合法手を1つずつ読む", "打ちで駒の記号が一致するものの行き先を集める"],
  "引数": {
    "legalMoves": "合法手の USI の並び",
    "letter": "持ち駒の記号（P・L・N・S・G・B・R）"
  },
  "戻り値": { "squares": "打てる升の USI の並び" },
  "副作用": [],
  "エラー": {}
}
  */
  function dropDestinations(legalMoves, letter) {
    var squares = [];
    (legalMoves || []).forEach(function (usi) {
      var move = parseMove(usi);
      if (move && move.drop === letter) {
        squares.push(move.to);
      }
    });
    return squares;
  }

  /*
{
  "責務": { "promotionChoice": "移動先で成りと不成りのどちらが合法かを調べる" },
  "処理": ["from から to への手を合法手から探す", "成りと不成りの両方があるかを判定する"],
  "引数": {
    "legalMoves": "合法手の USI の並び",
    "from": "移動元の升",
    "to": "移動先の升"
  },
  "戻り値": { "choice": "both（選ばせる）・promote（成りのみ）・plain（不成りのみ）・none（合法手に無い）" },
  "副作用": [],
  "エラー": {}
}
  */
  function promotionChoice(legalMoves, from, to) {
    var plain = false;
    var promoted = false;
    (legalMoves || []).forEach(function (usi) {
      var move = parseMove(usi);
      if (!move || move.drop !== null || move.from !== from || move.to !== to) {
        return;
      }
      if (move.promote) {
        promoted = true;
      } else {
        plain = true;
      }
    });
    if (plain && promoted) {
      return "both";
    }
    if (promoted) {
      return "promote";
    }
    return plain ? "plain" : "none";
  }

  /*
{
  "責務": { "reasonMessage": "対局プロセスが返した拒否の理由を、画面の文言にする" },
  "処理": ["既知の理由は対応する文言を返す", "未知の理由は一般の文言にする"],
  "引数": { "reason": "拒否の理由の識別子" },
  "戻り値": { "message": "画面に出す日本語の文言" },
  "副作用": [],
  "エラー": {}
}
  */
  function reasonMessage(reason) {
    switch (reason) {
      case "illegal_move":
        return "その手は指せません（違法手）。盤面は変わりません。別の手を指してください。";
      case "game_over":
        return "対局は終了しています。新しく対局を始めてください。";
      case "time_forfeit":
        return "持ち時間を超えたため、対局が終了しました。";
      default:
        return "操作できませんでした。もう一度試してください。";
    }
  }

  /*
{
  "責務": { "sideName": "手番の色を画面の名前にする" },
  "処理": ["black は先手、white は後手にする", "それ以外は空文字"],
  "引数": { "color": "black か white" },
  "戻り値": { "name": "先手・後手。不正なら空文字" },
  "副作用": [],
  "エラー": {}
}
  */
  function sideName(color) {
    if (color === "black") {
      return "先手";
    }
    if (color === "white") {
      return "後手";
    }
    return "";
  }

  /*
{
  "責務": { "resultMessage": "終局の結果を、勝者と理由の文言にする" },
  "処理": ["勝者の名前と理由の名前を組み立てる", "結果が無ければ空文字"],
  "引数": { "result": "state の result（reason と winner を持つ。無ければ null）" },
  "戻り値": { "message": "例: 先手の勝ち（詰み）。対局中は空文字" },
  "副作用": [],
  "エラー": {}
}
  */
  function resultMessage(result) {
    if (!result) {
      return "";
    }
    var reasons = {
      checkmate: "詰み",
      resignation: "投了",
      time_forfeit: "時間切れ",
      no_legal_moves: "指す手がない"
    };
    var reason = reasons[result.reason] || "終局";
    return sideName(result.winner) + "の勝ち（" + reason + "）";
  }

  /*
{
  "責務": { "formatClock": "ミリ秒を m:ss の表示にする" },
  "処理": ["負や不正な値は 0:00 にする", "秒を切り捨てて分と秒にする"],
  "引数": { "ms": "残りのミリ秒（null なら --:--）" },
  "戻り値": { "text": "表示文字列" },
  "副作用": [],
  "エラー": {}
}
  */
  function formatClock(ms) {
    if (ms === null || ms === undefined) {
      return "--:--";
    }
    var total = Math.max(0, Math.floor(Number(ms) / 1000));
    var minutes = Math.floor(total / 60);
    var seconds = total % 60;
    return minutes + ":" + (seconds < 10 ? "0" : "") + seconds;
  }

  /*
{
  "責務": { "clockLabel": "時計の表示を作る。持ち時間を使い切った後は秒読み中と分かるようにする" },
  "処理": ["残りが 0 なら 0:00 に秒読みの表示を添える", "それ以外は formatClock の表示にする"],
  "引数": { "ms": "持ち時間の残りのミリ秒（null なら表示なし）" },
  "戻り値": { "text": "表示文字列" },
  "副作用": [],
  "エラー": {}
}
  */
  function clockLabel(ms) {
    if (ms === 0) {
      return formatClock(ms) + "（秒読み）";
    }
    return formatClock(ms);
  }

  var api = {
    PIECE_NAMES: PIECE_NAMES,
    HAND_ORDER: HAND_ORDER,
    pieceName: pieceName,
    parseCell: parseCell,
    indexToSquare: indexToSquare,
    squareToIndex: squareToIndex,
    parseMove: parseMove,
    destinationsFrom: destinationsFrom,
    dropDestinations: dropDestinations,
    promotionChoice: promotionChoice,
    reasonMessage: reasonMessage,
    sideName: sideName,
    resultMessage: resultMessage,
    formatClock: formatClock,
    clockLabel: clockLabel
  };

  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  } else {
    root.GameLogic = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
