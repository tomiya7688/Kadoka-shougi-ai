#include "kadoka/trap_mouse/trap_pipeline.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::trap_mouse {

// {
//   責務: [make_reply_distribution: 合法応手ごとの評価と、相手応手の予測確率を組み合わせて罠の候補の応手分布を作る],
//   処理: [1: 評価の数と合法応手の数が一致することを検証する] [2: 評価が有限であることを検証する] [3: 予測の確率と評価を応手の順に組み合わせる],
//   引数: [prediction: 局面の相手応手分布の予測（合法応手の順）] [reply_values: 各合法応手を指した後の手番側から見た評価（合法応手の順）],
//   戻り値: [TrapCandidateInput::replies に入れる応手分布],
//   副作用: [なし],
//   エラー: [個数の不一致・非有限の評価はinvalid_argument]
// }
std::vector<ReplyEvaluation> make_reply_distribution(const OpponentPrediction& prediction,
                                                     const std::span<const double> reply_values) {
    if (prediction.probabilities.size() != reply_values.size())
        throw std::invalid_argument("reply values must match the predicted legal replies");
    std::vector<ReplyEvaluation> replies;
    replies.reserve(reply_values.size());
    for (std::size_t i = 0; i < reply_values.size(); ++i) {
        if (!std::isfinite(reply_values[i]))
            throw std::invalid_argument("reply value must be finite");
        replies.push_back(ReplyEvaluation{reply_values[i], prediction.probabilities[i]});
    }
    return replies;
}

// {
//   責務: [make_trap_candidates: 根の手ごとの評価と相手の応手予測を、罠の選択へ渡す TrapCandidateInput の並びへ変換する],
//   処理: [1: 各根の手について、応手の評価と予測を組み合わせて応手分布を作る] [2: 手番が後手なら値の符号を反転し、保存時の視点（先手の視点）へ揃える] [3: 入力の順を保って返す],
//   引数: [sources: 根の手ごとの評価と予測（根の合法手の順）] [mover_is_black: 手番が先手ならtrue（choose_trap_move の mover_is_black と同じ値を渡す）],
//   戻り値: [保存時の視点の候補。choose_trap_move へそのまま渡せる],
//   副作用: [なし],
//   エラー: [基礎評価・応手評価が非有限、または応手評価の個数と予測の個数が一致しない時は invalid_argument]
// }
std::vector<TrapCandidateInput> make_trap_candidates(const std::span<const RootCandidateSource> sources,
                                                     const bool mover_is_black) {
    // 後手番の値は符号を反転し、choose_trap_move の orient_candidates で手番側へ戻る保存時の視点にする。
    const double sign = mover_is_black ? 1.0 : -1.0;
    std::vector<TrapCandidateInput> candidates;
    candidates.reserve(sources.size());
    for (const RootCandidateSource& source : sources) {
        if (!std::isfinite(source.base_value))
            throw std::invalid_argument("base value must be finite");
        TrapCandidateInput candidate;
        candidate.move_id = source.move_id;
        candidate.robust_value = sign * source.base_value;
        candidate.induces_forced_loss = source.induces_forced_loss;
        candidate.refuted_by_deep_search = source.refuted_by_deep_search;
        // 応手が無い（終局）時は、予測の個数も 0 でなければ make_reply_distribution が拒否する。
        std::vector<double> values;
        values.reserve(source.reply_values.size());
        for (const double value : source.reply_values)
            values.push_back(sign * value);
        candidate.replies = make_reply_distribution(source.prediction, values);
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

// {
//   責務: [choose_trap_move: 基礎エンジンの候補から、手番側の視点へ揃え、窓と上限で絞り、罠を選ぶ一連の処理を行う],
//   処理: [1: 保存時の視点の候補を手番側へ揃える] [2: 詰み誘発・否定を除き、窓と上限で候補を絞る] [3: 絞った候補の中から罠を選ぶ（取消は baseline）],
//   引数: [request: 罠の選択の入力],
//   戻り値: [絞った候補と選択結果。候補が無い時は decision.index が無し],
//   副作用: [なし],
//   エラー: [候補・信頼度・重みの値が不正ならinvalid_argument]
// }
TrapMoveResult choose_trap_move(const TrapMoveRequest& request) {
    // 先後の符号を揃えてから、窓と上限で候補を絞る。
    const std::vector<TrapCandidateInput> oriented = orient_candidates(request.base_lines, request.mover_is_black);
    TrapMoveResult result;
    result.candidates = generate_trap_candidates(oriented, request.generation);
    result.decision = select_trap_move(result.candidates, request.model_confidence, request.weights);
    return result;
}

} // namespace kadoka::trap_mouse
