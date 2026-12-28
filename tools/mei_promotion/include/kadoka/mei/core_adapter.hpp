#pragma once

/*
{
  "責務": {
    "core_adapter": "Core の盤面・合法手から、鳴の評価入力（成り候補・PromotionDelta・Corridor・Potential・Pressure・効用の各項）を作る"
  },
  "依存": ["kadoka_shogi_core（盤面・合法手・攻撃判定）", "kadoka_shogi_mei_promotion（純粋関数）"],
  "補足": [
    "成りの区分（禁止・任意・強制）は Core の擬似合法手生成の成り規則から取る。合法性は generate_legal_moves で確かめる",
    "盤面に依存しない計算（式そのもの）は mei_promotion.hpp にあり、この層は特徴量の作り方だけを持つ",
    "確率の代わりに、決定的な指標（0か1）を使う箇所は、その旨を各宣言の補足に書く。学習による推定は後続単位（#357）"
  ]
}
*/

#include "kadoka/mei/mei_promotion.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::mei {

/*
{
  "責務": { "PromotionCandidate": "同じ移動元と移動先で、成る手と成らない手を組にした成り候補を表す" },
  "フィールド": {
    "from": "移動元のマス",
    "to": "移動先のマス",
    "kind": "成った場合の成駒の種類",
    "rule": "合法手で確かめた成りの区分。Optional（任意）か Mandatory（強制）だけを持つ",
    "promote_move": "成る手（Core の Move）",
    "nonpromote_move": "成らない手。合法でなければ empty（強制成りの場合）"
  },
  "補足": ["候補は rule が None の手を含まない", "Mandatory のとき nonpromote_move は empty である"]
}
*/
struct PromotionCandidate {
    shogi::Square from{};
    shogi::Square to{};
    PromotedKind kind = PromotedKind::Tokin;
    PromotionRule rule = PromotionRule::Optional;
    shogi::Move promote_move{};
    std::optional<shogi::Move> nonpromote_move{};
};

/*
{
  "責務": {
    "promotion_candidates": "手番側の合法な成り候補を、移動元と移動先の組ごとに作る"
  },
  "処理": [
    "1: 合法手のうち成る手を順に見る（成れない駒の手は候補にしない）",
    "2: 同じ移動元と移動先の成らない合法手があれば Optional、無ければ Mandatory とする",
    "3: 成らない手の有無は、Core の擬似合法手の成り規則（強制成りは成らない手を生成しない）と合法性で決まる"
  ],
  "引数": { "position": "判定する局面（手番側が指す）" },
  "戻り値": { "candidates": "成り候補の一覧（合法手の生成順に並ぶ）" },
  "エラー": { "なし": "局面が不正な場合は Core の例外をそのまま送出する" },
  "補足": ["持ち駒の打ちは成りを持たないため対象外", "強制成りの手は決定の母数に入れない（identity metrics の混同防止）"]
}
*/
[[nodiscard]] std::vector<PromotionCandidate> promotion_candidates(const shogi::Position& position);

/*
{
  "責務": {
    "promotion_delta_features": "1つの成り候補について、成る前後の機能差（PromotionDelta）の入力を Core の盤面から作る"
  },
  "処理": [
    "1: 成る前の移動先（非成りの駒）を擬似合法手から集める",
    "2: 成る手を適用し、手番を戻した局面で成駒の移動先を集める",
    "3: 増えた移動先を mobility_gain、失った移動先を lost_native_movement、差を control_gain にする",
    "4: 新たに取れる敵駒の数を tactical_gain、玉の周囲への増分を king_pressure_gain にする",
    "5: 成駒の移動先が敵の利きに入るかで survival_gain を 1・0・-1 にする"
  ],
  "引数": {
    "position": "成る前の局面（候補の手番側が指す）",
    "candidate": "成り候補（promote_move を使う）"
  },
  "戻り値": { "features": "PromotionDelta の入力" },
  "エラー": { "invalid_argument": "候補の移動元に手番側の駒がない場合" },
  "補足": [
    "tactical_gain は新規に取れる敵駒数で近似する。両取りや詰めの評価は後続単位（#357）",
    "survival_gain の 0 は、敵の利きがあるが味方の利きで守られている場合を指す"
  ]
}
*/
[[nodiscard]] PromotionDeltaFeatures promotion_delta_features(const shogi::Position& position,
                                                              const PromotionCandidate& candidate);

