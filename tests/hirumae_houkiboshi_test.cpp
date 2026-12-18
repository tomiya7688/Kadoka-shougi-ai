// 真昼のほうき星（#308）の C++ 推論部品の単体テスト。
// 特徴量と確率が Python の出力（fixture）と一致すること、危険度指標、方針の選択、着手の選択、不正入力を検証する。

#include "kadoka/hirumae/distribution_value.hpp"
#include "kadoka/hirumae/risk_search.hpp"
#include "kadoka/hirumae/risk_selector.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/json/json_document.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "失敗: " << message << '\n';
    }
}

bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

std::string read_file(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("fixture を開けません: " + path);
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// fixture の数値の配列を取り出す。
std::vector<double> numbers(const kadoka::shogi::json::Node& node) {
    std::vector<double> out;
    for (const auto& item : node.values) {
        out.push_back(std::strtod(item.text.c_str(), nullptr));
    }
    return out;
}

void test_features_and_probs_match_python_fixture() {
    const auto fixture = kadoka::shogi::json::parse(read_file(HIRUMAE_FIXTURE_DIR "/features_pst_game0.json"));
    const auto model = kadoka::hirumae::DistValueModel::from_checkpoint_text(read_file(HIRUMAE_CHECKPOINT_PATH));
    expect(model.model_version() == "distvalue-linear-v1-e2b60970e61f", "model_version が一致しない");

    const auto& moves = fixture.find("moves")->values;
    const auto& features = fixture.find("features")->values;
    const auto& probs = fixture.find("probs")->values;
    const auto start_ply =
        static_cast<std::size_t>(std::strtoull(fixture.find("start_ply")->text.c_str(), nullptr, 10));
    expect(start_ply + features.size() == moves.size() + 1, "fixture の手数と特徴量の数が合わない");

    // 特徴量は start_ply 手目（定跡の後）から比べる。それより前は手順を進めるだけ。
    auto position = kadoka::shogi::Position::startpos();
    double max_feature_diff = 0.0;
    double max_prob_diff = 0.0;
    for (std::size_t ply = 0; ply <= moves.size(); ++ply) {
        if (ply < start_ply || ply - start_ply >= features.size()) {
            if (ply < moves.size()) {
                const auto move = kadoka::shogi::move_from_usi(position, moves[ply].text);
                expect(move.has_value(), "fixture の手が合法でない: " + moves[ply].text);
                if (!move) {
                    return;
                }
                position = position.after_move(*move);
            }
            continue;
        }
        const std::size_t row = ply - start_ply;
        const auto actual = kadoka::hirumae::state_features(position);
        const auto expected = numbers(features[row]);
        expect(actual.size() == expected.size(), "特徴量の次元が Python と一致しない");
        for (std::size_t j = 0; j < actual.size() && j < expected.size(); ++j) {
            if (std::fabs(actual[j] - expected[j]) > 1e-9 && max_feature_diff == 0.0) {
                std::cerr << "最初の不一致: 手数 " << ply << " 次元 " << j << " C++ " << actual[j] << " Python "
                          << expected[j] << '\n';
            }
            max_feature_diff = std::max(max_feature_diff, std::fabs(actual[j] - expected[j]));
        }
        const auto predicted = model.predict_probs(position);
        const auto expected_probs = numbers(probs[row]);
        for (std::size_t k = 0; k < predicted.size() && k < expected_probs.size(); ++k) {
            max_prob_diff = std::max(max_prob_diff, std::fabs(predicted[k] - expected_probs[k]));
        }
        if (ply < moves.size()) {
            const auto move = kadoka::shogi::move_from_usi(position, moves[ply].text);
            expect(move.has_value(), "fixture の手が合法でない: " + moves[ply].text);
            if (!move) {
                return;
            }
            position = position.after_move(*move);
        }
    }
    expect(max_feature_diff < 1e-9, "特徴量が Python と一致しない（最大差 " + std::to_string(max_feature_diff) + "）");
    expect(max_prob_diff < 1e-9, "確率が Python と一致しない（最大差 " + std::to_string(max_prob_diff) + "）");
}

void test_features_start_position() {
    const auto f = kadoka::hirumae::state_features(kadoka::shogi::Position::startpos());
    expect(f.size() == kadoka::hirumae::kFeatureDim, "次元が 34 でない");
    // 手番側の歩は 9 枚、成り駒は 0。手数は開始局面で 0、駒得と玉安全の差は 0（両軍対称）、定数項は 1。
    expect(near(f[0], 9.0), "開始局面の歩の数");
    expect(near(f[kadoka::hirumae::kFeatureDim - 4], 0.0), "開始局面の手数は 0");
    expect(near(f[kadoka::hirumae::kFeatureDim - 3], 0.0), "開始局面の駒得は 0");
    expect(near(f[kadoka::hirumae::kFeatureDim - 2], 0.0), "開始局面の玉安全の差は 0");
    expect(near(f[kadoka::hirumae::kFeatureDim - 1], 1.0), "定数項は 1");
}

void test_support_points() {
    const auto points = kadoka::hirumae::support_points();
    expect(near(points.front(), -1.0) && near(points.back(), 1.0), "支持点の端が -1 と 1 でない");
    expect(near(points[4], 0.0), "支持点の中央が 0 でない");
}

void test_metrics() {
    using kadoka::hirumae::compute_metrics;
    // 1 点に集中（確率 1 で +1）: 期待値 1、勝ち 1、分散 0、CVaR 1
    const std::array<double, 9> sure_win{0, 0, 0, 0, 0, 0, 0, 0, 1};
    const auto win = compute_metrics(sure_win);
    expect(near(win.expected_value, 1.0) && near(win.win_probability, 1.0) && near(win.variance, 0.0) &&
               near(win.cvar, 1.0),
           "確実な勝ちの指標が一致しない");
    // 下側 10% の平均: 最下点（-1）に 0.05、0 に 0.95 → CVaR = (0.05 × -1) / 0.1 = -0.5
    const std::array<double, 9> tail{0.05, 0, 0, 0, 0.95, 0, 0, 0, 0};
    const auto t = compute_metrics(tail);
    expect(near(t.cvar, -0.5), "CVaR が -0.5 でない（" + std::to_string(t.cvar) + "）");
    expect(near(t.tail_risk, 0.05), "-0.5 未満の確率が一致しない");
    expect(near(t.downside_probability, 0.05), "0 未満の確率が一致しない");
    expect(near(t.comeback_probability, 0.0), "0 を超える確率が一致しない");
}

void test_policy_selection() {
    using kadoka::hirumae::GameContext;
    using kadoka::hirumae::select_policy_name;
    GameContext c;
    c.advantage = 0.0;
    c.remaining_ms = 60000;
    expect(select_policy_name(c) == "ev", "互角は ev");
    c.advantage = 0.3;
    expect(select_policy_name(c) == "safe", "優勢（0.25 以上）は safe");
    c.advantage = -0.3;
    expect(select_policy_name(c) == "upside", "劣勢（-0.25 以下）は upside");
    c.remaining_ms = 500;
    expect(select_policy_name(c) == "ev", "残り 1 秒未満は ev");
    c.remaining_ms = 60000;
    c.ev_only = true;
    expect(select_policy_name(c) == "ev", "ev_only は ev");
    c.ev_only = false;
    c.advantage = 1.5;
    bool threw = false;
    try {
        select_policy_name(c);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "advantage が範囲外なら拒否する");
    threw = false;
    try {
        kadoka::hirumae::get_policy("unknown");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "未定義の方針は拒否する");
}

kadoka::hirumae::Candidate make_candidate(const std::array<double, 9>& probs,
                                          kadoka::hirumae::ProvenResult proven = kadoka::hirumae::ProvenResult::None) {
    kadoka::hirumae::Candidate c;
    c.move = kadoka::shogi::Move{};
    c.probs = probs;
    c.proven = proven;
    return c;
}

void test_root_selection() {
    using kadoka::hirumae::GameContext;
    using kadoka::hirumae::ProvenResult;
    using kadoka::hirumae::select_root_move;
    GameContext context;
    context.advantage = 0.0;
    context.remaining_ms = 60000;

    // 期待値の高い候補を ev は選ぶ
    const std::array<double, 9> low{0, 0, 0, 0, 1, 0, 0, 0, 0};
    const std::array<double, 9> high{0, 0, 0, 0, 0, 0, 0, 0, 1};
    const auto ev = select_root_move({make_candidate(low), make_candidate(high)}, context, std::string("ev"));
    expect(ev.index == 1 && ev.policy == "ev", "ev は期待値の高い候補を選ぶ");

    // 証明された勝ちは点数より優先する
    const auto forced =
        select_root_move({make_candidate(high), make_candidate(low, ProvenResult::Win)}, context, std::nullopt);
    expect(forced.index == 1 && forced.policy == "forced", "証明済みの勝ちを優先する");

    // 証明された負けは除く
    const auto skip =
        select_root_move({make_candidate(high, ProvenResult::Loss), make_candidate(low)}, context, std::string("ev"));
    expect(skip.index == 1, "証明済みの負けを除く");

    // 全部負けなら先頭
    const auto all_loss = select_root_move(
        {make_candidate(high, ProvenResult::Loss), make_candidate(low, ProvenResult::Loss)}, context, std::nullopt);
    expect(all_loss.index == 0 && all_loss.policy == "forced", "全候補が負けなら先頭");

    // 同点は先頭を選ぶ
    const auto tie = select_root_move({make_candidate(low), make_candidate(low)}, context, std::string("ev"));
    expect(tie.index == 0, "同点は先頭");

    // safe は下側の裾が重い候補を避け、期待値が少し低くても安定した候補を選ぶ
    const std::array<double, 9> steady{0, 0, 0, 0, 0, 0, 0, 1, 0};    // 常に +0.25
    const std::array<double, 9> risky{0.1, 0, 0, 0, 0, 0, 0, 0, 0.9}; // 大崩れ 10%、大勝 90%
    const auto safe = select_root_move({make_candidate(risky), make_candidate(steady)}, context, std::string("safe"));
    expect(safe.index == 1, "safe は下側の裾が重い候補を避ける");

    // 空の候補と未定義の方針は拒否
    bool threw = false;
    try {
        select_root_move({}, context, std::nullopt);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "候補が空なら拒否する");
}

void test_checkpoint_errors() {
    bool threw = false;
    try {
        static_cast<void>(kadoka::hirumae::DistValueModel::from_checkpoint_text("[]"));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "オブジェクトでない JSON は拒否する");

    threw = false;
    try {
        kadoka::hirumae::DistValueModel::from_checkpoint_text(
            R"({"feature_dim": 3, "mean": [0], "scale": [1], "w_cat": [0], "b_cat": [0], "model_version": "x"})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "次元が違うチェックポイントは拒否する");

    // 校正が恒等写像でない場合は、本エンジンでは扱わないので拒否する（#308）
    const auto text = read_file(HIRUMAE_CHECKPOINT_PATH);
    const std::string key = "\"slope\": 1.0";
    const auto pos = text.find(key);
    threw = false;
    if (pos == std::string::npos) {
        expect(false, "チェックポイントに platt の傾き（恒等写像の 1.0）が見つからない");
    } else {
        std::string altered = text;
        altered.replace(pos, key.size(), "\"slope\": 2.0");
        try {
            kadoka::hirumae::DistValueModel::from_checkpoint_text(altered);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        expect(threw, "校正が恒等写像でないチェックポイントは拒否する");
    }
}

} // namespace

// {
//   責務: [test_material_feature_in_hand: 持ち駒の歩 1 枚の差を、駒得の特徴量（÷ 1000）として検査する（#308）],
//   処理: [1: 先手が持ち駒の歩を 1 枚持つ局面を作る] [2: 駒得の特徴量が 100 ÷ 1000 = 0.1 になることを確かめる] [3: 玉安全の差は 0 のままにする],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は失敗件数を増やす],
//   エラー: [なし]
// }
void test_material_feature_in_hand() {
    const auto position = kadoka::shogi::Position::from_sfen(
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1");
    const auto f = kadoka::hirumae::state_features(position);
    expect(near(f[kadoka::hirumae::kFeatureDim - 3], 0.1), "持ち駒の歩 1 枚の駒得は 0.1（100 ÷ 1000）");
    expect(near(f[kadoka::hirumae::kFeatureDim - 2], 0.0), "玉安全の差は 0");
}

// {
//   責務: [test_depth2_matches_full_minimax: 深さ 2 の αβ が、全探索の根の選択と一致し、打ち切った候補の点数が全探索より小さくならないことを検査する（#308）],
//   処理: [1: 学習済みモデルを読む] [2: 開始局面と持ち駒のある局面で、方針 ev と safe について αβ の候補を作る] [3: 全探索で各根の手の最小の点数を求める]
//   [4: 最良の根の位置が一致し、αβ の点数が全探索の点数以上であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は失敗件数を増やす],
//   エラー: [fixture が読めない時は例外を送出する]
// }
void test_depth2_matches_full_minimax() {
    const auto model = kadoka::hirumae::DistValueModel::from_checkpoint_text(read_file(HIRUMAE_CHECKPOINT_PATH));
    const std::vector<std::string> sfens{
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1",
    };
    for (const std::string policy : {"ev", "safe"}) {
        for (const auto& sfen : sfens) {
            const auto position = kadoka::shogi::Position::from_sfen(sfen);
            kadoka::hirumae::SearchStats stats{};
            const auto candidates = kadoka::hirumae::search_depth2(position, model, policy, 1000, &stats);
            const auto moves = kadoka::shogi::generate_legal_moves(position);
            expect(candidates.size() == moves.size(), "候補の数が合法手の数と一致しない");
            const auto rule = kadoka::hirumae::get_policy(policy);
            std::vector<double> full(moves.size(), 0.0);
            std::vector<double> searched(moves.size(), 0.0);
            for (std::size_t i = 0; i < moves.size(); ++i) {
                const auto child = position.after_move(moves[i]);
                const auto replies = kadoka::shogi::generate_legal_moves(child);
                double minimum = std::numeric_limits<double>::infinity();
                for (const auto& reply : replies) {
                    const auto grandchild = child.after_move(reply);
                    double score = 0.0;
                    if (kadoka::shogi::generate_legal_moves(grandchild).empty()) {
                        score = -std::numeric_limits<double>::infinity();
                    } else {
                        score = kadoka::hirumae::score_metrics(
                            kadoka::hirumae::compute_metrics(model.predict_probs(grandchild)), rule);
                    }
                    minimum = std::min(minimum, score);
                }
                full[i] = replies.empty() ? std::numeric_limits<double>::infinity() : minimum;
                const auto& c = candidates[i];
                searched[i] = c.proven == kadoka::hirumae::ProvenResult::Win
                                  ? std::numeric_limits<double>::infinity()
                              : c.proven == kadoka::hirumae::ProvenResult::Loss
                                  ? -std::numeric_limits<double>::infinity()
                                  : kadoka::hirumae::score_metrics(kadoka::hirumae::compute_metrics(c.probs), rule);
                expect(searched[i] >= full[i] - 1e-9, "αβ の点数が全探索より小さい（policy " + std::string(policy) + "）");
            }
            const auto best_full = std::max_element(full.begin(), full.end()) - full.begin();
            const auto best_searched = std::max_element(searched.begin(), searched.end()) - searched.begin();
            expect(best_full == best_searched, "αβ と全探索の根の選択が一致しない（policy " + std::string(policy) + "）");
            expect(stats.leaves > 0, "葉が 1 つも評価されていない");
        }
    }
}

// {
//   責務: [full_depth_value: 局面の値を、αβ を使わない全探索で求める（深さ 3 の検査の基準）],
//   処理: [1: 手番に合法手が無ければ詰み（根の手番は -∞、相手の手番は +∞）] [2: 残りの手数が 0 なら葉の分布を予測し、相手の手番なら反転する] [3: 根は最大、相手は最小を取る],
//   引数: [position: 局面] [remaining: 残りの手数] [root_to_move: 手番が根の側か] [model: 分布 Value] [rule: 方針],
//   戻り値: [value: 根の視点の点数],
//   副作用: [なし],
//   エラー: [なし]
// }
double full_depth_value(const kadoka::shogi::Position& position, int remaining, bool root_to_move,
                        const kadoka::hirumae::DistValueModel& model, const kadoka::hirumae::RiskPolicy& rule) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return root_to_move ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    }
    if (remaining == 0) {
        auto probs = model.predict_probs(position);
        if (!root_to_move) {
            std::reverse(probs.begin(), probs.end());
        }
        return kadoka::hirumae::score_metrics(kadoka::hirumae::compute_metrics(probs), rule);
    }
    double best = root_to_move ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    for (const auto move : moves) {
        const double value = full_depth_value(position.after_move(move), remaining - 1, !root_to_move, model, rule);
        best = root_to_move ? std::max(best, value) : std::min(best, value);
    }
    return best;
}

// {
//   責務: [test_depth3_matches_full_minimax: 深さ 3 の αβ が、全探索の根の最良の手を選び、各根の手の点数が全探索以上であることを検査する（#308）],
//   処理: [1: 学習済みモデルを読む] [2: 開始局面と持ち駒のある局面で、方針 ev と safe について search_depth3 の候補を作る] [3: 全探索で各根の手の値を求める] [4: αβ が選ぶ手の全探索の値が、全探索の最良と一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は失敗件数を増やす],
//   エラー: [fixture が読めない時は例外を送出する]
// }
void test_depth3_matches_full_minimax() {
    const auto model = kadoka::hirumae::DistValueModel::from_checkpoint_text(read_file(HIRUMAE_CHECKPOINT_PATH));
    const std::vector<std::string> sfens{
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1",
    };
    for (const std::string policy : {"ev", "safe"}) {
        const auto rule = kadoka::hirumae::get_policy(policy);
        for (const auto& sfen : sfens) {
            const auto position = kadoka::shogi::Position::from_sfen(sfen);
            kadoka::hirumae::SearchStats stats{};
            const auto candidates = kadoka::hirumae::search_depth3(position, model, policy, 1000, &stats);
            const auto moves = kadoka::shogi::generate_legal_moves(position);
            expect(candidates.size() == moves.size(), "深さ 3: 候補の数が合法手の数と一致しない");
            std::vector<double> full(moves.size(), 0.0);
            std::vector<double> searched(moves.size(), 0.0);
            for (std::size_t i = 0; i < moves.size(); ++i) {
                full[i] = full_depth_value(position.after_move(moves[i]), 2, false, model, rule);
                const auto& c = candidates[i];
                searched[i] = c.proven == kadoka::hirumae::ProvenResult::Win
                                  ? std::numeric_limits<double>::infinity()
                              : c.proven == kadoka::hirumae::ProvenResult::Loss
                                  ? -std::numeric_limits<double>::infinity()
                                  : kadoka::hirumae::score_metrics(kadoka::hirumae::compute_metrics(c.probs), rule);
                expect(searched[i] >= full[i] - 1e-9, "深さ 3: αβ の点数が全探索より小さい（policy " + policy + "）");
            }
            const auto best_full = *std::max_element(full.begin(), full.end());
            const auto pick = std::max_element(searched.begin(), searched.end()) - searched.begin();
            expect(full[pick] >= best_full - 1e-9, "深さ 3: αβ が選んだ手が全探索の最良でない（policy " + policy + "）");
        }
    }
}

int main() {
    test_support_points();
    test_features_start_position();
    test_features_and_probs_match_python_fixture();
    test_metrics();
    test_policy_selection();
    test_root_selection();
    test_checkpoint_errors();
    test_material_feature_in_hand();
    test_depth2_matches_full_minimax();
    test_depth3_matches_full_minimax();
    if (failures != 0) {
        std::cerr << failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "hirumae_houkiboshi_test: 成功\n";
    return 0;
}
