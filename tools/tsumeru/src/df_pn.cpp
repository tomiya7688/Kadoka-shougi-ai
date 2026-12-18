#include "kadoka/tsumeru/df_pn.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kadoka::tsumeru {

namespace {

// 証明数・反証数の無限大（加算で溢れないよう半分の値を使う）
constexpr std::uint64_t kInfinity = std::numeric_limits<std::uint64_t>::max() / 4;

/* {
  "責務": { "add_saturated": "無限大で頭打ちにした和を返す" },
  "引数": { "a": "加数", "b": "加数" },
  "戻り値": { "sum": "a + b。kInfinity を超えたら kInfinity" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t add_saturated(const std::uint64_t a, const std::uint64_t b) {
    return std::min(kInfinity, a + b);
}

/* {
  "責務": { "Entry": "置換表の1局面分の証明数と反証数を保持する" },
  "フィールド": { "pn": "証明数（0 で証明済み）", "dn": "反証数（0 で反証済み）" }
} */
struct Entry {
    std::uint64_t pn = 1;
    std::uint64_t dn = 1;
};

/* {
  "責務": { "Child": "節の子（局面・残りの攻め手数・置換表の鍵）を保持する" },
  "フィールド": {
    "position": "子の局面",
    "remaining": "子の節の残りの攻め手数",
    "key": "置換表の鍵"
  }
} */
struct Child {
    shogi::Position position;
    unsigned remaining = 0;
    std::string key;
};

/* {
  "責務": { "make_key": "局面と残りの攻め手数から置換表の鍵を作る（手数の番号は含めない）" },
  "引数": { "position": "局面", "remaining": "残りの攻め手数" },
  "戻り値": { "key": "鍵" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string make_key(const shogi::Position& position, const unsigned remaining) {
    std::istringstream fields(position.to_sfen());
    std::string board;
    std::string side;
    std::string hands;
    fields >> board >> side >> hands;
    return board + " " + side + " " + hands + " |" + std::to_string(remaining);
}

/* {
  "責務": { "DfPnSolver": "1回の df-pn 探索の状態（攻め側・予算・置換表・経路）を保持する" },
  "フィールド": {
    "attacker": "攻め側（根の手番）",
    "node_limit": "展開する局面の数の上限",
    "nodes": "展開した局面の数",
    "exhausted": "予算切れが起きたか",
    "table": "置換表（鍵から証明数・反証数）",
    "path": "探索経路上の鍵（循環の判定に使う）"
  }
} */
class DfPnSolver {
  public:
    /* {
      "責務": { "DfPnSolver": "攻め側と予算を受け取って探索の状態を作る" },
      "引数": { "attacker": "攻め側", "node_limit": "ノード上限" },
      "戻り値": { "solver": "作った探索" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    DfPnSolver(shogi::Color attacker, std::uint64_t node_limit) : attacker_(attacker), node_limit_(node_limit) {}

    /* {
      "責務": { "search": "節を証明数・反証数の閾値の内側で展開する（mid 関数）" },
      "処理": [
        "節の子を作り、証明数と反証数を更新する",
        "閾値に達したら戻る。達しなければ最も有望な子を選んで再帰する"
      ],
      "引数": {
        "position": "節の局面",
        "remaining": "節の残りの攻め手数",
        "threshold_pn": "証明数の閾値",
        "threshold_dn": "反証数の閾値"
      },
      "戻り値": "なし（結果は置換表に書く）",
      "副作用": "nodes を増やし、置換表と経路を更新する",
      "エラー": "なし"
    } */
    void search(const shogi::Position& position, unsigned remaining, std::uint64_t threshold_pn,
                std::uint64_t threshold_dn) {
        ++nodes_;
        if (nodes_ > node_limit_) {
            exhausted_ = true;
            return;
        }
        const std::string key = make_key(position, remaining);
        const bool is_or = position.side_to_move() == attacker_;
        if (is_or && remaining == 0) {
            table_[key] = Entry{kInfinity, 0};
            return;
        }

        std::vector<Child> children;
        if (is_or) {
            for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
                shogi::Position after = position.after_move(move);
                if (!shogi::is_in_check(after, after.side_to_move())) {
                    continue;
                }
                children.push_back(Child{after, remaining - 1, make_key(after, remaining - 1)});
            }
        } else {
            const std::vector<shogi::Move> replies = shogi::generate_legal_moves(position);
            if (replies.empty()) {
                table_[key] = Entry{0, kInfinity};
                return;
            }
            for (const shogi::Move& reply : replies) {
                shogi::Position next = position.after_move(reply);
                children.push_back(Child{next, remaining, make_key(next, remaining)});
            }
        }
        if (children.empty()) {
            table_[key] = Entry{kInfinity, 0};
            return;
        }

