#pragma once

#include <string_view>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaReason": "かどかの思考を安定した reason code で表す。台詞文字列は持たない" },
  "処理": ["選択理由と無駄な推論の種類を列挙する"],
  "補足": [
    "台詞への変換は KadokaPresenter が行い、decision logic には埋め込まない",
    "値の並びを変えると保存済み trace の意味が変わるため、末尾へだけ追加する"
  ]
} */
enum class KadokaReason : unsigned char {
    SelectedHere,
    CanCapture,
    ManyPlaces,
    MikanFound,
    MikanEat,
    MikanTasty,
    NoCandidate,
};

/* {
  "責務": { "reason_code": "reason を安定した英字のコードへ変換する（trace と保存用）" },
  "処理": ["列挙値ごとに固定の文字列を返す"],
  "引数": { "reason": "変換する理由" },
  "戻り値": { "code": "reason code の文字列" },
  "補足": [ "selected_here / can_capture / many_places / mikan_found / mikan_eat / mikan_tasty / no_candidate" ]
} */
constexpr std::string_view reason_code(KadokaReason reason) {
    switch (reason) {
    case KadokaReason::SelectedHere:
        return "selected_here";
    case KadokaReason::CanCapture:
        return "can_capture";
    case KadokaReason::ManyPlaces:
        return "many_places";
    case KadokaReason::MikanFound:
        return "mikan_found";
    case KadokaReason::MikanEat:
        return "mikan_eat";
    case KadokaReason::MikanTasty:
        return "mikan_tasty";
    case KadokaReason::NoCandidate:
        return "no_candidate";
    }
    return "unknown";
}

} // namespace kadoka::shogi::obake_kadoka
