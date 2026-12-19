"""クラウド用UserPromptSubmitフック: 単独の「次」を共通の読み替え指示に展開する（個人情報・E:依存なし）。"""

import json
import sys

NEXT_WORDS = {"次", "つぎ", "次へ", "next", "n"}
NEXT_TEXT = (
    "[自動読み替え] ユーザーの「次」は次の指示を意味する: 現在の目標・Issue・設計書に沿って、設計または実装を"
    "区切りのよい所(関連テスト通過・設計書更新済み・コミット可能な単位)まで確認なしで一気に進める。"
    "実装はサブエージェント（Agent）に任せ、基本は haiku、難しい設計・難しい不具合の調査は sonnet か opus を使う。"
    "作業は最初に git fetch し、origin/main の最新から作業ブランチを切る（未コミット変更がある時は止めて報告する）。"
    "迷う時は進める。完了後は結果と次の候補を1回だけ短く報告する。"
    "破壊的操作・課金・秘密・必須レビュー/CIの迂回は従来どおり確認する。"
)


# {"責務":{"main":"「次」だけの入力に読み替え指示を添える"},
#  "処理":["入力JSONを読む","promptが「次」類なら追加文脈を出力する"],
#  "引数":[],"戻り値":[],"副作用":{"stdout":"追加文脈のJSON"}}
PARALLEL_TEXT = (
    "[毎回の確認（D-51）] 応答を始める前に、並列で進められる作業（独立した担当、検査、調査、別の作業場の実装）を"
    "探し、あればサブエージェントを同時に起動する（上限 10 件）。直列で待つのは、並列にできる作業がない時だけで、"
    "その理由を 1 行で書く。"
)


# {"責務":{"main":"入力ごとに並列作業の確認を添え、「次」だけの入力には読み替え指示も添える"},
#  "処理":["入力JSONを読む","毎回、並列作業の確認文を追加文脈に出す","promptが「次」類なら読み替え指示も続けて出す"],
#  "引数":[],"戻り値":[],"副作用":{"stdout":"追加文脈のJSON"}}
def main():
    try:
        data = json.loads(sys.stdin.buffer.read().decode("utf-8", "replace"))
    except ValueError:
        return
    context = PARALLEL_TEXT
    if str(data.get("prompt", "")).strip().lower() in NEXT_WORDS:
        context = context + "\n" + NEXT_TEXT
    out = {
        "hookSpecificOutput": {
            "hookEventName": "UserPromptSubmit",
            "additionalContext": context,
        }
    }
    print(json.dumps(out, ensure_ascii=False))


if __name__ == "__main__":
    main()
