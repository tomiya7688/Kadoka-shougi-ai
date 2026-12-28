#pragma once

/*
{
  "責務": {
    "mei_extensions": "鳴の周辺機能（成り対策の学習相手・データタグ・Pure参照の登録・詳細表示・再利用部品・局所専門家の助言）を提供する"
  },
  "依存": ["core_adapter", "mei_promotion", "kadoka_shogi_best_manifest（Registry）"],
  "補足": ["GUI（#323）と Merry Slime（#16）への接続は、ここで返す値を相手側が読む形にする"]
}
*/

#include "kadoka/mei/core_adapter.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {
class ParticipantRegistry;
}

namespace kadoka::mei {

/*
{
  "責務": { "anti_promotion_reply_features": "成り対策側の1手が、相手の成りを妨げる内容を Core の盤面から作る" },
  "引数": { "position": "成り対策側の手番の局面", "reply": "成り対策側の合法手" },
  "戻り値": { "features": "封鎖・犠牲の妨害・成る前の駒交換・成駒の罠・王手の反撃・侵入路の閉鎖の有無" },
  "エラー": { "Core の例外": "手が不正な場合はそのまま送出する" }
}
*/
[[nodiscard]] AntiPromotionReplyFeatures anti_promotion_reply_features(const shogi::Position& position,
                                                                       const shogi::Move& reply);

/*
{
  "責務": { "select_anti_mei_move": "成りを最も妨げる合法手を選ぶ学習相手（Anti-Promotion exploiter）" },
  "引数": {
    "position": "成り対策側の手番の局面",
    "base_value": "着手後の局面と指した側の色から通常の評価値を返す関数。空なら妨害の大きさだけで選ぶ"
  },
  "戻り値": { "move": "選んだ手。合法手が無ければ empty" },
  "補足": ["同点は合法手の生成順で先の手を選ぶ"]
}
*/
[[nodiscard]] std::optional<shogi::Move>
select_anti_mei_move(const shogi::Position& position,
                     const std::function<double(const shogi::Position&, shogi::Color)>& base_value = {});

/*
{
  "責務": { "promotion_preference_bonus": "任意のAIが着手の評価に足せる lambda * PromotionUtility を返す（再利用部品）" },
  "引数": { "position": "指す前の局面", "move": "合法手", "preference": "部品の設定" },
  "戻り値": { "bonus": "加点の値" },
  "エラー": { "invalid_argument": "設定が不正、または手が合法手でない場合" }
}
*/
[[nodiscard]] double promotion_preference_bonus(const shogi::Position& position, const shogi::Move& move,
                                                const PromotionPreference& preference);

/*
{
  "責務": { "format_preference_component": "PromotionPreference を「キー=値;...」の固定順の文字列にする" },
  "引数": { "preference": "部品の設定" },
  "戻り値": { "text": "AI作成ツールの保存形式。構成ハッシュにも使う" }
}
*/
[[nodiscard]] std::string format_preference_component(const PromotionPreference& preference);

/*
{
  "責務": { "parse_preference_component": "format_preference_component の文字列から設定を復元する" },
  "引数": { "text": "全キーを1回ずつ持つ「キー=値;...」の文字列" },
  "戻り値": { "preference": "検査済みの設定" },
  "エラー": { "invalid_argument": "キーの不足・重複・未知、数値でない値、範囲外の値" }
}
*/
[[nodiscard]] PromotionPreference parse_preference_component(std::string_view text);

/*
{
  "責務": { "PromotionAdvice": "成り候補1件への局所専門家の助言を表す（#16 の Expert が読む）" },
  "フィールド": {
    "candidate": "成り候補",
    "promote_bonus": "成る手の lambda * PromotionUtility",
    "nonpromote_bonus": "成らない手の値。強制成りは0",
    "recommendation": "成り/不成の推奨",
    "delta": "PromotionDelta",
    "safe_entry_points": "動く駒の安全な敵陣侵入点の数"
  }
}
*/
struct PromotionAdvice {
    PromotionCandidate candidate{};
    double promote_bonus = 0.0;
    double nonpromote_bonus = 0.0;
    PromotionChoice recommendation{};
    double delta = 0.0;
    int safe_entry_points = 0;
};

/*
{
  "責務": { "advise_promotions": "局面の全成り候補に、成り/不成の助言と侵入評価を付ける" },
  "引数": { "position": "手番側の局面", "preference": "部品の設定" },
  "戻り値": { "advice": "候補の生成順の助言。候補が無ければ空" }
}
*/
[[nodiscard]] std::vector<PromotionAdvice> advise_promotions(const shogi::Position& position,
                                                             const PromotionPreference& preference);

/*
{
  "責務": { "position_detail_json": "#323 の鳴の詳細表示に渡す1行のJSONを作る" },
  "処理": [
    "1: 手番側の盤上の成駒を並べる",
    "2: 成り候補ごとに、区分・成り/不成の値と推奨・PromotionDelta・各項の内訳を並べる",
    "3: 任意の成り率を加える"
  ],
  "引数": { "position": "手番側の局面", "preference": "部品の設定", "counters": "対局中の identity 集計" },
  "戻り値": { "json": "1行のJSONオブジェクト" }
}
*/
[[nodiscard]] std::string position_detail_json(const shogi::Position& position, const PromotionPreference& preference,
                                               const IdentityCounters& counters);

/*
{
  "責務": { "promotion_tag_facts": "局面・着手・相手の応手から、データセットのタグの事実を作る" },
  "引数": {
    "position": "着手前の局面",
    "move": "指した合法手",
    "preference": "地平線と重み",
    "reply": "相手の応手。未知なら empty で、応手に依存する事実は false"
  },
  "戻り値": { "facts": "classify_dataset_tags の入力" },
  "エラー": { "invalid_argument": "着手または応手が合法手でない場合" }
}
*/
[[nodiscard]] TagFacts promotion_tag_facts(const shogi::Position& position, const shogi::Move& move,
                                           const PromotionPreference& preference,
                                           const std::optional<shogi::Move>& reply = std::nullopt);

/*
{
  "責務": { "promotion_dataset_record": "タグ付きの学習データ1行（JSON）を作る" },
  "引数": {
    "position": "着手前の局面",
    "move": "指した合法手",
    "preference": "地平線と重み",
    "reply": "相手の応手。未知なら empty"
  },
  "戻り値": { "json": "sfen・move・pair（成り/不成の対の手。無ければ null）・tags を持つ1行" },
  "エラー": { "invalid_argument": "着手または応手が合法手でない場合" }
}
*/
[[nodiscard]] std::string promotion_dataset_record(const shogi::Position& position, const shogi::Move& move,
                                                   const PromotionPreference& preference,
                                                   const std::optional<shogi::Move>& reply = std::nullopt);

/*
{
  "責務": { "register_mei_pure_references": "Pure参照5種を ParticipantRegistry に登録する" },
  "引数": { "registry": "登録先", "model_version": "鳴のバージョン表記" },
  "戻り値": { "なし": "model_id は Pure参照名" },
  "エラー": { "invalid_argument": "Registry が重複などを拒否した場合" }
}
*/
void register_mei_pure_references(kadoka::best::ParticipantRegistry& registry, std::string_view model_version);

} // namespace kadoka::mei
