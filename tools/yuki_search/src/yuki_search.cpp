#include "kadoka/yuki/yuki_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <string>

namespace kadoka::yuki {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

namespace {

using Clock = std::chrono::steady_clock;

// 置換表の境界の種類。
enum Bound : std::uint8_t { kBoundNone = 0, kBoundExact = 1, kBoundLower = 2, kBoundUpper = 3 };

// 詰み点とみなす閾値。
constexpr int kMateThreshold = kMateScore - 1000;

// 時刻・取消を確認するノード数の間隔（2の冪）。
constexpr std::uint64_t kCheckInterval = 256;

/*
{
  "責務": {
    "splitmix": "擬似乱数（splitmix64）を1つ進める"
  },
  "処理": [
    "擬似乱数（splitmix64）を1つ進める"
  ],
  "引数": {
    "state": "状態"
  },
  "戻り値": {
    "値": "乱数"
  }
}
*/
std::uint64_t splitmix(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": {
    "ZobristTable": "局面のハッシュの乱数表（固定の種から作る）"
  },
  "フィールド": {
    "piece": "色x駒種x升",
    "hand": "色x駒種x枚数",
    "side": "後手番"
  }
}
*/
struct ZobristTable {
    std::array<std::array<std::array<std::uint64_t, 81>, 15>, 2> piece{};
    std::array<std::array<std::array<std::uint64_t, 19>, 8>, 2> hand{};
    std::uint64_t side{0};
    ZobristTable() {
        std::uint64_t s = 0x59554B494D555241ULL;
        for (auto& c : piece)
            for (auto& t : c)
                for (auto& q : t)
                    q = splitmix(s);
        for (auto& c : hand)
            for (auto& t : c)
                for (auto& q : t)
                    q = splitmix(s);
        side = splitmix(s);
    }
};

/*
{
  "責務": {
    "zobrist": "乱数表の唯一の実体を返す"
  },
  "処理": [
    "乱数表の唯一の実体を返す"
  ],
  "引数": {},
  "戻り値": {
    "値": "ZobristTable"
  }
}
*/
const ZobristTable& zobrist() {
    static const ZobristTable table;
    return table;
}

/*
{
  "責務": {
    "hash_position": "局面のハッシュを全再計算する（履歴を含まない）"
  },
  "処理": [
    "局面のハッシュを全再計算する（履歴を含まない）"
  ],
  "引数": {
    "position": "局面"
  },
  "戻り値": {
    "値": "64bitハッシュ"
  }
}
*/
std::uint64_t hash_position(const Position& position) {
    const ZobristTable& z = zobrist();
    std::uint64_t h = 0;
    int idx = 0;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file, ++idx) {
            const Piece& p = position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (p.empty())
                continue;
            h ^= z.piece[static_cast<std::size_t>(p.color)][static_cast<std::size_t>(p.type)]
                        [static_cast<std::size_t>(idx)];
        }
    }
    for (const Color c : {Color::Black, Color::White}) {
        for (int t = 1; t <= 7; ++t) {
            const int n = std::min<int>(position.hand_count(c, static_cast<PieceType>(t)), 18);
            h ^= z.hand[static_cast<std::size_t>(c)][static_cast<std::size_t>(t)][static_cast<std::size_t>(n)];
        }
    }
    if (position.side_to_move() == Color::White)
        h ^= z.side;
    return h;
}

/*
{
  "責務": {
    "same_move": "2つの手が同じか判定する"
  },
  "処理": [
    "2つの手が同じか判定する"
  ],
  "引数": {
    "a": "手",
    "b": "手"
  },
  "戻り値": {
    "値": "同じなら true"
  }
}
*/
bool same_move(const Move& a, const Move& b) noexcept {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": {
    "pack_move": "手を32bitに詰める（置換表用）"
  },
  "処理": [
    "手を32bitに詰める（置換表用）"
  ],
  "引数": {
    "m": "手"
  },
  "戻り値": {
    "値": "詰めた値。0は手なし"
  }
}
*/
std::uint32_t pack_move(const Move& m) noexcept {
    const std::uint32_t from = m.from ? static_cast<std::uint32_t>((m.from->rank - 1) * 9 + (m.from->file - 1)) : 127U;
    const std::uint32_t to = static_cast<std::uint32_t>((m.to.rank - 1) * 9 + (m.to.file - 1));
    return 0x80000000U | from | (to << 7) | (static_cast<std::uint32_t>(m.drop_piece) << 14) |
           (m.promote ? (1U << 18) : 0U);
}

