#undef NDEBUG
// {
//   責務: [ユキムラの NNUE 差分更新・特徴・重み読込・探索・時間制御・Expert 境界を検証する],
//   依存: [kadoka_yuki]
// }
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/yuki/yuki_expert.hpp"
#include "kadoka/yuki/yuki_participant.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <set>
#include <sstream>
#include <thread>

using namespace kadoka;
using namespace kadoka::yuki;
using shogi::Position;

namespace {

/*
{
  "責務": {
    "require": "条件が偽なら失敗理由を出して終了する"
  },
  "処理": [
    "条件が偽なら失敗理由を出して終了する"
  ],
  "引数": {
    "ok": "条件",
    "what": "理由"
  },
  "戻り値": []
}
*/
void require(bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "失敗: " << what << "\n";
        std::exit(1);
    }
}

/*
{
  "責務": {
    "serialize": "Network を kadoka.yuki_nnue.v1 の JSON にする（読込の往復試験用）"
  },
  "処理": [
    "Network を kadoka.yuki_nnue.v1 の JSON にする（読込の往復試験用）"
  ],
  "引数": {
    "n": "重み"
  },
  "戻り値": {
    "値": "JSON"
  }
}
*/
std::string serialize(const Network& n) {
    std::ostringstream o;
    o << "{\"format\":\"" << kNnueFormat << "\",\"feature_count\":" << n.feature_count
      << ",\"hidden_size\":" << n.hidden_size << ",\"qa\":" << n.qa << ",\"feature_weights\":[";
    for (int f = 0; f < n.feature_count; ++f) {
        o << (f ? "," : "") << "[";
        for (int h = 0; h < n.hidden_size; ++h)
            o << (h ? "," : "") << n.feature_weights[static_cast<std::size_t>(f * n.hidden_size + h)];
        o << "]";
    }
    o << "],\"feature_bias\":[";
    for (int h = 0; h < n.hidden_size; ++h)
        o << (h ? "," : "") << n.feature_bias[static_cast<std::size_t>(h)];
    o << "],\"output_weights\":[";
    for (int h = 0; h < n.hidden_size; ++h)
        o << (h ? "," : "") << n.output_weights[static_cast<std::size_t>(h)];
    o << "],\"output_bias\":" << n.output_bias << "}";
    return o.str();
}

/*
{
  "責務": {
    "rnd": "擬似乱数を進める"
  },
  "処理": [
    "擬似乱数を進める"
  ],
  "引数": {
    "s": "状態"
  },
  "戻り値": {
    "値": "乱数"
  }
}
*/
std::uint64_t rnd(std::uint64_t& s) {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    return s >> 17;
}

/*
{
  "責務": {
    "test_incremental_matches_refresh": "ランダムな対局で、差分更新の累積和が全再計算と一致することを確かめる"
  },
  "処理": [
    "ランダムな対局で、差分更新の累積和が全再計算と一致することを確かめる"
  ],
  "引数": {
    "ev": "評価器"
  },
  "戻り値": []
}
*/
void test_incremental_matches_refresh(const NnueEvaluator& ev) {
    std::uint64_t seed = 12345;
    int checked = 0, refreshes = 0, drops = 0, promotes = 0, captures = 0, king_moves = 0;
    for (int g = 0; g < 60; ++g) {
        Position pos = Position::startpos();
        AccumulatorState acc;
        ev.refresh(pos, acc);
        for (int ply = 0; ply < 160; ++ply) {
            const auto moves = shogi::generate_legal_moves(pos);
            if (moves.empty())
                break;
            // 打ち・成り・取る手・玉の手を優先して多く選ぶ。
            std::vector<shogi::Move> special;
            for (const auto& m : moves) {
                if (m.is_drop() || m.promote || !pos.at(m.to).empty() ||
                    (!m.is_drop() && pos.at(*m.from).type == shogi::PieceType::King))
                    special.push_back(m);
            }
            const auto& pool = (!special.empty() && rnd(seed) % 3 != 0) ? special : moves;
            const shogi::Move m = pool[rnd(seed) % pool.size()];
            drops += m.is_drop();
            promotes += m.promote;
            captures += !pos.at(m.to).empty();
            king_moves += (!m.is_drop() && pos.at(*m.from).type == shogi::PieceType::King);
            const Position next = pos.after_move(m);
            refreshes += ev.apply_move(pos, m, next, acc);
            AccumulatorState full;
            ev.refresh(next, full);
            for (int i = 0; i < ev.network().hidden_size; ++i)
                require(acc.values[static_cast<std::size_t>(i)] == full.values[static_cast<std::size_t>(i)],
                        "差分更新が全再計算と一致しません");
            require(ev.raw_score(acc) == ev.raw_score(full), "評価値が一致しません");
            require(acc.king_bucket == full.king_bucket, "玉バケットが一致しません");
            ++checked;
            pos = next;
        }
    }
    require(checked > 3000 && drops > 50 && promotes > 20 && captures > 100 && king_moves > 50,
            "検査の網羅が足りません");
    require(refreshes > 0, "玉のバケット移動による全再計算が1度も起きていません");
    std::cout << "差分更新: " << checked << " 手を照合（打ち " << drops << "、成り " << promotes << "、取り "
              << captures << "、玉 " << king_moves << "、全再計算 " << refreshes << "）\n";
}

