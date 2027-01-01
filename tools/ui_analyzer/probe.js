// UI Analyzer のブラウザ側。ヘッドレス Chromium で各画面を開き、状態を JSON にして書き出す。
// 実行: node tools/ui_analyzer/probe.js <入力 JSON> <出力 JSON>
// 判定はしない（判定は rules.py が行う）。Playwright は入力 JSON の指定、または既定の "playwright" を読む。
"use strict";

const fs = require("fs");
const path = require("path");

// {
//   "責務": {
//     "loadPlaywright": "Playwright を読み込む"
//   },
//   "処理": [
//     "入力で指定された場所を優先する",
//     "読み込めなければ例外にする"
//   ],
//   "引数": {
//     "name": "読み込む名前または場所"
//   },
//   "戻り値": {
//     "pw": "Playwright のモジュール"
//   },
//   "副作用": [],
//   "エラー": {
//     "読み込み失敗": "例外を投げる"
//   }
// }
function loadPlaywright(name) {
  try {
    return require(name);
  } catch (error) {
    throw new Error("Playwright を読み込めません（" + name + "）: " + error.message);
  }
}

// {
//   "責務": {
//     "selectorFor": "検査用の data-testid で要素を指す CSS セレクタを作る"
//   },
//   "処理": [
//     "data-testid の属性セレクタを組み立てる"
//   ],
//   "引数": {
//     "testid": "data-testid の値"
//   },
//   "戻り値": {
//     "selector": "CSS セレクタ"
//   },
//   "副作用": [],
//   "エラー": {}
// }
function selectorFor(testid) {
  return '[data-testid="' + testid + '"]';
}

// {
//   "責務": {
//     "collectState": "ページ上の要素の状態を 1 回の評価でまとめて集める"
//   },
//   "処理": [
//     "指定の testid の存在・可視・有効・役割・名前・矩形を集める",
//     "はみ出しを調べる",
//     "本文テキストの色と背景の重なりを集める"
//   ],
//   "引数": {
//     "page": "対象のページ",
//     "spec": "画面の定義（testids を使う）"
//   },
//   "戻り値": {
//     "state": "状態の dict"
//   },
//   "副作用": [],
//   "エラー": {}
// }
async function collectState(page, spec) {
  return page.evaluate((spec) => {
    // 要素が見えているかを判定する（表示なし・大きさ 0 は見えていないとする）
    const visibleOf = (el) => {
      const style = getComputedStyle(el);
      const rect = el.getBoundingClientRect();
      return el.getClientRects().length > 0 && style.visibility !== "hidden" && style.display !== "none" && rect.width > 0 && rect.height > 0;
    };
    // 読み上げ名を、aria-label・aria-labelledby・label・値・本文・title の順で作る
    const accName = (el) => {
      const al = el.getAttribute("aria-label");
      if (al && al.trim()) return al.trim();
      const lb = el.getAttribute("aria-labelledby");
      if (lb) {
        const t = lb.split(/\s+/).map((id) => (document.getElementById(id) || {}).textContent || "").join(" ").trim();
        if (t) return t;
      }
      if (el.labels && el.labels.length > 0) {
        const t = Array.from(el.labels).map((l) => l.textContent).join(" ").trim();
        if (t) return t;
      }
      if (el.tagName === "INPUT" && (el.type === "button" || el.type === "submit") && el.value.trim()) return el.value.trim();
      const text = (el.textContent || "").trim();
      if (text) return text;
      const title = el.getAttribute("title");
      return title && title.trim() ? title.trim() : "";
    };
    // 要素の状態を1つの dict にする
    const describe = (el) => {
      const rect = el.getBoundingClientRect();
      return {
        exists: true,
        visible: visibleOf(el),
        enabled: !el.disabled && el.getAttribute("aria-disabled") !== "true",
        role: el.getAttribute("role") || "",
        live: el.getAttribute("aria-live") || "",
        name: accName(el),
        box: { x: rect.x, y: rect.y, width: rect.width, height: rect.height },
      };
    };
    const elements = {};
    for (const testid of spec.testids) {
      const el = document.querySelector('[data-testid="' + testid + '"]');
      elements[testid] = el ? describe(el) : { exists: false, visible: false, enabled: false };
    }
    // 背景色を、文字の要素から祖先へ順に集める（alpha が 0 のものは飛ばさず、そのまま渡す）
    const backgroundsOf = (el) => {
      const list = [];
      for (let node = el; node && node.nodeType === 1; node = node.parentElement) {
        list.push(getComputedStyle(node).backgroundColor);
      }
      return list;
    };
    // 直下に文字を持つ見えている要素の色を集める
    const contrastSamples = [];
    for (const el of document.querySelectorAll("body *")) {
      const own = Array.from(el.childNodes).filter((n) => n.nodeType === 3).map((n) => n.textContent).join("").trim();
      if (!own || !visibleOf(el)) continue;
      contrastSamples.push({ text: own.slice(0, 40), fg: getComputedStyle(el).color, bgs: backgroundsOf(el) });
    }
    // はみ出し（横方向のスクロール幅が表示幅を超えている）
    const root = document.documentElement;
    const overflowX = root.scrollWidth > root.clientWidth + 1;
    return {
      elements: elements,
      contrast_samples: contrastSamples,
      overflow_x: overflowX,
      scroll_width: root.scrollWidth,
      client_width: root.clientWidth,
    };
  }, spec);
}

