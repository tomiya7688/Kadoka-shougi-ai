#include "kadoka/seismic/seismic_radar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::seismic::analyze_seismic;
using kadoka::seismic::CandidateEffect;
using kadoka::seismic::choose_candidate;
using kadoka::seismic::fixed_probe_set;
using kadoka::seismic::ProbeKind;
using kadoka::seismic::score_candidates;
using kadoka::seismic::SeismicAnalysis;
using kadoka::seismic::SeismicParams;
using kadoka::seismic::StructuralEdge;
using kadoka::seismic::StructuralFeatureType;
using kadoka::seismic::StructuralGraph;
using kadoka::seismic::StructuralNode;
using kadoka::seismic::summarize_telemetry;
using kadoka::seismic::TurnSeismicCache;

int g_failures = 0;

/* {
  "責務": "[consume: 戻り値を捨てることを明示する検査補助（[[nodiscard]] の警告を避ける）]",
  "処理": "[1: 引数を受け取って何もしない]",
  "引数": "[value: 捨てる値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
template <typename T> void consume(const T& value) {
    static_cast<void>(value);
}

/* {
  "責務": "[check: 条件が偽なら失敗を数えて表示する検査補助]",
  "処理": "[1: 条件が真なら何もしない] [2: 偽なら失敗数を増やし、ラベルを表示する]",
  "引数": "[condition: 検査する条件] [label: 検査の名前]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更し、標準出力へ表示する]",
  "エラー": "[なし]"
} */
void check(bool condition, const std::string& label) {
    if (!condition) {
        ++g_failures;
        std::cout << "FAIL: " << label << "\n";
    }
}

/* {
  "責務": "[near: 2つの実数が許容誤差内で等しいかを返す検査補助]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[a: 比較する値] [b: 比較する値] [tolerance: 許容誤差]",
  "戻り値": "[ok: 許容誤差内なら真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "[expect_throw: 処理が指定の例外を投げることを検査する補助]",
  "処理": "[1: 処理を実行する] [2: 指定の例外型が投げられたら成功と数える] [3: 投げられなければ失敗と数える]",
  "引数": "[label: 検査の名前] [action: 実行する処理]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更し、標準出力へ表示する]",
  "エラー": "[なし]"
} */
template <typename E> void expect_throw(const std::string& label, const std::function<void()>& action) {
    try {
        action();
    } catch (const E&) {
        return;
    } catch (const std::exception& error) {
        check(false, label + " (別の例外: " + error.what() + ")");
        return;
    }
    check(false, label + " (例外が投げられなかった)");
}