/*
{
  "責務": {
    "promotion_corridor_features": "指定した駒が手数 horizon 以内に敵陣へ至る侵入路の集計を、Core の合法な手順から作る"
  },
  "処理": [
    "1: 移動元の駒を起点に、その駒だけが動く手順を幅優先で horizon 手まで広げる",
    "2: 到達したマスごとに、味方の利きでの支え・敵の守り・自駒の塞ぎ・強制成りを数える",
    "3: 敵陣のマスのうち、敵の利きに入らないものを安全な侵入点として数える"
  ],
  "引数": {
    "position": "局面（移動元の駒の手番側が指す）",
    "from": "起点のマス",
    "horizon": "手数の上限（1以上）"
  },
  "戻り値": { "features": "CorridorFeatures の値" },
  "エラー": {
    "invalid_argument": "horizon が 1 未満、起点が盤外、または起点が手番側の駒でない場合"
  },
  "補足": [
    "侵入路は駒1枚だけの動きで数える。他の駒の遮りは、自駒による塞ぎの数（blocked_squares）でだけ表す",
    "blocked_squares は敵陣の段にある自駒の数、sacrifice_required_squares は敵の守りがある敵駒の数"
  ]
}
*/
[[nodiscard]] CorridorFeatures promotion_corridor_features(const shogi::Position& position, shogi::Square from,
                                                           int horizon);

/*
{
  "責務": {
    "promotion_wave_features": "複数の成り候補駒が敵陣へ同時に進む波（PromotionWave）の入力を、Core の盤面から作る"
  },
  "処理": [
    "1: 移動元の重複を除き、侵入路に安全な侵入点がある駒を候補駒として数える",
    "2: 候補駒ごとに、horizon 手以内に届く敵陣のマスを数える",
    "3: 2駒以上が届く敵陣のマスの数を corridor_overlap にする",
    "4: そのうち敵の利きがあるマスの数を defender_overload にする",
    "5: 重なり数を候補駒数で割った値を chain_synergy にする（候補駒が無ければ 0）"
  ],
  "引数": {
    "position": "成る前の局面（候補の手番側が指す）",
    "candidates": "成り候補の一覧（promotion_candidates の戻り値）",
    "preference": "地平線（potential_horizon）を含む PromotionPreference"
  },
  "戻り値": [
    "PromotionWave の入力（viable_candidates・corridor_overlap・defender_overload・chain_synergy）"
  ],
  "エラー": [
    "候補の移動元が手番側の駒でない場合、または horizon が1未満の場合は invalid_argument（侵入路の検査をそのまま送出）"
  ],
  "補足": [
    "候補駒は移動元で数えるため、同じ駒の成り先が複数あっても1駒と数える",
    "成りの区分（任意・強制）は問わない。成りの波は局面の機会を見るため、identity metrics の母数には使わない",
    "chain_synergy は重なり数を候補駒数で割った比とする。PromotionWave の仕様は #357 で定め、学習による置き換えは後続単位（#357）"
  ]
}
*/
[[nodiscard]] WaveFeatures promotion_wave_features(const shogi::Position& position,
                                                   std::span<const PromotionCandidate> candidates,
                                                   const PromotionPreference& preference);

/*
{
  "責務": {
    "promotion_potential_probability": "侵入路から、地平線以内に安全な侵入点へ届くかの指標（0か1）を返す"
  },
  "処理": ["1: 安全な侵入点が1つでもあれば1を返す", "2: 無ければ0を返す"],
  "引数": { "corridor": "侵入路の集計（horizon で作ったもの）" },
  "戻り値": { "probability": "0 か 1 の指標" },
  "補足": ["確率の推定は学習によって置き換える。その作業は後続単位（#357）"]
}
*/
[[nodiscard]] double promotion_potential_probability(const CorridorFeatures& corridor);

/*
{
  "責務": {
    "promotion_pressure_features": "成り候補がもたらす圧力（PromotionPressure）の入力を Core の盤面から作る"
  },
  "処理": [
    "1: 敵陣のマスのうち、安全な侵入点の割合を threat_credibility にする",
    "2: 成った後に味方の利きが入る敵陣のマス数を opponent_defense_cost にする",
    "3: 成った前後で味方の利きが入る敵陣のマス数の差を territory_gain にする",
    "4: 他の成り候補の数を alternative_threats にする"
  ],
  "引数": {
    "position": "成る前の局面",
    "candidate": "成り候補",
    "corridor": "同じ候補の侵入路（zone_squares と safe_entry_points を使う）",
    "candidate_count": "局面にある成り候補の総数"
  },
  "戻り値": { "features": "PromotionPressure の入力" },
  "補足": ["敵陣のマスは、手番側から見た成れる段（3段または7段から先）とする"]
}
*/
[[nodiscard]] PressureFeatures promotion_pressure_features(const shogi::Position& position,
                                                           const PromotionCandidate& candidate,
                                                           const CorridorFeatures& corridor,
                                                           std::size_t candidate_count);

