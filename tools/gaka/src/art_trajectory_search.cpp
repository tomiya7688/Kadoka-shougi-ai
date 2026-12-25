#include "kadoka/gaka/art_trajectory_search.hpp"

#include "kadoka/movegen.hpp"

#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::gaka {
namespace {

// 停止理由の文字列
constexpr const char* kStopDepthComplete = "depth_complete";
constexpr const char* kStopNodeLimit = "node_limit";
constexpr const char* kStopNoLegalMoves = "no_legal_moves";

/* {
  "責務": "TrajectoryVisitor: 節点数の予算つきで交互の読みを行う内部の作業場",
  "フィールド": ["value: 末端の値を返す関数（参照。呼び出し側が有効に保つ）", "limit: 評価する節点数の上限", "nodes: これまでに評価した節点数", "exhausted: 予算を使い切って打ち切ったか"],
  "副作用": "nodes と exhausted を書き換える",
  "エラー": "なし"
} */
class TrajectoryVisitor {
  public:
    /* {
      "責務": "TrajectoryVisitor: 値の関数と予算を受け取って作業場を作る",
      "引数": ["value: 末端の値を返す関数", "limit: 節点数の上限"],
      "副作用": "なし",
      "エラー": "なし"
    } */
    TrajectoryVisitor(const std::function<double(const shogi::Position&)>& value, std::size_t limit)
        : value_(value), limit_(limit) {}

    /* {
      "責務": "visit: 局面から残り手数の読みを行い、交互に最大・最小を取った値を返す",
      "処理": ["1: 残り手数が0なら末端の値を返す", "2: 予算切れなら末端の値を返し exhausted を立てる", "3: 合法手が無ければ末端の値を返す", "4: 子を順に評価し、手番側に応じて最大か最小を取る"],
      "引数": ["position: 読む局面", "plies_left: 残り手数", "maximizing: 自分の手番なら true"],
      "戻り値": "読みの値",
      "副作用": "nodes を増やし、予算切れなら exhausted を立てる",
      "エラー": "なし"
    } */
    double visit(const shogi::Position& position, int plies_left, bool maximizing) {
        if (plies_left <= 0)
            return value_(position);
        if (nodes_ >= limit_) {
            exhausted_ = true;
            return value_(position);
        }
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return value_(position);

        double best = maximizing ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
        for (const shogi::Move& move : moves) {
            if (nodes_ >= limit_) {
                exhausted_ = true;
                break;
            }
            ++nodes_;
            const double child = visit(position.after_move(move), plies_left - 1, !maximizing);
            if (maximizing ? child > best : child < best)
                best = child;
        }
        return best;
    }

    /* {
      "責務": "nodes: 評価した節点数を返す",
      "引数": "なし",
      "戻り値": "節点数",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::size_t nodes() const noexcept {
        return nodes_;
    }

    /* {
      "責務": "exhausted: 予算切れで打ち切ったかを返す",
      "引数": "なし",
      "戻り値": "打ち切ったら true",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] bool exhausted() const noexcept {
        return exhausted_;
    }

    /* {
      "責務": "add_node: 根から子を評価するときの節点数を1つ増やす",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "nodes を1増やす",
      "エラー": "なし"
    } */
    void add_node() noexcept {
        ++nodes_;
    }

    /* {
      "責務": "mark_exhausted: 根の段階で予算切れになったことを記録する",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "exhausted を立てる",
      "エラー": "なし"
    } */
    void mark_exhausted() noexcept {
        exhausted_ = true;
    }

    /* {
      "責務": "has_budget: まだ節点を増やせるかを返す",
      "引数": "なし",
      "戻り値": "増やせれば true",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] bool has_budget() const noexcept {
        return nodes_ < limit_;
    }

  private:
    const std::function<double(const shogi::Position&)>& value_;
    std::size_t limit_;
    std::size_t nodes_{0};
    bool exhausted_{false};
};

} // namespace

/* {
  "責務": "search_art_trajectory: 自分は値を最大化し、相手は値を最小化する決定的な多手読みで手を選ぶ",
  "処理": ["1: 設定を検査する", "2: 根の合法手ごとに相手の応手を depth-1 手まで交互に読む", "3: 予算切れなら根の走査を止める", "4: 最大の根の手を選ぶ（同点は先の手）"],
  "引数": ["root: 根の局面", "value: 局面の値を返す関数（大きいほど良い）", "config: 軌跡探索の設定"],
  "戻り値": "TrajectorySearchResult",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
TrajectorySearchResult search_art_trajectory(const shogi::Position& root,
                                             const std::function<double(const shogi::Position&)>& value,
                                             const TrajectorySearchConfig& config) {
    if (config.depth < 1)
        throw std::invalid_argument("TrajectorySearchConfig: depth must be at least 1");
    if (config.node_limit < 1)
        throw std::invalid_argument("TrajectorySearchConfig: node_limit must be at least 1");
    if (!value)
        throw std::invalid_argument("search_art_trajectory: value function is empty");

    TrajectorySearchResult result;
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(root);
    if (moves.empty()) {
        result.stop_reason = kStopNoLegalMoves;
        return result;
    }

    TrajectoryVisitor visitor(value, config.node_limit);
    bool first = true;
    for (const shogi::Move& move : moves) {
        // 予算が尽きても、少なくとも1手は評価してから止める
        if (!first && !visitor.has_budget()) {
            visitor.mark_exhausted();
            break;
        }
        visitor.add_node();
        const double child = visitor.visit(root.after_move(move), config.depth - 1, false);
        if (first || child > result.value) {
            result.best = move;
            result.value = child;
            first = false;
        }
    }
    result.nodes = visitor.nodes();
    result.stop_reason = visitor.exhausted() ? kStopNodeLimit : kStopDepthComplete;
    return result;
}

} // namespace kadoka::gaka