/* {
  "責務": "[make_chain: 支え→依存の3節点の直線グラフを作る（安定度は引数の値、結合は全て1）]",
  "処理": "[1: 節点 1・2・3 を升 40・41・42 に置く] [2: 1→2、2→3 の辺を結合 1 で作る]",
  "引数": "[stability_a: 節点1の安定度] [stability_b: 節点2の安定度] [stability_c: 節点3の安定度]",
  "戻り値": "[graph: 直線グラフ]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
StructuralGraph make_chain(double stability_a, double stability_b, double stability_c) {
    StructuralGraph graph;
    graph.nodes = {
        StructuralNode{1, StructuralFeatureType::Defender, 40, stability_a},
        StructuralNode{2, StructuralFeatureType::PinSupport, 41, stability_b},
        StructuralNode{3, StructuralFeatureType::KingZoneCover, 42, stability_c},
    };
    graph.edges = {StructuralEdge{1, 2, 1.0}, StructuralEdge{2, 3, 1.0}};
    return graph;
}

/* {
  "責務": "[test_probe_set: 固定 ProbeSet の順序・件数・範囲外の検査]",
  "処理": "[1: 件数 1 から 4 の先頭の順序を検査する] [2: 0 と 5 は invalid_argument]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_probe_set() {
    const auto one = fixed_probe_set(1);
    check(one.size() == 1 && one[0] == ProbeKind::ControlPressure, "probe 1件は ControlPressure");
    const auto four = fixed_probe_set(4);
    check(four.size() == 4 && four[3] == ProbeKind::LineOpenClose, "probe 4件の末尾は LineOpenClose");
    expect_throw<std::invalid_argument>("probe 0件は invalid_argument", [] { consume(fixed_probe_set(0)); });
    expect_throw<std::invalid_argument>("probe 5件は invalid_argument", [] { consume(fixed_probe_set(5)); });
}

/* {
  "責務": "[test_isolated_and_strong_ground: 支えの無い節点の局所損傷と、安定度1の地盤が揺れないことを検査する]",
  "処理": "[1: 安定度0の単独節点の局所損傷は magnitude、伝播は0、増幅率は1] [2: 安定度1の節点は全て0]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_isolated_and_strong_ground() {
    StructuralGraph fragile;
    fragile.nodes = {StructuralNode{7, StructuralFeatureType::Attacker, 4, 0.0}};
    const SeismicAnalysis a = analyze_seismic(fragile, SeismicParams{});
    check(a.map.nodes.size() == 1, "単独節点は1件");
    check(near(a.map.nodes[0].result.local_damage, 0.5), "安定度0の局所損傷は 0.5");
    check(near(a.map.nodes[0].result.propagated_damage, 0.0), "支えが無ければ伝播は 0");
    check(near(a.map.nodes[0].result.amplification, 1.0), "伝播が無ければ増幅率は 1");
    check(near(a.map.nodes[0].stability_reserve, 0.5), "震度 0.5 の StabilityReserve は 0.5");

    StructuralGraph strong = make_chain(1.0, 1.0, 1.0);
    const SeismicAnalysis b = analyze_seismic(strong, SeismicParams{});
    bool all_zero = true;
    for (const auto& node : b.map.nodes) {
        all_zero = all_zero && near(node.intensity, 0.0) && near(node.stability_reserve, 1.0);
    }
    check(all_zero, "安定度1の地盤は震度 0・StabilityReserve 1");
    check(b.fault_lines.empty(), "安定な地盤に断層線は無い");
}

/* {
  "責務": "[test_chain_propagation: 直線グラフで、向きごとの伝播と深さ上限・SeismicIntensity の平均を検査する]",
  "処理": "[1: 支えの節点 1 に摂動すると、Forward の2種類が 2 と 3 へ伝わる（震度 1.25）] [2: 深さ1では 3 に届かない（震度 0.875）] [3: 依存先の節点 3 は Backward の摂動で 1・2 へ伝わる] [4: 同じ入力は同じ結果になる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_chain_propagation() {
    const StructuralGraph graph = make_chain(0.0, 0.0, 0.0);
    const SeismicAnalysis a = analyze_seismic(graph, SeismicParams{});
    // ControlPressure(両向き) 1.5 + DefenderRemoval(順方向) 1.5 + AttackerAddition(逆向き) 0.5 + LineOpenClose(両向き) 1.5 の平均
    // 節点1の probe 別の崩壊量: Control 1.5・Defender 1.5・Attacker 0.5（支えが無い）・LineOpen 1.5
    check(near(a.map.nodes[0].intensity, 1.25), "節点1の震度は 1.25");
    // 伝播の平均は (1 + 1 + 0 + 1) / 4、増幅率の平均は (3 + 3 + 1 + 3) / 4
    check(near(a.map.nodes[0].result.propagated_damage, 0.75), "節点1の伝播の平均は 0.75");
    check(near(a.map.nodes[0].result.amplification, 2.5), "節点1の増幅率の平均は 2.5");
    check(a.map.nodes[0].result.propagation_depth == 2, "節点1の伝播の深さは 2");
    check(a.map.nodes[0].result.propagation_breadth == 2, "節点1の広がりは 2");

    SeismicParams shallow;
    shallow.propagation_depth = 1;
    const SeismicAnalysis b = analyze_seismic(graph, shallow);
    check(near(b.map.nodes[0].intensity, 0.875), "深さ1では節点1の震度は 0.875");
    check(b.map.nodes[0].result.propagation_depth == 1, "深さ1の伝播の深さは 1");

    // 依存先の節点3: Control 1.5・Defender 0.5（依存先が無い）・Attacker 1.5・LineOpen 1.5（逆向きに1・2へ伝わる）
    check(near(a.map.nodes[2].intensity, 1.25), "節点3の震度は probe の平均 1.25");

    const SeismicAnalysis again = analyze_seismic(graph, SeismicParams{});
    bool same = again.map.nodes.size() == a.map.nodes.size();
    for (std::size_t i = 0; same && i < a.map.nodes.size(); ++i) {
        same = near(a.map.nodes[i].intensity, again.map.nodes[i].intensity, 0.0);
    }
    check(same, "同じ入力は同じ震度になる");
}

/* {
  "責務": "[test_fault_lines_and_map: 断層線の経路・降順・上限と、SeismicMap の升の並びと上限を検査する]",
  "処理": "[1: 3節点の全経路（長さ3の経路を含む）が列挙される] [2: 断層線の経路の平均スコアは節点の震度の平均と一致する] [3: 経路は降順、上限 fault_lines_max で切られる] [4: 升は震度の降順で、important_squares で切られる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_fault_lines_and_map() {
    const StructuralGraph graph = make_chain(0.0, 0.0, 0.0);
    const SeismicAnalysis a = analyze_seismic(graph, SeismicParams{});
    const auto& intensity = a.map.nodes;

    bool found_full = false;
    for (const auto& line : a.fault_lines) {
        if (line.path == std::vector<std::uint32_t>{1, 2, 3}) {
            found_full = true;
            const double mean = (intensity[0].intensity + intensity[1].intensity + intensity[2].intensity) / 3.0;
            check(near(line.score, mean), "長さ3の断層線のスコアは平均");
        }
        check(line.path.size() >= 2, "断層線は2節点以上");
    }
    check(found_full, "長さ3の断層線が列挙される");
    for (std::size_t i = 1; i < a.fault_lines.size(); ++i) {
        check(a.fault_lines[i - 1].score >= a.fault_lines[i].score, "断層線はスコアの降順");
    }

    SeismicParams limited;
    limited.fault_lines_max = 1;
    limited.important_squares = 1;
    const SeismicAnalysis b = analyze_seismic(graph, limited);
    check(b.fault_lines.size() == 1, "fault_lines_max で上限が効く");
    check(b.map.squares.size() == 1, "important_squares で上限が効く");

    // 升は震度の降順。節点1の升 40 が最も脆い（安定度が最も低い）
    StructuralGraph mixed;
    mixed.nodes = {StructuralNode{1, StructuralFeatureType::Defender, 40, 0.0},
                   StructuralNode{2, StructuralFeatureType::Defender, 41, 0.9}};
    const SeismicAnalysis c = analyze_seismic(mixed, SeismicParams{});
    check(c.map.squares.size() == 2, "升は節点の数だけ");
    check(c.map.squares[0].square == 40, "最も震度の高い升が先頭");
    check(c.map.squares[0].intensity >= c.map.squares[1].intensity, "升は震度の降順");
}

/* {
  "責務": "[test_candidates: 根の候補の攻め・守りの利得、震源、基礎評価の下限と選択を検査する]",
  "処理": "[1: 揺さぶる候補は震源を持つ] [2: 刺激の無い候補は利得0で震源なし] [3: 補強は min(補強量, 1 - 安定度) * 震度 で求める] [4: 下限未満の候補は選ばれない] [5: 同点は先の候補] [6: 不正な入力は例外]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_candidates() {
    const StructuralGraph graph = make_chain(0.0, 0.5, 1.0);
    const SeismicAnalysis a = analyze_seismic(graph, SeismicParams{});
    const double intensity_b = a.map.nodes[1].intensity;

    std::vector<CandidateEffect> candidates(3);
    candidates[0] = CandidateEffect{0, {1}, {}, 0.0, 0.0};
    candidates[1] = CandidateEffect{1, {}, {2}, 0.5, 0.0};
    candidates[2] = CandidateEffect{2, {}, {}, 0.0, 0.0};
    const auto scores = score_candidates(a, candidates, SeismicParams{});
    check(scores.size() == 3, "候補の件数は入力と一致");
    check(scores[0].epicenter.has_value() && *scores[0].epicenter == 1, "揺さぶった節点1が震源");
    check(scores[0].attack_seismic_gain >= a.map.nodes[0].intensity - 1e-12, "攻めの利得は震度以上");
    check(!scores[2].epicenter.has_value() && near(scores[2].attack_seismic_gain, 0.0), "刺激の無い候補は震源なし");
    // 節点2の安定度 0.5 → 補強できる量は 0.5（補強量 0.5 と同じ）
    check(near(scores[1].reinforcement_gain, std::min(0.5, 1.0 - 0.5) * intensity_b), "補強の利得の式");

    // 安定度1の節点の補強は利得0（補強の余地が無い）
    std::vector<CandidateEffect> strong_reinforce{CandidateEffect{0, {}, {3}, 1.0, 0.0}};
    const auto strong = score_candidates(a, strong_reinforce, SeismicParams{});
    check(near(strong[0].reinforcement_gain, 0.0), "安定度1の節点の補強は利得0");

    // 下限未満の候補は、スコアが大きくても選ばれない
    SeismicParams weighted;
    weighted.alpha = 10.0;
    std::vector<CandidateEffect> floor_case{CandidateEffect{0, {1}, {}, 0.0, -0.9},
                                            CandidateEffect{1, {}, {}, 0.0, 0.0}};
    const auto floored = score_candidates(a, floor_case, weighted);
    check(!floored[0].above_floor && floored[1].above_floor, "基礎評価 -0.9 は下限 -0.5 未満");
    const auto chosen = choose_candidate(floored);
    check(chosen.has_value() && *chosen == 1, "下限未満の候補は選ばれない");

    // 同点は先の候補を選ぶ
    std::vector<CandidateEffect> tie{CandidateEffect{0, {}, {}, 0.0, 0.5}, CandidateEffect{1, {}, {}, 0.0, 0.5}};
    const auto tied = choose_candidate(score_candidates(a, tie, SeismicParams{}));
    check(tied.has_value() && *tied == 0, "同点は先の候補");

    // 下限を満たす候補が無ければ nothing
    std::vector<CandidateEffect> none{CandidateEffect{0, {}, {}, 0.0, -0.9}};
    check(!choose_candidate(score_candidates(a, none, SeismicParams{})).has_value(),
          "下限を満たす候補が無ければ nothing");

    expect_throw<std::out_of_range>("未知の節点の刺激は out_of_range", [&] {
        std::vector<CandidateEffect> bad{CandidateEffect{0, {99}, {}, 0.0, 0.0}};
        consume(score_candidates(a, bad, SeismicParams{}));
    });
    expect_throw<std::invalid_argument>("補強量 1.5 は invalid_argument", [&] {
        std::vector<CandidateEffect> bad{CandidateEffect{0, {}, {1}, 1.5, 0.0}};
        consume(score_candidates(a, bad, SeismicParams{}));
    });
    expect_throw<std::invalid_argument>("候補が root_top_n を超えると invalid_argument", [&] {
        std::vector<CandidateEffect> many(9);
        consume(score_candidates(a, many, SeismicParams{}));
    });
}

/* {
  "責務": "[test_invalid_inputs: 不正な構造グラフと調整値が invalid_argument になることを検査する]",
  "処理": "[1: 識別子の重複・辺の端点の欠落・自己ループ・範囲外の安定度・升の番号・結合・節点数超過を検査する] [2: 調整値の範囲外を検査する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_invalid_inputs() {
    StructuralGraph duplicate;
    duplicate.nodes = {StructuralNode{1, StructuralFeatureType::Defender, 0, 0.5},
                       StructuralNode{1, StructuralFeatureType::Attacker, 1, 0.5}};
    expect_throw<std::invalid_argument>("識別子の重複", [&] { consume(analyze_seismic(duplicate, SeismicParams{})); });

    StructuralGraph dangling = make_chain(0.5, 0.5, 0.5);
    dangling.edges.push_back(StructuralEdge{1, 9, 0.5});
    expect_throw<std::invalid_argument>("未知の端点", [&] { consume(analyze_seismic(dangling, SeismicParams{})); });

    StructuralGraph loop = make_chain(0.5, 0.5, 0.5);
    loop.edges = {StructuralEdge{2, 2, 0.5}};
    expect_throw<std::invalid_argument>("自己ループ", [&] { consume(analyze_seismic(loop, SeismicParams{})); });

    StructuralGraph bad_stability = make_chain(1.5, 0.5, 0.5);
    expect_throw<std::invalid_argument>("安定度 1.5",
                                        [&] { consume(analyze_seismic(bad_stability, SeismicParams{})); });

    StructuralGraph bad_square = make_chain(0.5, 0.5, 0.5);
    bad_square.nodes[0].square = 81;
    expect_throw<std::invalid_argument>("升の番号 81", [&] { consume(analyze_seismic(bad_square, SeismicParams{})); });

    StructuralGraph bad_coupling = make_chain(0.5, 0.5, 0.5);
    bad_coupling.edges[0].coupling = std::nan("");
    expect_throw<std::invalid_argument>("結合が NaN", [&] { consume(analyze_seismic(bad_coupling, SeismicParams{})); });

    StructuralGraph too_many;
    for (std::uint32_t i = 0; i < 257; ++i) {
        too_many.nodes.push_back(StructuralNode{i, StructuralFeatureType::SquareControl, 0, 0.5});
    }
    expect_throw<std::invalid_argument>("節点が 257 件", [&] { consume(analyze_seismic(too_many, SeismicParams{})); });

    SeismicParams deep;
    deep.propagation_depth = 4;
    expect_throw<std::invalid_argument>("伝播の深さ 4", [&] { consume(analyze_seismic(make_chain(0, 0, 0), deep)); });

    SeismicParams many_probes;
    many_probes.probes_per_square = 5;
    expect_throw<std::invalid_argument>("probe 5件",
                                        [&] { consume(analyze_seismic(make_chain(0, 0, 0), many_probes)); });

    SeismicParams wide_root;
    wide_root.root_top_n = 9;
    expect_throw<std::invalid_argument>("root_top_n 9",
                                        [&] { consume(analyze_seismic(make_chain(0, 0, 0), wide_root)); });
}

/* {
  "責務": "[test_telemetry: telemetry の要約（深さ・広がり・増幅率・震度の最大）を検証する]",
  "処理": "[1: 安定度1の地盤は全て0になることを確かめる] [2: 安定度0の直線グラフは節点数と深さの上限（3）の範囲に収まることを確かめる] [3: 空のグラフは全て0になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[なし]"
} */
void test_telemetry() {
    const auto solid = summarize_telemetry(analyze_seismic(make_chain(1, 1, 1), SeismicParams{}));
    check(solid.node_count == 3 && solid.max_propagation_depth == 0 && solid.max_propagation_breadth == 0,
          "安定度1の地盤は伝播が0");
    check(near(solid.max_amplification, 0.0) && near(solid.max_intensity, 0.0), "安定度1の地盤は増幅率と震度が0");

    const auto weak = summarize_telemetry(analyze_seismic(make_chain(0, 0, 0), SeismicParams{}));
    check(weak.node_count == 3 && weak.max_propagation_depth >= 1 && weak.max_propagation_depth <= 3,
          "安定度0の直線は深さが1以上3以下");
    check(weak.max_propagation_breadth >= 1 && weak.max_propagation_breadth <= 3, "安定度0の直線は広がりが1以上3以下");
    check(weak.max_intensity > 0.0 && weak.max_amplification >= 1.0, "安定度0の直線は震度と増幅率が正");

    const auto empty = summarize_telemetry(analyze_seismic(StructuralGraph{}, SeismicParams{}));
    check(empty.node_count == 0 && empty.fault_line_count == 0 && empty.max_intensity == 0.0, "空のグラフは全て0");
}