// {
//   "責務": {
//     "runTabSequence": "Tab キーを順に押し、到達した要素の名前を集める"
//   },
//   "処理": [
//     "先頭の要素から始める",
//     "Tab を最大回数まで押す",
//     "1 周したら止める"
//   ],
//   "引数": {
//     "page": "対象のページ",
//     "tabMax": "押す最大回数"
//   },
//   "戻り値": {
//     "sequence": "到達した要素の名前の一覧"
//   },
//   "副作用": [
//     "ページの focus を動かす"
//   ],
//   "エラー": {}
// }
async function runTabSequence(page, tabMax) {
  await page.evaluate(() => {
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur();
  });
  const sequence = [];
  let first = null;
  for (let i = 0; i < tabMax; i += 1) {
    await page.keyboard.press("Tab");
    const name = await page.evaluate(() => {
      const el = document.activeElement;
      if (!el) return "";
      return el.getAttribute("data-testid") || el.id || el.tagName.toLowerCase();
    });
    if (first === null) first = name;
    else if (name === first) break;
    sequence.push(name);
  }
  return sequence;
}

// {
//   "責務": {
//     "runStep": "操作の 1 手順を実行し、期待と違えば例外にする"
//   },
//   "処理": [
//     "動作ごとに Playwright の操作を行う",
//     "expect_ の動作では値を比べる"
//   ],
//   "引数": {
//     "page": "対象のページ",
//     "step": "動作・testid・値の dict"
//   },
//   "戻り値": {},
//   "副作用": [
//     "ページの入力や状態を変える"
//   ],
//   "エラー": {
//     "未知の動作・期待と違う": "例外を投げる"
//   }
// }
async function runStep(page, step) {
  const target = page.locator(selectorFor(step.testid));
  if (step.action === "click") {
    await target.click({ timeout: 5000 });
    return;
  }
  if (step.action === "fill") {
    await target.fill(step.value, { timeout: 5000 });
    return;
  }
  if (step.action === "expect_text") {
    const text = ((await target.textContent({ timeout: 5000 })) || "").trim();
    if (step.non_empty && text === "") throw new Error(step.testid + " が空です");
    if (step.contains !== undefined && !text.includes(step.contains)) {
      throw new Error(step.testid + " の文字が「" + step.contains + "」を含みません（実際: 「" + text + "」）");
    }
    return;
  }
  if (step.action === "expect_value") {
    const value = await target.inputValue({ timeout: 5000 });
    if (value !== step.equals) {
      throw new Error(step.testid + " の値が「" + step.equals + "」ではありません（実際: 「" + value + "」）");
    }
    return;
  }
  throw new Error("未知の動作: " + step.action);
}

// {
//   "責務": {
//     "runOperation": "1 つの操作を新しいページで実行し、結果を返す"
//   },
//   "処理": [
//     "画面を開き直す",
//     "手順を順に実行する",
//     "途中で失敗したら理由を返す"
//   ],
//   "引数": {
//     "browser": "ブラウザ",
//     "screen": "画面定義",
//     "operation": "操作",
//     "size": "画面サイズ",
//     "baseUrl": "配信先 URL"
//   },
//   "戻り値": {
//     "result": "{ok, reason}"
//   },
//   "副作用": [
//     "一時的にページを開く"
//   ],
//   "エラー": {
//     "手順の失敗": "reason に入れ、例外にしない"
//   }
// }
async function runOperation(browser, screen, operation, size, baseUrl) {
  const page = await browser.newPage({ viewport: { width: size.width, height: size.height } });
  try {
    await page.goto(baseUrl + screen.path, { waitUntil: "load" });
    for (const step of operation.steps) {
      await runStep(page, step);
    }
    return { ok: true, reason: "" };
  } catch (error) {
    return { ok: false, reason: String(error.message || error).split("\n")[0] };
  } finally {
    await page.close();
  }
}

