#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::shogi::tsume {

/*
{
  "責務": { "TsumeStatus": "詰み証明の結論を表す" },
  "値": {
    "Mate": "攻め方が指定した手数以内に詰ませることを証明した",
    "NoMateWithinDepth": "指定した手数の範囲では詰みが見つからなかった。不詰の証明ではない",
    "BudgetExhausted": "ノード予算を使い切ったため結論を出せなかった（unknown）",
    "InvalidInput": "手番が攻め方でないなど、入力が前提を満たさない"
  },
  "補足": ["NoMateWithinDepth は不詰（詰まないこと）の証明ではない"]
}
*/
enum class TsumeStatus : std::uint8_t {
    Mate,
    NoMateWithinDepth,
    BudgetExhausted,
    InvalidInput,
};

/*
{
  "責務": { "TsumeLimits": "詰み証明の探索範囲と予算、攻め方の候補範囲を表す" },
  "フィールド": {
    "max_attacker_moves": "攻め方が指してよい最大手数。反復深化で 1 から順に試す。既定は 5 手（#190 の仮の値、実測後に決める）",
    "node_budget": "探索ノード数の上限。既定は 1000000 ノード（#190 の仮の値、実測後に決める）",
    "checks_only": "true なら攻め方の候補を王手だけにする（詰み）。false なら非王手も候補にする（必至・詰めろ、#192）"
  },
  "補足": ["どの値も設定化された初期値であり、強さの目標から導いた値ではない"]
}
*/
struct TsumeLimits {
    unsigned max_attacker_moves{5};
    std::uint64_t node_budget{1000000};
    bool checks_only{true};
};

/*
{
  "責務": { "TsumeProofResult": "詰み証明の結果と、最初に指すべき手と探索の痕跡を保持する" },
  "フィールド": {
    "status": "証明の結論",
    "first_move": "Mate のとき、詰みに至る最初の攻め方の手。それ以外は空",
    "attacker_moves": "Mate のとき、攻め方が指す手数（反復深化で見つけた最短手数）",
    "nodes": "探索したノード数の合計",
    "tt_hits": "置換表から結論を再利用した回数",
    "cycle_hits": "同じ局面が探索経路上に再出現した回数（循環の検出数）",
    "trace": "停止理由や最大深さを表す固有の痕跡文字列"
  },
  "補足": ["first_move は反復深化で最短の詰みを優先する"]
}
*/
struct TsumeProofResult {
    TsumeStatus status{TsumeStatus::NoMateWithinDepth};
    std::optional<Move> first_move{};
    unsigned attacker_moves{0};
    std::uint64_t nodes{0};
    std::uint64_t tt_hits{0};
    std::uint64_t cycle_hits{0};
    std::string trace{};
};

/*
{
  "責務": { "prove_checkmate": "攻め方の候補手（limits.checks_only で王手のみか全合法手か選ぶ）から、防御側の全合法応手を検査する詰み証明を行う" },
  "処理": [
    "手番が attacker でなければ InvalidInput を返す",
    "攻め方手数 n を 1 から max_attacker_moves まで増やし、各 n で or_search を行う",
    "OR 節（攻め方）は候補手を順に試す。AND 節（防御側）は全合法応手を検査する",
    "AND 節の結論（Mate と NoMate）は、局面と残り手数をキーに置換表へ保存し再利用する",
    "探索経路上に同じ局面が再出現したら cycle_hits を増やす（深さ有限のため探索は必ず終わる）",
    "ノード数が node_budget に達したら BudgetExhausted で打ち切る"
  ],
  "引数": {
    "position": "探索の起点となる局面。履歴（千日手・持将棋）は見ない",
    "attacker": "攻め方の色",
    "limits": "探索範囲、予算、候補の範囲"
  },
  "戻り値": { "result": "証明の結論、最初の手、手数、ノード数、置換表と循環の数、痕跡" },
  "補足": [
    "循環は深さ有限の探索では停止性を壊さない。無限の証明探索（df-pn）に進む時の判定材料として数える",
    "履歴つき局面（#217）の扱いは未対応。本関数は履歴を使わない"
  ]
}
*/
[[nodiscard]] TsumeProofResult prove_checkmate(const Position& position, Color attacker, const TsumeLimits& limits);

/*
{
  "責務": { "HissiStatus": "必至の判定結論を表す" },
  "値": {
    "Hissi": "防御側の全合法応手の後に、攻め方が指定手数以内に詰ませられる",
    "NotHissi": "全応手に対する詰みが指定手数内で証明できない",
    "Unknown": "ノード予算切れで結論を出せない",
    "InvalidInput": "手番が防御側でない"
  }
}
*/
enum class HissiStatus : std::uint8_t {
    Hissi,
    NotHissi,
    Unknown,
    InvalidInput,
};

/*
{
  "責務": { "HissiResult": "必至判定の結論と探索の痕跡を保持する" },
  "フィールド": {
    "status": "判定結論",
    "nodes": "探索したノード数",
    "trace": "痕跡文字列"
  }
}
*/
struct HissiResult {
    HissiStatus status{HissiStatus::NotHissi};
    std::uint64_t nodes{0};
    std::string trace{};
};