/*
{
  "責務": {
    "test_simd_matches_scalar": "AVX2 の累積と内積が、スカラー版と完全に一致することを確かめる"
  },
  "処理": [
    "幅 1〜40・乱数の重みで add_row と dot を両方の版で比べる",
    "SIMD の有効・無効で、乱数対局の評価値が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_simd_matches_scalar() {
    require(simd_available(), "この環境は AVX2 に対応していません（SIMD の検査ができません）");
    std::uint64_t seed = 777;
    for (int n = 1; n <= 40; ++n) {
        for (int round = 0; round < 50; ++round) {
            std::vector<std::int16_t> row(static_cast<std::size_t>(n)), w(static_cast<std::size_t>(n));
            std::vector<std::int32_t> a(static_cast<std::size_t>(n)), b;
            for (int i = 0; i < n; ++i) {
                row[static_cast<std::size_t>(i)] =
                    static_cast<std::int16_t>(static_cast<int>(rnd(seed) % 65536) - 32768);
                w[static_cast<std::size_t>(i)] = static_cast<std::int16_t>(static_cast<int>(rnd(seed) % 65536) - 32768);
                a[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(rnd(seed) % 400001) - 200000;
            }
            b = a;
            const int sign = (round % 2 == 0) ? +1 : -1;
            simd::add_row_scalar(a.data(), row.data(), n, sign);
            simd::add_row_avx2(b.data(), row.data(), n, sign);
            require(a == b, "add_row の AVX2 版がスカラー版と一致しません");
            const int qa = 1 + static_cast<int>(rnd(seed) % 32767);
            require(simd::dot_scalar(a.data(), w.data(), n, qa) == simd::dot_avx2(a.data(), w.data(), n, qa),
                    "dot の AVX2 版がスカラー版と一致しません");
        }
    }
    const NnueEvaluator ev(make_seeded_network(24, 255, 5, 40));
    Position pos = Position::startpos();
    for (int ply = 0; ply < 60; ++ply) {
        const auto moves = shogi::generate_legal_moves(pos);
        if (moves.empty())
            break;
        AccumulatorState on, off;
        set_simd_enabled(true);
        ev.refresh(pos, on);
        const std::int64_t score_on = ev.raw_score(on);
        set_simd_enabled(false);
        ev.refresh(pos, off);
        require(on.values == off.values && ev.raw_score(off) == score_on, "SIMD の有無で評価が一致しません");
        pos = pos.after_move(moves[rnd(seed) % moves.size()]);
    }
    set_simd_enabled(true);
}

/*
{
  "責務": {
    "test_toggle_side": "null move 用の手番反転が、手番を替えた局面の全再計算と一致することを確かめる"
  },
  "処理": [
    "null move 用の手番反転が、手番を替えた局面の全再計算と一致することを確かめる"
  ],
  "引数": {
    "ev": "評価器"
  },
  "戻り値": []
}
*/
void test_toggle_side(const NnueEvaluator& ev) {
    const Position black = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    const Position white = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    AccumulatorState a, b;
    ev.refresh(black, a);
    ev.refresh(white, b);
    ev.toggle_side(a, shogi::Color::Black);
    require(a.values == b.values, "手番反転が全再計算と一致しません");
    ev.toggle_side(a, shogi::Color::White);
    ev.refresh(black, b);
    require(a.values == b.values, "手番反転を2回行っても元に戻りません");
}

