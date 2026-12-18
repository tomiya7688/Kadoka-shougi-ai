#pragma once

#include "kadoka/obake_maru/maru_fruit_thought.hpp"
#include "kadoka/obake_maru/maru_local_scorer.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>
#include <string>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruCharacterEvent": "キャラクターの発話の契機（勝ち・負け・自駒を取られた）を表す" },
  "補足": ["発話は engine の decision logic と分けて扱う。Core には人格処理を入れない"]
}
*/
enum class MaruCharacterEvent : std::uint8_t {
    Win,
    Loss,
    OwnPieceCaptured,
};

/*
{
  "責務": { "MaruSpeechCatalog": "理由コード・イベント・果物の思考を発話文へ変換する文言の表" },
  "フィールド": {
    "win": "勝った時の発話",
    "loss": "負けた時の発話",
    "own_piece_captured": "自分の駒を取られた時の発話（駒の種類によらない）",
    "capture": "取れた時の発話",
    "promotion": "成る時の発話",
    "forward": "前へ進む時の発話",
    "attack": "敵駒へ寄る時の発話",
    "pawn_abundance": "歩がたくさん見える時の発話",
    "abundance": "他の駒がたくさん見える時の発話",
    "scarcity": "1 枚しか見えない時の発話",
    "king_pressure": "敵玉へ寄る時の発話",
    "self_loss": "すぐ取られそうな時の発話",
    "king_danger": "玉が危ない時の発話",
    "check_response": "王手を受けて、おうさまをまもる時の発話",
    "intuition": "ノイズによる時の発話",
    "fallback": "理由がない時の発話",
    "fruit_apple": "りんごを考える時の発話",
    "fruit_pear": "なしを考える時の発話",
    "fruit_compare": "比べる時の発話"
  },
  "補足": ["文言は差し替えてよい。engine は文言を見ないので、着手は変わらない"]
}
*/
struct MaruSpeechCatalog {
    std::string win{"勝ったのだ！まるつよいのだ！"};
    std::string loss{"負けたのだ！しょんぼりなのだ..."};
    std::string own_piece_captured{"ひどいのだ！"};
    std::string capture{"とれるのだ！"};
    std::string promotion{"つよくなるのだ！"};
    std::string forward{"すすむのだ！"};
    std::string attack{"なんかこれ強そうなのだ！"};
    std::string pawn_abundance{"歩はたくさんいるのだ！"};
    std::string abundance{"たくさんいるのだ！"};
    std::string scarcity{"これあんまりいないのだ？"};
    std::string king_pressure{"おいつめたのだ！"};
    std::string self_loss{"あぶないのだ……"};
    std::string king_danger{"おうさまがあぶないのだ……"};
    std::string check_response{"おうさまをまもるのだ！"};
    std::string intuition{"なんとなくなのだ！"};
    std::string fallback{"これなのだ！"};
    std::string fruit_apple{"りんごなのだ！"};
    std::string fruit_pear{"なしもあるのだ！"};
    std::string fruit_compare{"どっちがおいしいのだ……？"};
};

/*
{
  "責務": { "MaruPresenter": "engine の理由コード・イベントを、発話の文言へ変換する（ON/OFF できる）" },
  "フィールド": {
    "enabled_": "発話を出すか。偽なら全て発話なし（headless・benchmark・training 用）",
    "catalog_": "文言の表"
  },
  "補足": [
    "発話は着手・予算・Thought Trace の内容へ影響しない",
    "engine は本クラスを呼ばない。呼び出し側（UI）が結果を受け取って使う"
  ]
}
*/
class MaruPresenter {
  public:
    /*
    {
      "責務": { "MaruPresenter": "発話の有無と文言の表を受け取る" },
      "引数": {
        "enabled": "発話を出すなら真",
        "catalog": "文言の表"
      }
    }
    */
    MaruPresenter(bool enabled, MaruSpeechCatalog catalog);

    /*
    {
      "責務": { "enabled": "発話が有効かを返す" },
      "戻り値": { "enabled": "有効なら真" }
    }
    */
    [[nodiscard]] bool enabled() const noexcept {
        return enabled_;
    }

    /*
    {
      "責務": { "speech_for_event": "キャラクターのイベントを発話文にする" },
      "処理": ["発話が無効なら何も返さない", "イベントに対応する文言を返す"],
      "引数": { "event": "勝ち・負け・自駒を取られた" },
      "戻り値": { "speech": "発話文。無効なら nullopt" }
    }
    */
    [[nodiscard]] std::optional<std::string> speech_for_event(MaruCharacterEvent event) const;

    /*
    {
      "責務": { "speech_for_reason": "理由コードと駒の種類を発話文にする" },
      "処理": ["発話が無効なら何も返さない", "理由コードに対応する文言を返す（歩の多さは歩専用の文言）"],
      "引数": {
        "reason": "理由コード",
        "piece": "たくさん・希少の理由で動かした駒の種類"
      },
      "戻り値": { "speech": "発話文。無効なら nullopt" }
    }
    */
    [[nodiscard]] std::optional<std::string> speech_for_reason(MaruReasonCode reason, PieceType piece) const;

    /*
    {
      "責務": { "speech_for_fruit": "Fruit Thought の種類を発話文にする" },
      "処理": ["発話が無効なら何も返さない", "果物の種類に対応する文言を返す"],
      "引数": { "kind": "Fruit Thought の種類" },
      "戻り値": { "speech": "発話文。無効なら nullopt" }
    }
    */
    [[nodiscard]] std::optional<std::string> speech_for_fruit(MaruFruitKind kind) const;

  private:
    bool enabled_;
    MaruSpeechCatalog catalog_;
};

/*
{
  "責務": { "detect_own_piece_captured": "相手の着手で、まるの駒が取られたかを判定する" },
  "処理": [
    "着手前の局面で手番が まる の相手であることを確かめる",
    "移動先にまるの駒があるかを調べる"
  ],
  "引数": {
    "before": "着手前の局面",
    "move": "相手の着手",
    "maru_color": "まるの色"
  },
  "戻り値": { "captured": "まるの駒（種類によらない）が取られたなら真" },
  "補足": ["取られた駒の価値は見ない。歩でも飛車でも同じイベント"]
}
*/
[[nodiscard]] bool detect_own_piece_captured(const Position& before, const Move& move, Color maru_color);

} // namespace kadoka::shogi::obake_maru
