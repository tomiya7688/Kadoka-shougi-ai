#include "kadoka/pure_ssstar/ssstar_core.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <stdexcept>
#include <utility>

namespace kadoka::pure_ssstar {
namespace {

// 無効な節の添字。根の親や、親を持たない節を表す。
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

// 根の見込み値の初期値。葉の値（int32）より大きい。
constexpr std::int32_t kInfiniteMerit = std::numeric_limits<std::int32_t>::max();

/*
{
  "責務": { "Record": "作業中の節1つ分の記録（木の節・親・子・展開状態）を保持する" },
  "フィールド": {
    "id": "木の実装が付けた節の識別子",
    "parent": "親の添字。根は kNone",
    "index": "親の子の列での位置",
    "is_max": "根視点で最大化する節か",
    "closed": "親が解決済みのため、以後の処理を不要にした節か",
    "children": "展開済みの子の添字の列。未展開なら空"
  }
}
*/
struct Record {
    NodeId id = 0;
    std::uint32_t parent = kNone;
    std::uint32_t index = 0;
    bool is_max = true;
    bool closed = false;
    std::vector<std::uint32_t> children{};
};

/*
{
  "責務": { "Entry": "優先キューに入る項目（節・状態・見込み値・投入順）を保持する" },
  "フィールド": {
    "record": "Record の添字",
    "solved": "SOLVED なら true、LIVE なら false",
    "merit": "見込み値（上界）",
    "seq": "投入順。同じ見込み値では先に入れたものを先に取り出す"
  }
}
*/
struct Entry {
    std::uint32_t record = kNone;
    bool solved = false;
    std::int32_t merit = 0;
    std::uint64_t seq = 0;
};

/*
{
  "責務": { "EntryOrder": "優先キューの順序（見込み値の大きい順、同点は投入順）を定める" },
  "処理": [
    "見込み値が異なれば、大きい方を先に取り出す",
    "同じなら投入順が早い方を先に取り出す"
  ],
  "引数": { "lhs": "比較する項目", "rhs": "比較する項目" },
  "戻り値": { "順序": "lhs を rhs より後に取り出すなら true" },
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
struct EntryOrder {
    bool operator()(const Entry& lhs, const Entry& rhs) const {
        if (lhs.merit != rhs.merit) {
            return lhs.merit < rhs.merit;
        }
        return lhs.seq > rhs.seq;
    }
};

/*
{
  "責務": { "SsstarRunner": "SSS*の1回の実行（OPEN・節の記録・予算）を保持し、LIVE/SOLVEDの規則を適用する" },
  "フィールド": {
    "tree_": "探索する木（参照）",
    "options_": "予算と締切",
    "arena_": "作った節の記録",
    "open_": "OPEN（優先キュー）",
    "seq_": "次に投入する項目の投入順",
    "expansions_": "ノード展開の回数",
    "max_open_": "OPEN の最大の大きさ",
    "root_best_": "根が最大化節のとき、根を解決した子"
  },
  "補足": ["根の記録は arena_ の先頭（添字0）に置く"]
}
*/
class SsstarRunner {
  public:
    /*
    {
      "責務": { "SsstarRunner": "木と予算を受け取って実行の状態を初期化する" },
      "引数": { "tree": "探索する木", "options": "予算と締切" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    SsstarRunner(SsstarTree& tree, const SsstarOptions& options) : tree_(tree), options_(options) {}

    /*
    {
      "責務": { "run": "根が SOLVED になるか、予算・締切に達するまで OPEN を処理する" },
      "処理": [
        "根を LIVE で投入する",
        "OPEN から項目を取り出す",
        "予算と締切を確かめる",
        "LIVE なら葉の評価か子の展開、SOLVED なら親への伝播を行う"
      ],
      "戻り値": { "result": "終了理由と結果" },
      "副作用": ["木の子節を作る"],
      "エラー": ["OPEN が空になった場合は std::logic_error"]
    }
    */
    [[nodiscard]] SsstarResult run() {
        const NodeId root_id = tree_.root();
        arena_.push_back(Record{root_id, kNone, 0, tree_.is_max(root_id), false, {}});
        push(0, false, kInfiniteMerit);

        while (true) {
            if (open_.empty()) {
                throw std::logic_error("SSS* open list became empty before the root was solved");
            }
            if (open_.size() > max_open_) {
                max_open_ = open_.size();
            }
            const Entry entry = open_.top();
            open_.pop();
            if (arena_[entry.record].closed) {
                continue;
            }
            if (entry.solved) {
                if (arena_[entry.record].parent == kNone) {
                    return finish(SsstarStatus::Completed, entry.merit, entry.merit);
                }
                propagate_solved(entry.record, entry.merit);
                continue;
            }
            if (options_.node_limit <= expansions_) {
                return finish(SsstarStatus::NodeLimit, 0, entry.merit);
            }
            if (deadline_passed()) {
                return finish(SsstarStatus::DeadlineReached, 0, entry.merit);
            }
            ++expansions_;
            expand_live(entry.record, entry.merit);
            if (stopped_ != SsstarStatus::Completed) {
                return finish(stopped_, 0, stop_merit_);
            }
        }
    }