/*
{
  "責務": {
    "promotion_utility_terms": "成り候補の成る手または成らない手について、PromotionUtility の各項を Core の盤面から作る"
  },
  "処理": [
    "1: 成る手では、成駒の実現価値・活動・生存・連鎖・過伸び・罠の各項を作る",
    "2: 成らない手では、成らずに移動した後の駒の成り機会（Potential）の項だけを作る（plain_move_utility_terms に委ねる）",
    "3: 他の項は 0 のままにする"
  ],
  "引数": {
    "position": "成る前の局面",
    "candidate": "成り候補",
    "all_candidates": "局面にある全成り候補（連鎖の数え上げに使う）",
    "preference": "重みと地平線を含む PromotionPreference",
    "promote": "true なら成る手、false なら成らない手の項を作る"
  },
  "戻り値": { "terms": "PromotionUtility の各項" },
  "エラー": { "invalid_argument": "候補の手が合法でない形の場合（Core の例外をそのまま送出）" },
  "補足": [
    "生存は敵の利きに入らない場合を1、罠は敵の利きに入り味方の利きが無い場合を1とする（決定的な指標）",
    "連鎖は、成駒の移動先に、他の成り候補の移動先が含まれる数で近似する",
    "成らない手が無い候補（強制成り）の成らない側の項は 0 とする"
  ]
}
*/
[[nodiscard]] PromotionUtilityTerms promotion_utility_terms(const shogi::Position& position,
                                                            const PromotionCandidate& candidate,
                                                            std::span<const PromotionCandidate> all_candidates,
                                                            const PromotionPreference& preference, bool promote);

/*
{
  "責務": {
    "plain_move_utility_terms": "成らない手（通常の着手）について、移動後の駒の成り機会（Potential）の項だけを Core の盤面から作る"
  },
  "処理": [
    "1: 打ち駒・成れない駒・成る手には、成り機会の項を作らない",
    "2: 移動後の局面で、移動先の駒の侵入路を測る",
    "3: 安全な侵入点へ届く指標から Potential を作る"
  ],
  "引数": {
    "position": "移動前の局面（手番側が指す）",
    "move": "成らない手",
    "preference": "重みと地平線を含む PromotionPreference"
  },
  "戻り値": { "terms": "成り機会の項だけを入れた PromotionUtility の各項" },
  "エラー": { "invalid_argument": "移動元が手番側の駒でない場合（Core の例外も送出）" },
  "補足": ["敵陣へ既に入って成らずに残った駒は、起点を侵入路の到達数に含めないため、成り機会は0になり得る"]
}
*/
[[nodiscard]] PromotionUtilityTerms plain_move_utility_terms(const shogi::Position& position, const shogi::Move& move,
                                                             const PromotionPreference& preference);

/*
{
  "責務": {
    "after_move_for_mover": "指し手を適用した後の局面を、手番を指し手の側に戻して返す（移動した駒の視点で盤面を見るため）"
  },
  "引数": {
    "position": "指し手の前の局面（手番側が指す）",
    "move": "適用する手"
  },
  "戻り値": { "position": "手番が指し手の側に戻った局面" },
  "エラー": { "invalid_argument": "Core が不正と判定した手（Core の例外をそのまま送出）" }
}
*/
[[nodiscard]] shogi::Position after_move_for_mover(const shogi::Position& position, const shogi::Move& move);

/*
{
  "責務": { "promotion_census": "指定した側の成駒・敵陣侵入・成駒連鎖の数を Core の盤面から数える" },
  "処理": [
    "1: 盤上の成駒と敵陣の駒を数える",
    "2: 成駒ごとに、その駒を相手の色に置き換えた局面で、そこへ利く味方の成駒を Core の擬似合法手から調べる",
    "3: 支えの組と、支えでつながる最大の塊を数える"
  ],
  "引数": { "position": "数える局面（手番はどちらでもよい）", "color": "数える側" },
  "戻り値": { "census": "PromotionCensus" },
  "補足": ["支えは1手で届く利きだけを見る。数手先の連鎖の期待値は探索器（#210）が要る"]
}
*/
[[nodiscard]] PromotionCensus promotion_census(const shogi::Position& position, shogi::Color color);

