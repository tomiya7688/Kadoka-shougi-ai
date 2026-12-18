#pragma once

#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_reason.hpp"

#include <string>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaSpeechEvent": "発言の対象になる出来事（着手・勝利・敗北）を表す" },
  "補足": ["IllegalMove は GUI 側の演出（#87）で扱うため、ここには含めない"]
} */
enum class KadokaSpeechEvent : unsigned char {
    Move,
    Win,
    Lose,
};

/* {
  "責務": { "KadokaPresenter": "reason code と出来事を、表示用の台詞と画像の可否へ変換する。decision logic には関与しない" },
  "処理": [
    "発言モードが無効なら空文字を返す",
    "出来事ごとに固定の台詞を返す",
    "思考の reason code は台詞として表示用の文字列にする"
  ],
  "補足": [
    "台詞の文字列は decision logic へ埋め込まない",
    "presentation_enabled の ON/OFF で候補・選択は変わらない（#216 の設計）"
  ]
} */
class KadokaPresenter {
  public:
    /* {
      "責務": { "speech": "出来事に対応する公開発言を返す" },
      "処理": [
        "発言モードが無効なら空を返す",
        "着手は「ここ」、勝利は「かった うれしい」、敗北は「まけた」"
      ],
      "引数": { "event": "出来事", "config": "表示の設定" },
      "戻り値": { "text": "表示する台詞。表示しない時は空" }
    } */
    [[nodiscard]] static std::string speech(KadokaSpeechEvent event, const KadokaConfig& config);

    /* {
      "責務": { "thought_text": "思考の reason code を脳内の短い言葉へ変換する（debug・分析用）" },
      "処理": ["列挙値ごとに固定の言葉を返す", "NoCandidate は言葉を持たないため空を返す"],
      "引数": { "reason": "思考の理由" },
      "戻り値": { "text": "脳内の言葉" }
    } */
    [[nodiscard]] static std::string thought_text(KadokaReason reason);

    /* {
      "責務": { "image_visible": "かどかの画像を表示するかを返す" },
      "処理": ["発言モードの設定に従う"],
      "引数": { "config": "表示の設定" },
      "戻り値": { "visible": "表示するなら true" },
      "補足": ["画像そのものは GUI の担当（#87）。ここでは可否だけを決める"]
    } */
    [[nodiscard]] static bool image_visible(const KadokaConfig& config);
};

} // namespace kadoka::shogi::obake_kadoka
