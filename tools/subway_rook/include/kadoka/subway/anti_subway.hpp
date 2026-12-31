#pragma once

/*
{
  "責務": "地下鉄飛車を止めようとする相手の対策を値として表し、局面の特徴量から静的に検出する（Issue #338 の 10. Anti-Subway Exploiter）",
  "依存": ["kadoka_shogi_subway_rook の territory（特徴量）"],
  "補足": "7種の対策を指す相手の集団（AntiSubwayEngine）も提供する。hard dataset への追加は subway_benchmark が行う"
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/subway/territory.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "AntiSubwayTactic": "地下鉄飛車を止める相手の対策の種類を表す" },
  "値": {
    "BlockBottomRank": "降下路を塞ぎ、最下段へ降ろせなくする（静的に検出する）",
    "RestrictLateral": "最下段の横移動を1升以下に制限する（静的に検出する）",
    "PunishTempo": "地下鉄化の手数を咎める（探索が要る）",
    "KingSideFirst": "玉側へ先攻する（探索が要る）",
    "IsolateRook": "地下の飛車を孤立させる（探索が要る）",
    "FakeWeakness": "偽の弱点で誘導する（探索が要る）",
    "PreemptTransfer": "転線先を先回りして塞ぐ（探索が要る）"
  },
  "補足": ["探索が要る値は静的検出の対象外で、AntiSubwayEngine が指して試す"]
}
*/
enum class AntiSubwayTactic : std::uint8_t {
    BlockBottomRank,
    RestrictLateral,
    PunishTempo,
    KingSideFirst,
    IsolateRook,
    FakeWeakness,
    PreemptTransfer,
};

/*
{
  "責務": { "AntiSubwayFinding": "検出した対策 1 件と、そのデータ区分を保持する" },
  "フィールド": {
    "tactic": "対策の種類",
    "bucket": "データ区分（常に ANTI_SUBWAY）"
  }
}
*/
struct AntiSubwayFinding {
    AntiSubwayTactic tactic{AntiSubwayTactic::BlockBottomRank};
    DatasetBucket bucket{DatasetBucket::AntiSubway};
};

/*
{
  "責務": { "detect_static_anti_subway": "特徴量から、静的に検出できる相手の対策を列挙する" },
  "処理": [
    "飛車が無ければ空を返す",
    "飛車が地下に無く、降下路が塞がれていれば BlockBottomRank を入れる",
    "飛車が地下にあり、最下段の横の到達幅が 1 以下なら RestrictLateral を入れる"
  ],
  "引数": { "features": "局面の特徴量（extract_territory の結果）" },
  "戻り値": { "findings": "検出した対策の列（順序は上の処理の順）" },
  "補足": ["到達幅 1 以下の判定は classify_railway_state の BlockedLine と同じ基準にする"]
}
*/
[[nodiscard]] std::vector<AntiSubwayFinding> detect_static_anti_subway(const TerritoryFeatures& features);

// 対策の集団の全種類
inline constexpr std::array<AntiSubwayTactic, 7> kAntiSubwayTactics{
    AntiSubwayTactic::BlockBottomRank, AntiSubwayTactic::RestrictLateral, AntiSubwayTactic::PunishTempo,
    AntiSubwayTactic::KingSideFirst,   AntiSubwayTactic::IsolateRook,     AntiSubwayTactic::FakeWeakness,
    AntiSubwayTactic::PreemptTransfer};

/*
{
  "責務": { "anti_subway_bonus": "指した後の局面が、対策の狙いにどれだけ合うかを返す" },
  "処理": [
    "BlockBottomRank: 相手の飛車が地下に無く降下路が塞がれていれば 100",
    "RestrictLateral: 相手の横の到達幅が小さいほど大きい",
    "PunishTempo: 相手の最良路線の手数が長いほど大きい。路線が無ければ 100",
    "KingSideFirst: 相手玉の周り3升以内の自駒の数",
    "IsolateRook: 地下の相手の飛車の周りの相手の駒が少ないほど大きい",
    "FakeWeakness: 持ち駒の守りがある時、相手の行き先が薄く見えるほど大きい（誘い）",
    "PreemptTransfer: 相手の行き先の筋の守りが厚いほど大きい"
  ],
  "引数": { "child": "対策側が指した後の局面", "attacker": "地下鉄側の色", "tactic": "対策" },
  "戻り値": { "bonus": "0〜100 の加点（cp。初期値 #338）" }
}
*/
[[nodiscard]] int anti_subway_bonus(const Position& child, Color attacker, AntiSubwayTactic tactic);

/*
{
  "責務": { "AntiSubwayEngine": "対策1種を狙う相手を Engine として動かす（対策の集団の1個体）" },
  "フィールド": { "tactic_": "狙う対策" },
  "補足": ["安全床の内側でだけ対策の加点を足すので、駒損をしてまで妨害しない"]
}
*/
class AntiSubwayEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [AntiSubwayEngine: 狙う対策を設定する],
    //   引数: [tactic: 対策]
    // }
    explicit AntiSubwayEngine(AntiSubwayTactic tactic);

    // {
    //   責務: [name: 対策ごとの名前を返す],
    //   戻り値: [name: anti_subway_対策名_v1]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 安全床の内側で対策の加点が最大の手を選ぶ],
    //   引数: [position: 局面] [limits: 探索の制限],
    //   戻り値: [result: 指し手と説明]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    AntiSubwayTactic tactic_;
};

} /* namespace kadoka::shogi::subway */
