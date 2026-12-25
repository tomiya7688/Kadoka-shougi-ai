#undef NDEBUG
#include "kadoka/obake_kadoka/kadoka_engine.hpp"
#include "kadoka/obake_kadoka/kadoka_player.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::obake_kadoka;
using namespace kadoka::shogi::runtime;

namespace {

// 平手の初期局面（先手番）
constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
// 先手の飛車 5i が後手の歩 5e を取れる局面（玉は 1i と 5a）
constexpr const char* kCaptureSfen = "4k4/9/9/9/4p4/9/9/9/4R3K b - 1";
// 先手の玉 5i と歩 1g 9g だけの局面（玉の 5 手が同点になる）
constexpr const char* kTieSfen = "4k4/9/9/9/9/9/P7P/9/4K4 b - 1";
// 先手の玉と歩が全て動けない局面（候補が空になる）
constexpr const char* kEmptySfen = "3LKL3/3PPP3/9/9/9/9/9/9/9 b - 1";
// 先手の玉が無い局面（終局扱い）
constexpr const char* kNoKingSfen = "4k4/9/9/9/9/9/9/9/4R4 b - 1";

PlayerObservation observation_of(const std::string& sfen) {
    PlayerObservation observation;
    observation.sfen = sfen;
    observation.side_to_move = Position::from_sfen(sfen).side_to_move();
    return observation;
}

bool contains_usi(const std::vector<KadokaCandidate>& candidates, const std::string& usi) {
    return std::any_of(candidates.begin(), candidates.end(),
                       [&](const KadokaCandidate& candidate) { return candidate.usi == usi; });
}

bool has_reason(const KadokaChoice& choice, const std::string& reason) {
    return std::find(choice.reasons.begin(), choice.reasons.end(), reason) != choice.reasons.end();
}

ActionResult illegal_result() {
    ActionResult result;
    result.status = ActionResultStatus::Illegal;
    result.reason = "illegal";
    return result;
}

// {
//   責務: [run_sequence: 同じ局面で拒否を返しながら提案列を作る（再現性の検査用）]
//   引数: [
//     player: 提案する Player,
//     sfen: 局面,
//     count: 提案の回数
//   ]
//   戻り値: [
//     提案された USI の列
//   ]
//   副作用: player の内部状態を進める
//   エラー: なし
// }
std::vector<std::string> run_sequence(KadokaPlayer& player, const std::string& sfen, int count) {
    std::vector<std::string> usis;
    for (int i = 0; i < count; ++i) {
        const auto choice = player.propose(observation_of(sfen));
        assert(choice.has_value());
        usis.push_back(choice->usi);
        player.report(*choice, illegal_result());
    }
    return usis;
}

} // namespace

// 不正な手を 1 回返し、その後は合法手を返す探索器（Runtime の拒否通知を記録する）
class RejectThenAcceptEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "reject-then-accept-test";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        SearchResult result;
        result.best_move = calls_ == 0 ? move_from_usi("5i5a") : move_from_usi("7g7f");
        ++calls_;
        return result;
    }

    void observe_move_feedback(const Position&, const Move&, bool accepted) override {
        feedback_.push_back(accepted);
    }

    std::vector<bool> feedback_{};

  private:
    unsigned calls_{0};
};

