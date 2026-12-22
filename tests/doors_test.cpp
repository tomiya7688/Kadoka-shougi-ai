#undef NDEBUG
#include "kadoka/doors/doors_engine.hpp"
#include "kadoka/doors/doors_network.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::doors;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれればtrue]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [count_ones: 入力ベクトルで 1 である要素数を数える],
//   引数: [input: 入力ベクトル],
//   戻り値: [1 の個数]
// }
std::size_t count_ones(const std::vector<float>& input) {
    std::size_t count = 0;
    for (float v : input) {
        if (v == 1.0f) {
            ++count;
        }
    }
    return count;
}

// {
//   責務: [test_encode_startpos: 平手の入力は盤面 81 個と手番 1 個の one-hot だけになる],
//   処理: [盤面の各マスが one-hot で 1 を 1 つ持つ] [持ち駒は 0] [手番は先手で 1 を 1 つ]
// }
void test_encode_startpos() {
    const std::vector<float> input = encode_position(Position::startpos());
    assert(input.size() == kInputSize);
    // 盤面 81 マスの one-hot と手番の one-hot で 1 は 82 個
    assert(count_ones(input) == 82U);
    assert(input[kSideOffset + 0U] == 1.0f);
    assert(input[kSideOffset + 1U] == 0.0f);
}

// {
//   責務: [test_encode_hand_count: 持ち駒は枚数を 18 で割った値として入る],
//   処理: [持ち駒 2 枚の先手の歩が 2/18 になる]
// }
void test_encode_hand_count() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const std::vector<float> input = encode_position(position);
    const float expected = 2.0f / 18.0f;
    assert(std::fabs(input[kHandOffset + 0U] - expected) < 1e-6f);
    assert(input[kHandOffset + kHandTypes] == 0.0f);
}

// {
//   責務: [test_move_index_range: 平手の合法手の添字は範囲内で互いに異なる],
//   処理: [全合法手の添字を集め、範囲と重複を確かめる]
// }
void test_move_index_range() {
    const std::vector<Move> moves = generate_legal_moves(Position::startpos());
    assert(!moves.empty());
    std::set<std::size_t> indices;
    for (const Move& move : moves) {
        const std::size_t index = move_index(move);
        assert(index < kPolicySize);
        indices.insert(index);
    }
    assert(indices.size() == moves.size());
}

// {
//   責務: [test_network_seed_determinism: 同じ seed は同じ出力、違う seed は違う出力を返す],
//   処理: [同じ seed の 2 網の出力を比べる] [別 seed の網と比べる] [価値は [-1,1] にある]
// }
void test_network_seed_determinism() {
    const std::vector<float> input = encode_position(Position::startpos());
    const DoorsNetwork a = DoorsNetwork::seeded({16}, 7);
    const DoorsNetwork b = DoorsNetwork::seeded({16}, 7);
    const DoorsNetwork c = DoorsNetwork::seeded({16}, 8);
    const NetworkOutput oa = a.forward(input);
    const NetworkOutput ob = b.forward(input);
    const NetworkOutput oc = c.forward(input);
    assert(oa.policy_logits.size() == kPolicySize);
    assert(oa.policy_logits == ob.policy_logits);
    assert(oa.value == ob.value);
    assert(oa.policy_logits != oc.policy_logits);
    assert(oa.value >= -1.0f && oa.value <= 1.0f);
}

// {
//   責務: [test_network_shape_and_cost: パラメータ数と演算数が層の形から一致する],
//   処理: [隠れ層 16 の網で、重みとバイアスの総数と 2 * 積の和を計算して比べる]
// }
void test_network_shape_and_cost() {
    const DoorsNetwork network = DoorsNetwork::seeded({16}, 1);
    const std::uint64_t params = kInputSize * 16U + 16U + 16U * kPolicySize + kPolicySize + 16U + 1U;
    assert(network.parameter_count() == params);
    const std::uint64_t flops = 2U * (kInputSize * 16U + 16U * kPolicySize + 16U);
    assert(network.flops_per_forward() == flops);
    assert(network.hidden_sizes() == std::vector<std::size_t>{16});
}