/*
{
  "責務": {
    "unpack_move": "詰めた値を手に戻す"
  },
  "処理": [
    "詰めた値を手に戻す"
  ],
  "引数": {
    "v": "詰めた値"
  },
  "戻り値": {
    "値": "手"
  }
}
*/
Move unpack_move(std::uint32_t v) noexcept {
    Move m;
    const std::uint32_t from = v & 127U;
    const std::uint32_t to = (v >> 7) & 127U;
    if (from != 127U)
        m.from = Square{static_cast<std::uint8_t>(from % 9 + 1), static_cast<std::uint8_t>(from / 9 + 1)};
    m.to = Square{static_cast<std::uint8_t>(to % 9 + 1), static_cast<std::uint8_t>(to / 9 + 1)};
    m.drop_piece = static_cast<PieceType>((v >> 14) & 15U);
    m.promote = ((v >> 18) & 1U) != 0;
    return m;
}

/*
{
  "責務": {
    "order_value": "並べ替え用の駒の価値を返す"
  },
  "処理": [
    "並べ替え用の駒の価値を返す"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "値": "価値"
  }
}
*/
int order_value(PieceType type) noexcept {
    switch (type) {
    case PieceType::Pawn:
        return 100;
    case PieceType::Lance:
        return 300;
    case PieceType::Knight:
        return 400;
    case PieceType::Silver:
        return 500;
    case PieceType::Gold:
        return 600;
    case PieceType::Bishop:
        return 800;
    case PieceType::Rook:
        return 1000;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 600;
    case PieceType::Horse:
        return 1000;
    case PieceType::Dragon:
        return 1200;
    default:
        return 0;
    }
}

/*
{
  "責務": {
    "TtEntry": "置換表の1項目"
  },
  "フィールド": {
    "key": "局面ハッシュ",
    "move": "詰めた最善手",
    "score": "評価値",
    "depth": "深さ",
    "bound": "境界",
    "gen": "世代"
  }
}
*/
struct TtEntry {
    std::uint64_t key{0};
    std::uint32_t move{0};
    std::int32_t score{0};
    std::int16_t depth{-1};
    std::uint8_t bound{kBoundNone};
    std::uint8_t gen{0};
};

/*
{
  "責務": {
    "Frame": "探索の各手数で持つ局面と累積和"
  },
  "フィールド": {
    "pos": "局面",
    "acc": "NNUE 累積和",
    "key": "ハッシュ"
  }
}
*/
struct Frame {
    Position pos;
    AccumulatorState acc;
    std::uint64_t key{0};
};

// 探索の中断を伝える例外ではなく、旗で伝える。
} // namespace

const char* stop_reason_name(StopReason reason) noexcept {
    switch (reason) {
    case StopReason::Completed:
        return "completed";
    case StopReason::SoftBudget:
        return "soft_budget";
    case StopReason::HardDeadline:
        return "hard_deadline";
    case StopReason::NodeLimit:
        return "node_limit";
    case StopReason::Cancelled:
        return "cancelled";
    case StopReason::Terminal:
        return "terminal";
    case StopReason::NoLegalMoves:
        return "no_legal_moves";
    case StopReason::ForcedMove:
        return "forced_move";
    }
    return "unknown";
}

TimeTier tier_for_budget_ms(std::int64_t budget_ms) noexcept {
    if (budget_ms < 1000)
        return TimeTier::UltraShort;
    if (budget_ms <= 10000)
        return TimeTier::Normal;
    return TimeTier::Long;
}

YukiOptions options_for_tier(TimeTier tier) noexcept {
    YukiOptions o;
    switch (tier) {
    case TimeTier::UltraShort:
        o.tt_mb = 8;
        o.aspiration = false;
        o.qsearch_max_ply = 4;
        o.check_extension = false;
        break;
    case TimeTier::Normal:
        o.tt_mb = 32;
        o.aspiration = true;
        o.qsearch_max_ply = 8;
        break;
    case TimeTier::Long:
        o.tt_mb = 128;
        o.aspiration = true;
        o.qsearch_max_ply = 12;
        o.check_extension = true;
        break;
    }
    return o;
}