  private:
    /*
    {
      "責務": { "push": "節の項目を OPEN に投入する" },
      "引数": {
        "record": "投入する節の添字",
        "solved": "SOLVED なら true",
        "merit": "見込み値"
      },
      "副作用": ["OPEN と投入順を変える"],
      "エラー": ["なし"]
    }
    */
    void push(std::uint32_t record, bool solved, std::int32_t merit) {
        open_.push(Entry{record, solved, merit, seq_});
        ++seq_;
    }

    /*
    {
      "責務": { "deadline_passed": "締切を過ぎたかを確かめる" },
      "戻り値": { "過ぎた": "締切があり、現在時刻がそれ以後なら true" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] bool deadline_passed() const {
        return options_.deadline.has_value() && std::chrono::steady_clock::now() >= *options_.deadline;
    }

    /*
    {
      "責務": { "finish": "終了理由と値・上界から結果を組み立てる" },
      "引数": {
        "status": "終了理由",
        "value": "根の値（Completed の時だけ使う）",
        "bound": "停止時点の根視点の上界（完了時は根の値と同じ）"
      },
      "戻り値": { "result": "上界・消費量と最善の子を含む結果" },
      "処理": [
        "上界を結果に入れる（#483: 停止時も上界を記録する）",
        "完了した時だけ根の最善の子を入れる"
      ],
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] SsstarResult finish(SsstarStatus status, std::int32_t value, std::int32_t bound) const {
        SsstarResult result;
        result.status = status;
        result.value = value;
        result.upper_bound = bound;
        result.expansions = expansions_;
        result.arena_nodes = arena_.size();
        result.max_open_size = max_open_;
        if (status == SsstarStatus::Completed) {
            result.best_child = root_best_;
        }
        return result;
    }

    /*
    {
      "責務": { "expand_live": "LIVE の節を、葉なら評価し、内部節なら規則に従って子を投入する" },
      "引数": {
        "record": "LIVE の節の添字",
        "merit": "その項目の見込み値"
      },
      "処理": [
        "葉なら (SOLVED, min(見込み値, 葉の値)) を投入する",
        "最大化節なら全ての子を LIVE で、同じ見込み値で投入する",
        "最小化節なら先頭の子だけを LIVE で投入する",
        "予算（保持ノード数）を展開の前に確かめる",
        "展開の前後に締切を確かめる"
      ],
      "副作用": ["子節の記録を作り、OPEN を変える。停止時は stopped_ を設定する"],
      "エラー": ["内部節に子が無い場合は std::logic_error"]
    }
    */
    void expand_live(std::uint32_t record, std::int32_t merit) {
        const NodeId id = arena_[record].id;
        if (const auto leaf = tree_.leaf_value(id)) {
            push(record, true, std::min(merit, *leaf));
            return;
        }
        const std::vector<NodeId> kids = tree_.children(id);
        if (kids.empty()) {
            throw std::logic_error("SSS* internal node must have at least one child");
        }
        if (arena_.size() + kids.size() > options_.max_arena_nodes) {
            stopped_ = SsstarStatus::MemoryLimit;
            stop_merit_ = merit;
            return;
        }
        if (deadline_passed()) {
            stopped_ = SsstarStatus::DeadlineReached;
            stop_merit_ = merit;
            return;
        }
        const bool child_is_max = !arena_[record].is_max;
        std::vector<std::uint32_t> child_records;
        child_records.reserve(kids.size());
        for (std::size_t i = 0; i < kids.size(); ++i) {
            arena_.push_back(Record{kids[i], record, static_cast<std::uint32_t>(i), child_is_max, false, {}});
            child_records.push_back(static_cast<std::uint32_t>(arena_.size() - 1));
        }
        arena_[record].children = child_records;
        if (arena_[record].is_max) {
            for (const std::uint32_t child : child_records) {
                push(child, false, merit);
            }
        } else {
            push(child_records.front(), false, merit);
        }
    }