/* {
  "責務": "[test_turn_cache: TurnSeismicCache が同じ手の中で解析を1回だけ作り、調整値・手の変更で作り直し、失敗時に内容を壊さないことを検証する]",
  "処理": "[1: 同じ手と調整値で2回呼び、実行回数が1のままで同じ参照を返すことを確かめる] [2: 手の識別子を変えると作り直すことを確かめる] [3: 調整値を変えると作り直すことを確かめる] [4: clear の後は作り直すことを確かめる] [5: 不正な入力の失敗では保持している解析が残ることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を変更する]",
  "エラー": "[不正な入力は invalid_argument として検査する]"
} */
void test_turn_cache() {
    TurnSeismicCache cache;
    const StructuralGraph graph = make_chain(0, 0.5, 1);
    const SeismicParams params;

    const SeismicAnalysis& first = cache.analysis_for(7, graph, params);
    const SeismicAnalysis* first_address = &first;
    check(cache.compute_count() == 1, "初回は解析を1回作る");
    const SeismicAnalysis& second = cache.analysis_for(7, graph, params);
    check(cache.compute_count() == 1 && &second == first_address, "同じ手と調整値では再計算しない");

    consume(cache.analysis_for(8, graph, params));
    check(cache.compute_count() == 2, "手の識別子が変わると作り直す");

    SeismicParams changed = params;
    changed.alpha = 2.0;
    consume(cache.analysis_for(8, graph, changed));
    check(cache.compute_count() == 3, "調整値が変わると作り直す");

    cache.clear();
    consume(cache.analysis_for(8, graph, changed));
    check(cache.compute_count() == 4, "clear の後は作り直す");

    const StructuralGraph bad = make_chain(1.5, 0.5, 0.5);
    expect_throw<std::invalid_argument>("不正な入力は例外", [&] { consume(cache.analysis_for(9, bad, changed)); });
    check(cache.compute_count() == 4, "失敗した時は実行回数を増やさない");
    consume(cache.analysis_for(8, graph, changed));
    check(cache.compute_count() == 4, "失敗の後も保持している解析が残る");
}

} // namespace

int main() {
    test_probe_set();
    test_isolated_and_strong_ground();
    test_chain_propagation();
    test_fault_lines_and_map();
    test_candidates();
    test_invalid_inputs();
    test_telemetry();
    test_turn_cache();
    if (g_failures != 0) {
        std::cout << "seismic_radar_test: 失敗 " << g_failures << " 件\n";
        return 1;
    }
    std::cout << "seismic_radar_test: 成功\n";
    return 0;
}
