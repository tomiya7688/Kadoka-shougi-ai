#include "kadoka/gaka/art_benchmark.hpp"

#include "kadoka/movegen.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::gaka {
namespace {

// Elo 式の係数（400 点で勝率が 10 倍になる）
constexpr double kEloScale = 400.0;

/* {
  "責務": "require_finite_scores: ArtScore の列が空でなく、すべて有限であることを確かめる",
  "処理": ["1: 空なら例外", "2: 有限でない値があれば例外"],
  "引数": ["scores: 検査する列", "name: エラーに出す列の名前"],
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void require_finite_scores(const std::vector<double>& scores, const char* name) {
    if (scores.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
    for (const double score : scores) {
        if (!std::isfinite(score))
            throw std::invalid_argument(std::string(name) + " must contain finite values");
    }
}

} // namespace

/* {
  "責務": "estimate_rating: 対局結果から Gaka の Rating を Elo 式で推定する",
  "処理": ["1: 結果が空、または相手 Rating が有限でなければ例外にする", "2: 得点率を（得点 + 0.5）/（局数 + 1）で求める", "3: 相手 Rating + 400 * log10(s / (1 - s)) を返す"],
  "引数": ["outcomes: Gaka 側から見た各局の結果", "opponent_rating: 相手の Rating"],
  "戻り値": "推定 Rating",
  "副作用": "なし",
  "エラー": "結果が空、または相手 Rating が有限でない時は std::invalid_argument"
} */
double estimate_rating(const std::vector<GameOutcome>& outcomes, double opponent_rating) {
    if (outcomes.empty())
        throw std::invalid_argument("estimate_rating: outcomes must not be empty");
    if (!std::isfinite(opponent_rating))
        throw std::invalid_argument("estimate_rating: opponent_rating must be finite");
    double points = 0.0;
    for (const GameOutcome outcome : outcomes) {
        switch (outcome) {
        case GameOutcome::Win:
            points += 1.0;
            break;
        case GameOutcome::Draw:
            points += 0.5;
            break;
        case GameOutcome::Loss:
            break;
        default:
            throw std::invalid_argument("estimate_rating: unknown GameOutcome");
        }
    }
    const auto games = static_cast<double>(outcomes.size());
    const double rate = (points + 0.5) / (games + 1.0);
    return opponent_rating + kEloScale * std::log10(rate / (1.0 - rate));
}

/* {
  "責務": "compare_on_off: 同じ局面の ON と OFF の ArtScore を対応づけて比べる",
  "処理": ["1: 両者の件数が同じで空でないことを確かめる", "2: 各局面の差（ON - OFF）を数えて平均する", "3: 平均と勝ち数を返す"],
  "引数": ["on_scores: ON 側の ArtScore（局面順）", "off_scores: OFF 側の ArtScore（局面順）"],
  "戻り値": "OnOffComparison",
  "副作用": "なし",
  "エラー": "件数の不一致・空・有限でない値は std::invalid_argument"
} */
OnOffComparison compare_on_off(const std::vector<double>& on_scores, const std::vector<double>& off_scores) {
    require_finite_scores(on_scores, "on_scores");
    require_finite_scores(off_scores, "off_scores");
    if (on_scores.size() != off_scores.size())
        throw std::invalid_argument("compare_on_off: on_scores and off_scores must have the same size");

    OnOffComparison result;
    double sum_on = 0.0;
    double sum_off = 0.0;
    for (std::size_t i = 0; i < on_scores.size(); ++i) {
        sum_on += on_scores[i];
        sum_off += off_scores[i];
        if (on_scores[i] > off_scores[i])
            ++result.on_better;
        else if (off_scores[i] > on_scores[i])
            ++result.off_better;
        else
            ++result.equal;
    }
    const auto count = static_cast<double>(on_scores.size());
    result.mean_on = sum_on / count;
    result.mean_off = sum_off / count;
    result.mean_delta = result.mean_on - result.mean_off;
    return result;
}

/* {
  "責務": "evaluate_against_control: 選ばれた手を、合法手を一様に選ぶ対照と比べる",
  "処理": ["1: 選択に手があるか確かめる", "2: 合法手を生成し、無ければ例外にする", "3: 各合法手の後の ArtScore の平均を対照とする", "4: 選ばれた手の ArtScore との差を利得として返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定", "selection: 選ばれた手の結果"],
  "戻り値": "ControlEvaluation",
  "副作用": "なし",
  "エラー": "合法手が無い、または選択に手が無い時は std::invalid_argument"
} */
ControlEvaluation evaluate_against_control(const shogi::Position& position, RenderPreset preset,
                                           const ArtEvaluatorConfig& config, const SelectionResult& selection) {
    if (!selection.move.has_value())
        throw std::invalid_argument("evaluate_against_control: selection has no move");
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty())
        throw std::invalid_argument("evaluate_against_control: position has no legal moves");

    double sum = 0.0;
    for (const shogi::Move& move : legal)
        sum += art_score_of_position(position.after_move(move), preset, config).score;

    ControlEvaluation result;
    result.legal_moves = legal.size();
    result.control_art_score = sum / static_cast<double>(legal.size());
    result.selected_art_score = selection.art_score;
    result.gain = result.selected_art_score - result.control_art_score;
    return result;
}

} // namespace kadoka::gaka