    /*
    {
      "責務": { "propagate_solved": "SOLVED になった子の値を親へ伝える" },
      "引数": {
        "record": "SOLVED になった子の添字",
        "merit": "子の確定値"
      },
      "処理": [
        "親が最大化節なら、親を SOLVED にし、兄弟を閉じる。親が根なら根の最善の子を記録する",
        "親が最小化節で次の兄弟があれば、兄弟を LIVE で同じ値で投入する",
        "親が最小化節で全ての子が解決済みなら、親を SOLVED にする"
      ],
      "引数の補足": ["record は親を持つ節であること"],
      "副作用": ["OPEN を変え、兄弟の閉じた状態を変える。根の最善の子を記録する"],
      "エラー": ["なし"]
    }
    */
    void propagate_solved(std::uint32_t record, std::int32_t merit) {
        const std::uint32_t parent = arena_[record].parent;
        if (arena_[parent].is_max) {
            if (parent == 0) {
                root_best_ = arena_[record].id;
            }
            for (const std::uint32_t sibling : arena_[parent].children) {
                arena_[sibling].closed = true;
            }
            push(parent, true, merit);
            return;
        }
        const std::uint32_t next_index = arena_[record].index + 1;
        if (next_index < arena_[parent].children.size()) {
            push(arena_[parent].children[next_index], false, merit);
        } else {
            push(parent, true, merit);
        }
    }

    SsstarTree& tree_;
    SsstarOptions options_;
    std::vector<Record> arena_{};
    std::priority_queue<Entry, std::vector<Entry>, EntryOrder> open_{};
    std::uint64_t seq_ = 0;
    std::uint64_t expansions_ = 0;
    std::size_t max_open_ = 0;
    std::optional<NodeId> root_best_{};
    SsstarStatus stopped_ = SsstarStatus::Completed;
    // 停止時に取り出していた項目の見込み値（停止時の根の上界）。#483
    std::int32_t stop_merit_ = 0;
};

/*
{
  "責務": { "validate_options": "予算の値が実行できる範囲かを確かめる" },
  "引数": { "options": "検査する予算" },
  "処理": ["node_limit と max_arena_nodes が 1 以上かを確かめる"],
  "副作用": ["なし"],
  "エラー": ["どちらかが 0 なら std::invalid_argument"]
}
*/
void validate_options(const SsstarOptions& options) {
    if (options.node_limit == 0) {
        throw std::invalid_argument("SSS* node_limit must be at least 1");
    }
    if (options.max_arena_nodes == 0) {
        throw std::invalid_argument("SSS* max_arena_nodes must be at least 1");
    }
}

} // namespace

SsstarResult run_ssstar(SsstarTree& tree, const SsstarOptions& options) {
    validate_options(options);
    SsstarRunner runner(tree, options);
    return runner.run();
}

} // namespace kadoka::pure_ssstar
