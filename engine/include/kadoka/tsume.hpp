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
  "責務": { "TsumeStatus": "王手限定の詰み証明の結論を表す" },
  "値": {
    "Mate": "攻め方の王手列で、指定した手数以内に詰むことを証明した",
    "NoMateWithinDepth": "指定した手数の範囲では詰みが見つからなかった。不詰の証明ではない",
    "BudgetExhausted": "ノード予算を使い切ったため結論を出せなかった（unknown）",
    "InvalidInput": "手番が攻め方でないなど、入力が前提を満たさない"
  },
  "補足": ["NoMateWithinDepth は不詰（詰まないこと）の証明ではない。王手以外の攻め方の手は見ない"]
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
  "責務": { "TsumeLimits": "詰み証明の探索範囲と予算を表す" },
  "フィールド": {
    "max_attacker_moves": "攻め方が指してよい最大手数。反復深化で 1 から順に試す。既定は 5 手（#190 の仮の値、実測後に決める）",
    "node_budget": "探索ノード数の上限。既定は 1000000 ノード（#190 の仮の値、実測後に決める）"
  },
  "補足": ["どちらの値も設定化された初期値であり、強さの目標から導いた値ではない"]
}
*/
struct TsumeLimits {
    unsigned max_attacker_moves{5};
    std::uint64_t node_budget{1000000};
};

/*
{
  "責務": { "TsumeProofResult": "詰み証明の結果と、最初に指すべき王手と探索の痕跡を保持する" },
  "フィールド": {
    "status": "証明の結論",
    "first_move": "Mate のとき、詰みに至る最初の攻め方の王手。それ以外は空",
    "attacker_moves": "Mate のとき、攻め方が指す手数（反復深化で見つけた最短手数）",
    "nodes": "探索したノード数の合計",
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
    std::string trace{};
};

/*
{
  "責務": { "prove_checkmate": "攻め方の王手だけを手として、防御側の全合法応手を検査する詰み証明を行う" },
  "処理": [
    "手番が attacker でなければ InvalidInput を返す",
    "攻め方手数 n を 1 から max_attacker_moves まで増やし、各 n で AND/OR 探索を行う",
    "OR 節（攻め方）は王手になる合法手だけを候補にする",
    "AND 節（防御側）は全合法応手を検査し、一つでも詰まない応手があれば失敗にする",
    "防御側に合法手が無い局面を詰みとみなす（将棋の詰み判定）",
    "ノード数が node_budget に達したら BudgetExhausted で打ち切る"
  ],
  "引数": {
    "position": "探索の起点となる局面。履歴（千日手・持将棋）は見ない",
    "attacker": "攻め方の色",
    "limits": "探索範囲と予算"
  },
  "戻り値": { "result": "証明の結論、最初の王手、手数、ノード数、痕跡" },
  "補足": [
    "置換表を使わないため、同一局面の再訪問が多いと遅くなる。改善は #191 の後続で行う",
    "履歴つき局面（#217）の扱いは未対応。本関数は履歴を使わない"
  ]
}
*/
[[nodiscard]] TsumeProofResult prove_checkmate(const Position& position, Color attacker, const TsumeLimits& limits);

/*
{
  "責務": { "TsumeEngine": "詰み証明を先に行い、証明できない時は合法手を返す通常対局用の Engine 実装を表す" },
  "フィールド": {
    "limits_": "詰み証明の探索範囲と予算"
  },
  "処理": [
    "search では現在の手番を攻め方として prove_checkmate を呼ぶ",
    "Mate なら最初の王手を返す。それ以外は合法手の先頭を返す（寄せ評価は #193 の未了部分）",
    "history_aware は既定の false のまま（履歴対応は #217 の未了部分）"
  ],
  "補足": [
    "通常対局用の最小動作であり、詰みの証明だけを強さの根拠にしない",
    "Registry への登録は #196 の未了部分"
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
      "責務": { "search": "詰み証明を行い、詰みが見つかればその王手を、なければ合法手の先頭を返す" },
      "処理": [
        "limits の node_limit があれば node_budget の代わりに使う",
        "prove_checkmate を呼ぶ",
        "Mate なら first_move を、それ以外は合法手の先頭を best_move にする",
        "合法手が無ければ best_move は既定値のままにし info に no_legal_move と書く"
      ],
      "引数": {
        "position": "現在の局面。手番側を攻め方とする",
        "limits": "SearchLimits。node_limit のみ参照する"
      },
      "戻り値": { "result": "best_move、score_cp、nodes、info を含む SearchResult" },
      "補足": ["score_cp は詰み証明の成否を表す仮の値（#190）であり、評価値ではない"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    TsumeLimits limits_{};
};

} // namespace kadoka::shogi::tsume
