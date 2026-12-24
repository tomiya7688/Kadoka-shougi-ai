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

/* {
  "責務": "間宮久夢流の段階の固定名を列挙値から引く",
  "処理": [
    "段階ごとに固定名を switch で返す",
    "範囲外の値は既定の分岐で例外にする"
  ],
  "引数": { "stage": "名前を求める段階" },
  "戻り値": { "name": "固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "RetreatRetry の名前 RETREAT_RETRY は #342 の仮の統合名"
} */
std::string_view kyumu_state_name(const KyumuState stage) {
    switch (stage) {
    case KyumuState::DreamSeed:
        return "DREAM_SEED";
    case KyumuState::ThirdRankKing:
        return "THIRD_RANK_KING";
    case KyumuState::FrontierClearing:
        return "FRONTIER_CLEARING";
    case KyumuState::GoldRam:
        return "GOLD_RAM";
    case KyumuState::BishopSilverDrill:
        return "BISHOP_SILVER_DRILL";
    case KyumuState::KingRoll:
        return "KING_ROLL";
    case KyumuState::EnemyBorder:
        return "ENEMY_BORDER";
    case KyumuState::EnteringKing:
        return "ENTERING_KING";
    case KyumuState::EnemyCampFortress:
        return "ENEMY_CAMP_FORTRESS";
    case KyumuState::DeclarationBuild:
        return "DECLARATION_BUILD";
    case KyumuState::RetreatRetry:
        return "RETREAT_RETRY";
    case KyumuState::Descendant:
        return "DESCENDANT";
    }
    throw std::invalid_argument("久夢流の段階が範囲外です: " + std::to_string(static_cast<int>(stage)));
}

/* {
  "責務": "資料の由来の層の固定名を列挙値から引く",
  "処理": [
    "層ごとに固定名を switch で返す",
    "範囲外の値は既定の分岐で例外にする"
  ],
  "引数": { "layer": "名前を求める由来の層" },
  "戻り値": { "name": "固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "名前は provenance の保存形式と一致させるため変更しない"
} */
std::string_view historical_layer_name(const HistoricalLayer layer) {
    switch (layer) {
    case HistoricalLayer::SourceConfirmed:
        return "SOURCE_CONFIRMED";
    case HistoricalLayer::ReconstructedCanonical:
        return "RECONSTRUCTED_CANONICAL";
    case HistoricalLayer::ModernReanalysis:
        return "MODERN_REANALYSIS";
    case HistoricalLayer::SelfPlayExtension:
        return "SELF_PLAY_EXTENSION";
    case HistoricalLayer::AntiKyumuExploiter:
        return "ANTI_KYUMU_EXPLOITER";
    case HistoricalLayer::WeirdDeviation:
        return "WEIRD_DEVIATION";
    }
    throw std::invalid_argument("由来の層が範囲外です: " + std::to_string(static_cast<int>(layer)));
}

/* {
  "責務": "相手の棒玉殺しの分類の固定名を列挙値から引く",
  "処理": [
    "分類ごとに固定名を switch で返す",
    "範囲外の値は既定の分岐で例外にする"
  ],
  "引数": { "exploit": "名前を求める分類" },
  "戻り値": { "name": "固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "名前は hard dataset の保存形式と一致させるため変更しない"
} */
std::string_view anti_bougyoku_exploit_name(const AntiBougyokuExploit exploit) {
    switch (exploit) {
    case AntiBougyokuExploit::ContinuousCheck:
        return "CONTINUOUS_CHECK";
    case AntiBougyokuExploit::SacrificeCheck:
        return "SACRIFICE_CHECK";
    case AntiBougyokuExploit::RetreatLaneCut:
        return "RETREAT_LANE_CUT";
    case AntiBougyokuExploit::EscortRemoval:
        return "ESCORT_REMOVAL";
    case AntiBougyokuExploit::LongRangeTargeting:
        return "LONG_RANGE_TARGETING";
    case AntiBougyokuExploit::MatingNet:
        return "MATING_NET";
    case AntiBougyokuExploit::KingIsolation:
        return "KING_ISOLATION";
    case AntiBougyokuExploit::FakeOpeningCorridor:
        return "FAKE_OPENING_CORRIDOR";
    case AntiBougyokuExploit::ForwardKingTrap:
        return "FORWARD_KING_TRAP";
    }
    throw std::invalid_argument("棒玉殺しの分類が範囲外です: " + std::to_string(static_cast<int>(exploit)));
}

} // namespace kadoka::fumkorogashi
