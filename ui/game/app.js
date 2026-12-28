/*
 * 対局画面の操作と描画。
 *
 * 盤面と手番は、対局プロセスの状態（POST /api/game の state）をそのまま描く。
 * 利用者の操作は、選択の状態を持つだけで、合法性の判定は対局プロセスが行う。
 * 違法手は対局プロセスが拒否し、画面は理由を出して盤面を変えない（Issue #87）。
 */
(function () {
  "use strict";

  var L = window.GameLogic;
  // 手番が終わっていない間、時計を更新する間隔（ミリ秒）
  var POLL_MS = 1000;

  // 画面の状態。state は対局プロセスの最新の状態、selected は選んだ升、dropLetter は選んだ持ち駒
  var view = {
    state: null,
    selected: null,
    dropLetter: null,
    pendingPromotion: null,
    timer: null
  };

  var els = {
    board: document.getElementById("board"),
    message: document.querySelector('[data-testid="message"]'),
    turn: document.querySelector('[data-testid="turn"]'),
    clockBlack: document.querySelector('[data-testid="clock-black"]'),
    clockWhite: document.querySelector('[data-testid="clock-white"]'),
    result: document.querySelector('[data-testid="result"]'),
    moves: document.querySelector('[data-testid="move-list"]'),
    handBlack: document.querySelector('[data-testid="hand-black"]'),
    handWhite: document.querySelector('[data-testid="hand-white"]'),
    newGame: document.querySelector('[data-testid="new-game"]'),
    resign: document.querySelector('[data-testid="resign"]'),
    promotion: document.querySelector('[data-testid="promotion-dialog"]'),
    promoteYes: document.querySelector('[data-testid="promote-yes"]'),
    promoteNo: document.querySelector('[data-testid="promote-no"]'),
    promoteCancel: document.querySelector('[data-testid="promote-cancel"]')
  };

  /*
{
  "責務": { "send": "対局プロセスへの1つの要求を、サーバー経由で送り、応答を返す" },
  "処理": ["JSON を POST /api/game へ送る", "応答の JSON を読む"],
  "引数": { "payload": "op と必要な項目を持つ要求" },
  "戻り値": { "promise": "応答の JSON に解決する Promise" },
  "副作用": ["サーバーへ通信する"],
  "エラー": { "通信の失敗": "Promise が拒否される" }
}
  */
  function send(payload) {
    return fetch("/api/game", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload)
    }).then(function (response) {
      return response.json();
    });
  }

  /*
{
  "責務": { "showMessage": "利用者へ出す文言を表示する。空なら隠す" },
  "処理": ["文言が空なら要素を隠す", "文言があれば表示する"],
  "引数": { "text": "表示する文言" },
  "戻り値": {},
  "副作用": ["メッセージ欄の表示を変える"],
  "エラー": {}
}
  */
  function showMessage(text) {
    els.message.textContent = text || "";
    els.message.hidden = !text;
  }

  /*
{
  "責務": { "isOver": "対局が終わったかを返す" },
  "処理": ["状態が無ければ終わっていない扱いにせず、真を返す", "結果が入っていれば真"],
  "引数": {},
  "戻り値": { "over": "終わっていれば真" },
  "副作用": [],
  "エラー": {}
}
  */
  function isOver() {
    return !view.state || view.state.result !== null;
  }

  /*
{
  "責務": { "clearSelection": "選んだ升と持ち駒と行き先の表示を消す" },
  "処理": ["選んだ升と持ち駒を空にする"],
  "引数": {},
  "戻り値": {},
  "副作用": ["画面の選択状態を変える"],
  "エラー": {}
}
  */
  function clearSelection() {
    view.selected = null;
    view.dropLetter = null;
  }

  /*
{
  "責務": { "applyResponse": "対局プロセスの応答を画面の状態へ反映し、理由があれば出す" },
  "処理": ["state があれば置き換える", "受理されなかった理由を文言にして出す", "描画を更新する"],
  "引数": { "response": "対局プロセスの応答" },
  "戻り値": {},
  "副作用": ["view の状態を変え、画面を描き直す"],
  "エラー": {}
}
  */
  function applyResponse(response) {
    if (response && response.state) {
      view.state = response.state;
    }
    if (!response || !response.ok) {
      showMessage("対局プロセスに接続できません。画面サーバーの起動を確かめてください。");
    } else if (!response.accepted && response.reason) {
      showMessage(L.reasonMessage(response.reason));
    } else {
      showMessage("");
    }
    render();
  }

  /*
{
  "責務": { "submitMove": "指し手を対局プロセスへ送り、応答を画面に反映する" },
  "処理": ["選択を消す", "move の要求を送る", "応答を画面に反映する"],
  "引数": { "usi": "送る指し手の USI 文字列" },
  "戻り値": {},
  "副作用": ["サーバーへ通信し、画面を更新する"],
  "エラー": { "通信の失敗": "接続できない旨の文言を出す" }
}
  */
  function submitMove(usi) {
    clearSelection();
    send({ op: "move", usi: usi }).then(applyResponse, function () {
      applyResponse(null);
    });
  }

  /*
{
  "責務": { "onCellClick": "盤面の升を押した時、選択・移動・打ち・成りの操作を振り分ける" },
  "処理": [
    "終局していれば何もしない",
    "持ち駒を選んでいれば、その升への打ちを送る",
    "升を選んでいれば、移動先として成りを判定して送る（自駒なら選び直す）",
    "何も選んでいなければ、手番の駒を選ぶ"
  ],
  "引数": { "index": "盤面の添字（0 から 80）" },
  "戻り値": {},
  "副作用": ["指し手を送る、または選択を変える"],
  "エラー": {}
}
  */
  function onCellClick(index) {
    if (isOver()) {
      showMessage(L.reasonMessage("game_over"));
      return;
    }
    var square = L.indexToSquare(index);
    var cell = L.parseCell(view.state.board[index]);
    var mover = view.state.side_to_move;
    var legal = view.state.legal_moves;

    if (view.dropLetter) {
      var letter = view.dropLetter;
      clearSelection();
      submitMove(letter + "*" + square);
      return;
    }

    if (view.selected) {
      // 同じ駒をもう一度押したら選択を消す
      if (view.selected === square) {
        clearSelection();
        render();
        return;
      }
      // 自分の別の駒を押したら選び直す
      if (cell.color === mover) {
        view.selected = square;
        showMessage("");
        render();
        return;
      }
      var choice = L.promotionChoice(legal, view.selected, square);
      var from = view.selected;
      if (choice === "both") {
        // 成りと不成りの両方が合法なら、利用者に選ばせる
        view.pendingPromotion = { from: from, to: square };
        els.promotion.showModal();
        return;
      }
      if (choice === "promote") {
        submitMove(from + square + "+");
        return;
      }
      // 通常の不成り（plain）と、合法手に無い行き先（none）は同じ形で送る。
      // 合法手に無い行き先は対局プロセスが違法手として拒否し、その理由を出す
      submitMove(from + square);
      return;
    }

    if (cell.letter === null) {
      return;
    }
    if (cell.color !== mover) {
      showMessage("今は" + L.sideName(mover) + "の手番です。");
      return;
    }
    view.selected = square;
    showMessage("");
    render();
  }

  /*
{
  "責務": { "onHandClick": "持ち駒を押した時、手番側の持ち駒なら打つ駒として選ぶ" },
  "処理": ["終局していれば何もしない", "手番側でなければ案内を出す", "選んだ持ち駒を記録して描き直す"],
  "引数": {
    "color": "持ち主の色（black か white）",
    "letter": "持ち駒の記号"
  },
  "戻り値": {},
  "副作用": ["選択を変え、画面を描き直す"],
  "エラー": {}
}
  */
  function onHandClick(color, letter) {
    if (isOver()) {
      showMessage(L.reasonMessage("game_over"));
      return;
    }
    if (color !== view.state.side_to_move) {
      showMessage("今は" + L.sideName(view.state.side_to_move) + "の手番です。");
      return;
    }
    clearSelection();
    view.dropLetter = letter;
    showMessage("");
    render();
  }

  /*
{
  "責務": { "refresh": "定期的に対局プロセスの状態を取り、時計だけ、または画面全体を更新する" },
  "処理": [
    "state を要求する",
    "局面が同じなら時計と手番の表示だけを更新する（盤面の再描画で操作の焦点を失わないため）",
    "局面が変わっていれば画面全体を描き直す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": ["サーバーへ通信する"],
  "エラー": { "通信の失敗": "接続できない旨の文言を出す" }
}
  */
  function refresh() {
    send({ op: "state" }).then(function (response) {
      if (response && response.state && view.state && response.state.sfen === view.state.sfen) {
        view.state = response.state;
        updateClocks();
        schedulePoll(isOver());
        return;
      }
      applyResponse(response);
    }, function () {
      applyResponse(null);
    });
  }

  /*
{
  "責務": { "updateClocks": "時計と手番と結果の表示だけを、今の状態で更新する" },
  "処理": ["残り時間の表示を更新する", "手番と結果の表示を更新する"],
  "引数": {},
  "戻り値": {},
  "副作用": ["時計・手番・結果の DOM を書き換える"],
  "エラー": {}
}
  */
  function updateClocks() {
    var state = view.state;
    var over = isOver();
    els.turn.textContent = over ? "対局終了" : "手番: " + L.sideName(state.side_to_move);
    els.clockBlack.textContent = clockText(state.clock.black_main_remaining_ms);
    els.clockWhite.textContent = clockText(state.clock.white_main_remaining_ms);
    var resultText = L.resultMessage(state.result);
    els.result.textContent = resultText;
    els.result.hidden = !resultText;
  }

  /*
{
  "責務": { "newGame": "新しい平手の対局を始め、画面を初期化する" },
  "処理": ["new_game を送る", "応答の状態で画面を置き換える"],
  "引数": {},
  "戻り値": {},
  "副作用": ["対局プロセスの対局を作り直す"],
  "エラー": {}
}
  */
  function newGame() {
    clearSelection();
    send({ op: "new_game" }).then(applyResponse, function () {
      applyResponse(null);
    });
  }

  /*
{
  "責務": { "resignGame": "手番側の投了を送り、結果を画面に反映する" },
  "処理": ["確認を取る", "resign を送る", "応答を画面に反映する"],
  "引数": {},
  "戻り値": {},
  "副作用": ["対局を終わらせる"],
  "エラー": {}
}
  */
  function resignGame() {
    if (isOver()) {
      return;
    }
    if (!window.confirm("投了しますか。")) {
      return;
    }
    clearSelection();
    send({ op: "resign" }).then(applyResponse, function () {
      applyResponse(null);
    });
  }

  /*
{
  "責務": { "focusedTestId": "描き直しで失われる焦点を戻すため、焦点のある要素の data-testid を返す" },
  "処理": ["焦点のある要素の data-testid を読む"],
  "引数": {},
  "戻り値": { "testid": "data-testid の値。無ければ null" },
  "副作用": [],
  "エラー": {}
}
  */
  function focusedTestId() {
    var active = document.activeElement;
    return active ? active.getAttribute("data-testid") : null;
  }

  /*
{
  "責務": { "restoreFocus": "キーボード操作が途切れないよう、描き直しの後に焦点を戻す" },
  "処理": [
    "覚えた要素が無ければ何もしない",
    "同じ data-testid の要素が使えれば焦点を戻す",
    "終局で使えなくなった時は、再対局できるよう新規対局ボタンへ移す"
  ],
  "引数": {
    "testid": "描き直す前に焦点があった要素の data-testid（無ければ null）",
    "over": "終局していれば真"
  },
  "戻り値": {},
  "副作用": ["焦点を移す"],
  "エラー": {}
}
  */
  function restoreFocus(testid, over) {
    if (!testid) {
      return;
    }
    var target = document.querySelector('[data-testid="' + testid + '"]');
    if (target && !target.disabled) {
      target.focus();
    } else if (over) {
      els.newGame.focus();
    }
  }

  /*
{
  "責務": { "render": "view の状態を盤面・持ち駒・時計・指し手・結果へ描き直す" },
  "処理": ["描き直す前に焦点のある要素を覚える", "盤面の升を作り直し、選択と行き先の印を付ける", "持ち駒を両者分描く", "時計・手番・指し手・結果を描く", "終局ならボタンを無効にする", "覚えた要素へ焦点を戻す"],
  "引数": {},
  "戻り値": {},
  "副作用": ["DOM を書き換える"],
  "エラー": {}
}
  */
  function render() {
    if (!view.state) {
      return;
    }
    var state = view.state;
    var over = isOver();
    var legal = state.legal_moves;
    var focused = focusedTestId();

    // 行き先の升。打ちの選択中は打てる升、移動の選択中は行ける升
    var targets = {};
    if (view.dropLetter) {
      L.dropDestinations(legal, view.dropLetter).forEach(function (sq) { targets[sq] = true; });
    } else if (view.selected) {
      L.destinationsFrom(legal, view.selected).forEach(function (sq) { targets[sq] = true; });
    }

    els.board.innerHTML = "";
    state.board.forEach(function (cellText, index) {
      var square = L.indexToSquare(index);
      var cell = L.parseCell(cellText);
      var button = document.createElement("button");
      button.type = "button";
      button.className = "cell";
      button.setAttribute("data-testid", "cell-" + square);
      button.setAttribute("data-square", square);
      if (cell.color) {
        button.classList.add(cell.color);
      }
      if (view.selected === square) {
        button.classList.add("selected");
      }
      if (targets[square]) {
        button.classList.add("target");
        button.setAttribute("data-target", "true");
      }
      if (state.last_move && state.last_move.slice(2, 4) === square) {
        button.classList.add("last");
      }
      var label = cell.letter ? L.pieceName(cell.letter) : "";
      button.textContent = label;
      button.setAttribute("aria-label", square + " " + (cell.color ? L.sideName(cell.color) + " " + label : "空き"));
      button.disabled = over;
      button.addEventListener("click", function () {
        onCellClick(index);
      });
      els.board.appendChild(button);
    });

    renderHand(els.handBlack, "black", state.hands.black);
    renderHand(els.handWhite, "white", state.hands.white);

    els.turn.textContent = over ? "対局終了" : "手番: " + L.sideName(state.side_to_move);
    els.clockBlack.textContent = clockText(state.clock.black_main_remaining_ms);
    els.clockWhite.textContent = clockText(state.clock.white_main_remaining_ms);

    els.moves.innerHTML = "";
    state.moves.forEach(function (usi) {
      var item = document.createElement("li");
      item.textContent = usi;
      els.moves.appendChild(item);
    });

    var resultText = L.resultMessage(state.result);
    els.result.textContent = resultText;
    els.result.hidden = !resultText;

    els.resign.disabled = over;
    restoreFocus(focused, over);
    schedulePoll(over);
  }

  /*
{
  "責務": { "renderHand": "一方の持ち駒を、手番側だけ押せる形で描く" },
  "処理": ["持ち駒の欄を空にする", "持ち駒の種類ごとに枚数のあるものだけボタンにする", "手番側でなければ押せないようにする"],
  "引数": {
    "container": "描く欄の要素",
    "color": "持ち主の色",
    "counts": "持ち駒の枚数（記号から枚数）"
  },
  "戻り値": {},
  "副作用": ["DOM を書き換える"],
  "エラー": {}
}
  */
  function renderHand(container, color, counts) {
    container.innerHTML = "";
    var title = document.createElement("span");
    title.className = "hand-title";
    title.textContent = L.sideName(color) + "の持ち駒";
    container.appendChild(title);
    var over = isOver();
    L.HAND_ORDER.forEach(function (letter) {
      var count = counts[letter] || 0;
      if (count === 0) {
        return;
      }
      var button = document.createElement("button");
      button.type = "button";
      button.className = "hand-piece";
      if (view.dropLetter === letter && view.state.side_to_move === color) {
        button.classList.add("selected");
      }
      button.setAttribute("data-testid", "hand-" + color + "-" + letter);
      button.textContent = L.pieceName(letter) + count;
      button.setAttribute("aria-label", L.sideName(color) + "の" + L.pieceName(letter) + " " + count + "枚");
      button.disabled = over || view.state.side_to_move !== color;
      button.addEventListener("click", function () {
        onHandClick(color, letter);
      });
      container.appendChild(button);
    });
  }

  /*
{
  "責務": { "clockText": "残り時間の表示を作る" },
  "処理": ["GameLogic.clockLabel で表示文字列にする"],
  "引数": { "ms": "残りのミリ秒（null なら表示なし）" },
  "戻り値": { "text": "表示文字列" },
  "副作用": [],
  "エラー": {}
}
  */
  function clockText(ms) {
    return L.clockLabel(ms);
  }

  /*
{
  "責務": { "schedulePoll": "対局中だけ時計のために状態を定期的に取り直す" },
  "処理": ["既存の予約を消す", "終局していなければ一定間隔で refresh を予約する"],
  "引数": { "over": "終局していれば真" },
  "戻り値": {},
  "副作用": ["タイマーを作り直す"],
  "エラー": {}
}
  */
  function schedulePoll(over) {
    if (view.timer) {
      clearInterval(view.timer);
      view.timer = null;
    }
    if (!over) {
      view.timer = setInterval(refresh, POLL_MS);
    }
  }

  /*
{
  "責務": { "bindPromotionDialog": "成り選択の確認ボタンを、指し手の送信へ結びつける" },
  "処理": ["成る・成らないを押した時、保留の手を USI にして送る", "やめる、または Escape キーは保留を捨てて閉じる"],
  "引数": {},
  "戻り値": {},
  "副作用": ["ダイアログを閉じ、指し手を送る"],
  "エラー": {}
}
  */
  function bindPromotionDialog() {
    function finish(suffix) {
      var pending = view.pendingPromotion;
      view.pendingPromotion = null;
      els.promotion.close();
      if (pending && suffix !== null) {
        submitMove(pending.from + pending.to + suffix);
      } else {
        clearSelection();
        render();
      }
    }
    els.promoteYes.addEventListener("click", function () { finish("+"); });
    els.promoteNo.addEventListener("click", function () { finish(""); });
    els.promoteCancel.addEventListener("click", function () { finish(null); });
    // Escape で閉じた時も、保留の手と選択を残さない
    els.promotion.addEventListener("cancel", function (event) {
      event.preventDefault();
      finish(null);
    });
  }

  els.newGame.addEventListener("click", newGame);
  els.resign.addEventListener("click", resignGame);
  bindPromotionDialog();
  refresh();
})();
