// Doors へようこそ（Issue #320）の単体試験。
// 低水準入力・方策添字・ネットワークの寸法と決定性・Engine の予算・Registry 登録を確かめる。
#include "kadoka/doors/doors_engine.hpp"
#include "kadoka/doors/doors_input.hpp"
#include "kadoka/doors/doors_league.hpp"
#include "kadoka/doors/doors_network.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kd = kadoka::shogi::doors;
namespace ks = kadoka::shogi;

namespace {

int g_failures = 0;

// 失敗を数えて表示する確認。NDEBUG に関係なく動く
#define DOORS_CHECK(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__);                             \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

/*
{
  "責務": { "feature_at": "入力ベクトルの盤上のマスと分類に対応する添字を返す" },
  "引数": { "square": "マス", "klass": "分類番号" },
  "戻り値": { "index": "入力ベクトルの添字" }
}
*/
std::size_t feature_at(ks::Square square, std::size_t klass) {
    return kd::board_index(square) * kd::kSquareClassCount + klass;
}

/*
{
  "責務": { "test_input_layout": "startpos の入力の寸法・盤上の one-hot・持ち駒・手番を確かめる" },
  "処理": [
    "次元が kDoorsInputDim と一致する",
    "盤上の各マスは 1 つだけ 1 になる",
    "1i の先手香、5a の後手玉が期待の分類になる",
    "持ち駒は 0、手番は先手"
  ]
}
*/
void test_input_layout() {
    const ks::Position start = ks::Position::startpos();
    const std::vector<float> features = kd::encode_low_level_input(start);
    DOORS_CHECK(features.size() == kd::kDoorsInputDim);

    std::size_t ones_in_board = 0;
    for (std::size_t square = 0; square < 81; ++square) {
        float sum = 0.0F;
        for (std::size_t klass = 0; klass < kd::kSquareClassCount; ++klass) {
            sum += features[square * kd::kSquareClassCount + klass];
        }
        DOORS_CHECK(sum == 1.0F);
        ones_in_board += static_cast<std::size_t>(sum);
    }
    DOORS_CHECK(ones_in_board == 81);

    // 1i（file 1, rank 9）は先手香（PieceType::Lance = 2）
    DOORS_CHECK(features[feature_at(ks::Square{1, 9}, 2)] == 1.0F);
    // 5a（file 5, rank 1）は後手玉（14 + King(8) = 22）
    DOORS_CHECK(features[feature_at(ks::Square{5, 1}, 22)] == 1.0F);

    const std::size_t hand_offset = 81 * kd::kSquareClassCount;
    for (std::size_t i = 0; i < 2 * kd::kHandTypeCount; ++i) {
        DOORS_CHECK(features[hand_offset + i] == 0.0F);
    }
    const std::size_t turn_offset = hand_offset + 2 * kd::kHandTypeCount;
    DOORS_CHECK(features[turn_offset] == 1.0F);
    DOORS_CHECK(features[turn_offset + 1] == 0.0F);
}

/*
{
  "責務": { "test_class_distinguishes_owner_and_promotion": "先後と成りの違いが別の分類になることを確かめる" },
  "処理": [
    "先手歩と後手歩は別の分類",
    "歩と と金（成駒）は別の分類",
    "空は 0"
  ]
}
*/
void test_class_distinguishes_owner_and_promotion() {
    const ks::Piece black_pawn{ks::PieceType::Pawn, ks::Color::Black};
    const ks::Piece white_pawn{ks::PieceType::Pawn, ks::Color::White};
    const ks::Piece black_pro_pawn{ks::PieceType::ProPawn, ks::Color::Black};
    const ks::Piece empty{};
    DOORS_CHECK(kd::square_class(black_pawn) != kd::square_class(white_pawn));
    DOORS_CHECK(kd::square_class(black_pawn) != kd::square_class(black_pro_pawn));
    DOORS_CHECK(kd::square_class(empty) == 0);
    DOORS_CHECK(kd::square_class(black_pawn) < kd::kSquareClassCount);
    DOORS_CHECK(kd::square_class(white_pawn) < kd::kSquareClassCount);
}

/*
{
  "責務": { "test_hands_turn_and_ply_independence": "持ち駒の正規化、手番だけの差分、手数に依らないことを確かめる" },
  "処理": [
    "先手の持ち駒歩 2 枚は 2 / 18 になる",
    "手番を変えると手番の one-hot だけが変わる",
    "手数だけが違う局面は同じ入力になる（手数は入力に含めない）"
  ]
}
*/
void test_hands_turn_and_ply_independence() {
    const ks::Position with_hand = ks::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const std::vector<float> hand_features = kd::encode_low_level_input(with_hand);
    const std::size_t hand_offset = 81 * kd::kSquareClassCount;
    DOORS_CHECK(std::fabs(hand_features[hand_offset] - 2.0F / 18.0F) < 1e-6F);

    const ks::Position white_to_move = ks::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2P 1");
    const std::vector<float> turn_features = kd::encode_low_level_input(white_to_move);
    const std::size_t turn_offset = hand_offset + 2 * kd::kHandTypeCount;
    DOORS_CHECK(turn_features[turn_offset] == 0.0F);
    DOORS_CHECK(turn_features[turn_offset + 1] == 1.0F);
    DOORS_CHECK(turn_features[hand_offset] == hand_features[hand_offset]);

    const ks::Position early = ks::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const ks::Position late = ks::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 50");
    DOORS_CHECK(kd::encode_low_level_input(early) == kd::encode_low_level_input(late));
}

/*
{
  "責務": { "test_policy_index_is_injective": "startpos の合法手の方策添字が範囲内で互いに異なる" },
  "処理": [
    "全ての合法手の添字は kPolicyDim 未満",
    "添字は重複しない"
  ]
}
*/
void test_policy_index_is_injective() {
    const std::vector<ks::Move> moves = ks::generate_legal_moves(ks::Position::startpos());
    std::set<std::size_t> seen;
    for (const ks::Move& move : moves) {
        const std::size_t index = kd::policy_index(move);
        DOORS_CHECK(index < kd::kPolicyDim);
        seen.insert(index);
    }
    DOORS_CHECK(seen.size() == moves.size());

    // 成りと非成りは別の添字（同じ移動元と移動先でも成りの有無で区別する）
    ks::Move plain{ks::Square{7, 7}, ks::Square{7, 6}, ks::PieceType::None, false};
    ks::Move promoted = plain;
    promoted.promote = true;
    DOORS_CHECK(kd::policy_index(plain) != kd::policy_index(promoted));

    // 駒打ちは盤上の移動の後ろに置く
    ks::Move drop{std::nullopt, ks::Square{5, 5}, ks::PieceType::Pawn, false};
    DOORS_CHECK(kd::policy_index(drop) >= 2 * 81 * 81);

    // 持ち駒にならない駒種の駒打ちは拒否する
    ks::Move bad_drop{std::nullopt, ks::Square{5, 5}, ks::PieceType::King, false};
    bool threw = false;
    try {
        (void)kd::policy_index(bad_drop);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    DOORS_CHECK(threw);
}

/*
{
  "責務": { "test_network_dimensions_and_determinism": "パラメータ数の式、順伝播の決定性、価値のみの計算の一致、不正入力の拒否を確かめる" },
  "処理": [
    "Tiny（幅 32・深さ 1）のパラメータ数が式と一致する",
    "同じ設定の 2 つのネットワークは同じ出力、seed が違えば別の出力",
    "forward_value は forward の価値と一致する",
    "入力次元が違う場合と設定が 0 の場合は例外"
  ]
}
*/
void test_network_dimensions_and_determinism() {
    const kd::DoorsNetworkConfig tiny = kd::preset_config(kd::DoorsPreset::Tiny);
    const kd::DoorsNetwork network(tiny);
    const std::size_t h = tiny.hidden_width;
    const std::size_t expected = (kd::kDoorsInputDim * h + h) + (h * kd::kPolicyDim + kd::kPolicyDim) + (h + 1);
    DOORS_CHECK(network.parameter_count() == expected);
    DOORS_CHECK(network.flops_per_forward() > network.flops_per_value());

    const std::vector<float> features = kd::encode_low_level_input(ks::Position::startpos());
    const kd::DoorsNetwork::Output first = network.forward(features);
    const kd::DoorsNetwork::Output second = kd::DoorsNetwork(tiny).forward(features);
    DOORS_CHECK(first.policy_logits == second.policy_logits);
    DOORS_CHECK(first.value == second.value);
    DOORS_CHECK(first.policy_logits.size() == kd::kPolicyDim);
    DOORS_CHECK(first.value >= -1.0F && first.value <= 1.0F);

    kd::DoorsNetworkConfig other_seed = tiny;
    other_seed.seed = 2;
    DOORS_CHECK(kd::DoorsNetwork(other_seed).forward(features).policy_logits != first.policy_logits);

    DOORS_CHECK(network.forward_value(features) == first.value);

    bool threw_dim = false;
    try {
        (void)network.forward(std::vector<float>(3, 0.0F));
    } catch (const std::invalid_argument&) {
        threw_dim = true;
    }
    DOORS_CHECK(threw_dim);

    bool threw_config = false;
    try {
        kd::DoorsNetwork bad(kd::DoorsNetworkConfig{0, 1, 1});
        (void)bad;
    } catch (const std::invalid_argument&) {
        threw_config = true;
    }
    DOORS_CHECK(threw_config);
}

/*
{
  "責務": { "test_latency_report": "計測の結果が寸法と整合し、0 回の計測を拒否することを確かめる" },
  "処理": [
    "iterations・パラメータ数・バイト数（単精度 4 バイト）・演算量が一致する",
    "最短時間は平均以下、時間は非負"
  ]
}
*/
void test_latency_report() {
    const kd::DoorsNetwork network(kd::preset_config(kd::DoorsPreset::Tiny));
    const kd::LatencyReport report = kd::measure_forward_latency(network, 3);
    DOORS_CHECK(report.iterations == 3);
    DOORS_CHECK(report.parameters == network.parameter_count());
    DOORS_CHECK(report.parameter_bytes == report.parameters * sizeof(float));
    DOORS_CHECK(report.flops == network.flops_per_forward());
    DOORS_CHECK(report.mean_ms >= 0.0);
    DOORS_CHECK(report.min_ms >= 0.0);
    DOORS_CHECK(report.min_ms <= report.mean_ms + 1e-9);

    bool threw = false;
    try {
        (void)kd::measure_forward_latency(network, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    DOORS_CHECK(threw);
}

/*
{
  "責務": { "test_direct_policy_engine": "Direct Policy が合法手を 1 回の順伝播で選び、同じ入力で同じ手を返すことを確かめる" },
  "処理": [
    "返す手は startpos の合法手に含まれる",
    "nodes は 1、name は Registry ID と一致する",
    "同じ局面で 2 回呼ぶと同じ手になる"
  ]
}
*/
void test_direct_policy_engine() {
    kd::DirectPolicyEngine engine(kd::DoorsNetwork(kd::preset_config(kd::DoorsPreset::Tiny)));
    DOORS_CHECK(engine.name() == "doors_direct_policy");
    const ks::Position start = ks::Position::startpos();
    const ks::SearchResult first = engine.search(start, ks::SearchLimits{});
    const ks::SearchResult second = engine.search(start, ks::SearchLimits{});

    std::set<std::string> legal;
    for (const ks::Move& move : ks::generate_legal_moves(start)) {
        legal.insert(ks::move_to_usi(move));
    }
    DOORS_CHECK(legal.count(ks::move_to_usi(first.best_move)) == 1);
    DOORS_CHECK(first.nodes == 1);
    DOORS_CHECK(ks::move_to_usi(first.best_move) == ks::move_to_usi(second.best_move));
    DOORS_CHECK(first.score_cp == second.score_cp);
}

/*
{
  "責務": { "test_policy_value_search_budget": "固定予算の探索が予算以下の順伝播で合法手を返し、予算 0 を拒否することを確かめる" },
  "処理": [
    "予算 1 では順伝播 1 回で合法手を返す",
    "予算 8 では nodes が 8 以下で合法手を返す",
    "予算 0 は std::invalid_argument"
  ]
}
*/
void test_policy_value_search_budget() {
    kd::PolicyValueSearchEngine engine(kd::DoorsNetwork(kd::preset_config(kd::DoorsPreset::Tiny)));
    DOORS_CHECK(engine.name() == "doors_policy_value_search");
    const ks::Position start = ks::Position::startpos();

    std::set<std::string> legal;
    for (const ks::Move& move : ks::generate_legal_moves(start)) {
        legal.insert(ks::move_to_usi(move));
    }

    ks::SearchLimits one;
    one.node_limit = 1;
    const ks::SearchResult budget_one = engine.search(start, one);
    DOORS_CHECK(budget_one.nodes == 1);
    DOORS_CHECK(legal.count(ks::move_to_usi(budget_one.best_move)) == 1);

    ks::SearchLimits eight;
    eight.node_limit = 8;
    const ks::SearchResult budget_eight = engine.search(start, eight);
    DOORS_CHECK(budget_eight.nodes >= 1 && budget_eight.nodes <= 8);
    DOORS_CHECK(legal.count(ks::move_to_usi(budget_eight.best_move)) == 1);
    const ks::SearchResult again = engine.search(start, eight);
    DOORS_CHECK(ks::move_to_usi(again.best_move) == ks::move_to_usi(budget_eight.best_move));

    ks::SearchLimits zero;
    zero.node_limit = 0;
    bool threw = false;
    try {
        (void)engine.search(start, zero);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    DOORS_CHECK(threw);
}

/*
{
  "責務": { "test_participant_registration": "Registry への登録、ID の決定性、規模と運用形態による ID の違い、種別 experimental を確かめる" },
  "処理": [
    "同じ設定の ID は同じ、規模か運用形態が違えば ID も違う",
    "登録後に Registry から見つかり、同じ ID の再登録は例外",
    "種別は experimental、family は Registry ID"
  ]
}
*/
void test_participant_registration() {
    kd::DoorsParticipantConfig direct;
    kd::DoorsParticipantConfig search = direct;
    search.mode = kd::DoorsMode::PolicyValueSearch;
    kd::DoorsParticipantConfig standard = direct;
    standard.preset = kd::DoorsPreset::Standard;

    DOORS_CHECK(kd::make_doors_participant(direct).id == kd::make_doors_participant(direct).id);
    DOORS_CHECK(kd::make_doors_participant(direct).id != kd::make_doors_participant(search).id);
    DOORS_CHECK(kd::make_doors_participant(direct).id != kd::make_doors_participant(standard).id);

    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = kd::register_doors_participant(registry, search);
    DOORS_CHECK(registered.family == "doors_policy_value_search");
    DOORS_CHECK(registered.kind == kadoka::best::ParticipantKind::experimental);
    DOORS_CHECK(registered.id.value.rfind("sha256:", 0) == 0);
    DOORS_CHECK(registry.find(registered.id) != nullptr);

    bool threw = false;
    try {
        (void)kd::register_doors_participant(registry, search);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    DOORS_CHECK(threw);
}

/*
{
  "責務": { "test_scaling_table": "規模の表が 5 段で、寸法・バイト数・演算量が単調に増え、各段が個別の網と一致することを確かめる" },
  "処理": [
    "行数は 5、順序は Tiny から Experimental",
    "各行のパラメータ数・バイト数・演算量が preset_config の網と一致する",
    "規模が進むとパラメータ数と順伝播の演算量が増える"
  ]
}
*/
void test_scaling_table() {
    const std::vector<kd::ScalingRow> rows = kd::scaling_table();
    DOORS_CHECK(rows.size() == 5);
    if (rows.size() != 5) {
        return;
    }
    const kd::DoorsPreset expected[] = {
        kd::DoorsPreset::Tiny,  kd::DoorsPreset::Small,        kd::DoorsPreset::Standard,
        kd::DoorsPreset::Large, kd::DoorsPreset::Experimental,
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const kd::DoorsNetworkConfig config = kd::preset_config(expected[i]);
        const kd::DoorsNetwork network(config);
        DOORS_CHECK(rows[i].preset == expected[i]);
        DOORS_CHECK(rows[i].width == config.hidden_width);
        DOORS_CHECK(rows[i].depth == config.trunk_depth);
        DOORS_CHECK(rows[i].parameters == network.parameter_count());
        DOORS_CHECK(rows[i].parameter_bytes == rows[i].parameters * sizeof(float));
        DOORS_CHECK(rows[i].flops_per_forward == network.flops_per_forward());
        DOORS_CHECK(rows[i].flops_per_value == network.flops_per_value());
        if (i > 0) {
            DOORS_CHECK(rows[i].parameters > rows[i - 1].parameters);
            DOORS_CHECK(rows[i].flops_per_forward > rows[i - 1].flops_per_forward);
        }
    }
}

} // namespace

int main() {
    test_input_layout();
    test_class_distinguishes_owner_and_promotion();
    test_hands_turn_and_ply_independence();
    test_policy_index_is_injective();
    test_network_dimensions_and_determinism();
    test_latency_report();
    test_scaling_table();
    test_direct_policy_engine();
    test_policy_value_search_budget();
    test_participant_registration();
    if (g_failures != 0) {
        std::fprintf(stderr, "doors_test: %d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("doors_test: all checks passed\n");
    return EXIT_SUCCESS;
}
