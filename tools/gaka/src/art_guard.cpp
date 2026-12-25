#include "kadoka/gaka/art_guard.hpp"

#include "kadoka/movegen.hpp"

#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::gaka {
namespace {

// 理由の文字列（art_selector と同じ語を使う）
constexpr const char* kReasonNoLegalMoves = "no_legal_moves";
constexpr const char* kReasonSelected = "selected";

/* {
  "責務": "validate_guard_input: ガードつき選択の入力（設定・epsilon・将棋値関数）を検査する",
  "処理": ["1: 絵評価器の設定を検査する", "2: epsilon が有限かつ0以上か確かめる", "3: NearEqual なら将棋値関数があるか確かめる"],
  "引数": ["config: 絵評価器の設定", "guard: ガード preset", "epsilon: 許容差", "shogi_value: 将棋値関数"],
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void validate_guard_input(const ArtEvaluatorConfig& config, StrengthGuard guard, double epsilon,
                          const ShogiValueFn& shogi_value) {
    validate_art_evaluator_config(config);
    if (!std::isfinite(epsilon) || epsilon < 0.0)
        throw std::invalid_argument("select_guarded_painting: epsilon must be a finite value of 0 or more");
    if (guard == StrengthGuard::NearEqual && !shogi_value)
        throw std::invalid_argument("select_guarded_painting: NearEqual needs a shogi value function");
    if (guard != StrengthGuard::Pure && guard != StrengthGuard::NearEqual)
        throw std::invalid_argument("select_guarded_painting: unknown StrengthGuard");
}

} // namespace

/* {
  "責務": "guard_preset_name: ガード preset の名前を返す",
  "処理": ["1: guard ごとの固定文字列を返す"],
  "引数": ["guard: ガード preset"],
  "戻り値": "preset 名",
  "副作用": "なし",
  "エラー": "定義外の値は unknown"
} */
std::string_view guard_preset_name(StrengthGuard guard) noexcept {
    switch (guard) {
    case StrengthGuard::Pure:
        return "GAKA_PURE";
    case StrengthGuard::NearEqual:
        return "GAKA_NEAR_EQUAL";
    }
    return "unknown";
}

/* {
  "責務": "select_guarded_painting: ガードの規則で候補を絞り、その中で手後の ArtScore が最大の手を選ぶ",
  "処理": ["1: 入力を検査する", "2: 合法手を生成する", "3: Pure なら全合法手を候補にする", "4: NearEqual なら将棋値の最大から epsilon 以内の手を候補にする", "5: 候補の手後 ArtScore が最大の手を選ぶ（同点は先に出た手を残す）"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定", "guard: ガード preset", "epsilon: NearEqual の許容差", "shogi_value: 将棋値関数"],
  "戻り値": "GuardedSelection",
  "副作用": "なし",
  "エラー": "入力が不正、または将棋値が有限でない時は std::invalid_argument"
} */
GuardedSelection select_guarded_painting(const shogi::Position& position, RenderPreset preset,
                                         const ArtEvaluatorConfig& config, StrengthGuard guard, double epsilon,
                                         const ShogiValueFn& shogi_value) {
    validate_guard_input(config, guard, epsilon, shogi_value);

    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    GuardedSelection result;
    result.selection.candidates = legal.size();
    if (legal.empty()) {
        result.selection.reason = kReasonNoLegalMoves;
        return result;
    }

    // ガードを通った手の添字（Pure では全合法手）
    std::vector<std::size_t> candidates;
    if (guard == StrengthGuard::Pure) {
        candidates.reserve(legal.size());
        for (std::size_t i = 0; i < legal.size(); ++i)
            candidates.push_back(i);
    } else {
        std::vector<double> values;
        values.reserve(legal.size());
        double best = 0.0;
        for (std::size_t i = 0; i < legal.size(); ++i) {
            const double value = shogi_value(position, legal[i]);
            if (!std::isfinite(value))
                throw std::invalid_argument("select_guarded_painting: shogi value must be finite");
            values.push_back(value);
            if (i == 0 || value > best)
                best = value;
        }
        for (std::size_t i = 0; i < legal.size(); ++i) {
            if (values[i] >= best - epsilon)
                candidates.push_back(i);
        }
    }
    result.guard_candidates = candidates.size();

    // 候補の中で手後の ArtScore が最大の手（strict な比較で同点は先の手を残す）
    double best_art = 0.0;
    std::size_t best_index = candidates.front();
    for (std::size_t order = 0; order < candidates.size(); ++order) {
        const std::size_t index = candidates[order];
        const double art = art_score_of_position(position.after_move(legal[index]), preset, config).score;
        if (order == 0 || art > best_art) {
            best_art = art;
            best_index = index;
        }
    }

    result.selection.move = legal[best_index];
    result.selection.value = best_art;
    result.selection.art_score = best_art;
    result.selection.similarity = std::nullopt;
    result.selection.reason = kReasonSelected;
    return result;
}

} // namespace kadoka::gaka
