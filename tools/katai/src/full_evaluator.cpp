#include "kadoka/katai/full_evaluator.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/katai/katai_risk.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::katai {

namespace {

// 崩壊が無い手の統合危険度の上限。即詰みを許す手（1.0）と区別するための値（#199）。
constexpr double kNonCollapseCeiling = 0.99;

// {
//   責務: [ReplyOutlook: 1手を指した後の応手全体の見通しを保持する],
//   フィールド: [utilities: 応手ごとの駒の収支（0 以下。低いほど悪い）] [allows_mate: 即詰みにされる応手があるか]
// }
struct ReplyOutlook {
    std::vector<double> utilities{};
    bool allows_mate = false;
};

// {
//   責務: [inspect_replies: 指した後の相手の全応手を調べ、駒の収支と即詰みの有無を求める],
//   処理: [1: 自分の手で取った駒の価値を得点にする] [2: 応手で失う駒の価値を引く]
//         [3: 取り返せるなら相手の駒の価値を戻し、0 以下・下限以上に収める]
//         [4: 王手の応手で自分に合法手が無ければ即詰みとする],
//   引数: [before: 指す前の局面] [move: 指す手] [full_loss: 収支の下限（正の点）],
//   戻り値: [outlook: 応手の収支と即詰みの有無]
// }
ReplyOutlook inspect_replies(const shogi::Position& before, const Move& move, const double full_loss) {
    const shogi::Color mover = before.side_to_move();
    const shogi::Position after = before.after_move(move);
    const shogi::Piece& taken = before.at(move.to);
    const double gain = taken.empty() ? 0.0 : bad_move::piece_loss_value(taken.type);

    ReplyOutlook outlook;
    for (const Move& reply : shogi::generate_legal_moves(after)) {
        const shogi::Position next = after.after_move(reply);
        const shogi::Piece& target = after.at(reply.to);
        double utility = gain;
        if (!target.empty() && target.color == mover) {
            utility -= bad_move::piece_loss_value(target.type);
            // 利きがある時だけ合法手を作り、ピンされた駒の取り返しを除く。
            if (shogi::is_square_attacked(next, reply.to, mover)) {
                const auto answers = shogi::generate_legal_moves(next);
                const bool can_recapture = std::any_of(answers.begin(), answers.end(),
                                                       [&reply](const Move& answer) { return answer.to == reply.to; });
                if (can_recapture)
                    utility += bad_move::piece_loss_value(next.at(reply.to).type);
            }
        }
        outlook.utilities.push_back(std::clamp(utility, -full_loss, 0.0));
        if (!outlook.allows_mate && shogi::is_in_check(next, mover) && shogi::generate_legal_moves(next).empty())
            outlook.allows_mate = true;
    }
    return outlook;
}

} // namespace

// {
//   責務: [KataiFusion::name: 方式名を返す],
//   戻り値: [name: "katai_fusion_v1"]
// }
std::string KataiFusion::name() const {
    return "katai_fusion_v1";
}

// {
//   責務: [KataiFusion::fuse: badness・risk・collapse を統合危険度にする],
//   処理: [1: 前2件を加重平均する] [2: collapse で 1.0 側へ引き上げる],
//   引数: [inputs: 3件の入力],
//   戻り値: [score: 統合危険度。前2件が欠損なら nullopt],
//   エラー: [件数や値の不正は std::invalid_argument]
// }
std::optional<double> KataiFusion::fuse(std::span<const score_fusion::FusionInput> inputs) const {
    if (inputs.size() != 3)
        throw std::invalid_argument("katai fusion needs badness, risk and collapse");
    const auto average = score_fusion::WeightedFusion{}.fuse(inputs.first(2));
    if (!average)
        return std::nullopt;
    const double collapse = std::clamp(inputs[2].value.value_or(0.0), 0.0, 1.0);
    return collapse + (1.0 - collapse) * kNonCollapseCeiling * std::clamp(*average, 0.0, 1.0);
}

// {
//   責務: [FullEngineEvaluator: 設定を検査し、集約方式と統合方式を用意する],
//   引数: [base: 元の評価器] [config: 設定] [should_stop: 中断判定] [fusion: 統合方式],
//   エラー: [設定が不正なら std::invalid_argument]
// }
FullEngineEvaluator::FullEngineEvaluator(const bad_move::BadMoveEvaluator& base, FullEngineConfig config,
                                         std::function<bool()> should_stop,
                                         std::shared_ptr<const score_fusion::ScoreFusion> fusion)
    : base_(base), config_(std::move(config)), fusion_(std::move(fusion)), should_stop_(std::move(should_stop)) {
    const auto errors = validate_full_engine_config(config_);
    if (!errors.empty())
        throw std::invalid_argument(errors.front());
    if (config_.risk_strategy == "cvar")
        strategy_ = std::make_unique<risk_search::CvarStrategy>(config_.cvar_alpha);
    else
        strategy_ = std::make_unique<risk_search::WorstCaseStrategy>();
    if (!fusion_)
        fusion_ = std::make_shared<KataiFusion>();
}

// {
//   責務: [FullEngineEvaluator::name: 元の評価器の名前を返す],
//   戻り値: [name: 評価器名]
// }
std::string_view FullEngineEvaluator::name() const noexcept {
    return base_.name();
}

// {
//   責務: [FullEngineEvaluator::evaluate: 応手危険度と統合を重ねた評価を返す],
//   処理: [1: 元の評価を検査する] [2: 応手を調べる（打ち切り後は risk=1.0）]
//         [3: 元の risk・collapse があれば大きい方を採る] [4: 統合して badness にする],
//   引数: [position: 局面] [legal_moves: 合法手],
//   戻り値: [evaluation: 入力順の評価],
//   エラー: [契約違反は std::invalid_argument]
// }
bad_move::BadMoveEvaluation FullEngineEvaluator::evaluate(const shogi::Position& position,
                                                          std::span<const Move> legal_moves) const {
    bad_move::BadMoveEvaluation evaluation = base_.evaluate(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);

    bool stopped = false;
    for (bad_move::BadMoveScore& score : evaluation.moves) {
        stopped = stopped || (should_stop_ && should_stop_());
        double risk = 1.0;
        double collapse = 0.0;
        if (!stopped) {
            const ReplyOutlook outlook = inspect_replies(position, score.move, config_.full_loss_value);
            // 応手が無い手は相手を詰ませる手なので、危険度は 0 とする。
            risk = risk_from_replies(*strategy_, outlook.utilities, 0.0, -config_.full_loss_value).value_or(0.0);
            collapse = outlook.allows_mate ? 1.0 : 0.0;
        }
        score.risk = std::max(score.risk.value_or(0.0), risk);
        score.collapse = std::max(score.collapse.value_or(0.0), collapse);

        const std::array<score_fusion::FusionInput, 3> inputs{{
            {score.badness, 1.0, config_.badness_weight, 1.0},
            {score.risk, 1.0, config_.risk_weight, 1.0},
            {score.collapse, 1.0, 1.0, 1.0},
        }};
        // 統合できない手は最も危険とみなす。
        score.badness = std::clamp(fusion_->fuse(inputs).value_or(1.0), 0.0, 1.0);
    }
    return evaluation;
}

} // namespace kadoka::katai