/*
{
  "責務": {
    "test_features": "特徴の範囲・重複・初期局面の件数を確かめる"
  },
  "処理": [
    "特徴の範囲・重複・初期局面の件数を確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_features() {
    const auto f = collect_features(Position::startpos());
    require(std::set<int>(f.begin(), f.end()).size() == f.size(), "特徴が重複しています");
    require(std::all_of(f.begin(), f.end(), [](int x) { return x >= 0 && x < kFeatureCount; }), "特徴が範囲外です");
    // 初期局面: 玉以外の38枚 x (2視点 + 玉位置に依存しない1) = 114。持駒なし、先手番。
    require(f.size() == 114, "初期局面の特徴数が 114 ではありません");
    const auto white = collect_features(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2P 1"));
    require(std::count(white.begin(), white.end(), kSideFeature) == 1, "後手番の特徴がありません");
    require(white.size() == 3, "玉だけ + 歩2枚(温度計2) + 手番の3特徴のはずです");
}

/*
{
  "責務": {
    "test_network_io": "重みの往復と不正入力を確かめる"
  },
  "処理": [
    "重みの往復と不正入力を確かめる"
  ],
  "引数": {
    "net": "重み"
  },
  "戻り値": []
}
*/
void test_network_io(const Network& net) {
    const Network back = parse_network(serialize(net));
    require(back.feature_weights == net.feature_weights && back.feature_bias == net.feature_bias &&
                back.output_weights == net.output_weights && back.output_bias == net.output_bias && back.qa == net.qa,
            "重みの往復が一致しません");
    bool threw = false;
    try {
        (void)parse_network("{\"format\":\"other\"}");
    } catch (const NnueError&) {
        threw = true;
    }
    require(threw, "不正な format を受け付けました");
    threw = false;
    try {
        std::string bad = serialize(net);
        bad.replace(bad.find("\"qa\":"), 5, "\"zz\":");
        (void)parse_network(bad);
    } catch (const NnueError&) {
        threw = true;
    }
    require(threw, "項目欠落を受け付けました");
}

