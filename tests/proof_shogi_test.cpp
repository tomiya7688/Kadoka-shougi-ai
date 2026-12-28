#include "kadoka/proof_number/pn_mcts.hpp"
#include "kadoka/proof_number/proof_dataset.hpp"
#include "kadoka/proof_number/shogi_game.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::proof_number;
using kadoka::shogi::Color;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {"責務": "require: Releaseでも条件を評価する", "処理": ["1: 偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "偽ならruntime_error"} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "test_mates: 1手詰と3手詰を証明し、checker・教師・期限を確認する", "処理": ["1: 1手詰を PN-MCTS で確認する", "2: 3手詰は期限3で証明し期限1では証明しない", "3: 確認済みの証跡だけから教師を作る"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_mates() {
    const ShogiGame game(Color::Black);
    const ShogiGame::State one{Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1")};
    PnMctsConfig config;
    config.proof_every = 1;
    config.rollout_limit = 0;
    PnMcts<ShogiGame> search(game, one, config);
    const auto result = search.run(500);
    require(result.proven_win && result.move.has_value(), "1手詰を証明できない");
    require(game.terminal(game.apply(one, *result.move)) == Outcome::RootWin, "選んだ手が詰みでない");

    const ShogiGame::State three{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2G 1")};
    require(!prove_claim(game, three, Claim::RootWins, 2000, 1U), "期限1で3手詰を証明した");
    PropositionSpec spec;
    spec.predicate_id = "mate";
    spec.horizon_plies = 3;
    ProofSearch<ShogiGame> proof(game, three, spec);
    proof.run(200000);
    require(proof.confirm().ok, "3手詰を証明できない");
    auto certificate = *proof.build_certificate();
    const auto records = make_teacher_records(game, three, certificate, 3U, "mate", "checker-1");
    require(!records.empty() && records.back().distance == 3 && records.back().witness.has_value(), "根の教師");
    require(records.back().certificate_hash != 0, "由来");
    certificate.children.front().children.clear();
    require(make_teacher_records(game, three, certificate, 3U, "mate", "checker-1").empty(), "改ざん証跡から教師");
}

/* {"責務": "test_rules: 打ち歩詰めと千日手を共通審判で扱う", "処理": ["1: 打ち歩詰めの手が合法手に無いことを確認する", "2: 玉の往復で4回目の同一局面が引分になることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_rules() {
    const ShogiGame game(Color::Black);
    const ShogiGame::State drop{Position::from_sfen("7nk/9/7G1/9/9/9/9/9/4K4 b P 1")};
    const ShogiMove pawn{{std::nullopt, Square{1, 2}, PieceType::Pawn, false}};
    const auto moves = game.legal_moves(drop);
    require(std::find(moves.begin(), moves.end(), pawn) == moves.end(), "打ち歩詰めが合法手にある");

    ShogiGame::State history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
    const auto step = [](Square from, Square to) { return ShogiMove{{from, to, PieceType::None, false}}; };
    for (int i = 0; i < 3; ++i) {
        require(!game.terminal(history).has_value(), "早すぎる終局");
        history = game.apply(history, step({5, 9}, {5, 8}));
        history = game.apply(history, step({5, 1}, {5, 2}));
        history = game.apply(history, step({5, 8}, {5, 9}));
        history = game.apply(history, step({5, 2}, {5, 1}));
    }
    require(game.terminal(history) == Outcome::Draw, "千日手が引分でない");
}

/* {"責務": "test_promotion: 誤証明と混入は昇格不可であることを確認する", "処理": ["1: 3種の判定を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_promotion() {
    const PromotionThresholds thresholds{10, 0.5};
    require(judge_promotion({0, 10, 0.6, false}, thresholds) == PromotionDecision::Promote, "昇格");
    require(judge_promotion({0, 9, 0.9, false}, thresholds) == PromotionDecision::Hold, "対局不足");
    require(judge_promotion({1, 99, 0.9, false}, thresholds) == PromotionDecision::Reject, "誤証明");
    require(judge_promotion({0, 99, 0.9, true}, thresholds) == PromotionDecision::Reject, "混入");
}

} // namespace

/* {"責務": "main: 全試験を実行する", "処理": ["1: 試験を順に実行し失敗を報告する"], "引数": {}, "戻り値": {"code": "成功0、失敗1"}, "副作用": "出力", "エラー": "例外は戻り値にする"} */
int main() {
    try {
        test_mates();
        test_rules();
        test_promotion();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
