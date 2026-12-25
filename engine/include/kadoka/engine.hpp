#pragma once

#include "kadoka/position.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

namespace kadoka::shogi {

struct SearchLimits {
    std::optional<std::chrono::milliseconds> time_limit{};
    std::optional<std::uint64_t> node_limit{};
    std::optional<unsigned> depth_limit{};
};

enum class EngineAction : std::uint8_t {
    Move,
    Resign,
    DeclareEnteringKing,
    OfferMutualImpasse,
};

enum class MutualImpasseResponse : std::uint8_t {
    Decline,
    Accept,
};

struct SearchResult {
    Move best_move{};
    std::int32_t score_cp{0};
    std::uint64_t nodes{0};
    unsigned depth{0};
    std::string info{};
    // Defaults to Move so existing engines remain source-compatible.
    EngineAction action{EngineAction::Move};
};

/*
{
  "責務": { "SearchHistoryView": "対局の局面履歴を読み取り専用で渡す境界を表す" },
  "フィールド": { "positions": "初期局面から現在局面までの時系列の局面列。末尾は探索対象の局面と一致する" },
  "補足": [
    "positions は借用する。寿命は呼び出し側が保証する",
    "探索側は履歴を書き換えない"
  ]
}
*/
struct SearchHistoryView {
    std::span<const Position> positions{};
};

/*
{
  "責務": { "SearchRequest": "探索対象の局面、制限、履歴をまとめて Engine::search へ渡す" },
  "フィールド": {
    "position": "探索対象の局面。寿命は呼び出し側が保証する",
    "limits": "探索の時間・ノード・深さの制限",
    "history": "履歴の読み取り専用ビュー"
  },
  "補足": [
    "参照メンバを持つため、代入はできない。値として渡す場合も寿命に注意する"
  ]
}
*/
struct SearchRequest {
    const Position& position;
    SearchLimits limits;
    SearchHistoryView history;
};

namespace detail {

/*
{
  "責務": { "same_position": "2つの局面が盤面・持ち駒・手番で一致するかを判定する" },
  "処理": [
    "手数（ply）は比較しない",
    "盤面の81マスを1つずつ比べる",
    "持ち駒と手番を比べる"
  ],
  "引数": {
    "lhs": "比較する一方の局面",
    "rhs": "比較するもう一方の局面"
  },
  "戻り値": { "same": "盤面・持ち駒・手番がすべて一致すれば true" },
  "補足": [
    "Position に等値比較が無いため、ここで比べる",
    "Piece に等値比較が無いため、種類と色を個別に比べる"
  ]
}
*/
inline bool same_position(const Position& lhs, const Position& rhs) {
    if (lhs.side_to_move() != rhs.side_to_move()) {
        return false;
    }
    if (lhs.hands().black != rhs.hands().black || lhs.hands().white != rhs.hands().white) {
        return false;
    }
    const Board& left = lhs.board();
    const Board& right = rhs.board();
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].type != right[index].type || left[index].color != right[index].color) {
            return false;
        }
    }
    return true;
}

} // namespace detail

class Engine {
  public:
    virtual ~Engine() = default;

    [[nodiscard]] virtual std::string name() const = 0;
    [[nodiscard]] virtual SearchResult search(const Position& position, const SearchLimits& limits) = 0;

    /*
    {
      "責務": { "history_aware": "履歴つき探索 search(const SearchRequest&) を実装して履歴を使うかを返す" },
      "処理": ["既定では false を返す"],
      "戻り値": { "aware": "履歴を使う実装なら true。既定は false" },
      "補足": ["既存の派生クラスは変更なしで false のまま動く"]
    }
    */
    [[nodiscard]] virtual bool history_aware() const {
        return false;
    }

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。既定では履歴を検証してレガシー search へ委譲する（互換アダプタ）" },
      "処理": [
        "履歴が空なら std::invalid_argument を投げる",
        "履歴の末尾と request.position が盤面・持ち駒・手番で一致するかを確かめる",
        "一致しなければ std::invalid_argument を投げる",
        "一致すれば search(request.position, request.limits) を呼んで結果を返す"
      ],
      "引数": { "request": "探索対象の局面、制限、履歴をまとめた要求" },
      "戻り値": { "result": "レガシー search の探索結果" },
      "副作用": { "履歴": "読み取りのみ。既定では探索器の状態はレガシー search に従う" },
      "エラー": {
        "std::invalid_argument": "履歴が空、または履歴の末尾が request.position と一致しない"
      },
      "補足": [
        "履歴を使う派生クラスは override し、history_aware() を true にする",
        "千日手判定と探索統合は後続の段階で扱う"
      ]
    }
    */
    [[nodiscard]] virtual SearchResult search(const SearchRequest& request) {
        // 履歴が空なら末尾を比べられないため拒否する
        if (request.history.positions.empty()) {
            throw std::invalid_argument("search request history must not be empty");
        }
        // 履歴の末尾が探索対象の局面と一致することを確かめる
        if (!detail::same_position(request.history.positions.back(), request.position)) {
            throw std::invalid_argument("search request history must end at the searched position");
        }
        return search(request.position, request.limits);
    }

    // Agreement is intentionally out-of-band from the opponent's normal turn.
    // Existing engines decline by default and therefore remain compatible.
    [[nodiscard]] virtual MutualImpasseResponse respond_to_mutual_impasse_offer(const Position&) {
        return MutualImpasseResponse::Decline;
    }

    // {
    //   責務: [observe_move_feedback: Runtime が受理または拒否した自分の手を探索器へ知らせる]
    //   引数: [
    //     position: 手を提案された局面（指す前の局面）,
    //     move: 提案された手,
    //     accepted: Core が受理したなら true、拒否（IllegalMove）なら false
    //   ]
    //   戻り値: [なし]
    //   副作用: 既定では何もしない。拒否情報を使う探索器だけが override して状態を更新する
    //   エラー: なし
    //   補足: 既存の派生クラスは変更なしで動く。Runtime の再試行を探索器が知るための口
    // }
    virtual void observe_move_feedback(const Position&, const Move&, bool) {}
};

} // namespace kadoka::shogi
