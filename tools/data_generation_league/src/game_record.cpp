#include "kadoka/datagen/game_record.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "risk_tier: 安全状態を選択の優先順位（小さいほど優先）に変換する",
  "引数": "risk: 安全状態",
  "戻り値": "0（proven_win）から4（proven_loss）の順位",
  "処理": "列挙子を表の順で返す",
  "補足": "順位の表は #500 の優先順（証明勝ち > 安全確認 > 未検査 > 危険 > 証明負け）"
} */
int risk_tier(RiskStatus risk) {
    switch (risk) {
    case RiskStatus::proven_win:
        return 0;
    case RiskStatus::safe_checked:
        return 1;
    case RiskStatus::unchecked:
        return 2;
    case RiskStatus::dangerous:
        return 3;
    case RiskStatus::proven_loss:
        return 4;
    }
    throw std::invalid_argument("unknown risk status");
}

/* {
  "責務": "worst_or_lowest: 検査済みの最悪応手scoreを比較用の値にする。未確認は最小値として扱う",
  "引数": "worst: 検査した最悪応手のscore（未確認は std::nullopt）",
  "戻り値": "worst の値。未確認なら負の無限大",
  "処理": "値があればそのまま、無ければ負の無限大を返す",
  "補足": "未確認の候補を least-bad の選択で有利に扱わないため（#500）"
} */
double worst_or_lowest(const std::optional<double>& worst) {
    return worst ? *worst : -std::numeric_limits<double>::infinity();
}

/* {
  "責務": "require_text: 空でない文字列の必須項目を検査する",
  "引数": "value: 検査する値 / field: 違反時に示す項目名",
  "戻り値": "なし。空なら std::invalid_argument を送出する",
  "処理": "文字列が空かを確かめる",
  "補足": "項目名は英語の識別子で書く（例外文の一部）"
} */
void require_text(const std::string& value, const char* field) {
    if (value.empty())
        throw std::invalid_argument(std::string(field) + " must not be empty");
}

/* {
  "責務": "require_probability: 0以上1以下の有限な値を検査する",
  "引数": "value: 検査する値 / field: 違反時に示す項目名",
  "戻り値": "なし。範囲外なら std::invalid_argument を送出する",
  "処理": "有限性と範囲を確かめる",
  "補足": "選択確率と信頼度に使う（#500）"
} */
void require_probability(double value, const char* field) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(field) + " must be a finite value in [0, 1]");
}

} // namespace

/* {
  "責務": "validate_game_record: 生成局の記録が保存の規則を満たすかを検査する",
  "引数": "record: 検査する生成局の記録",
  "戻り値": "なし。違反があれば理由を含む std::invalid_argument を送出する",
  "処理": "ID・job_key・参加者・設定hashの空欄、開始由来と親IDの対応、外部棋譜の利用範囲、停止理由と結果の整合（打切りは引分にしない）、手ごとの件数・確率・信頼度の範囲、CPU時間の有限性と非負を順に確かめる",
  "補足": "初期局面で親IDがある、または分岐で親IDが無い場合は拒否する（#500）。合法性・終局の再生は別の試験で行う"
} */
void validate_game_record(const GameRecord& record) {
    require_text(record.game_id, "game_id");
    require_text(record.job_key, "job_key");
    require_text(record.black_id, "black_id");
    require_text(record.white_id, "white_id");
    require_text(record.participant_config_hash, "participant_config_hash");

    // 初期局面は親を持たず、分岐（prefix・archive）は親を必ず持つ（#500）
    if (record.start_kind == StartKind::initial_position) {
        if (!record.parent_game_id.empty())
            throw std::invalid_argument("initial position must not have parent_game_id");
    } else {
        require_text(record.parent_game_id, "parent_game_id");
        if (record.parent_game_id == record.game_id)
            throw std::invalid_argument("parent_game_id must differ from game_id");
    }

    // 外部棋譜は利用範囲の記録が無いと拒否する。それ以外の出所に利用範囲は付けない（#428 の確認まで）
    if (record.source == SourceKind::external_kifu)
        require_text(record.usage_scope, "usage_scope");
    else if (!record.usage_scope.empty())
        throw std::invalid_argument("usage_scope is allowed only for external_kifu");

    // 打切りや異常は結果を引分や敗北にせず未観測として保存する（#500）
    if (record.termination == Termination::normal_end) {
        if (record.result == GameResult::unobserved)
            throw std::invalid_argument("normal_end requires an observed result");
        if (record.moves.empty())
            throw std::invalid_argument("normal_end requires at least one move");
    } else if (record.result != GameResult::unobserved) {
        throw std::invalid_argument("budget_cutoff and abnormal must keep result unobserved");
    }

    for (const auto& move : record.moves) {
        require_text(move.chosen_move, "chosen_move");
        if (move.candidate_count == 0)
            throw std::invalid_argument("candidate_count must be positive");
        if (move.checked_candidate_count > move.candidate_count)
            throw std::invalid_argument("checked_candidate_count must not exceed candidate_count");
        require_probability(move.selection_probability, "selection_probability");
        // 判定元と信頼度は対で保存する。判定元の無い信頼度は拒否する（#500）
        if (move.quality_judge.empty() != !move.quality_confidence.has_value())
            throw std::invalid_argument("quality_judge and quality_confidence must be set together");
        if (move.quality_confidence)
            require_probability(*move.quality_confidence, "quality_confidence");
    }

    // CPU時間は計測した場合だけ値を持つ。計測値は有限かつ非負でなければ拒否する（#500）
    if (record.cpu_seconds && (!std::isfinite(*record.cpu_seconds) || *record.cpu_seconds < 0.0))
        throw std::invalid_argument("cpu_seconds must be a finite non-negative value when measured");
}

/* {
  "責務": "eligible_candidate_indices: 候補手のうち選択に使ってよい集合を、安全状態の優先順で返す",
  "引数": "candidates: 1局面の合法候補（空でないこと）",
  "戻り値": "添字の列（昇順）。最優先の状態に属する候補だけを含む",
  "処理": "proven_win があればそれだけ、無ければ safe_checked、無ければ unchecked、無ければ dangerous、全て proven_loss ならそれ。dangerous の中では worst_observed_reply が最大（未確認は最小扱い）のものだけを残す（least-bad）",
  "補足": "証明済み敗北は他に候補があれば除外する。全候補が危険な場合も合法手を1つ以上返す（#500）。空の候補は std::invalid_argument"
} */
std::vector<std::size_t> eligible_candidate_indices(const std::vector<CandidateRecord>& candidates) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    int best_tier = 4;
    for (const auto& candidate : candidates) {
        if (!std::isfinite(candidate.selector_score))
            throw std::invalid_argument("selector_score must be finite");
        if (candidate.worst_observed_reply && !std::isfinite(*candidate.worst_observed_reply))
            throw std::invalid_argument("worst_observed_reply must be finite when present");
        if (risk_tier(candidate.risk) < best_tier)
            best_tier = risk_tier(candidate.risk);
    }

    std::vector<std::size_t> indices;
    double best_worst = -std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const auto& candidate = candidates[index];
        if (risk_tier(candidate.risk) != best_tier)
            continue;
        if (best_tier == 3) {
            // 全候補が危険な場合は、最悪応手の評価が最も良い（least-bad）ものだけを残す
            const double worst = worst_or_lowest(candidate.worst_observed_reply);
            if (indices.empty() || worst > best_worst) {
                indices.clear();
                best_worst = worst;
            }
            if (worst != best_worst)
                continue;
        }
        indices.push_back(index);
    }
    return indices;
}

} // namespace kadoka::datagen