/*
{
  "責務": {
    "test_search": "探索の基本（詰み・決定性・上限・取消・期限・終局・構成の網羅）を確かめる"
  },
  "処理": [
    "探索の基本（詰み・決定性・上限・取消・期限・終局・構成の網羅）を確かめる"
  ],
  "引数": {
    "ev": "評価器"
  },
  "戻り値": []
}
*/
void test_search(const NnueEvaluator& ev) {
    const std::vector<Position> mate1{Position::from_sfen("8k/9/8P/9/9/9/9/9/K8 b G 1")};
    {
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.max_depth = 4;
        const SearchResult r = s.search(mate1, l);
        require(r.best_move && shogi::move_to_usi(*r.best_move) == "G*1b", "1手詰めを見つけられません");
        require(r.score_cp >= kMateScore - 1000, "詰みの評価値になりません");
        require(r.depth_reached >= 1 && !r.fallback, "完了した深さがありません");
    }
    std::cout << "詰み検出: 成功\n";
    // 決定性（同じ入力・同じノード数で同じ結果）
    {
        SearchLimits l;
        l.max_depth = 4;
        const std::vector<Position> h{Position::startpos()};
        YukiSearch a(ev, YukiOptions{}), b(ev, YukiOptions{});
        const SearchResult ra = a.search(h, l), rb = b.search(h, l);
        require(ra.nodes == rb.nodes && ra.score_cp == rb.score_cp &&
                    shogi::move_to_usi(*ra.best_move) == shogi::move_to_usi(*rb.best_move),
                "探索が決定的ではありません");
        require(ra.depth_reached == 4 && ra.stop == StopReason::Completed, "深さ4が完了しません");
        require(!ra.pv.empty() && shogi::move_to_usi(ra.pv[0]) == shogi::move_to_usi(*ra.best_move),
                "読み筋の先頭が最善手と違います");
    }
    std::cout << "決定性: 成功\n";
    // ノード上限・途中でも合法手
    {
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.node_limit = 300;
        const std::vector<Position> h{Position::startpos()};
        const SearchResult r = s.search(h, l);
        require(r.stop == StopReason::NodeLimit && r.nodes <= 300, "ノード上限で止まりません");
        require(r.best_move && shogi::is_legal_move(h.back(), *r.best_move),
                "上限で止まっても合法手を返す必要があります");
    }
    std::cout << "ノード上限: 成功\n";
    // 取消: 開始前
    {
        YukiSearch s(ev, YukiOptions{});
        std::atomic<bool> cancel{true};
        SearchLimits l;
        l.cancel = &cancel;
        const SearchResult r = s.search({Position::startpos()}, l);
        require(r.stop == StopReason::Cancelled && r.best_move && r.fallback, "開始前の取消で代替手を返しません");
    }
    std::cout << "開始前取消: 成功\n";
    // 取消: 探索中（別スレッド）
    {
        YukiSearch s(ev, YukiOptions{});
        std::atomic<bool> cancel{false};
        SearchLimits l;
        l.cancel = &cancel;
        std::thread t([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            cancel = true;
        });
        const auto t0 = std::chrono::steady_clock::now();
        const SearchResult r = s.search({Position::startpos()}, l);
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        t.join();
        require(r.stop == StopReason::Cancelled && r.best_move, "探索中の取消に応じません");
        require(ms < 400, "取消の遅延が大きすぎます: " + std::to_string(ms));
    }
    std::cout << "探索中取消: 成功\n";
    // hard 期限・anytime 通知
    {
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.hard_ms = 80;
        int notified = 0, last_depth = 0;
        const auto t0 = std::chrono::steady_clock::now();
        const SearchResult r = s.search({Position::startpos()}, l, [&](const IterationInfo& info) {
            ++notified;
            require(info.depth == last_depth + 1, "通知の深さが連続しません");
            last_depth = info.depth;
        });
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        require(r.stop == StopReason::HardDeadline && ms < 300, "hard 期限で止まりません: " + std::to_string(ms));
        require(notified == r.depth_reached && notified >= 1 && r.best_move, "途中結果（anytime）が返りません");
    }
    std::cout << "hard 期限: 成功\n";
    // soft 予算: 次の深さを始めずに止まる
    {
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.soft_ms = 30;
        l.hard_ms = 5000;
        const SearchResult r = s.search({Position::startpos()}, l);
        require(r.stop == StopReason::SoftBudget && r.elapsed_ms < 1000, "soft 予算で止まりません");
    }
    std::cout << "soft 予算: 成功\n";
    // 終局・合法手なし・強制手
    {
        YukiSearch s(ev, YukiOptions{});
        const SearchResult r = s.search({Position::from_sfen("8k/8G/8P/9/9/9/9/9/K8 w - 1")}, SearchLimits{});
        require(r.stop == StopReason::Terminal && !r.best_move, "詰まされた局面は Terminal で手なしのはずです");
    }
    {
        // 低戦力の終盤局面（合法手を返せること）
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.max_depth = 4;
        const SearchResult r = s.search({Position::from_sfen("4k4/9/9/9/9/9/9/4r4/3K1G3 b - 1")}, l);
        require(r.best_move.has_value() && r.depth_reached >= 1, "手があるはず");
    }
    std::cout << "終局: 成功\n";
    // 構成の網羅: 各機能の ON/OFF で合法手を返し、1手詰めを落とさない
    for (int mask = 0; mask < 64; ++mask) {
        YukiOptions o;
        o.pvs = mask & 1;
        o.lmr = mask & 2;
        o.null_move = mask & 4;
        o.futility = mask & 8;
        o.check_extension = mask & 16;
        o.aspiration = mask & 32;
        YukiSearch s(ev, o);
        SearchLimits l;
        l.max_depth = 3;
        const SearchResult r = s.search(mate1, l);
        require(r.best_move && shogi::move_to_usi(*r.best_move) == "G*1b",
                "構成 " + std::to_string(mask) + " で1手詰めを落としました");
        YukiSearch s2(ev, o);
        const SearchResult r2 = s2.search({Position::startpos()}, l);
        require(r2.best_move && shogi::is_legal_move(Position::startpos(), *r2.best_move),
                "構成で非合法手を返しました");
    }
    // 履歴付き: GameJudge の履歴を渡せる
    {
        shogi::GameJudge game;
        game.apply(*shogi::move_from_usi(game.current(), "7g7f"));
        game.apply(*shogi::move_from_usi(game.current(), "3c3d"));
        YukiSearch s(ev, YukiOptions{});
        SearchLimits l;
        l.max_depth = 3;
        const SearchResult r = s.search(game.history(), l);
        require(r.best_move && game.legal_moves().size() > 0 && shogi::is_legal_move(game.current(), *r.best_move),
                "履歴付き探索が合法手を返しません");
    }
}

