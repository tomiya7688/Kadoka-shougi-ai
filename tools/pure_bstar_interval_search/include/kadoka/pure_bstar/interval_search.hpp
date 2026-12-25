#pragma once

/*
{
  "責務": { "B*区間探索": "根手ごとの木に悲観境界と楽観境界の区間を持たせ、最良候補の悲観境界が対抗候補の楽観境界以上になるまで判定に効く経路だけを展開する、ゲーム非依存の探索を提供する（Issue #553）" },
  "依存": { "標準ライブラリ": "局面・合法手・終局・静的評価は Callbacks で受け取り、独自の合法手生成をしない" },
  "補足": [
    "区間は手番側の視点の値。非終局の葉の区間は経験的区間（静的評価の前後に幅を付けたもの）で、証明には使わない",
    "証明を宣言するのは、根の候補の区間がすべて厳密で、最良候補が対抗候補と分離した時だけ"
  ]
}
*/

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
#include <malloc.h>
#define KADOKA_PURE_BSTAR_HAS_MALLINFO2 1
#endif
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::pure_bstar {

/*
{
  "責務": { "kMaxSearchDepth": "深さ上限の既定値。根の着手を1手目として数える。#482 の Best-First と同じ 4 にして比べる" }
}
*/
inline constexpr int kMaxSearchDepth = 4;

/*
{
  "責務": { "kTerminalScore": "終局の基準点。勝ちは kTerminalScore - 深さ、負けはその符号反転、引き分けは 0 とする" }
}
*/
inline constexpr double kTerminalScore = 1000000.0;

/*
{
  "責務": { "TerminalResult": "終局の結果を、判定対象の局面の手番側の視点で表す" },
  "補足": ["Win は手番側の勝ち、Loss は手番側の負け、Draw は引き分け"]
}
*/
enum class TerminalResult : std::uint8_t {
    Win,
    Loss,
    Draw,
};

/*
{
  "責務": { "StopReason": "探索が止まった理由を表す" },
  "補足": [
    "Separated は最良候補の悲観境界が対抗候補の楽観境界以上になり、判定が確定したこと",
    "Exhausted は判定に効く未展開の葉が無くなったこと",
    "NodeBudget は展開回数の上限に達したこと",
    "Deadline は時間上限を過ぎたこと",
    "Cancelled は取り消し要求があったこと"
  ]
}
*/
enum class StopReason : std::uint8_t {
    Separated,
    Exhausted,
    NodeBudget,
    Deadline,
    Cancelled,
};

/*
{
  "責務": { "Interval": "手番側の視点の値の区間を表す" },
  "フィールド": {
    "lower": "悲観境界。経験的区間の時は保証ではない",
    "upper": "楽観境界。経験的区間の時は保証ではない",
    "empirical": "経験的区間を含むかどうか。true の値は証明に使わない"
  },
  "補足": ["終局の値は lower と upper が等しく empirical が false の点区間になる"]
}
*/
struct Interval {
    double lower = 0.0;
    double upper = 0.0;
    bool empirical = true;
};

/*
{
  "責務": { "Callbacks": "探索対象の状態に対する合法手・遷移・終局判定・静的評価を外部から受け取る" },
  "フィールド": {
    "legal_moves": "局面の合法手の列（決定的な順序）",
    "apply": "局面に手を指した後の局面を返す",
    "terminal": "経路（path[0] は根、path.back() が判定対象）の終局を、path.back() の手番側の視点で返す。終局でなければ空",
    "evaluate": "局面の静的評価値を、手番側の視点で返す"
  },
  "補足": ["State と Move は既定構築可能で、値として扱えること"]
}
*/
template <typename State, typename Move> struct Callbacks {
    std::function<std::vector<Move>(const State&)> legal_moves{};
    std::function<State(const State&, const Move&)> apply{};
    std::function<std::optional<TerminalResult>(const std::vector<State>&)> terminal{};
    std::function<double(const State&)> evaluate{};
};

/*
{
  "責務": { "heap_in_use_bytes": "プロセスのヒープの使用中のバイト数を返す（木の消費量の測定用、Issue #553）" },
  "処理": [
    "glibc 2.33 以上では mallinfo2 の使用中の合計（uordblks と hblkhd）を返す",
    "それ以外では測定できないため、空の値を返す"
  ],
  "引数": {},
  "戻り値": { "bytes": "使用中のバイト数（測定できない時は空）" },
  "副作用": "なし",
  "補足": ["プロセス全体の値なので、同じ時点で他のスレッドが確保した分も含む。探索は単一スレッドで呼ぶ前提"]
}
*/
inline std::optional<std::uint64_t> heap_in_use_bytes() {
#ifdef KADOKA_PURE_BSTAR_HAS_MALLINFO2
    const struct mallinfo2 info = mallinfo2();
    return static_cast<std::uint64_t>(info.uordblks) + static_cast<std::uint64_t>(info.hblkhd);
#else
    return std::nullopt; // glibc 2.33 未満では測れない（Issue #553 の環境依存の制約）
#endif
}

/*
{
  "責務": { "Options": "探索の深さ・展開回数・経験的区間の幅・時間・取り消しの上限を保持する" },
  "フィールド": {
    "max_depth": "深さ上限（1 以上、既定は kMaxSearchDepth）。この深さの葉は展開しない",
    "expansion_budget": "葉の展開回数の上限（根の展開を含む）。固定値なので再現できる",
    "empirical_half_width": "非終局の葉の経験的区間の片側の幅（0 以上の有限値）",
    "time_limit": "時間上限（空なら時間制限なし）",
    "cancel": "取り消しフラグ（空なら取り消しなし）。呼び出し中に寿命が尽きないこと"
  },
  "補足": ["時間は各展開の前に確認するため、上限を少し超えることはある"]
}
*/
struct Options {
    int max_depth = kMaxSearchDepth;
    std::uint64_t expansion_budget = 1000;
    double empirical_half_width = 300.0;
    std::optional<std::chrono::milliseconds> time_limit{};
    const std::atomic<bool>* cancel = nullptr;
};

/*
{
  "責務": { "SearchOutcome": "探索の結果（最善手・根視点の区間・消費量・停止理由・証明の有無）を保持する" },
  "フィールド": {
    "best_move": "最善手。根に合法手が無ければ空。根の合法手からのみ選ぶ",
    "root_interval": "最善手の根視点の区間",
    "value": "最善手の根視点の区間の中点",
    "proven": "厳密な区間だけで判定が確定したかどうか。true の時だけ証明と呼ぶ",
    "expansions": "実行した展開回数（根の展開を含む）",
    "nodes_created": "作成したノード数（根の子を含む）",
    "overlap_count": "最善手の楽観境界より上の楽観境界を持つ対抗候補の数（区間の重複）",
    "stop": "停止理由",
    "tree_heap_bytes": "探索の開始から停止までに増えたヒープの使用中のバイト数（木の消費量の近似。測定できない時は 0。Issue #553）",
    "heap_measured": "tree_heap_bytes を測定できたかどうか（false の時は tree_heap_bytes を使わない）"
  }
}
*/
template <typename Move> struct SearchOutcome {
    std::optional<Move> best_move{};
    Interval root_interval{};
    double value = 0.0;
    bool proven = false;
    std::uint64_t expansions = 0;
    std::uint64_t nodes_created = 0;
    std::size_t overlap_count = 0;
    StopReason stop = StopReason::Exhausted;
    std::uint64_t tree_heap_bytes = 0;
    bool heap_measured = false;
};

/*
{
  "責務": { "calibrate_half_width": "観測した静的評価の誤差の分位点から、経験的区間の片側の幅を求める" },
  "処理": [
    "誤差が空なら fallback を返す",
    "誤差を昇順に並べ、分位点の順位（切り上げ）の値を返す",
    "順位は 1 以上にする"
  ],
  "引数": {
    "absolute_errors": "観測した絶対誤差（0 以上の有限値）",
    "quantile": "分位点（0 より大きく 1 以下）",
    "fallback": "誤差が無い時の幅（0 以上の有限値）"
  },
  "戻り値": { "half_width": "経験的区間の片側の幅" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "分位点・誤差・fallback が範囲外の時" }
}
*/
inline double calibrate_half_width(std::vector<double> absolute_errors, double quantile, double fallback) {
    if (!(quantile > 0.0 && quantile <= 1.0))
        throw std::invalid_argument("bstar calibration quantile must be in (0, 1]");
    if (!std::isfinite(fallback) || fallback < 0.0)
        throw std::invalid_argument("bstar calibration fallback must be finite and non-negative");
    for (const double error : absolute_errors) {
        if (!std::isfinite(error) || error < 0.0)
            throw std::invalid_argument("bstar calibration errors must be finite and non-negative");
    }
    if (absolute_errors.empty())
        return fallback;
    std::sort(absolute_errors.begin(), absolute_errors.end());
    const auto count = static_cast<double>(absolute_errors.size());
    const auto rank = static_cast<std::size_t>(std::max(1.0, std::ceil(quantile * count)));
    return absolute_errors[std::min(rank, absolute_errors.size()) - 1];
}

/*
{
  "責務": { "BStarIntervalSearch": "根手ごとの木に区間を持たせ、判定に効く未展開の葉を展開して、悲観境界最大の根手を選ぶ" },
  "処理": [
    "根を展開して根の子を作り、合法 fallback を確保する",
    "悲観境界最大の候補と、対抗候補のうち楽観境界最大の候補を選ぶ",
    "両者が分離していれば止める。分離していなければ、区間幅の大きい方の判定に効く経路の未展開の葉を展開する",
    "展開のたびに祖先の区間を、相手側は最小、自分側は最大で再計算する",
    "展開回数・時間・取り消しの上限に達したら止め、悲観境界最大の根手を返す"
  ],
  "補足": [
    "区間は手番側の視点。親の区間は子の区間の符号を反転して、上限と下限を入れ替えたものの最大で求める",
    "未展開の手は、静的評価と経験的幅からなる区間のまま残る（未展開手の区間）",
    "ノードは配列で持ち、添字で親子を結ぶ"
  ]
}
*/
template <typename State, typename Move> class BStarIntervalSearch {
  public:
    using CallbacksType = Callbacks<State, Move>;
    using OutcomeType = SearchOutcome<Move>;

    /*
    {
      "責務": { "search": "根の状態から区間探索を行い、最善手と停止理由を返す" },
      "処理": ["オプションを確かめ、探索器を作って実行する"],
      "引数": {
        "root": "探索の根の状態",
        "callbacks": "合法手・遷移・終局・静的評価",
        "options": "深さ・展開回数・経験的幅・時間・取り消しの上限"
      },
      "戻り値": { "outcome": "探索の結果" },
      "副作用": "なし（渡された状態と設定は変更しない）",
      "エラー": { "std::invalid_argument": "深さ上限が 1 未満、または経験的幅が負・非有限の時" }
    }
    */
    [[nodiscard]] static OutcomeType search(const State& root, const CallbacksType& callbacks, const Options& options) {
        check_options(options);
        BStarIntervalSearch searcher(callbacks, options);
        return searcher.run(root);
    }

  private:
    /*
    {
      "責務": { "Node": "探索木の1ノードの状態・親子・区間・展開と閉鎖の印を保持する" },
      "フィールド": {
        "state": "局面",
        "move": "親から指した手（根は既定値）",
        "parent": "親の添字（根は -1）",
        "depth": "根からの深さ（根は 0）",
        "interval": "手番側の視点の区間",
        "children": "子の添字の列（展開前は空）",
        "expanded": "子を作ったかどうか",
        "closed": "これ以上の展開が判定に効かない（終局・深さ上限・全子が閉鎖）かどうか"
      }
    }
    */
    struct Node {
        State state{};
        Move move{};
        int parent = -1;
        int depth = 0;
        Interval interval{};
        std::vector<int> children{};
        bool expanded = false;
        bool closed = false;
    };

    /*
    {
      "責務": { "Selection": "根の候補のうち、悲観境界最大の候補と対抗候補と分離の有無を保持する" },
      "フィールド": {
        "best": "悲観境界最大の根の子の添字（根に子が無ければ -1）",
        "rival": "best 以外で楽観境界最大の根の子の添字（候補が1つなら -1）",
        "separated": "best の悲観境界が rival の楽観境界以上か（候補が1つなら true）"
      }
    }
    */
    struct Selection {
        int best = -1;
        int rival = -1;
        bool separated = false;
    };

    /*
    {
      "責務": { "BStarIntervalSearch（非公開）": "探索の設定と木を持ち、探索を1回実行する" },
      "引数": {
        "callbacks": "合法手・遷移・終局・静的評価（参照を保持するので寿命は呼び出し中に限る）",
        "options": "探索の上限（値として保持する）"
      },
      "副作用": "なし（木は実行ごとに作る）"
    }
    */
    BStarIntervalSearch(const CallbacksType& callbacks, const Options& options)
        : callbacks_(callbacks), options_(options) {}

    /*
    {
      "責務": { "check_options": "探索の上限が登録可能な範囲かを確かめる" },
      "処理": ["深さ上限が 1 以上か確かめる", "経験的幅が 0 以上の有限値か確かめる"],
      "引数": { "options": "確かめる上限" },
      "戻り値": { "なし": "範囲外なら例外を投げる" },
      "エラー": { "std::invalid_argument": "範囲外の値がある時" }
    }
    */
    static void check_options(const Options& options) {
        if (options.max_depth < 1)
            throw std::invalid_argument("bstar max_depth must be at least 1");
        if (!std::isfinite(options.empirical_half_width) || options.empirical_half_width < 0.0)
            throw std::invalid_argument("bstar empirical_half_width must be finite and non-negative");
    }

    /*
    {
      "責務": { "terminal_interval": "終局の結果を、その局面の手番側の視点の点区間にする" },
      "処理": ["勝ちは kTerminalScore - 深さ、負けはその符号反転、引き分けは 0 にする", "区間は厳密（empirical が false）にする"],
      "引数": { "result": "手番側の視点の終局結果", "depth": "根からの深さ" },
      "戻り値": { "interval": "厳密な点区間" },
      "副作用": "なし"
    }
    */
    static Interval terminal_interval(TerminalResult result, int depth) {
        const double magnitude = kTerminalScore - static_cast<double>(depth);
        switch (result) {
        case TerminalResult::Win:
            return Interval{magnitude, magnitude, false};
        case TerminalResult::Loss:
            return Interval{-magnitude, -magnitude, false};
        case TerminalResult::Draw:
            return Interval{0.0, 0.0, false};
        }
        return Interval{0.0, 0.0, false};
    }

    /*
    {
      "責務": { "static_interval": "非終局の葉の静的評価を、経験的区間（前後に幅を付けたもの）にする" },
      "処理": ["評価値の前後に経験的幅を付け、経験的区間の印を付ける"],
      "引数": { "value": "手番側の視点の静的評価値" },
      "戻り値": { "interval": "経験的区間" },
      "副作用": "なし",
      "補足": ["経験的区間は証明に使わない"]
    }
    */
    [[nodiscard]] Interval static_interval(double value) const {
        return Interval{value - options_.empirical_half_width, value + options_.empirical_half_width, true};
    }

    /*
    {
      "責務": { "path_to": "根から指定ノードまでの局面の列を作る" },
      "処理": ["親をたどって添字を集め、根から順に局面を並べる"],
      "引数": { "index": "対象ノードの添字" },
      "戻り値": { "path": "根から対象ノードまでの局面の列（path[0] が根）" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::vector<State> path_to(int index) const {
        std::vector<State> path;
        for (int current = index; current != -1; current = nodes_[static_cast<std::size_t>(current)].parent)
            path.push_back(nodes_[static_cast<std::size_t>(current)].state);
        std::reverse(path.begin(), path.end());
        return path;
    }

    /*
    {
      "責務": { "refresh": "子の区間から親の区間を再計算する（相手側は最小、自分側は最大の規則）" },
      "処理": [
        "子の区間の符号を反転し、上限と下限を入れ替える",
        "その最大を親の悲観境界と楽観境界にする",
        "子に経験的区間が1つでもあれば親も経験的区間にする"
      ],
      "引数": { "index": "再計算する親の添字（子が無ければ何もしない）" },
      "戻り値": { "なし": "親の区間を更新する" },
      "副作用": "nodes_ の親の区間を書き換える"
    }
    */
    void refresh(int index) {
        const std::vector<int> children = nodes_[static_cast<std::size_t>(index)].children;
        if (children.empty())
            return;
        double lower = std::numeric_limits<double>::lowest();
        double upper = std::numeric_limits<double>::lowest();
        bool empirical = false;
        for (const int child : children) {
            const Interval& interval = nodes_[static_cast<std::size_t>(child)].interval;
            lower = std::max(lower, -interval.upper);
            upper = std::max(upper, -interval.lower);
            empirical = empirical || interval.empirical;
        }
        nodes_[static_cast<std::size_t>(index)].interval = Interval{lower, upper, empirical};
    }

    /*
    {
      "責務": { "expand": "葉を展開して子を作り、終局と深さ上限を判定し、祖先の区間を再計算する" },
      "処理": [
        "根からの局面の列を作り、合法手を生成する",
        "合法手が無ければ手番側の負けの点区間にして閉じる",
        "各手について遷移し、終局なら厳密な点区間、そうでなければ経験的区間にする",
        "深さ上限の子は閉じる（展開しない）",
        "祖先の区間を根に向かって再計算する"
      ],
      "引数": { "index": "展開する葉の添字（未展開で閉じていないこと）" },
      "戻り値": { "なし": "木を更新する" },
      "副作用": "展開回数と作成ノード数を加算する",
      "補足": ["終局の判定には根から子までの局面の列を渡す（千日手などは履歴つきの callbacks が判定する）"]
    }
    */
    void expand(int index) {
        const std::vector<State> path = path_to(index);
        const State state = path.back();
        const int depth = nodes_[static_cast<std::size_t>(index)].depth;
        const std::vector<Move> moves = callbacks_.legal_moves(state);
        nodes_[static_cast<std::size_t>(index)].expanded = true;
        expansions_ += 1;
        if (moves.empty()) {
            nodes_[static_cast<std::size_t>(index)].interval = terminal_interval(TerminalResult::Loss, depth);
            nodes_[static_cast<std::size_t>(index)].closed = true;
        }
        for (const Move& move : moves) {
            State child_state = callbacks_.apply(state, move);
            std::vector<State> child_path = path;
            child_path.push_back(child_state);
            Node child;
            child.state = child_state;
            child.move = move;
            child.parent = index;
            child.depth = depth + 1;
            const std::optional<TerminalResult> terminal = callbacks_.terminal(child_path);
            if (terminal.has_value()) {
                child.interval = terminal_interval(*terminal, child.depth);
                child.closed = true;
            } else {
                child.interval = static_interval(callbacks_.evaluate(child_state));
                child.closed = child.depth >= options_.max_depth;
            }
            nodes_.push_back(std::move(child));
            nodes_created_ += 1;
            nodes_[static_cast<std::size_t>(index)].children.push_back(static_cast<int>(nodes_.size()) - 1);
        }
        refresh(index);
        for (int current = nodes_[static_cast<std::size_t>(index)].parent; current != -1;
             current = nodes_[static_cast<std::size_t>(current)].parent) {
            refresh(current);
        }
    }

    /*
    {
      "責務": { "find_open": "判定に効く未展開の葉を、指定の側の境界を縮める経路に沿って探す" },
      "処理": [
        "閉じていれば見つからないとする",
        "未展開なら、その葉を返す",
        "展開済みなら、refine_upper に応じて子を並べ（上限を縮めるなら子の悲観境界の小さい順、下限を上げるなら子の楽観境界の小さい順）、開いている子から順に再帰する",
        "開いている葉が見つからなければ、このノードを閉じる"
      ],
      "引数": {
        "index": "探すノードの添字",
        "refine_upper": "このノードの楽観境界を縮めるか（false なら悲観境界を上げる）"
      },
      "戻り値": { "leaf": "展開すべき葉の添字（無ければ -1）" },
      "副作用": "見つからなかったノードを閉じる"
    }
    */
    int find_open(int index, bool refine_upper) {
        if (nodes_[static_cast<std::size_t>(index)].closed)
            return -1;
        if (!nodes_[static_cast<std::size_t>(index)].expanded)
            return index;
        std::vector<int> order = nodes_[static_cast<std::size_t>(index)].children;
        std::stable_sort(order.begin(), order.end(), [this, refine_upper](int left, int right) {
            const Interval& a = nodes_[static_cast<std::size_t>(left)].interval;
            const Interval& b = nodes_[static_cast<std::size_t>(right)].interval;
            return refine_upper ? a.lower < b.lower : a.upper < b.upper;
        });
        for (const int child : order) {
            if (nodes_[static_cast<std::size_t>(child)].closed)
                continue;
            const int found = find_open(child, !refine_upper);
            if (found >= 0)
                return found;
        }
        nodes_[static_cast<std::size_t>(index)].closed = true;
        return -1;
    }

    /*
    {
      "責務": { "root_view": "根の子の区間を根の手番側の視点へ直す" },
      "処理": ["子の区間の符号を反転し、上限と下限を入れ替える"],
      "引数": { "child": "根の子の添字" },
      "戻り値": { "interval": "根視点の区間" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] Interval root_view(int child) const {
        const Interval& interval = nodes_[static_cast<std::size_t>(child)].interval;
        return Interval{-interval.upper, -interval.lower, interval.empirical};
    }

    /*
    {
      "責務": { "select": "根の候補から、悲観境界最大の候補と対抗候補を選び、分離したかを判定する" },
      "処理": [
        "best は悲観境界最大（同じなら楽観境界が大きい方、さらに同じなら添字の早い方）",
        "rival は best 以外で楽観境界最大（同じなら添字の早い方）",
        "best の悲観境界が rival の楽観境界以上なら分離とする"
      ],
      "引数": {},
      "戻り値": { "selection": "候補の添字と分離の有無" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] Selection select() const {
        Selection selection;
        const std::vector<int>& roots = nodes_[0].children;
        for (const int child : roots) {
            if (selection.best < 0) {
                selection.best = child;
                continue;
            }
            const Interval candidate = root_view(child);
            const Interval current = root_view(selection.best);
            if (candidate.lower > current.lower ||
                (candidate.lower == current.lower && candidate.upper > current.upper))
                selection.best = child;
        }
        for (const int child : roots) {
            if (child == selection.best)
                continue;
            if (selection.rival < 0 || root_view(child).upper > root_view(selection.rival).upper)
                selection.rival = child;
        }
        selection.separated =
            selection.rival < 0 || root_view(selection.best).lower >= root_view(selection.rival).upper;
        return selection;
    }

    /*
    {
      "責務": { "find_leaf_for": "区間幅の大きい方の候補から、判定に効く未展開の葉を探す" },
      "処理": [
        "best と rival の区間幅を比べ、大きい方を先に、小さい方を後にする",
        "best は根視点の悲観境界を上げる側（子の楽観境界を縮める）、rival は根視点の楽観境界を下げる側（子の悲観境界を上げる）として探す",
        "先に見つかった葉を返す"
      ],
      "引数": { "selection": "select が返した候補" },
      "戻り値": { "leaf": "展開する葉の添字（無ければ -1）" },
      "副作用": "閉じたノードを印付けする"
    }
    */
    int find_leaf_for(const Selection& selection) {
        const Interval best = root_view(selection.best);
        const Interval rival = root_view(selection.rival);
        const bool best_first = (best.upper - best.lower) >= (rival.upper - rival.lower);
        const int first = best_first ? selection.best : selection.rival;
        const bool first_refine_upper = best_first;
        const int second = best_first ? selection.rival : selection.best;
        const bool second_refine_upper = !best_first;
        const int leaf = find_open(first, first_refine_upper);
        if (leaf >= 0)
            return leaf;
        return find_open(second, second_refine_upper);
    }

    /*
    {
      "責務": { "make_outcome": "停止時の木から、最善手・根視点の区間・証明の有無を結果にまとめる" },
      "処理": [
        "根の子が無ければ最善手は空にする",
        "best を最善手にし、その根視点の区間の中点を値にする",
        "証明は、分離で止まり、根の候補の区間がすべて厳密な時だけ true にする",
        "best の楽観境界より上の楽観境界を持つ候補の数を重複として数える",
        "開始時からのヒープの増分を木の消費量として記録する（Issue #553）"
      ],
      "引数": { "stop": "停止理由" },
      "戻り値": { "outcome": "探索の結果" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] OutcomeType make_outcome(StopReason stop) const {
        OutcomeType outcome;
        outcome.stop = stop;
        outcome.expansions = expansions_;
        outcome.nodes_created = nodes_created_;
        const auto heap_now = heap_in_use_bytes();
        if (heap_at_start_.has_value() && heap_now.has_value()) {
            outcome.heap_measured = true;
            outcome.tree_heap_bytes = *heap_now > *heap_at_start_ ? *heap_now - *heap_at_start_ : 0;
        }
        const std::vector<int>& roots = nodes_[0].children;
        if (roots.empty())
            return outcome;
        const Selection selection = select();
        const Interval best = root_view(selection.best);
        outcome.best_move = nodes_[static_cast<std::size_t>(selection.best)].move;
        outcome.root_interval = best;
        outcome.value = (best.lower + best.upper) / 2.0;
        bool any_empirical = false;
        for (const int child : roots) {
            any_empirical = any_empirical || root_view(child).empirical;
            if (child != selection.best && root_view(child).upper > best.lower)
                outcome.overlap_count += 1;
        }
        outcome.proven = stop == StopReason::Separated && !any_empirical;
        return outcome;
    }

    /*
    {
      "責務": { "run": "根を展開してから、判定が確定するか上限に達するまで葉を展開する" },
      "処理": [
        "時間上限があれば期限を決める",
        "開始時のヒープ使用量を記録する（木の消費量の測定、Issue #553）",
        "根を展開して根の子を作る（合法 fallback の確保のため、上限より先に行う）",
        "根の子が無ければ止める",
        "判定の分離、取り消し、時間、展開回数の順に確かめ、止める条件が無ければ判定に効く葉を展開する",
        "止めた時の結果を作る"
      ],
      "引数": { "root": "探索の根の状態" },
      "戻り値": { "outcome": "探索の結果" },
      "副作用": "木を作る"
    }
    */
    OutcomeType run(const State& root) {
        if (options_.time_limit.has_value())
            deadline_ = std::chrono::steady_clock::now() + *options_.time_limit;
        heap_at_start_ = heap_in_use_bytes();
        Node root_node;
        root_node.state = root;
        root_node.interval = static_interval(callbacks_.evaluate(root));
        nodes_.push_back(std::move(root_node));
        expand(0);
        if (nodes_[0].children.empty())
            return make_outcome(StopReason::Exhausted);
        while (true) {
            const Selection selection = select();
            if (selection.separated)
                return make_outcome(StopReason::Separated);
            if (options_.cancel != nullptr && options_.cancel->load())
                return make_outcome(StopReason::Cancelled);
            if (deadline_.has_value() && std::chrono::steady_clock::now() >= *deadline_)
                return make_outcome(StopReason::Deadline);
            if (expansions_ >= options_.expansion_budget)
                return make_outcome(StopReason::NodeBudget);
            const int leaf = find_leaf_for(selection);
            if (leaf < 0)
                return make_outcome(StopReason::Exhausted);
            expand(leaf);
        }
    }

    const CallbacksType& callbacks_;
    Options options_;
    std::vector<Node> nodes_{};
    std::uint64_t expansions_ = 0;
    std::uint64_t nodes_created_ = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline_{};
    std::optional<std::uint64_t> heap_at_start_{};
};

} // namespace kadoka::pure_bstar