/*
{
  "責務": { "prove_hissi": "防御側が手番の局面で、防御側の全合法応手の後に攻め方が詰ませられるかを判定する（非王手も含む必至、#192）" },
  "処理": [
    "手番が attacker なら InvalidInput を返す",
    "防御側の合法手が無ければ既に詰んでいるので Hissi を返す",
    "各応手の後の局面に対して、攻め方の全合法手候補で詰み証明を行い、一つでも詰まなければ NotHissi とする",
    "予算切れが出たら Unknown とする。探索は全応手で一つの予算を共有する"
  ],
  "引数": {
    "position": "防御側の手番の局面",
    "attacker": "攻め方の色",
    "limits": "手数と予算。checks_only は false として扱う（必至は非王手を含むため）"
  },
  "戻り値": { "result": "判定結論と痕跡" },
  "補足": ["必至の結論は、指定手数内で証明できた範囲に限る。証明できなければ必至でないとは断定しない"]
}
*/
[[nodiscard]] HissiResult prove_hissi(const Position& position, Color attacker, const TsumeLimits& limits);

/*
{
  "責務": { "prove_mate_threat": "防御側が手番の局面で、防御側が一手パスしたとき攻め方が詰ませられるかを判定する（詰めろ、#192）" },
  "処理": [
    "手番が attacker なら InvalidInput を返す",
    "局面の手番を attacker に入れ替えた仮想局面を作る（パスの近似）",
    "仮想局面で prove_checkmate を行い、結論と手数をそのまま返す"
  ],
  "引数": {
    "position": "防御側の手番の局面",
    "attacker": "攻め方の色",
    "limits": "探索範囲と予算"
  },
  "戻り値": { "result": "仮想局面での詰み証明の結論。Mate なら詰めろ" },
  "補足": ["パスの近似は手番の入れ替えで行う。玉が王手されている局面では結論の意味が変わる点は #192 の未了事項"]
}
*/
[[nodiscard]] TsumeProofResult prove_mate_threat(const Position& position, Color attacker, const TsumeLimits& limits);

/*
{
  "責務": { "score_attack_move": "攻め方の合法手を寄せの観点で点数化する（寄せ評価、#193）" },
  "処理": [
    "指した後の防御側の合法手数を数える。0 なら詰みとして最大点にする",
    "王手になる手に加点する",
    "防御側玉との距離が近い手ほど加点する",
    "防御側の合法手が少ないほど加点する"
  ],
  "引数": {
    "position": "攻め方の手番の局面",
    "move": "点数を付ける攻め方の合法手",
    "attacker": "攻め方の色"
  },
  "戻り値": { "score": "寄せの点数。大きいほど寄せに近い" },
  "補足": ["係数は仮の値（#193）。防御側の評価や駒得は含めない"]
}
*/
[[nodiscard]] std::int32_t score_attack_move(const Position& position, const Move& move, Color attacker);

/*
{
  "責務": { "select_attack_move": "攻め方の合法手から寄せ評価が最大の手を選ぶ（着手選択、#193）" },
  "処理": [
    "詰み証明で Mate なら、その最初の手を返す",
    "それ以外は合法手を score_attack_move で点数化し、最大の手を選ぶ",
    "同点は合法手の生成順で先に出た手を選ぶ（決定的な選択）"
  ],
  "引数": {
    "position": "攻め方の手番の局面",
    "attacker": "攻め方の色",
    "limits": "詰み証明の探索範囲と予算"
  },
  "戻り値": { "move": "選んだ手。合法手が無ければ空", "score": "選んだ手の点数", "trace": "選択の痕跡" }
}
*/
struct AttackChoice {
    std::optional<Move> move{};
    std::int32_t score{0};
    std::string trace{};
};

[[nodiscard]] AttackChoice select_attack_move(const Position& position, Color attacker, const TsumeLimits& limits);

/*
{
  "責務": { "TsumeEngine": "詰み証明を先に行い、詰みが無ければ寄せ評価で選んだ手を返す通常対局用の Engine 実装を表す" },
  "フィールド": {
    "limits_": "詰み証明の探索範囲と予算"
  },
  "処理": [
    "search では現在の手番を攻め方として select_attack_move を呼ぶ",
    "選んだ手を best_move にする。合法手が無ければ best_move は既定値のままにする",
    "history_aware は既定の false のまま（履歴対応は #217 の未了部分）"
  ],
  "補足": [
    "通常対局用の最小動作であり、詰みの証明だけを強さの根拠にしない",
    "Registry への登録は #196 の対応部分"
  ]
}
*/
class TsumeEngine final : public kadoka::shogi::Engine {
  public:
    // 基底の履歴つき search を隠さないために using する。
    using kadoka::shogi::Engine::search;

    /*
    {
      "責務": { "TsumeEngine": "既定の予算で詰み証明 Engine を作る" },
      "引数": { "limits": "詰み証明の探索範囲と予算" }
    }
    */
    explicit TsumeEngine(TsumeLimits limits = TsumeLimits{});

    /*
    {
      "責務": { "name": "Engine の表示名を返す" },
      "戻り値": { "name": "固定名 tsumeru" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "攻め方として寄せ評価を含む着手選択を行う" },
      "処理": [
        "limits の node_limit があれば node_budget の代わりに使う",
        "select_attack_move を呼ぶ",
        "選んだ手を best_move にし、痕跡を info に書く"
      ],
      "引数": {
        "position": "現在の局面。手番側を攻め方とする",
        "limits": "SearchLimits。node_limit のみ参照する"
      },
      "戻り値": { "result": "best_move、score_cp、nodes、info を含む SearchResult" },
      "補足": ["score_cp は寄せ点数であり、評価値の単位ではない（#193）"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    TsumeLimits limits_{};
};

} // namespace kadoka::shogi::tsume