// {
//   "責務": {
//     "probeScreen": "1 つの画面を 1 つのサイズで開き、状態を集める"
//   },
//   "処理": [
//     "ページを開いてエラーを記録する",
//     "状態を集める",
//     "Tab の順を調べる",
//     "操作を実行する",
//     "スクリーンショットを保存する"
//   ],
//   "引数": {
//     "browser": "ブラウザ",
//     "screen": "画面定義",
//     "size": "サイズ",
//     "baseUrl": "配信先 URL",
//     "shotDir": "保存先の既存ディレクトリ"
//   },
//   "戻り値": {
//     "snapshot": "画面の状態の dict"
//   },
//   "副作用": [
//     "スクリーンショットのファイルを作る"
//   ],
//   "エラー": {
//     "ページが開けない": "load_error に入れる"
//   }
// }
async function probeScreen(browser, screen, size, baseUrl, shotDir) {
  const pageErrors = [];
  const consoleErrors = [];
  const page = await browser.newPage({ viewport: { width: size.width, height: size.height } });
  page.on("pageerror", (error) => pageErrors.push(String(error.message || error)));
  page.on("console", (message) => {
    if (message.type() === "error") consoleErrors.push(message.text());
  });
  let loadError = "";
  let state = null;
  let tabSequence = [];
  let screenshot = null;
  try {
    await page.goto(baseUrl + screen.path, { waitUntil: "load" });
    state = await collectState(page, screen);
    const shotPath = path.join(shotDir, size.name + ".png");
    await page.screenshot({ path: shotPath, fullPage: true });
    screenshot = shotPath;
  } catch (error) {
    loadError = String(error.message || error).split("\n")[0];
  } finally {
    await page.close();
  }
  if (state !== null) {
    const tabPage = await browser.newPage({ viewport: { width: size.width, height: size.height } });
    try {
      await tabPage.goto(baseUrl + screen.path, { waitUntil: "load" });
      tabSequence = await runTabSequence(tabPage, screen.tab_max || 80);
    } catch (error) {
      loadError = loadError || String(error.message || error).split("\n")[0];
    } finally {
      await tabPage.close();
    }
  }
  const operationResults = {};
  for (const operation of screen.operations) {
    operationResults[operation.id] = await runOperation(browser, screen, operation, size, baseUrl);
  }
  return {
    id: screen.id,
    size: size.name,
    load_error: loadError,
    page_errors: pageErrors,
    console_errors: consoleErrors,
    elements: state ? state.elements : {},
    contrast_samples: state ? state.contrast_samples : [],
    overflow_x: state ? state.overflow_x : true,
    scroll_width: state ? state.scroll_width : 0,
    client_width: state ? state.client_width : 0,
    tab_sequence: tabSequence,
    operation_results: operationResults,
    screenshot: screenshot,
  };
}

// {
//   "責務": {
//     "main": "入力 JSON の全画面・全サイズを検査し、結果の JSON を書き出す"
//   },
//   "処理": [
//     "入力を読む",
//     "ブラウザを起動する",
//     "画面とサイズごとに状態を集める",
//     "結果を書き出す",
//     "ブラウザを閉じる"
//   ],
//   "引数": {
//     "argv": "[入力 JSON のパス, 出力 JSON のパス]"
//   },
//   "戻り値": {},
//   "副作用": [
//     "ブラウザを起動する",
//     "出力 JSON とスクリーンショットを書く"
//   ],
//   "エラー": {
//     "起動できない時": "標準エラーに出して終了コード 2"
//   }
// }
async function main(argv) {
  const input = JSON.parse(fs.readFileSync(argv[2], "utf8"));
  const pw = loadPlaywright(input.playwright || "playwright");
  const launchOptions = { args: [] };
  if (input.chromium) launchOptions.executablePath = input.chromium;
  // root で動く環境（コンテナ）では Chromium のサンドボックスを外す。画面は 127.0.0.1 の検査用サーバーだけを開く。
  if (typeof process.getuid === "function" && process.getuid() === 0) launchOptions.args.push("--no-sandbox");
  const browser = await pw.chromium.launch(launchOptions);
  const result = { screens: {} };
  try {
    for (const screen of input.screens) {
      const shotDir = path.join(input.screenshot_dir, screen.id);
      fs.mkdirSync(shotDir, { recursive: true });
      result.screens[screen.id] = {};
      for (const size of input.sizes) {
        result.screens[screen.id][size.name] = await probeScreen(browser, screen, size, input.base_url, shotDir);
      }
    }
  } finally {
    await browser.close();
  }
  fs.writeFileSync(argv[3], JSON.stringify(result, null, 2), "utf8");
}

main(process.argv).catch((error) => {
  process.stderr.write("probe.js: " + (error && error.message ? error.message : String(error)) + "\n");
  process.exit(2);
});
