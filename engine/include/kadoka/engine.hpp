#pragma once

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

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
  "責務": { "kDefaultRootCandidateCount": "根の候補手の既定の上限（上位8件）" },
  "補足": [ "出力に候補の上限を残すため、既定は8件とする（Issue #69）" ]
}
*/
inline constexpr std::size_t kDefaultRootCandidateCount = 8;

/*
{
  "責務": { "RootCandidate": "探索の根にある1つの候補手と、その評価値を保持する" },
  "フィールド": {
    "move": "候補手",
    "score_cp": "評価値（センチポーン。手番側から見た値）"
  }
}
*/
struct RootCandidate {
    Move move{};
    std::int32_t score_cp{0};
};

/*
{
  "責務": { "RootSearchResult": "従来の探索結果と、根の候補手の一覧をまとめて保持する" },
  "フィールド": {
    "result": "従来の探索結果（best_move・score_cp を含む。search と同じ値）",
    "candidates": "根の候補手。評価の高い順に、上位 top_n 件まで。合法手が無い時は空"
  }
}
*/
struct RootSearchResult {
    SearchResult result{};
    std::vector<RootCandidate> candidates{};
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
      "責務": { "search_root_candidates": "探索を1回行い、従来の結果と根の候補手の一覧を返す。既定は最善手1件だけの一覧を返す" },
      "処理": [
        "search(position, limits) を1回呼び、従来の結果を得る",
        "合法手が無ければ候補は空にする",
        "候補の既定は最善手1件（top_n が 0 なら空）"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "探索の制限",
        "top_n": "返す候補の上限（既定は kDefaultRootCandidateCount）"
      },
      "戻り値": { "root": "従来の結果と候補手の一覧" },
      "副作用": { "探索器": "search と同じ（既定では状態を変えない）" },
      "補足": [
        "既存のエンジンは変更なしで動く（候補は最善手1件になる）",
        "候補を複数返すエンジンは override する"
      ]
    }
    */
    [[nodiscard]] virtual RootSearchResult search_root_candidates(const Position& position, const SearchLimits& limits,
                                                                  std::size_t top_n = kDefaultRootCandidateCount) {
        RootSearchResult root;
        root.result = search(position, limits);
        if (top_n == 0 || generate_legal_moves(position).empty()) {
            return root;
        }
        root.candidates.push_back(RootCandidate{root.result.best_move, root.result.score_cp});
        return root;
    }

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
};

} // namespace kadoka::shogi