struct YukiSearch::Impl {
    const NnueEvaluator& eval;
    YukiOptions opt;
    std::vector<TtEntry> tt;
    std::uint8_t generation{0};
    std::array<std::array<Move, 2>, kMaxPly> killers{};
    std::array<std::array<std::array<std::int16_t, 15>, 81>, 2> history{};
    std::array<Frame, kMaxPly + 2> frames{};
    std::vector<std::uint64_t> path;
    std::array<std::array<Move, kMaxPly>, kMaxPly> pv{};
    std::array<int, kMaxPly> pv_len{};

    // 1回の探索の状態
    SearchLimits limits{};
    Clock::time_point start{};
    std::uint64_t nodes{0};
    std::uint64_t qnodes{0};
    std::uint64_t tt_hits{0};
    std::uint64_t rep_hits{0};
    int seldepth{0};
    bool aborted{false};
    StopReason abort_reason{StopReason::Completed};
    // 根の現在の反復で確定した改善手
    std::optional<Move> root_best{};
    int root_score{0};
    bool root_updated{false};
    std::vector<Move> root_moves{};

    /*
    {
      "責務": {
        "Impl": "探索器の内部状態を作る"
      },
      "処理": [
        "探索器の内部状態を作る"
      ],
      "引数": {
        "e": "評価器",
        "o": "構成"
      },
      "戻り値": []
    }
    */
    Impl(const NnueEvaluator& e, YukiOptions o) : eval(e), opt(o) {
        resize_tt();
    }

    /*
    {
      "責務": {
        "resize_tt": "構成に合わせて置換表を確保する（2の冪の項目数）"
      },
      "処理": [
        "構成に合わせて置換表を確保する（2の冪の項目数）"
      ],
      "引数": {},
      "戻り値": []
    }
    */
    void resize_tt() {
        if (!opt.use_tt) {
            tt.clear();
            return;
        }
        std::size_t entries = static_cast<std::size_t>(std::max(1, opt.tt_mb)) * 1024U * 1024U / sizeof(TtEntry);
        std::size_t pow2 = 1;
        while (pow2 * 2 <= entries)
            pow2 *= 2;
        tt.assign(pow2, TtEntry{});
    }

    /*
    {
      "責務": {
        "clear_all": "置換表と履歴表を空にする"
      },
      "処理": [
        "置換表と履歴表を空にする"
      ],
      "引数": {},
      "戻り値": []
    }
    */
    void clear_all() {
        for (auto& e : tt)
            e = TtEntry{};
        killers = {};
        history = {};
        generation = 0;
    }

