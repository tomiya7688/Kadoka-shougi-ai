#include "kadoka/tsumeru/attack_metrics.hpp"
#include "kadoka/tsumeru/label_dataset.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;
using kadoka::tsumeru::AttackMetrics;
using kadoka::tsumeru::compute_attack_metrics;
using kadoka::tsumeru::DatasetSplit;
using kadoka::tsumeru::GameResult;
using kadoka::tsumeru::LabelRecord;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::TsumeLabel;
using kadoka::tsumeru::VerificationState;

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "near": "2つの実数が許容差以内で等しいかを判定する" },
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容差" },
  "戻り値": { "same": "許容差以内なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double a, const double b, const double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

// 1手詰の局面（mate_proof テストと同じ）
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";

void test_label_positive_negative_unknown() {
    const ProofBudget budget;
    const LabelRecord positive =
        kadoka::tsumeru::label_position(Position::from_sfen(kMateInOne), 1, budget, "game-a", "test");
    require(positive.label == TsumeLabel::Positive, "1手詰は正のラベルになるべき");
    require(positive.verification == VerificationState::Verified, "正のラベルは再検証済みであるべき");
    require(positive.sfen == Position::from_sfen(kMateInOne).to_sfen(), "局面を SFEN で保存するべき");
    require(positive.provenance == "test" && positive.game_id == "game-a", "出自と対局 ID を保存するべき");

    const LabelRecord negative = kadoka::tsumeru::label_position(Position::startpos(), 1, budget, "game-b", "test");
    require(negative.label == TsumeLabel::Negative, "初期局面は王手限定の1手詰が無いので負のラベル");
    require(negative.verification == VerificationState::NotApplicable, "負のラベルには証明が無い");

    ProofBudget tiny;
    tiny.node_limit = 1;
    const LabelRecord unknown =
        kadoka::tsumeru::label_position(Position::from_sfen(kMateInOne), 1, tiny, "game-c", "test");
    require(unknown.label == TsumeLabel::Unknown, "予算切れは未確定であるべき");
}

void test_split_is_by_game_and_reproducible() {
    std::vector<LabelRecord> records;
    for (int game = 0; game < 40; ++game) {
        for (int position = 0; position < 3; ++position) {
            LabelRecord record;
            record.game_id = "game-" + std::to_string(game);
            record.sfen = "sfen-" + std::to_string(position);
            records.push_back(record);
        }
    }
    const DatasetSplit first = kadoka::tsumeru::split_by_game(records, 11);
    const DatasetSplit second = kadoka::tsumeru::split_by_game(records, 11);
    require(first.train.size() + first.valid.size() + first.test.size() == records.size(),
            "分割で件数が失われないべき");
    require(first.train.size() == second.train.size() && first.test.size() == second.test.size() &&
                first.valid.size() == second.valid.size(),
            "同じ seed なら同じ分割になるべき");

    // 同じ対局の局面は1つの分割にだけ入る
    auto contains_game = [](const std::vector<LabelRecord>& part, const std::string& game) {
        for (const LabelRecord& record : part) {
            if (record.game_id == game) {
                return true;
            }
        }
        return false;
    };
    for (int game = 0; game < 40; ++game) {
        const std::string id = "game-" + std::to_string(game);
        const int places = static_cast<int>(contains_game(first.train, id)) +
                           static_cast<int>(contains_game(first.valid, id)) +
                           static_cast<int>(contains_game(first.test, id));
        require(places == 1, "対局の局面は1つの分割だけに入るべき");
    }
}

void test_verification_failures_are_collected() {
    LabelRecord ok;
    ok.verification = VerificationState::Verified;
    LabelRecord bad;
    bad.verification = VerificationState::Failed;
    bad.game_id = "game-x";
    const auto failures = kadoka::tsumeru::collect_verification_failures({ok, bad, ok});
    require(failures.size() == 1 && failures[0].game_id == "game-x", "再検証に失敗した記録だけを集めるべき");
}

void test_wilson_interval_and_unknown_exclusion() {
    std::vector<GameResult> results;
    for (int i = 0; i < 8; ++i) {
        results.push_back(GameResult::AttackWin);
    }
    for (int i = 0; i < 2; ++i) {
        results.push_back(GameResult::AttackLoss);
    }
    const AttackMetrics plain = compute_attack_metrics(results);
    require(near(plain.win_rate, 0.8, 1e-12), "勝率は 8/10 のはず");
    require(near(plain.ci_low, 0.4902, 0.002) && near(plain.ci_high, 0.9432, 0.002),
            "Wilson 95% 区間は約 [0.4902, 0.9432] のはず");

    for (int i = 0; i < 5; ++i) {
        results.push_back(GameResult::Unknown);
    }
    const AttackMetrics with_unknown = compute_attack_metrics(results);
    require(with_unknown.unknowns == 5, "未確定を数えるべき");
    require(near(with_unknown.win_rate, 0.8, 1e-12), "未確定は分母から除くべき");
}

void test_empty_and_all_wins() {
    const AttackMetrics empty = compute_attack_metrics({});
    require(empty.win_rate == 0.0 && empty.ci_low == 0.0 && empty.ci_high == 1.0, "件数0では勝率0、区間 [0, 1] のはず");
    const AttackMetrics wins = compute_attack_metrics({GameResult::AttackWin, GameResult::AttackWin});
    require(near(wins.win_rate, 1.0, 1e-12) && wins.ci_high <= 1.0 + 1e-12 && wins.ci_low >= 0.0,
            "全勝でも区間は [0, 1] の内側にあるべき");
}

} // namespace

int main() {
    test_label_positive_negative_unknown();
    test_split_is_by_game_and_reproducible();
    test_verification_failures_are_collected();
    test_wilson_interval_and_unknown_exclusion();
    test_empty_and_all_wins();
    return 0;
}