/*
{
  "責務": {
    "test_tier_and_expert": "時間の帯と Expert の出力・宣言を確かめる"
  },
  "処理": [
    "時間の帯と Expert の出力・宣言を確かめる"
  ],
  "引数": {
    "ev": "評価器"
  },
  "戻り値": []
}
*/
void test_tier_and_expert(const NnueEvaluator& ev) {
    require(tier_for_budget_ms(999) == TimeTier::UltraShort && tier_for_budget_ms(1000) == TimeTier::Normal &&
                tier_for_budget_ms(10000) == TimeTier::Normal && tier_for_budget_ms(10001) == TimeTier::Long,
            "時間の帯の境界が違います");
    require(!options_for_tier(TimeTier::UltraShort).aspiration && options_for_tier(TimeTier::Long).check_extension,
            "帯ごとの構成が違います");
    YukiExpert expert(ev, "test-model", YukiOptions{});
    const ExpertManifest m = expert.manifest();
    require(m.id == "yuki" && m.cancelable && m.anytime && m.supports_history && m.perspective == "side_to_move",
            "Expert の宣言が違います");
    ExpertRequest req;
    req.history = {Position::from_sfen("8k/9/8P/9/9/9/9/9/K8 b G 1")};
    req.limits.max_depth = 4;
    req.limits.hard_ms = 500;
    req.seed = 7;
    const RootEvidence e = expert.run(req);
    require(e.move_usi == "G*1b" && e.score_type == ScoreType::Exact && e.model_version == "test-model" &&
                e.seed == 7 && e.tier == "ultra_short",
            "root evidence が違います");
    const std::string json = to_json(e);
    require(json.find("\"score_type\":\"exact\"") != std::string::npos &&
                json.find("\"move\":\"G*1b\"") != std::string::npos,
            "JSON に項目がありません");
    require(to_json(m).find("\"best_for\"") != std::string::npos, "宣言の JSON に best_for がありません");
    // 全 expert 失敗に相当: 終局局面は手なしで停止理由を返し、例外にしない。
    ExpertRequest dead;
    dead.history = {Position::from_sfen("8k/8G/8P/9/9/9/9/9/K8 w - 1")};
    const RootEvidence d = expert.run(dead);
    require(!d.move && d.stop == StopReason::Terminal, "終局局面で手なしを返しません");
    // 取消済みなら代替手
    std::atomic<bool> cancel{true};
    ExpertRequest c;
    c.history = {Position::startpos()};
    c.limits.cancel = &cancel;
    const RootEvidence ce = expert.run(c);
    require(ce.move && ce.fallback && ce.stop == StopReason::Cancelled, "取消で代替手を返しません");
}

/*
{
  "責務": {
    "test_participant": "競技個体Registryへの登録・ID再現・構成変更でIDが変わること・保存復元を確かめる"
  },
  "処理": [
    "競技個体Registryへの登録・ID再現・構成変更でIDが変わること・保存復元を確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_participant() {
    const YukiOptions base;
    const auto p1 = make_yuki_participant("sha256-abc", base, "nodes=20000");
    const auto p2 = make_yuki_participant("sha256-abc", base, "nodes=20000");
    require(p1.id == p2.id && p1.family == "yuki", "個体IDが再現しません");
    YukiOptions changed = base;
    changed.lmr = false;
    require(make_yuki_participant("sha256-abc", changed, "nodes=20000").id.value != p1.id.value,
            "探索構成の違いが個体IDに反映されません");
    require(make_yuki_participant("sha256-def", base, "nodes=20000").id.value != p1.id.value,
            "重みの違いが個体IDに反映されません");
    require(best::validate_participant(p1).empty(), "個体の検証に失敗しました");
    best::ParticipantRegistry registry;
    registry.register_participant(p1);
    const auto text = best::serialize_registry(registry);
    const auto back = best::deserialize_registry(text);
    require(back.find(p1.id) != nullptr, "保存復元で個体が失われました");
}

} // namespace

/*
{
  "責務": {
    "main": "全試験を実行する"
  },
  "処理": [
    "全試験を実行する"
  ],
  "引数": {},
  "戻り値": {
    "値": "成功は 0"
  }
}
*/
int main() {
    std::cout << std::unitbuf;
    const NnueEvaluator ev(make_seeded_network(16, 255, 20261218, 40));
    test_features();
    std::cout << "特徴: 成功\n";
    test_network_io(make_seeded_network(2, 127, 3, 20));
    test_simd_matches_scalar();
    test_toggle_side(ev);
    test_incremental_matches_refresh(ev);
    std::cout << "探索を開始\n";
    test_search(ev);
    test_tier_and_expert(ev);
    test_participant();
    std::cout << "kadoka_yuki_test: すべて成功\n";
    return 0;
}