        path_.insert(key);
        std::vector<Entry> entries(children.size());
        while (true) {
            // 子の値を集める。経路上の子は循環として不詰（pn=∞）にする
            for (std::size_t index = 0; index < children.size(); ++index) {
                const Child& child = children[index];
                if (path_.count(child.key) != 0) {
                    entries[index] = Entry{kInfinity, 0};
                } else {
                    entries[index] = lookup(child);
                }
            }
            std::uint64_t pn = 0;
            std::uint64_t dn = 0;
            if (is_or) {
                pn = kInfinity;
                for (const Entry& entry : entries) {
                    pn = std::min(pn, entry.pn);
                    dn = add_saturated(dn, entry.dn);
                }
            } else {
                dn = kInfinity;
                for (const Entry& entry : entries) {
                    pn = add_saturated(pn, entry.pn);
                    dn = std::min(dn, entry.dn);
                }
            }
            table_[key] = Entry{pn, dn};
            if (pn >= threshold_pn || dn >= threshold_dn) {
                break;
            }
            if (nodes_ > node_limit_) {
                exhausted_ = true;
                break;
            }

            // 最も有望な子を選び、閾値を子の二番目の値まで広げて再帰する
            std::size_t best = 0;
            std::uint64_t second = kInfinity;
            if (is_or) {
                for (std::size_t index = 1; index < entries.size(); ++index) {
                    if (entries[index].pn < entries[best].pn) {
                        best = index;
                    }
                }
                for (std::size_t index = 0; index < entries.size(); ++index) {
                    if (index != best) {
                        second = std::min(second, entries[index].pn);
                    }
                }
                const std::uint64_t other_dn = dn - std::min(dn, entries[best].dn);
                const std::uint64_t child_dn = threshold_dn > other_dn ? threshold_dn - other_dn : 0;
                const std::uint64_t child_pn = std::min(threshold_pn, add_saturated(second, 1));
                search(children[best].position, children[best].remaining, child_pn, child_dn);
            } else {
                for (std::size_t index = 1; index < entries.size(); ++index) {
                    if (entries[index].dn < entries[best].dn) {
                        best = index;
                    }
                }
                for (std::size_t index = 0; index < entries.size(); ++index) {
                    if (index != best) {
                        second = std::min(second, entries[index].dn);
                    }
                }
                const std::uint64_t other_pn = pn - std::min(pn, entries[best].pn);
                const std::uint64_t child_pn = threshold_pn > other_pn ? threshold_pn - other_pn : 0;
                const std::uint64_t child_dn = std::min(threshold_dn, add_saturated(second, 1));
                search(children[best].position, children[best].remaining, child_pn, child_dn);
            }
            if (exhausted_) {
                break;
            }
        }
        path_.erase(key);
    }

    /* {
      "責務": { "lookup": "子の証明数・反証数を置換表から取る（無ければ既定値 1・1、または不詰・詰みの終端値）" },
      "引数": { "child": "子" },
      "戻り値": { "entry": "子の値" },
      "副作用": "未登録の局面を置換表に加える",
      "エラー": "なし"
    } */
    Entry lookup(const Child& child) {
        const auto found = table_.find(child.key);
        if (found != table_.end()) {
            return found->second;
        }
        Entry entry{};
        if (child.position.side_to_move() == attacker_ && child.remaining == 0) {
            entry = Entry{kInfinity, 0};
        } else if (child.position.side_to_move() != attacker_ && shogi::generate_legal_moves(child.position).empty()) {
            entry = Entry{0, kInfinity};
        }
        table_[child.key] = entry;
        return entry;
    }

    /* {
      "責務": { "result": "根の鍵の値から結果の状態を決める" },
      "引数": { "root": "根の局面", "remaining": "根の残りの攻め手数" },
      "戻り値": { "result": "状態と展開した数" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] DfPnResult result(const shogi::Position& root, const unsigned remaining) const {
        const Entry entry = table_.at(make_key(root, remaining));
        DfPnResult out;
        out.nodes = nodes_;
        if (entry.pn == 0) {
            out.status = ProofStatus::Proved;
        } else if (entry.dn == 0) {
            out.status = ProofStatus::NoMateWithinDepth;
        } else {
            out.status = ProofStatus::BudgetExhausted;
        }
        return out;
    }

    /* {
      "責務": { "exhausted": "予算切れが起きたかを返す" },
      "戻り値": { "exhausted": "起きたら true" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] bool exhausted() const {
        return exhausted_;
    }

  private:
    shogi::Color attacker_;
    std::uint64_t node_limit_;
    std::uint64_t nodes_ = 0;
    bool exhausted_ = false;
    std::unordered_map<std::string, Entry> table_{};
    std::unordered_set<std::string> path_{};
};

} // namespace

/* {
  "責務": { "prove_mate_dfpn": "攻め側の手番の局面で、王手だけによる N 手以内の詰みを df-pn で調べる" },
  "処理": [
    "N とノード上限を検証する",
    "根の鍵を残り N 手で df-pn に渡し、証明数と反証数を見て結果を決める"
  ],
  "引数": {
    "root": "攻め側の手番の局面（変更しない）",
    "max_attacker_moves": "攻め側が指せる手数の上限 N（1以上）",
    "budget": "展開する局面の数の上限"
  },
  "戻り値": { "result": "状態と展開した局面の数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、またはノード上限が 0" }
} */
DfPnResult prove_mate_dfpn(const shogi::Position& root, const unsigned max_attacker_moves, const ProofBudget& budget) {
    if (max_attacker_moves == 0) {
        throw std::invalid_argument("df-pn attacker move limit must be 1 or more");
    }
    if (budget.node_limit == 0) {
        throw std::invalid_argument("df-pn node limit must be 1 or more");
    }
    DfPnSolver solver(root.side_to_move(), budget.node_limit);
    solver.search(root, max_attacker_moves, kInfinity - 1, kInfinity - 1);
    return solver.result(root, max_attacker_moves);
}

} // namespace kadoka::tsumeru