// {
//   責務: [test_save_load_roundtrip: 重みファイルへ書いて読み戻すと出力が一致する],
//   処理: [一時ファイルへ保存] [読み込み] [出力を比べ] [壊れた見出しは拒否する]
// }
void test_save_load_roundtrip() {
    const std::vector<float> input = encode_position(Position::startpos());
    const DoorsNetwork original = DoorsNetwork::seeded({8}, 3);
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "kadoka_doors_test_weights.txt";
    original.save(path.string());
    const DoorsNetwork loaded = DoorsNetwork::load(path.string());
    const NetworkOutput a = original.forward(input);
    const NetworkOutput b = loaded.forward(input);
    assert(a.policy_logits == b.policy_logits);
    assert(a.value == b.value);

    {
        const std::filesystem::path bad = std::filesystem::temp_directory_path() / "kadoka_doors_test_bad.txt";
        {
            std::FILE* file = std::fopen(bad.string().c_str(), "w");
            assert(file != nullptr);
            std::fputs("NOT_DOORS 1\n", file);
            std::fclose(file);
        }
        bool thrown = false;
        try {
            (void)DoorsNetwork::load(bad.string());
        } catch (const std::runtime_error&) {
            thrown = true;
        }
        assert(thrown);
        std::filesystem::remove(bad);
    }
    std::filesystem::remove(path);
}

// {
//   責務: [test_presets: 公式 preset の方式と未知の名前の拒否を確かめる],
//   処理: [2 つの preset の方式を比べる] [未知の名前は invalid_argument]
// }
void test_presets() {
    const DoorsConfig direct = make_preset_config("pure_end_to_end_policy_value_v1");
    assert(direct.mode == DoorsMode::DirectPolicy);
    const DoorsConfig search = make_preset_config("pure_giant_neural_evaluator_v1");
    assert(search.mode == DoorsMode::FixedBudgetSearch);
    bool thrown = false;
    try {
        (void)make_preset_config("unknown_preset");
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [test_direct_policy_returns_legal_move: 直接方策は合法手だけを返し、探索を使わない],
//   処理: [平手で合法手を得る] [探索結果の手が合法手に含まれる] [評価数は 0 で深さは 0]
// }
void test_direct_policy_returns_legal_move() {
    DoorsEngine engine(make_preset_config("pure_end_to_end_policy_value_v1"));
    const SearchResult result = engine.search(Position::startpos(), SearchLimits{});
    const std::vector<Move> moves = generate_legal_moves(Position::startpos());
    assert(contains_move(moves, result.best_move));
    assert(result.nodes == 0U);
    assert(result.depth == 0U);
    // 同じ局面なら同じ手（決定的）
    const SearchResult again = engine.search(Position::startpos(), SearchLimits{});
    assert(same_move(result.best_move, again.best_move));
}

// {
//   責務: [test_fixed_budget_respects_node_limit: 固定予算の探索は node_limit の評価数で止まり、合法手を返す],
//   処理: [node_limit 3 で評価数が 3 になる] [既定の予算より合法手が少ない場合は合法手数で止まる（予算は上限）]
// }
void test_fixed_budget_respects_node_limit() {
    DoorsEngine engine(make_preset_config("pure_giant_neural_evaluator_v1"));
    SearchLimits limits;
    limits.node_limit = 3;
    const SearchResult result = engine.search(Position::startpos(), limits);
    assert(result.nodes == 3U);
    assert(result.depth == 1U);
    assert(contains_move(generate_legal_moves(Position::startpos()), result.best_move));

    SearchLimits wide;
    wide.node_limit = 1000;
    const SearchResult all = engine.search(Position::startpos(), wide);
    assert(all.nodes == generate_legal_moves(Position::startpos()).size());
}

// {
//   責務: [test_zero_budget_is_rejected: 予算 0 は拒否する],
//   処理: [node_limit 0 で invalid_argument]
// }
void test_zero_budget_is_rejected() {
    DoorsEngine engine(make_preset_config("pure_giant_neural_evaluator_v1"));
    SearchLimits limits;
    limits.node_limit = 0;
    bool thrown = false;
    try {
        (void)engine.search(Position::startpos(), limits);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

int main() {
    test_encode_startpos();
    test_encode_hand_count();
    test_move_index_range();
    test_network_seed_determinism();
    test_network_shape_and_cost();
    test_save_load_roundtrip();
    test_presets();
    test_direct_policy_returns_legal_move();
    test_fixed_budget_respects_node_limit();
    test_zero_budget_is_rejected();
    return 0;
}