int main() {
    // 固定 sfen と固定 seed で、拒否を挟んだ提案列が再現する
    {
        KadokaPlayer first(KadokaConfig{}, 12345);
        KadokaPlayer second(KadokaConfig{}, 12345);
        // 上限 3 回までは候補を提案し、4 回目は再試行の上限で投了になる
        const auto lhs = run_sequence(first, kStartSfen, 3);
        const auto rhs = run_sequence(second, kStartSfen, 3);
        assert(lhs == rhs);
        assert(lhs.size() == 3);
        for (const auto& usi : lhs) {
            assert(!usi.empty());
        }
    }

    // 候補は手番側の駒だけから作り、白は向きを反転する
    {
        const Position black = Position::from_sfen("4k4/9/9/9/4P4/9/9/9/4R3K b - 1");
        const auto black_candidates = generate_candidates(black, KadokaConfig{});
        assert(contains_usi(black_candidates, "5e5d"));
        assert(!contains_usi(black_candidates, "5e5f"));

        const Position white = Position::from_sfen("4k4/9/9/9/4p4/9/9/9/4R3K w - 1");
        const auto white_candidates = generate_candidates(white, KadokaConfig{});
        assert(contains_usi(white_candidates, "5e5f"));
        assert(!contains_usi(white_candidates, "5e5d"));
        assert(!contains_usi(white_candidates, "5i5e"));
    }

    // 取れる手は can_capture と selected_here の理由を持つ（揺れなしで最大の候補を選ぶ）
    {
        // 玉の隣へ寄る手と同点にならないよう、駒価値の重みを大きくして取る手を唯一の最善にする
        KadokaConfig config;
        config.noise_weight = 0.0;
        config.material_weight = 100.0;
        KadokaPlayer player(config, 7);
        const auto choice = player.propose(observation_of(kCaptureSfen));
        assert(choice.has_value());
        assert(choice->usi == "5i5e");
        assert(has_reason(*choice, "selected_here"));
        assert(has_reason(*choice, "can_capture"));
        assert(has_reason(*choice, "many_places"));
        assert(choice->action.type == PlayerActionType::Move);
    }

    // 同点の候補は seed 付き乱数で選ばれ、複数の seed で別の候補が出る
    {
        KadokaConfig config;
        config.noise_weight = 0.0;
        std::set<std::string> chosen;
        for (std::uint64_t seed = 1; seed <= 40; ++seed) {
            KadokaPlayer player(config, seed);
            const auto choice = player.propose(observation_of(kTieSfen));
            assert(choice.has_value());
            chosen.insert(choice->usi);
        }
        assert(chosen.size() >= 2);
    }

    // 候補が無い局面は投了を返す（理由 no_candidate）
    {
        KadokaPlayer player(KadokaConfig{}, 3);
        const auto choice = player.propose(observation_of(kEmptySfen));
        assert(choice.has_value());
        assert(choice->action.type == PlayerActionType::Resign);
        assert(has_reason(*choice, "no_candidate"));
        assert(choice->usi.empty());
    }

    // 玉が無い局面は終局として提案しない
    {
        KadokaPlayer player(KadokaConfig{}, 3);
        assert(!player.propose(observation_of(kNoKingSfen)).has_value());
    }

    // 拒否された候補は直後の提案から除かれ、受理で再試行状態が空に戻る
    {
        KadokaConfig config;
        config.noise_weight = 0.0;
        config.material_weight = 100.0;
        KadokaPlayer player(config, 9);
        const auto first = player.propose(observation_of(kCaptureSfen));
        assert(first.has_value() && first->usi == "5i5e");
        player.report(*first, illegal_result());
        assert(player.retry_state().rejection_count() == 1);

        const auto second = player.propose(observation_of(kCaptureSfen));
        assert(second.has_value());
        assert(second->usi != "5i5e");

        ActionResult accepted;
        player.report(*second, accepted);
        assert(player.retry_state().rejection_count() == 0);
        assert(player.retry_state().last_rejected_usi().empty());
    }

    // 上限に達したら合法手一覧から直前拒否候補を除いて選ぶ。一覧が無ければ投了する
    {
        KadokaConfig config;
        config.noise_weight = 0.0;
        config.material_weight = 100.0;
        config.max_attempts_per_turn = 3;
        KadokaPlayer player(config, 11);
        for (int i = 0; i < 3; ++i) {
            const auto choice = player.propose(observation_of(kCaptureSfen));
            assert(choice.has_value());
            player.report(*choice, illegal_result());
        }
        assert(player.retry_state().exhausted());

        const auto resigned = player.propose(observation_of(kCaptureSfen));
        assert(resigned.has_value());
        assert(resigned->action.type == PlayerActionType::Resign);
        assert(has_reason(*resigned, "retry_exhausted"));

        const std::vector<std::string> legal{"5i5e", "4i4h", "1i1h"};
        const auto fallback = player.propose(observation_of(kCaptureSfen), &legal);
        assert(fallback.has_value());
        assert(fallback->usi != player.retry_state().last_rejected_usi());
        assert(std::find(legal.begin(), legal.end(), fallback->usi) != legal.end());
        assert(has_reason(*fallback, "legal_fallback"));
    }

    // 観測の手番と sfen の手番が違う場合は拒否する
    {
        KadokaPlayer player(KadokaConfig{}, 5);
        PlayerObservation observation = observation_of(kStartSfen);
        observation.side_to_move = Color::White;
        bool failed = false;
        try {
            (void)player.propose(observation);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    // 不正な設定は拒否する
    {
        bool failed = false;
        KadokaConfig negative;
        negative.material_weight = -1.0;
        try {
            KadokaPlayer player(negative, 1);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);

        failed = false;
        try {
            KadokaRetryState state(0);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    // 駒価値の表（歩 1、飛 10、龍 12、玉 0）
    {
        assert(material_value(PieceType::Pawn) == 1);
        assert(material_value(PieceType::Rook) == 10);
        assert(material_value(PieceType::Dragon) == 12);
        assert(material_value(PieceType::King) == 0);
    }

    // 自動更新なし: 拒否と受理を重ねても、設定の値は構築時のまま変わらず、同じ提案の列が続く
    {
        KadokaConfig config;
        const KadokaConfig before = config;
        KadokaPlayer player(config, 777);
        const auto first = run_sequence(player, kStartSfen, 3);
        assert(first.size() == 3);

        assert(config.noise_weight == before.noise_weight);
        assert(config.distraction_rate == before.distraction_rate);
        assert(config.material_weight == before.material_weight);
        assert(config.king_guard_weight == before.king_guard_weight);
        assert(config.mobility_weight == before.mobility_weight);
        assert(config.memory_weight == before.memory_weight);
        assert(config.max_attempts_per_turn == before.max_attempts_per_turn);
    }

    // 一局の記憶: 拒否は回数に応じて減点され、受理は回数だけを数え、リセットで空へ戻る
    {
        KadokaEpisodeMemory memory;
        memory.record_rejection("7g7f");
        memory.record_rejection("7g7f");
        assert(memory.penalty("7g7f", 6.0) == 12.0);
        assert(memory.penalty("2g2f", 6.0) == 0.0);
        memory.record_acceptance("2g2f");
        assert(memory.accepted_count() == 1);
        memory.reset();
        assert(memory.penalty("7g7f", 6.0) == 0.0);
        assert(memory.accepted_count() == 0);
    }

    // ルール仮説: 同じ型の手は同じキーになり、拒否と受理の回数から有界な評価値を作る。リセットで空へ戻る
    {
        const std::vector<KadokaCandidate> candidates =
            generate_candidates(Position::from_sfen(kStartSfen), KadokaConfig{});
        const auto find_candidate = [&](const std::string& usi) {
            return std::find_if(candidates.begin(), candidates.end(),
                                [&](const KadokaCandidate& candidate) { return candidate.usi == usi; });
        };
        const auto pawn_a = find_candidate("7g7f");
        const auto pawn_b = find_candidate("2g2f");
        assert(pawn_a != candidates.end() && pawn_b != candidates.end());
        assert(!pawn_a->hypothesis.empty());
        assert(pawn_a->hypothesis == pawn_b->hypothesis);

        KadokaEpisodeMemory memory;
        assert(memory.hypothesis_score(pawn_a->hypothesis) == 0.0);
        memory.record_rejection("7g7f", pawn_a->hypothesis);
        memory.record_rejection("2g2f", pawn_b->hypothesis);
        memory.record_acceptance("7g7f", pawn_a->hypothesis);
        // (受理 1 - 拒否 2) / (1 + 1 + 2) = -0.25
        assert(std::abs(memory.hypothesis_score(pawn_a->hypothesis) + 0.25) < 1e-12);
        // 空のキーは仮説を更新しない
        memory.record_rejection("9h9i");
        assert(memory.hypothesis_score("") == 0.0);
        memory.reset();
        assert(memory.hypothesis_score(pawn_a->hypothesis) == 0.0);
    }

    // 気散らし: 同じ seed なら同じ列になり、率 0 では起きず、率 1 では必ず理由と予算倍率を持つ
    {
        KadokaConfig always;
        always.distraction_rate = 1.0;
        KadokaConfig never;
        never.distraction_rate = 0.0;

        KadokaDistraction first(7);
        KadokaDistraction second(7);
        for (int turn = 0; turn < 50; ++turn) {
            const KadokaDistractionEvent lhs = first.roll(always);
            const KadokaDistractionEvent rhs = second.roll(always);
            assert(lhs.active == rhs.active && lhs.code == rhs.code);
            assert(lhs.active);
            assert(lhs.code == "mikan" || lhs.code == "window" || lhs.code == "sound");
            assert(lhs.budget_scale == 1.0 - always.distraction_budget_drop);
        }

        KadokaDistraction quiet(7);
        for (int turn = 0; turn < 50; ++turn) {
            const KadokaDistractionEvent event = quiet.roll(never);
            assert(!event.active && event.code.empty() && event.budget_scale == 1.0);
        }

        bool failed = false;
        try {
            KadokaConfig invalid;
            invalid.distraction_rate = 1.5;
            (void)quiet.roll(invalid);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    // 気散らしは手の選択を変えない（同じ seed なら率 0 と率 1 で同じ手を提案し、理由だけが付く）
    {
        KadokaConfig quiet;
        quiet.distraction_rate = 0.0;
        KadokaConfig loud = quiet;
        loud.distraction_rate = 1.0;

        KadokaPlayer calm(quiet, 99);
        KadokaPlayer noisy(loud, 99);
        for (int turn = 0; turn < 5; ++turn) {
            const auto calm_choice = calm.propose(observation_of(kStartSfen));
            const auto loud_choice = noisy.propose(observation_of(kStartSfen));
            assert(calm_choice.has_value() && loud_choice.has_value());
            assert(calm_choice->usi == loud_choice->usi);
            assert(calm_choice->distraction.empty());
            assert(!loud_choice->distraction.empty());
            assert(loud_choice->budget_scale == 1.0 - loud.distraction_budget_drop);
        }
    }

    // 一局の記憶は Player の拒否で増え、reset_episode で消える
    {
        KadokaConfig config;
        config.noise_weight = 0.0;
        KadokaPlayer player(config, 5);
        const auto choice = player.propose(observation_of(kCaptureSfen));
        assert(choice.has_value());
        player.report(*choice, ActionResult{ActionResultStatus::Illegal, std::nullopt});
        assert(player.episode_memory().penalty(choice->usi, config.memory_weight) == config.memory_weight);
        player.reset_episode();
        assert(player.episode_memory().penalty(choice->usi, config.memory_weight) == 0.0);
        assert(player.retry_state().rejection_count() == 0);
    }

    // 気散らし率は手で決めた値のまま使われ、同じ設定と seed なら提案の列が同じになる（自動では動かない）
    {
        KadokaConfig config;
        config.distraction_rate = 0.5;
        KadokaPlayer first(config, 99);
        KadokaPlayer second(config, 99);
        assert(config.distraction_rate == 0.5);
        assert(run_sequence(first, kStartSfen, 3) == run_sequence(second, kStartSfen, 3));
    }

    // Runtime の拒否と受理は探索器へ通知され、Kadoka の提案は headless 対局で同じ seed なら同じ手順になる
    {
        RejectThenAcceptEngine engine;
        MatchLimits limits;
        limits.max_plies = 1;
        const MatchResult match = run_headless_match(engine, engine, Position::from_sfen(kStartSfen), limits);
        assert(engine.feedback_.size() == 2);
        assert(!engine.feedback_[0] && engine.feedback_[1]);
        assert(match.black_illegal_outputs == 1);
        assert(match.accepted_moves.size() == 1);

        KadokaConfig config;
        MatchLimits short_limits;
        short_limits.max_plies = 20;
        KadokaEngine black(config, 1);
        KadokaEngine white(config, 2);
        const MatchResult first = run_headless_match(black, white, Position::from_sfen(kStartSfen), short_limits);
        KadokaEngine black_again(config, 1);
        KadokaEngine white_again(config, 2);
        const MatchResult second =
            run_headless_match(black_again, white_again, Position::from_sfen(kStartSfen), short_limits);
        assert(!first.accepted_moves.empty());
        assert(first.accepted_moves.size() == second.accepted_moves.size());
        for (std::size_t index = 0; index < first.accepted_moves.size(); ++index) {
            assert(move_to_usi(first.accepted_moves[index]) == move_to_usi(second.accepted_moves[index]));
        }
    }

    // KadokaEngine は拒否を一局の記憶へ入れ、玉が無い局面では投了を返す
    {
        KadokaEngine engine(KadokaConfig{}, 4);
        const SearchResult first = engine.search(Position::from_sfen(kStartSfen), SearchLimits{});
        assert(first.action == EngineAction::Move);
        engine.observe_move_feedback(Position::from_sfen(kStartSfen), first.best_move, false);
        assert(engine.player().retry_state().rejection_count() == 1);
        assert(engine.player().episode_memory().penalty(move_to_usi(first.best_move), 1.0) == 1.0);

        KadokaEngine no_king(KadokaConfig{}, 4);
        assert(no_king.search(Position::from_sfen(kNoKingSfen), SearchLimits{}).action == EngineAction::Resign);
    }

    // 演出は表示の層だけを変える（無効なら何も出さず、有効なら理由と気散らしの台詞を出す）
    {
        KadokaConfig config;
        config.noise_weight = 0.0;
        config.material_weight = 100.0;
        KadokaPlayer player(config, 3);
        const auto choice = player.propose(observation_of(kCaptureSfen));
        assert(choice.has_value());
        const std::vector<std::string> lines = presentation_lines(*choice, true);
        assert(std::find(lines.begin(), lines.end(), "取れる") != lines.end());
        assert(presentation_lines(*choice, false).empty());

        KadokaChoice distracted = *choice;
        distracted.distraction = "mikan";
        assert(presentation_lines(distracted, true).back() == "みかん……");
    }

    return 0;
}
