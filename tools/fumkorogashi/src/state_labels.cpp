#include "kadoka/fumkorogashi/state_labels.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::fumkorogashi {

/* {
  "責務": "棒玉の状態の固定名を列挙値から引く",
  "処理": [
    "列挙値ごとに固定名を switch で返す",
    "範囲外の値は既定の分岐で例外にする"
  ],
  "引数": { "state": "名前を求める棒玉の状態" },
  "戻り値": { "name": "固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "既定の分岐は、後から列挙を増やして名前の追加を忘れたときの検出にもなる"
} */
std::string_view dung_beetle_state_name(const DungBeetleState state) {
    switch (state) {
    case DungBeetleState::Nest:
        return "NEST";
    case DungBeetleState::Rolling:
        return "ROLLING";
    case DungBeetleState::EscortedRoll:
        return "ESCORTED_ROLL";
    case DungBeetleState::FrontKing:
        return "FRONT_KING";
    case DungBeetleState::Contact:
        return "CONTACT";
    case DungBeetleState::CheckStorm:
        return "CHECK_STORM";
    case DungBeetleState::Trapped:
        return "TRAPPED";
    case DungBeetleState::Retreating:
        return "RETREATING";
    case DungBeetleState::SecondAdvance:
        return "SECOND_ADVANCE";
    case DungBeetleState::Descendant:
        return "DESCENDANT";
    case DungBeetleState::Outside:
        return "OUTSIDE";
    }
    throw std::invalid_argument("棒玉の状態が範囲外です: " + std::to_string(static_cast<int>(state)));
}

/* {
  "責務": "学習データの区分の固定名を列挙値から引く",
  "処理": [
    "区分ごとに固定名を switch で返す",
    "範囲外の値は既定の分岐で例外にする"
  ],
  "引数": { "bucket": "名前を求める区分" },
  "戻り値": { "name": "固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "名前は保存形式と一致させるため変更しない"
} */
std::string_view dataset_bucket_name(const DatasetBucket bucket) {
    switch (bucket) {
    case DatasetBucket::Entry:
        return "ENTRY";
    case DatasetBucket::Rolling:
        return "ROLLING";
    case DatasetBucket::Escorted:
        return "ESCORTED";
    case DatasetBucket::FrontKing:
        return "FRONT_KING";
    case DatasetBucket::Contact:
        return "CONTACT";
    case DatasetBucket::CheckStorm:
        return "CHECK_STORM";
    case DatasetBucket::Trapped:
        return "TRAPPED";
    case DatasetBucket::Retreat:
        return "RETREAT";
    case DatasetBucket::SecondAdvance:
        return "SECOND_ADVANCE";
    case DatasetBucket::MateEscape:
        return "MATE_ESCAPE";
    case DatasetBucket::Descendant:
        return "DESCENDANT";
    case DatasetBucket::OutsideControl:
        return "OUTSIDE_CONTROL";
    }
    throw std::invalid_argument("データ区分が範囲外です: " + std::to_string(static_cast<int>(bucket)));
}

} // namespace kadoka::fumkorogashi
