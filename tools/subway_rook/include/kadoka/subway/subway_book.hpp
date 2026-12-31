#pragma once

/*
{
  "責務": "Book だけの版（pure_subway_rook_book_v1）を提供する。手書きの基本手順だけで地下鉄を作り、外れた後は材料評価で指す（Issue #338 の 19. Pure / Reference）",
  "依存": ["kadoka_shogi_subway_rook の root_search（安全床）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace kadoka::shogi::subway {

// 登録 ID（Book だけの版）
inline constexpr std::string_view kSubwayBookId = "pure_subway_rook_book_v1";

/*
{
  "責務": { "find_book_move": "手番側がまだ指していない基本手順の、最初の合法手を返す" },
  "処理": ["先手の座標の手順を順に見る。後手は 180 度回して使う", "出発升に期待する自駒があり、合法な最初の手を返す"],
  "引数": { "position": "局面" },
  "戻り値": { "move": "基本手順の手。無ければ空" }
}
*/
[[nodiscard]] std::optional<Move> find_book_move(const Position& position);

/*
{
  "責務": { "SubwayBookEngine": "Book だけの参照版を Engine として動かす（Route Planner と Territory を使わない）" },
  "補足": ["深さ 2・ノード上限 200000・安全床 150 は統合版の初期値と同じ（#338）"]
}
*/
class SubwayBookEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [name: 版の ID を返す],
    //   戻り値: [name: pure_subway_rook_book_v1]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 安全床の内側なら基本手順の手を選び、それ以外は材料評価の最善を選ぶ],
    //   引数: [position: 局面] [limits: 探索の制限],
    //   戻り値: [result: 指し手と説明]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
};

/*
{
  "責務": { "make_subway_book_participant": "Book 版の競技個体を作る" },
  "戻り値": { "participant": "個体" }
}
*/
[[nodiscard]] kadoka::best::Participant make_subway_book_participant();

} // namespace kadoka::shogi::subway
