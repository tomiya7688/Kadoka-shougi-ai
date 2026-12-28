#undef NDEBUG
#include "kadoka/ghost/board_ghost_net.hpp"
#include "kadoka/ghost/ghost_player.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi::ghost;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

namespace {

/*
{
  "責務": { "sample_planes": "試験用の決定的な特徴面を作る" },
  "引数": { "channels": "面の枚数", "phase": "局面ごとのずらし" },
  "戻り値": { "planes": "channels * 81 の配列" }
}
*/
std::vector<float> sample_planes(std::uint32_t channels, std::size_t phase) {
    std::vector<float> planes(static_cast<std::size_t>(channels) * 81);
    for (std::size_t i = 0; i < planes.size(); ++i) {
        planes[i] = static_cast<float>((i * 7 + phase * 13) % 11) / 11.0f;
    }
    return planes;
}

/*
{
  "責務": { "test_encoder": "試験用の 3 面の特徴（手番側の駒、相手の駒、定数）。共通 schema の代わりではない" },
  "引数": { "position": "局面" },
  "戻り値": { "planes": "3 * 81 の配列" }
}
*/
std::vector<float> test_encoder(const Position& position) {
    std::vector<float> planes(std::size_t{3} * 81, 0.0f);
    for (std::size_t sq = 0; sq < 81; ++sq) {
        const auto& piece = position.board()[sq];
        if (piece.type != kadoka::shogi::PieceType::None) {
            const std::size_t plane = piece.color == position.side_to_move() ? 0 : 1;
            planes[plane * 81 + sq] = static_cast<float>(piece.type) / 14.0f;
        }
        planes[2 * 81 + sq] = 1.0f;
    }
    return planes;
}

/*
{
  "責務": { "test_indexer": "試験用の着手番号（移動先と成り）" },
  "引数": { "move": "合法手" },
  "戻り値": { "index": "162 未満の番号" }
}
*/
std::size_t test_indexer(const Position&, const Move& move) {
    return static_cast<std::size_t>((move.to.rank * 9 + move.to.file) % 81) + (move.promote ? 81 : 0);
}

} // namespace