    /*
    {
      "責務": {
        "elapsed_ms": "経過時間をミリ秒で返す"
      },
      "処理": [
        "経過時間をミリ秒で返す"
      ],
      "引数": {},
      "戻り値": {
        "値": "ミリ秒"
      }
    }
    */
    std::int64_t elapsed_ms() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    }

    /*
    {
      "責務": {
        "tick": "ノードを1つ数え、上限・期限・取消を確認する"
      },
      "処理": [
        "ノードを1つ数え、上限・期限・取消を確認する"
      ],
      "引数": {},
      "戻り値": {
        "値": "続けてよければ true"
      },
      "副作用": {
        "tick": "aborted と abort_reason を更新する"
      }
    }
    */
    bool tick() {
        if (aborted)
            return false;
        if (nodes >= limits.node_limit) {
            aborted = true;
            abort_reason = StopReason::NodeLimit;
            return false;
        }
        ++nodes;
        if ((nodes & (kCheckInterval - 1)) == 0) {
            if (limits.cancel && limits.cancel->load(std::memory_order_relaxed)) {
                aborted = true;
                abort_reason = StopReason::Cancelled;
                return false;
            }
            if (limits.hard_ms && elapsed_ms() >= *limits.hard_ms) {
                aborted = true;
                abort_reason = StopReason::HardDeadline;
                return false;
            }
        }
        return true;
    }

    /*
    {
      "責務": {
        "make_child": "手を指した子の局面・累積和・ハッシュを frames[ply+1] に作る"
      },
      "処理": [
        "手を指した子の局面・累積和・ハッシュを frames[ply+1] に作る"
      ],
      "引数": {
        "ply": "親の手数",
        "move": "手"
      },
      "戻り値": []
    }
    */
    void make_child(int ply, const Move& move) {
        Frame& parent = frames[static_cast<std::size_t>(ply)];
        Frame& child = frames[static_cast<std::size_t>(ply) + 1];
        child.pos = parent.pos.after_move(move);
        child.acc = parent.acc;
        eval.apply_move(parent.pos, move, child.pos, child.acc);
        child.key = hash_position(child.pos);
    }

    /*
    {
      "責務": {
        "static_eval": "手番側の視点の静的評価を返す"
      },
      "処理": [
        "手番側の視点の静的評価を返す"
      ],
      "引数": {
        "ply": "手数"
      },
      "戻り値": {
        "値": "cp"
      }
    }
    */
    int static_eval(int ply) const {
        const Frame& f = frames[static_cast<std::size_t>(ply)];
        return eval.evaluate_cp(f.acc, f.pos.side_to_move());
    }

    /*
    {
      "責務": {
        "is_capture": "手が取る手か判定する"
      },
      "処理": [
        "手が取る手か判定する"
      ],
      "引数": {
        "pos": "局面",
        "m": "手"
      },
      "戻り値": {
        "値": "移動先に相手の駒があれば true"
      }
    }
    */
    static bool is_capture(const Position& pos, const Move& m) {
        return !pos.at(m.to).empty();
    }

    /*
    {
      "責務": {
        "order_moves": "手を並べ替える（置換表の手→取る手のMVV-LVA→成り→killer→history）"
      },
      "処理": [
        "手を並べ替える（置換表の手→取る手のMVV-LVA→成り→killer→history）"
      ],
      "引数": {
        "pos": "局面",
        "moves": "手（並べ替えられる）",
        "tt_move": "置換表の手",
        "ply": "手数"
      },
      "戻り値": []
    }
    */
    void order_moves(const Position& pos, std::vector<Move>& moves, std::uint32_t tt_move, int ply) {
        std::vector<std::pair<int, std::size_t>> keyed;
        keyed.reserve(moves.size());
        const std::size_t color = static_cast<std::size_t>(pos.side_to_move());
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const Move& m = moves[i];
            int score = 0;
            if (tt_move != 0 && pack_move(m) == tt_move) {
                score = 10'000'000;
            } else if (is_capture(pos, m)) {
                const Piece mover = m.is_drop() ? Piece{m.drop_piece, pos.side_to_move()} : pos.at(*m.from);
                score = 1'000'000 + order_value(pos.at(m.to).type) * 10 - order_value(mover.type) / 10;
            } else if (m.promote) {
                score = 900'000;
            } else if (opt.history_heuristic) {
                if (ply < kMaxPly && (same_move(m, killers[static_cast<std::size_t>(ply)][0]))) {
                    score = 800'000;
                } else if (ply < kMaxPly && same_move(m, killers[static_cast<std::size_t>(ply)][1])) {
                    score = 790'000;
                } else {
                    const PieceType t = m.is_drop() ? m.drop_piece : pos.at(*m.from).type;
                    score = history[color][static_cast<std::size_t>((m.to.rank - 1) * 9 + (m.to.file - 1))]
                                   [static_cast<std::size_t>(t)];
                }
            }
            keyed.emplace_back(score, i);
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<Move> sorted;
        sorted.reserve(moves.size());
        for (const auto& k : keyed)
            sorted.push_back(moves[k.second]);
        moves = std::move(sorted);
    }

    /*
    {
      "責務": {
        "record_cutoff": "静かな手のβカットを killer と history へ記録する"
      },
      "処理": [
        "静かな手のβカットを killer と history へ記録する"
      ],
      "引数": {
        "pos": "局面",
        "m": "手",
        "ply": "手数",
        "depth": "深さ"
      },
      "戻り値": []
    }
    */
    void record_cutoff(const Position& pos, const Move& m, int ply, int depth) {
        if (!opt.history_heuristic || is_capture(pos, m) || m.promote)
            return;
        auto& k = killers[static_cast<std::size_t>(ply)];
        if (!same_move(k[0], m)) {
            k[1] = k[0];
            k[0] = m;
        }
        const PieceType t = m.is_drop() ? m.drop_piece : pos.at(*m.from).type;
        auto& h = history[static_cast<std::size_t>(pos.side_to_move())]
                         [static_cast<std::size_t>((m.to.rank - 1) * 9 + (m.to.file - 1))][static_cast<std::size_t>(t)];
        h = static_cast<std::int16_t>(std::min(16000, h + depth * depth));
    }

    /*
    {
      "責務": {
        "probe": "置換表から項目を引く"
      },
      "処理": [
        "置換表から項目を引く"
      ],
      "引数": {
        "key": "ハッシュ"
      },
      "戻り値": {
        "値": "項目へのポインタ。無ければ空"
      }
    }
    */
    const TtEntry* probe(std::uint64_t key) const {
        if (tt.empty())
            return nullptr;
        const TtEntry& e = tt[key & (tt.size() - 1)];
        return (e.key == key && e.bound != kBoundNone) ? &e : nullptr;
    }

    /*
    {
      "責務": {
        "store": "置換表へ書く（詰み点は根からの距離を引いて保存）"
      },
      "処理": [
        "置換表へ書く（詰み点は根からの距離を引いて保存）"
      ],
      "引数": {
        "key": "ハッシュ",
        "move": "手",
        "score": "評価値",
        "depth": "深さ",
        "bound": "境界",
        "ply": "手数"
      },
      "戻り値": []
    }
    */
    void store(std::uint64_t key, const Move* move, int score, int depth, Bound bound, int ply) {
        if (tt.empty())
            return;
        TtEntry& e = tt[key & (tt.size() - 1)];
        if (e.key == key || e.bound == kBoundNone || e.gen != generation || e.depth <= depth + 2) {
            int stored = score;
            if (score >= kMateThreshold)
                stored = score + ply;
            else if (score <= -kMateThreshold)
                stored = score - ply;
            if (e.key != key || move)
                e.move = move ? pack_move(*move) : (e.key == key ? e.move : 0U);
            e.key = key;
            e.score = stored;
            e.depth = static_cast<std::int16_t>(depth);
            e.bound = bound;
            e.gen = generation;
        }
    }

    /*
    {
      "責務": {
        "from_tt_score": "詰み点を根からの距離へ補正して取り出す"
      },
      "処理": [
        "詰み点を根からの距離へ補正して取り出す"
      ],
      "引数": {
        "stored": "保存値",
        "ply": "手数"
      },
      "戻り値": {
        "値": "評価値"
      }
    }
    */
    static int from_tt_score(int stored, int ply) noexcept {
        if (stored >= kMateThreshold)
            return stored - ply;
        if (stored <= -kMateThreshold)
            return stored + ply;
        return stored;
    }

    /*
    {
      "責務": {
        "repeated": "path 上（履歴を含む）に同じ局面があるか調べる"
      },
      "処理": [
        "path 上（履歴を含む）に同じ局面があるか調べる"
      ],
      "引数": {
        "key": "ハッシュ"
      },
      "戻り値": {
        "値": "あれば true"
      }
    }
    */
    bool repeated(std::uint64_t key) const {
        // 同じ手番の局面だけが一致しうるので、2手ずつさかのぼる。
        for (std::size_t i = path.size(); i >= 2; i -= 2) {
            if (path[i - 2] == key)
                return true;
            if (i < 4)
                break;
        }
        return false;
    }

    /*
    {
      "責務": {
        "qsearch": "静止探索。取る手（王手中は全合法手）だけを読んで局面を静める"
      },
      "処理": [
        "静止探索。取る手（王手中は全合法手）だけを読んで局面を静める"
      ],
      "引数": {
        "ply": "手数",
        "alpha": "下限",
        "beta": "上限",
        "qply": "静止探索内の深さ"
      },
      "戻り値": {
        "値": "手番側の評価値"
      }
    }
    */
    int qsearch(int ply, int alpha, int beta, int qply) {
        if (!tick())
            return 0;
        ++qnodes;
        seldepth = std::max(seldepth, ply);
        Frame& f = frames[static_cast<std::size_t>(ply)];
        const bool in_check = shogi::is_in_check(f.pos, f.pos.side_to_move());
        int best = -kMateScore;
        int stand = static_eval(ply);
        if (ply >= kMaxPly - 2)
            return stand;
        if (!in_check) {
            if (stand >= beta)
                return stand;
            best = stand;
            alpha = std::max(alpha, stand);
            if (qply >= opt.qsearch_max_ply)
                return stand;
        } else if (qply >= opt.qsearch_max_ply + 4) {
            return stand;
        }
        std::vector<Move> moves;
        if (in_check) {
            moves = shogi::generate_legal_moves(f.pos);
            if (moves.empty())
                return -kMateScore + ply;
        } else {
            // 王手でない静止探索は、疑似合法手から取る手だけを選び、指した後に自玉が取られないかで合法性を確かめる（全合法手の生成を避ける）。
            moves = shogi::generate_pseudo_legal_moves(f.pos);
            moves.erase(
                std::remove_if(moves.begin(), moves.end(), [&](const Move& m) { return !is_capture(f.pos, m); }),
                moves.end());
        }
        order_moves(f.pos, moves, 0, kMaxPly - 1);
        for (const Move& m : moves) {
            make_child(ply, m);
            if (!in_check && shogi::is_in_check(frames[static_cast<std::size_t>(ply) + 1].pos, f.pos.side_to_move()))
                continue;
            path.push_back(f.key);
            const int score = -qsearch(ply + 1, -beta, -alpha, qply + 1);
            path.pop_back();
            if (aborted)
                return 0;
            if (score > best) {
                best = score;
                if (score > alpha) {
                    alpha = score;
                    if (score >= beta)
                        break;
                }
            }
        }
        return best;
    }

    /*
    {
      "責務": {
        "negamax": "PVS の αβ 探索（置換表・null move・futility・LMR・延長つき）"
      },
      "処理": [
        "PVS の αβ 探索（置換表・null move・futility・LMR・延長つき）"
      ],
      "引数": {
        "ply": "手数",
        "depth": "残りの深さ",
        "alpha": "下限",
        "beta": "上限",
        "pv_node": "PV ノードか",
        "allow_null": "null move を許すか"
      },
      "戻り値": {
        "値": "手番側の評価値。中断時は 0 で aborted が立つ"
      }
    }
    */
    int negamax(int ply, int depth, int alpha, int beta, bool pv_node, bool allow_null) {
        if (!tick())
            return 0;
        seldepth = std::max(seldepth, ply);
        pv_len[static_cast<std::size_t>(ply)] = ply;
        Frame& f = frames[static_cast<std::size_t>(ply)];
        if (ply > 0 && repeated(f.key)) {
            // 履歴に依存する結果なので、この結果を含む親は置換表へ書かない。
            ++rep_hits;
            return 0;
        }
        if (ply >= kMaxPly - 2)
            return static_eval(ply);
        if (depth <= 0) {
            if (opt.quiescence)
                return qsearch(ply, alpha, beta, 0);
            return static_eval(ply);
        }
        if (ply > 0) {
            alpha = std::max(alpha, -kMateScore + ply);
            beta = std::min(beta, kMateScore - ply - 1);
            if (alpha >= beta)
                return alpha;
        }
        const std::uint64_t rep_before = rep_hits;
        std::uint32_t tt_move = 0;
        if (opt.use_tt) {
            if (const TtEntry* e = probe(f.key)) {
                tt_move = e->move;
                if (ply > 0 && e->depth >= depth) {
                    const int s = from_tt_score(e->score, ply);
                    if (e->bound == kBoundExact || (e->bound == kBoundLower && s >= beta) ||
                        (e->bound == kBoundUpper && s <= alpha)) {
                        if (!pv_node || e->bound == kBoundExact) {
                            ++tt_hits;
                            return s;
                        }
                    }
                }
            }
        }
        const bool in_check = shogi::is_in_check(f.pos, f.pos.side_to_move());
        std::vector<Move> moves = shogi::generate_legal_moves(f.pos);
        if (moves.empty())
            return -kMateScore + ply;
        const int stand = static_eval(ply);

        if (opt.null_move && allow_null && !pv_node && !in_check && depth >= 3 && stand >= beta && ply > 0 &&
            std::abs(beta) < kMateThreshold) {
            std::string sfen = f.pos.to_sfen();
            const std::size_t sp = sfen.find(' ');
            if (sp != std::string::npos && sp + 1 < sfen.size()) {
                sfen[sp + 1] = sfen[sp + 1] == 'b' ? 'w' : 'b';
                Frame& child = frames[static_cast<std::size_t>(ply) + 1];
                child.pos = Position::from_sfen(sfen);
                child.acc = f.acc;
                eval.toggle_side(child.acc, f.pos.side_to_move());
                child.key = hash_position(child.pos);
                path.push_back(f.key);
                const int reduction = 2 + depth / 6;
                const int score = -negamax(ply + 1, depth - 1 - reduction, -beta, -beta + 1, false, false);
                path.pop_back();
                if (aborted)
                    return 0;
                if (score >= beta)
                    return std::abs(score) >= kMateThreshold ? beta : score;
            }
        }

        order_moves(f.pos, moves, tt_move, ply);
        int best = -kMateScore;
        Move best_move = moves.front();
        const int original_alpha = alpha;
        bool any_searched = false;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const Move& m = moves[i];
            const bool capture = is_capture(f.pos, m);
            make_child(ply, m);
            Frame& child = frames[static_cast<std::size_t>(ply) + 1];
            const bool quiet = !capture && !m.promote;
            // 王手の判定は費用が大きいので、結果を使う可能性のある手だけ求める。
            const bool futility_candidate = opt.futility && depth <= 2 && !pv_node && !in_check && quiet &&
                                            any_searched && stand + 200 * depth <= alpha &&
                                            std::abs(alpha) < kMateThreshold;
            const bool lmr_candidate = opt.pvs && opt.lmr && depth >= 3 && i >= 3 && quiet && !in_check && any_searched;
            const bool gives_check = (opt.check_extension || futility_candidate || lmr_candidate) &&
                                     shogi::is_in_check(child.pos, child.pos.side_to_move());
            if (futility_candidate && !gives_check)
                continue;
            const int extension = (opt.check_extension && gives_check) ? 1 : 0;
            const int new_depth = depth - 1 + extension;
            int score;
            path.push_back(f.key);
            if (!any_searched || !opt.pvs) {
                score = -negamax(ply + 1, new_depth, -beta, -alpha, pv_node, true);
            } else {
                int reduction = 0;
                if (lmr_candidate && !gives_check) {
                    reduction = 1 + (i >= 8 ? 1 : 0) + (depth >= 8 && i >= 16 ? 1 : 0);
                    reduction = std::min(reduction, new_depth - 1);
                    reduction = std::max(reduction, 0);
                }
                score = -negamax(ply + 1, new_depth - reduction, -alpha - 1, -alpha, false, true);
                if (!aborted && reduction > 0 && score > alpha)
                    score = -negamax(ply + 1, new_depth, -alpha - 1, -alpha, false, true);
                if (!aborted && pv_node && score > alpha && score < beta)
                    score = -negamax(ply + 1, new_depth, -beta, -alpha, true, true);
            }
            path.pop_back();
            if (aborted)
                return 0;
            any_searched = true;
            if (ply == 0 && score > alpha) {
                // 根では、完全に探索し終えた改善手だけを確定として残す。
                root_best = m;
                root_score = score;
                root_updated = true;
            }
            if (score > best) {
                best = score;
                best_move = m;
                if (score > alpha) {
                    alpha = score;
                    auto& line = pv[static_cast<std::size_t>(ply)];
                    line[static_cast<std::size_t>(ply)] = m;
                    const int child_len = pv_len[static_cast<std::size_t>(ply) + 1];
                    for (int j = ply + 1; j < child_len; ++j)
                        line[static_cast<std::size_t>(j)] =
                            pv[static_cast<std::size_t>(ply) + 1][static_cast<std::size_t>(j)];
                    pv_len[static_cast<std::size_t>(ply)] = std::max(child_len, ply + 1);
                    if (score >= beta) {
                        record_cutoff(f.pos, m, ply, depth);
                        break;
                    }
                }
            }
        }
        if (opt.use_tt && !aborted && rep_hits == rep_before) {
            const Bound b = best >= beta ? kBoundLower : (best > original_alpha ? kBoundExact : kBoundUpper);
            store(f.key, &best_move, best, depth, b, ply);
        }
        return best;
    }
};

