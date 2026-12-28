#!/usr/bin/env python3
# { "責務": "#500 の 60 データ生成参加者の監査表を、family・selector・特殊個体の定義から組み立てる" }
"""doc/development/audit_505/data_gen.psv を生成する（引数 --write で上書き、無ければ標準出力）。"""

import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "doc/development/audit_505/data_gen.psv"
HEADER = "id|name|issue|learn|preset|info|growth|time|objective|state|inference|training|failure|experiment|adoption"

# family: (固有の目的, 状態表現, 固有の失敗モード)
FAMILIES = {
    "material": ("駒価値差を重視した局面を作る", "盤上と持駒の価値差M", "駒得に偏り玉が危険になる"),
    "king_safety": ("玉の静的な安全を重視した局面を作る", "玉周囲の利きと逃走可能升K", "守りに偏り終局へ進まない"),
    "mobility": ("可動域の広い局面を作る", "疑似合法移動先数U", "無意味な手数かせぎになる"),
    "control": ("利きの支配を重視した局面を作る", "升ごとの利きと中央・敵陣の重みC", "利きの数だけ増え駒損になる"),
    "tactical": ("交換と応手の戦術局面を作る", "交換損益と浅い応手T", "浅い読みで危険な取りを選ぶ"),
    "balanced": ("偏りの無い対照局面を作る", "全特徴を尺度校正した和", "全familyが同じ分布に寄る"),
    "attack": ("敵玉圧力の高い局面を作る", "敵玉周辺の利きと王手候補A", "補償の無い攻め込み"),
    "defense": ("自玉の危険と相手の強制手を減らす局面を作る", "強制手数と危険の減少量", "千日手が増える"),
    "promotion": ("成りが絡む局面を作る", "成駒価値差と成り可能性P", "無意味な成り"),
    "development": ("駒の展開が進む局面を作る", "未展開駒の活動範囲D", "展開完了後に固有性が消える"),
    "drop": ("打ち駒が絡む局面を作る", "合法な打ち候補の有効性H", "打ち候補の全列挙で予算超過"),
    "endgame": ("終盤の寄せと玉逃走制限の局面を作る", "進行度と逃走路制限E", "序中盤の寄与が無い"),
}

# selector: (目的への付加, 選択則, 固有の失敗モード)
SELECTORS = {
    "r0": ("決定論の基準", "argmax、同点は固定順", "同一棋譜の重複"),
    "r1": ("最善に近い分岐", "差0.5以内をT=0.2でsoftmax", "尺度未校正で帯が無効"),
    "r2": ("広めの分岐", "差1.5以内をT=0.7でsoftmax", "悪手の混入"),
    "r3": ("最大の多様性", "重大悪手を除き差3.0以内を一様", "品質の低下"),
}

# 特殊12個体: (目的, 状態表現, 選択則, 失敗モード)
SPECIALS = {
    "opening_mix": ("戦型別の定跡prefixから始める", "戦型quotaと合法prefix", "prefix以降はbalanced R2", "外部由来の混同"),
    "opening_break": ("定跡の有力代替へ分岐する", "分岐点と代替手の品質", "代替を選び以降はbalanced R2", "代替が単なる悪手"),
    "sacrifice": ("補償のある駒損局面を作る", "駒損と敵玉圧力の増分", "補償を浅く検査して選ぶ", "無補償の自殺手"),
    "counterattack": ("脅威解消と反撃を両立する局面を作る", "脅威量と反撃量", "両立候補を優先", "受けを忘れた反撃"),
    "exchange": ("損の無い交換が多い局面を作る", "交換損益の連鎖", "非負の交換を優先", "浅い読みの損な交換"),
    "contact_avoid": ("接触を避け一方的な取りを作る", "相互攻撃数と安全な捕獲", "相互攻撃の減少を優先", "手待ちの重複"),
    "comeback": ("劣勢から相手が間違えやすい局面を作る", "劣勢判定と相手の良い応手数", "良い応手の少ない候補を優先", "罠頼みの悪手"),
    "conversion": ("優勢を終局へ変換する局面を作る", "反撃リスクと寄せ進行", "最悪応手評価と終局接近を優先", "優勢誤判定"),
    "rare_move": ("希少な安全手の局面を作る", "snapshot固定の出現回数", "回数+1の逆数で抽出", "異常局面の増加を成功扱い"),
    "disagreement": ("評価器が割れる局面を作る", "評価器別の順位分散", "分散の大きい安全候補を優先", "全員一致時の無効化"),
    "frontier": ("coverage不足のcellを埋める", "cell訪問数と厳密履歴key", "訪問数の逆数と新規cellを優先", "cell定義の偏り"),
    "weight_mix": ("重みの組合せから多様な棋風を作る", "seed抽出した制約付き重み", "対局開始時に固定して選ぶ", "極端な重みで玉を放置"),
}

COMMON_EXPERIMENT = "同じ開始履歴・先後・CPU予算で非重複局面数と重大悪手率をbalancedおよび一様randomと比較"
COMMON_ADOPTION = "leave-one-family-outで固有の非重複局面/CPU時間の寄与が正"


# { "責務": "60 参加者の行を順に組み立てる", "処理": "48 の組合せと特殊 12 を連結する", "引数": "なし", "戻り値": "見出し行を含む行の一覧" }
def build_rows():
    rows = [HEADER]
    for family, (objective, state, failure) in FAMILIES.items():
        for selector, (note, rule, selector_failure) in SELECTORS.items():
            key = f"dg_{family}_{selector}"
            rows.append("|".join([
                key, key, "#500", "none", "none", "B0", "G0", "T0",
                f"{objective}（{note}）", state, f"{family}の重みを強めた静的評価と浅い応手検査、{rule}",
                "非学習。生成物は各AIのrecipeへ由来付きで渡す",
                f"{failure}、{selector_failure}", COMMON_EXPERIMENT, COMMON_ADOPTION,
            ]))
    for name, (objective, state, rule, failure) in SPECIALS.items():
        key = f"dg_{name}"
        rows.append("|".join([
            key, key, "#500", "none", "none", "B0", "G0", "T0", objective, state, rule,
            "非学習。生成物は各AIのrecipeへ由来付きで渡す", failure,
            f"{name}の固有イベント発生率をbalanced対照と比較", f"{name}の固有イベント率が対照より高く品質が保たれる",
        ]))
    return rows


# { "責務": "監査表を出力する", "処理": "行を結合して書き出す", "引数": "argv（--write で data_gen.psv を上書き）", "戻り値": "終了コード" }
def main(argv):
    text = "\n".join(build_rows()) + "\n"
    if "--write" in argv:
        OUTPUT.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
