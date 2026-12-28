#pragma once

// メタルスライムのロム v0 の特徴量（接触・離脱・逃走網・追撃費用・一方的利益・殴り合い危険・行き止まり）を候補手ごとに計算する。
// 依存: kadoka_shogi_core（Position・Move・合法手生成・攻撃判定）

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::rom {

/*
{
  "責務": { "ThreatMode": "候補手の脅威への応じ方の種類を表す" },
  "値": {
    "None": "該当なし",
    "Evade": "接触している駒を安全圏へ逃がす",
    "Slip": "攻撃線をずらすが逃走路は残る",
    "Shed": "反撃を伴う捕獲で追跡要因を捨てる",
    "SafeHit": "反撃不能な捕獲",
    "BreakContact": "2つ以上の接触を一度に解除する"
  }
}
*/
enum class ThreatMode : std::uint8_t {
    None,
    Evade,
    Slip,
    Shed,
    SafeHit,
    BreakContact,
};

/*
{
  "責務": { "ContactMap": "手番側から見た接触の集計（脅かされている自駒・脅かしている敵駒・相互の組）を表す" },
  "フィールド": {
    "own_threatened": "敵の利きに入っている自分の玉以外の駒数",
    "enemy_threatened": "自分の利きに入っている敵の玉以外の駒数",
    "mutual": "相互脅威の組数（両者の小さい方で近似する）"
  }
}
*/
struct ContactMap {
    int own_threatened{0};
    int enemy_threatened{0};
    int mutual{0};

    /*
    {
      "責務": { "contact": "接触の総数を返す" },
      "引数": {},
      "戻り値": { "count": "接触の総数（自駒の脅威と敵駒の脅威の和）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] int contact() const noexcept {
        return own_threatened + enemy_threatened;
    }
};

/*
{
  "責務": { "RomWeights": "ROM スコア式の重み（DisengagementGain・EscapeQuality・PursuitCost・OneSidedGain・SlugfestRisk・DeadEndRisk）を表す" },
  "フィールド": {
    "disengagement": "α（0 以上の有限値）",
    "escape": "β（0 以上の有限値）",
    "pursuit": "γ（0 以上の有限値）",
    "one_sided": "δ（0 以上の有限値）",
    "slugfest": "μ（0 以上の有限値）",
    "dead_end": "ν（0 以上の有限値）"
  },
  "エラー": { "rom_score": "負または非有限の重みは invalid_argument にする" }
}
*/
struct RomWeights {
    double disengagement{0.4};
    double escape{0.2};
    double pursuit{0.1};
    double one_sided{0.5};
    double slugfest{0.5};
    double dead_end{0.5};
};

/*
{
  "責務": { "RomFeatures": "候補1手について計算した ROM の特徴量を、正規化前の値で表す" },
  "フィールド": {
    "contact_before": "指す前の接触数",
    "contact_after": "指した後の接触数",
    "disengagement": "接触の減少量（before - after）",
    "mutual_after": "指した後の相互脅威の組数",
    "retaliation_count": "指した後に敵が自駒（玉を除く）を取れる応手の数",
    "exposed_value": "指した後に敵が取れる自駒の最大価値",
    "safe_escape_count": "動かした駒が安全に行ける手数（1手先）",
    "escape_depth": "動かした駒の逃走の深さ（0・1・2。2は2手先まで安全な経路がある）",
    "escape_branching": "動かした駒の安全な2手目の総数（静的な近似）",
    "enemy_reply_count": "指した後の敵の合法応手数",
    "pressure_replies": "敵の応手のうち動かした駒を攻撃し続ける応手数（動かした駒を取る応手を含む）",
    "cornering_replies": "敵の応手のうち動かした駒を攻撃し、かつ安全な1手が無くなる応手数",
    "captured_value": "取った駒の価値（取らなければ0）",
    "safe_hit": "反撃も別地点の反撃も詰めろも無い捕獲か",
    "counter_threat_value": "捕獲でない敵の応手が新たに脅かす、動かした駒以外の自駒の最大価値（無ければ0）",
    "mate_threat": "敵の応手のうち、王手の後に自玉の合法手が1手以下になるものがあるか",
    "one_sided_gain": "捕獲価値 - max(露出価値, 別地点の反撃価値) - 接触増加量 - 詰めろの費用（生の値）",
    "slugfest_risk": "殴り合い危険（[0,1)）",
    "escape_quality": "逃走の質（[0,1]）",
    "pursuit_cost": "追撃費用（[0,1]。追撃の応手の割合を引いた値）",
    "dead_end_risk": "行き止まり危険（0・0.5・1）",
    "mode": "脅威への応じ方",
    "immediate_escape_count": "動かした駒が次に動ける手数（敵の利きの有無を問わない。ImmediateEscapeCount）"
  }
}
*/
struct RomFeatures {
    int contact_before{0};
    int contact_after{0};
    int disengagement{0};
    int mutual_after{0};
    int retaliation_count{0};
    int exposed_value{0};
    int safe_escape_count{0};
    int escape_depth{0};
    int escape_branching{0};
    int enemy_reply_count{0};
    int pressure_replies{0};
    int cornering_replies{0};
    int captured_value{0};
    bool safe_hit{false};
    int counter_threat_value{0};
    bool mate_threat{false};
    double one_sided_gain{0.0};
    double slugfest_risk{0.0};
    double escape_quality{0.0};
    double pursuit_cost{0.0};
    double dead_end_risk{0.0};
    ThreatMode mode{ThreatMode::None};
    int immediate_escape_count{0};
};

/*
{
  "責務": { "TurnContext": "同じ手番の局面で候補手の間に共有する情報（局面・手番側・合法手・指す前の接触・脅かされている自駒）を表す" },
  "フィールド": {
    "position": "指す前の局面（Core の Position の複製）",
    "mover": "手番側",
    "moves": "局面の合法手（並びは generate_legal_moves に従う）",
    "contact": "指す前の接触の集計",
    "threatened_own": "指す前に敵の利きに入っている自分の玉以外の駒の位置"
  },
  "補足": ["候補ごとに同じ値を計算し直さないため、RomEngine はこの文脈を1回作って使い回す"]
}
*/
struct TurnContext {
    shogi::Position position;
    shogi::Color mover;
    std::vector<shogi::Move> moves;
    ContactMap contact;
    std::vector<shogi::Square> threatened_own;
};

/*
{
  "責務": { "build_turn_context": "Core の Position から同一手番の共有文脈（合法手・指す前の接触・脅かされている自駒）を作る（Core 接続の入口）" },
  "処理": [
    "手番側を Position から取る",
    "合法手を生成する",
    "指す前の接触を数える",
    "脅かされている自駒の位置を求める",
    "文脈にまとめて返す"
  ],
  "引数": { "position": "対象の局面（手番は Position の手番）" },
  "戻り値": { "context": "同一手番の共有文脈" },
  "副作用": {},
  "エラー": {},
  "補足": ["履歴付き局面（千日手・#217）はこの入口に未接続。v0 は現局面のみを扱う"]
}
*/
[[nodiscard]] TurnContext build_turn_context(const shogi::Position& position);

/*
{
  "責務": { "analyze_contact": "手番側の視点で局面の接触（脅威を受ける自駒・脅かす敵駒・相互の組）を数える" },
  "処理": [
    "玉以外の各自駒について、敵の利きに入っているかを調べる",
    "玉以外の各敵駒について、自分の利きに入っているかを調べる",
    "相互の組数を両者の小さい方で近似する"
  ],
  "引数": { "position": "対象の局面（手番は問わない）", "mover": "視点とする側" },
  "戻り値": { "map": "接触の集計" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] ContactMap analyze_contact(const shogi::Position& position, shogi::Color mover);

/*
{
  "責務": { "own_threatened_squares": "視点側の玉以外の自駒で、敵の利きに入っているものの位置を求める" },
  "処理": ["盤上の各マスを調べ、視点側の玉以外の駒で敵の利きに入るものを集める"],
  "引数": { "position": "対象の局面（手番は問わない）", "mover": "視点とする側" },
  "戻り値": { "squares": "脅かされている自駒の位置の一覧" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<shogi::Square> own_threatened_squares(const shogi::Position& position, shogi::Color mover);

/*
{
  "責務": { "analyze_candidate": "文脈と指し手1手から ROM の特徴量を計算する（共有文脈を使う版）" },
  "処理": [
    "移動元の駒が手番側の駒か、移動先が盤内か検査する",
    "指した後の局面と接触を、共有文脈の指す前の接触と比べる",
    "敵の合法応手を列挙し、反撃・別地点の反撃・詰めろ・追い詰めを数える",
    "動かした駒の逃走を1手と2手まで数える",
    "捕獲の一方的利益と殴り合い危険を計算する",
    "脅威への応じ方を分類する"
  ],
  "引数": { "context": "同一手番の共有文脈", "move": "評価する合法手（移動元の駒は手番側のもの）" },
  "戻り値": { "features": "ROM の特徴量" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "移動先が盤外、移動元が空・敵の駒、移動先が自駒の場合"
  },
  "補足": ["逃走の2手目と詰めろは相手の応手を挟まない静的な近似（v0）"]
}
*/
[[nodiscard]] RomFeatures analyze_candidate(const TurnContext& context, shogi::Move move);

/*
{
  "責務": { "analyze_candidate": "局面と指し手1手から ROM の特徴量を計算する（局面だけを受け取る版）" },
  "処理": ["build_turn_context で文脈を作り、共有文脈の版に委譲する"],
  "引数": { "before": "指す前の局面（手番側が指す）", "move": "評価する合法手" },
  "戻り値": { "features": "ROM の特徴量" },
  "副作用": {},
  "エラー": { "invalid_argument": "analyze_candidate(TurnContext, Move) と同じ" }
}
*/
[[nodiscard]] RomFeatures analyze_candidate(const shogi::Position& before, shogi::Move move);

/*
{
  "責務": {
    "EscapeRoute": "1枚の駒の1手分の逃走経路（移動元・移動先・安全か）を表す"
  },
  "フィールド": {
    "from": "移動元",
    "to": "移動先",
    "safe": "移動先が敵の利きに入らないか"
  }
}
*/
struct EscapeRoute {
    shogi::Square from;
    shogi::Square to;
    bool safe{false};
};

/*
{
  "責務": {
    "escape_routes": "指定した駒の1手の逃走経路を列挙する（HUD の経路表示と ImmediateEscapeCount に使う）"
  },
  "処理": [
    "手番を駒の持ち主にした局面の静的な合法手を求める",
    "指定した駒の移動を経路にし、移動先が敵の利きに入るかで安全を決める"
  ],
  "引数": {
    "position": "対象の局面（手番は問わない）",
    "piece": "駒の位置",
    "mover": "駒の持ち主"
  },
  "戻り値": {
    "routes": "逃走経路の一覧（駒が無ければ空）"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "安全の判定は特徴量の safe_escape_count と同じ静的な近似"
  ]
}
*/
[[nodiscard]] std::vector<EscapeRoute> escape_routes(const shogi::Position& position, shogi::Square piece,
                                                     shogi::Color mover);

/*
{
  "責務": { "rom_score": "特徴量と重みから ROM スコアを [-1,1] で計算する（v0 の RomScore 式）" },
  "処理": [
    "重みが負または非有限なら拒否する",
    "接触の減少と一方的利益を正規化して [-1,1] に収める",
    "重み付き和を取り、殴り合い危険と行き止まり危険を減点する",
    "結果を [-1,1] に収める"
  ],
  "引数": { "features": "候補の特徴量", "weights": "スコア式の重み" },
  "戻り値": { "score": "ROM スコア（[-1,1]）" },
  "副作用": {},
  "エラー": { "invalid_argument": "重みが負または非有限" }
}
*/
[[nodiscard]] double rom_score(const RomFeatures& features, const RomWeights& weights);

/*
{
  "責務": { "threat_mode_name": "脅威への応じ方を telemetry 用の英字の名前にする" },
  "処理": ["列挙値ごとの名前を返す"],
  "引数": { "mode": "名前にする脅威への応じ方" },
  "戻り値": { "name": "英小文字の名前（none・evade・slip・shed・safe_hit・break_contact）" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string threat_mode_name(ThreatMode mode);

} // namespace kadoka::rom