YukiSearch::YukiSearch(const NnueEvaluator& evaluator, YukiOptions options) : impl_(new Impl(evaluator, options)) {}

YukiSearch::~YukiSearch() {
    delete impl_;
}

void YukiSearch::clear() {
    impl_->clear_all();
}

SearchResult YukiSearch::search(const std::vector<Position>& history, const SearchLimits& limits,
                                const std::function<void(const IterationInfo&)>& on_iteration) {
    if (history.empty())
        throw std::invalid_argument("history must not be empty");
    Impl& s = *impl_;
    SearchResult result;
    const Position& root = history.back();
    s.start = Clock::now();
    s.limits = limits;
    s.nodes = s.qnodes = s.tt_hits = s.rep_hits = 0;
    s.seldepth = 0;
    s.aborted = false;
    s.abort_reason = StopReason::Completed;
    s.root_best.reset();
    ++s.generation;

    const shogi::JudgeResult judged = shogi::judge_history(history);
    if (judged.status != shogi::JudgeStatus::Ongoing) {
        result.stop = StopReason::Terminal;
        return result;
    }
    std::vector<Move> legal = shogi::generate_legal_moves(root);
    if (legal.empty()) {
        result.stop = StopReason::NoLegalMoves;
        return result;
    }
    s.path.clear();
    for (std::size_t i = 0; i + 1 < history.size(); ++i)
        s.path.push_back(hash_position(history[i]));
    Frame& rf = s.frames[0];
    rf.pos = root;
    s.eval.refresh(root, rf.acc);
    rf.key = hash_position(root);

    // 探索が1手も完了しない場合の合法な代替手（並べ替えの先頭）。
    s.order_moves(root, legal, 0, kMaxPly - 1);
    result.best_move = legal.front();
    result.fallback = true;
    result.score_cp = s.static_eval(0);

    if (legal.size() == 1) {
        result.stop = StopReason::ForcedMove;
        result.fallback = false;
        result.pv = {legal.front()};
        result.elapsed_ms = s.elapsed_ms();
        return result;
    }
    if (limits.cancel && limits.cancel->load()) {
        result.stop = StopReason::Cancelled;
        return result;
    }

    int prev_score = 0;
    std::int64_t last_iter_ms = 0;
    for (int depth = 1; depth <= std::max(1, limits.max_depth); ++depth) {
        const std::int64_t iter_start = s.elapsed_ms();
        s.root_updated = false;
        int window = s.opt.aspiration_window_cp;
        int alpha = -kMateScore;
        int beta = kMateScore;
        const bool use_asp = s.opt.aspiration && depth >= 4 && std::abs(prev_score) < kMateThreshold;
        if (use_asp) {
            alpha = prev_score - window;
            beta = prev_score + window;
        }
        int score = 0;
        while (true) {
            s.root_updated = false;
            s.root_best.reset();
            // 根は最善手を先頭にして、前の反復の順を保つ。
            score = s.negamax(0, depth, alpha, beta, true, false);
            if (s.aborted)
                break;
            if (use_asp && (score <= alpha || score >= beta) && (alpha > -kMateScore || beta < kMateScore)) {
                window *= 4;
                alpha = score <= alpha ? std::max(-kMateScore, prev_score - window) : alpha;
                beta = score >= beta ? std::min(kMateScore, prev_score + window) : beta;
                if (window > 4000) {
                    alpha = -kMateScore;
                    beta = kMateScore;
                }
                continue;
            }
            break;
        }
        if (s.aborted) {
            // 途中の反復で確定した改善手があれば、それを使う（2回目以降の反復のみ）。
            if (depth > 1 && s.root_updated && s.root_best.has_value() && s.root_score > -kMateThreshold) {
                result.best_move = s.root_best;
                result.score_cp = s.root_score;
                result.partial_used = true;
                result.pv = {*s.root_best};
            }
            result.stop = s.abort_reason;
            break;
        }
        result.fallback = false;
        result.depth_reached = depth;
        result.score_cp = score;
        prev_score = score;
        result.best_move = s.pv[0][0];
        const int len = s.pv_len[0];
        result.pv.assign(s.pv[0].begin(), s.pv[0].begin() + std::max(len, 1));
        if (!result.best_move.has_value() || len == 0)
            result.best_move = s.root_best;
        // 次の反復では、前の最善手を置換表経由で先頭にする（TT の手）。
        const std::int64_t now = s.elapsed_ms();
        last_iter_ms = now - iter_start;
        if (on_iteration)
            on_iteration(IterationInfo{depth, score, s.nodes, now, result.pv});
        if (std::abs(score) >= kMateThreshold && depth >= 2 && score > 0) {
            result.stop = StopReason::Completed;
            break;
        }
        if (limits.soft_ms && now + last_iter_ms * 2 > *limits.soft_ms) {
            result.stop = StopReason::SoftBudget;
            break;
        }
        if (depth >= limits.max_depth)
            result.stop = StopReason::Completed;
    }
    if (result.pv.empty() && result.best_move)
        result.pv = {*result.best_move};
    result.nodes = s.nodes;
    result.qnodes = s.qnodes;
    result.tt_hits = s.tt_hits;
    result.seldepth = s.seldepth;
    result.elapsed_ms = s.elapsed_ms();
    return result;
}

} // namespace kadoka::yuki