int main() {
    // 4 規模は 9x9 を保ち、重み数が単調に増える。同じ seed は同じ出力、WDL は確率になる（#401）
    std::size_t previous = 0;
    for (const YuyuruScale scale : {YuyuruScale::XS, YuyuruScale::S, YuyuruScale::M, YuyuruScale::L}) {
        const BoardGhostNetConfig config = yuyuru_config(scale, 4);
        assert(!board_ghost_net_config_error(config).has_value());
        const BoardGhostNet net(config, 1);
        const auto planes = sample_planes(4, 0);
        const BoardGhostOutput out = net.forward(planes);
        assert(out.policy_logits.size() == std::size_t{81} * config.policy_channels);
        assert(std::fabs(out.wdl[0] + out.wdl[1] + out.wdl[2] - 1.0f) < 1e-5f);
        assert(out.value >= -1.0f && out.value <= 1.0f);
        assert(BoardGhostNet(config, 1).forward(planes).policy_logits == out.policy_logits);
        assert(BoardGhostNet(config, 2).forward(planes).policy_logits != out.policy_logits);
        assert(net.multiply_accumulates() > 0);
        assert(net.parameters().size() > previous);
        previous = net.parameters().size();
    }

    // ratio 1/2/3/4、cheap 3/5、spatial 3/5、SE の有無が推論できる。ratio 1 は intrinsic-only と一致する（#401）
    for (const std::uint32_t ratio : {1u, 2u, 3u, 4u}) {
        for (const std::uint32_t kernel : {3u, 5u}) {
            BoardGhostNetConfig config = yuyuru_config(YuyuruScale::XS, 4);
            config.ratio = ratio;
            config.cheap_kernel = kernel;
            config.spatial_kernel = kernel;
            config.se_reduction = ratio > 2 ? 4 : 0;
            const BoardGhostNet net(config, 3);
            const auto planes = sample_planes(4, 1);
            const auto full = net.forward(planes, {.capture = true});
            const auto cut = net.forward(planes, {.intrinsic_only = true});
            assert(full.activations.size() == std::size_t{2} * config.blocks);
            assert((full.policy_logits == cut.policy_logits) == (ratio == 1));
        }
    }

    // 重みの読み出しと読み込みで別の seed のモデルが一致し、長さ違いは拒否する（#401）
    {
        const BoardGhostNetConfig config = yuyuru_config(YuyuruScale::M, 4);
        const BoardGhostNet source(config, 5);
        BoardGhostNet target(config, 6);
        target.load_parameters(source.parameters());
        const auto planes = sample_planes(4, 2);
        assert(target.forward(planes).policy_logits == source.forward(planes).policy_logits);
        bool thrown = false;
        try {
            target.load_parameters(std::vector<float>(3));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
        BoardGhostNetConfig bad = config;
        bad.spatial_kernel = 4;
        assert(board_ghost_net_config_error(bad).has_value());
    }

    // 冗長性の診断は Module ごとに値を返し、ratio 1 では寄与が 0 になる（#401）
    {
        BoardGhostNetConfig config = yuyuru_config(YuyuruScale::XS, 4);
        const std::vector<std::vector<float>> positions{sample_planes(4, 0), sample_planes(4, 1)};
        const auto report = ghost_redundancy_diagnostics(BoardGhostNet(config, 7), positions);
        assert(report.modules.size() == 4);
        assert(report.policy_contribution > 0.0);
        for (const auto& module : report.modules) {
            assert(module.effective_rank >= 0.0);
            assert(module.channel_correlation >= 0.0 && module.channel_correlation <= 1.0 + 1e-9);
            assert(module.ablation_sensitivity >= 0.0);
        }
        config.ratio = 1;
        const auto dense = ghost_redundancy_diagnostics(BoardGhostNet(config, 7), positions);
        assert(dense.policy_contribution == 0.0 && dense.value_contribution == 0.0);
        assert(dense.modules.front().ghost_rms == 0.0);
    }

    // Raw / Integrated / Full と Pure / Reference は合法手を返し、合法手が無ければ空になる（#401）
    {
        BoardGhostNetConfig config = yuyuru_config(YuyuruScale::XS, 3);
        config.policy_channels = 2;
        const BoardGhostNet net(config, 11);
        const Position start = Position::startpos();
        const auto legal = kadoka::shogi::generate_legal_moves(start);
        const auto is_legal = [&](const std::optional<Move>& move) {
            return move && std::any_of(legal.begin(), legal.end(), [&](const Move& m) {
                       return m.to.file == move->to.file && m.to.rank == move->to.rank && m.promote == move->promote;
                   });
        };
        const kadoka::alpha_beta::SearchOptions options{.max_depth = 1};
        assert(is_legal(ghost_raw_move(net, start, test_encoder, test_indexer)));
        assert(is_legal(ghost_integrated_move(net, start, test_encoder, test_indexer, 1.0)));
        const auto full = ghost_full_search(net, start, test_encoder, options);
        assert(is_legal(full.best_move) && full.nodes > 0);
        for (const GhostReferenceVariant& variant : kGhostReferenceVariants) {
            if (variant.module_only) {
                bool thrown = false;
                try {
                    static_cast<void>(ghost_reference_move(variant, net, start, test_encoder, test_indexer, options));
                } catch (const std::invalid_argument&) {
                    thrown = true;
                }
                assert(thrown);
                continue;
            }
            assert(is_legal(ghost_reference_move(variant, net, start, test_encoder, test_indexer, options)));
        }
        // 全て 0 の重みでは全手が同点になり、合法手の先頭を選ぶ（#401）
        BoardGhostNet zero(config, 11);
        zero.load_parameters(std::vector<float>(zero.parameters().size(), 0.0f));
        const auto tie = ghost_raw_move(zero, start, test_encoder, test_indexer);
        assert(tie && tie->to.file == legal.front().to.file && tie->to.rank == legal.front().to.rank);
        // 詰まされた局面（合法手なし）は空を返す
        const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
        assert(kadoka::shogi::generate_legal_moves(mated).empty());
        assert(!ghost_raw_move(net, mated, test_encoder, test_indexer));
        assert(!ghost_integrated_move(net, mated, test_encoder, test_indexer, 1.0));
        assert(!ghost_full_search(net, mated, test_encoder, options).best_move);
        // 探索の評価値は value の尺度に収まる
        const int score = GhostEvaluator(net, test_encoder).evaluate(start);
        assert(std::abs(score) <= GhostEvaluator::kValueScale);
    }

    return 0;
}