/*
{
  "責務": { "promotable_pieces": "手番側で次の1手で成れる駒の移動元と移動先を、擬似合法手から作る" },
  "処理": [
    "1: 玉の捕獲を除く成る擬似合法手を集める"
  ],
  "引数": { "position": "局面" },
  "戻り値": { "candidates": "from・to・promote_move・kind だけを入れた候補（rule は None）" },
  "補足": [
    "着手後の局面を指した側の視点で読むと相手玉が取れる形があり、Core の合法手生成は使えないため、擬似合法手を使う",
    "成りの波と妨害の特徴量だけに使う。成り/不成の区分には promotion_candidates を使う"
  ]
}
*/
[[nodiscard]] std::vector<PromotionCandidate> promotable_pieces(const shogi::Position& position);

/*
{
  "責務": { "wave_of": "手番側の現在の成りの波の入力を作る" },
  "処理": ["1: promotable_pieces の駒で promotion_wave_features を呼ぶ"],
  "引数": { "position": "局面", "preference": "地平線を含む重み" },
  "戻り値": { "wave": "WaveFeatures" }
}
*/
[[nodiscard]] WaveFeatures wave_of(const shogi::Position& position, const PromotionPreference& preference);

/*
{
  "責務": { "anti_promotion_reply_features": "相手の合法な応手が、成りを妨げるかを Core の盤面から判定する" },
  "処理": [
    "1: 応手前に、成る側（手番でない側）の次に成れる駒と成り先を調べる",
    "2: blockade は成り先を味方に取られずに塞ぐこと、interception は成り先へ駒を捨てることとする",
    "3: exchange_before_promotion は成れる駒を取ること、closes_corridor は残った成れる駒の安全な侵入点が減ることとする",
    "4: traps_promoted_piece は新たに利きを受けた成駒の逃げ先がすべて利きの中にあること、king_counterattack は王手とする"
  ],
  "引数": { "position": "妨げる側の手番の局面", "reply": "妨げる側の合法手", "preference": "侵入路の地平線" },
  "戻り値": { "features": "AntiPromotionReplyFeatures" },
  "エラー": { "invalid_argument": "reply が局面に適用できない場合（Core の例外を送出）" },
  "補足": ["1手の決定的な判定。数手の読みは探索器（#210）が要る"]
}
*/
[[nodiscard]] AntiPromotionReplyFeatures anti_promotion_reply_features(const shogi::Position& position,
                                                                       const shogi::Move& reply,
                                                                       const PromotionPreference& preference);

/*
{
  "責務": { "choose_anti_promotion_move": "成りを最も妨げる合法手を選ぶ Anti-Promotion exploiter" },
  "処理": [
    "1: 全合法手の妨害の特徴を作り、select_anti_promotion_reply で選ぶ",
    "2: 最高点が0なら選ばない"
  ],
  "引数": { "position": "妨げる側の手番の局面", "preference": "侵入路の地平線" },
  "戻り値": { "move": "妨害の手。妨げる手が無ければ empty（呼び出し側が通常の手を選ぶ）" },
  "補足": ["同点は合法手の生成順で先の手を残す。学習相手としての対局接続は Game Adapter（#208）が要る"]
}
*/
[[nodiscard]] std::optional<shogi::Move> choose_anti_promotion_move(const shogi::Position& position,
                                                                    const PromotionPreference& preference);

/*
{
  "責務": { "promotion_tag_facts": "局面と指した手から、データセットのタグの判定事実を作る" },
  "処理": [
    "1: 指す前の成り候補から機会と成り/不成の組を判定する",
    "2: 敵陣の外（打ちを含む）から敵陣へ入る手を、利きを受けて支えが無ければ失敗、利きを受けなければ成功とする",
    "3: 成る手は、相手がその駒を取れるかで即時の取り返しと生存を分ける",
    "4: 着手後の波・連鎖・侵入路と、相手の成りを妨げる応手かを判定する"
  ],
  "引数": { "position": "指す前の局面", "move": "指した合法手", "preference": "地平線を含む重み" },
  "戻り値": { "facts": "TagFacts（classify_dataset_tags へ渡す）" },
  "エラー": { "invalid_argument": "手が局面に適用できない場合（Core の例外を送出）" },
  "補足": [
    "生存は直後の1手だけで判定する。k手の生存は探索器（#210）が要る",
    "学習データの書き出しは Game Adapter（#208）が要る"
  ]
}
*/
[[nodiscard]] TagFacts promotion_tag_facts(const shogi::Position& position, const shogi::Move& move,
                                           const PromotionPreference& preference);

} // namespace kadoka::mei
