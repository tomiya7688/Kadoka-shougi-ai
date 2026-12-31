#include "kadoka/wec/reference.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::wec {

namespace {

namespace shogi = kadoka::shogi;

/* {
  "責務": "kPieceValue: 駒得の仮の点数（PieceType 順）。対局評価で調整するまでの仮の値 (#332)",
  "値": "None から Dragon まで"
} */
constexpr std::array<int, 15> kPieceValue = {0, 1, 3, 3, 5, 6, 8, 10, 0, 6, 5, 5, 6, 10, 12}; // 仮の値 (#332)

/* {
  "責務": "kMateValue: 相手を詰ます手に与える仮の評価値 (#332)",
  "値": 10000
} */
constexpr int kMateValue = 10000; // 仮の値 (#332)

/* {
  "責務": "material: side から見た盤上と持ち駒の駒得を返す",
  "引数": { "position": "局面", "side": "視点" },
  "戻り値": "点数差",
  "副作用": "なし",
  "エラー": "なし"
} */
int material(const shogi::Position& position, const shogi::Color side) {
    int total = 0;
    for (const shogi::Piece& piece : position.board()) {
        const int value = kPieceValue[static_cast<std::size_t>(piece.type)];
        total += piece.color == side ? value : -value;
    }
    for (std::size_t i = 0; i < 7; ++i) {
        const int black = position.hands().black[i];
        const int white = position.hands().white[i];
        const int difference = side == shogi::Color::Black ? black - white : white - black;
        total += difference * kPieceValue[i + 1];
    }
    return total;
}

/* {
  "責務": "is_mate: 手番側が詰んでいるかを返す",
  "引数": { "position": "局面" },
  "戻り値": "詰みなら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_mate(const shogi::Position& position) {
    return shogi::adjudicate_terminal_position(position).status == shogi::TerminalPositionStatus::Checkmate;
}

/* {
  "責務": "CoreVerifier: Core のルールで述語を確かめる",
  "フィールド": {}
} */
class CoreVerifier final : public ClaimVerifier {
  public:
    ClaimCheck verify(const std::string& position_key, const std::string& move, const Claim& claim,
                      const VerificationTool tool) override {
        ClaimCheck check{claim.id, tool, ClaimStatus::Unverified, claim.predicate};
        try {
            const auto position = shogi::Position::from_sfen(position_key);
            const auto parsed = shogi::move_from_usi(position, move);
            const auto judge = [&](const bool holds) {
                check.status = holds ? ClaimStatus::Verified : ClaimStatus::Refuted;
            };
            if (claim.predicate == "legal") {
                judge(parsed.has_value());
                return check;
            }
            if (!parsed)
                return check;
            const auto next = position.after_move(*parsed);
            if (claim.predicate == "gives_check") {
                judge(shogi::is_in_check(next, next.side_to_move()));
                return check;
            }
            const auto replies = shogi::generate_legal_moves(next);
            if (claim.predicate == "destination_safe") {
                judge(std::none_of(replies.begin(), replies.end(),
                                   [&](const shogi::Move& reply) { return reply.to == parsed->to; }));
            } else if (claim.predicate == "no_mate_reply") {
                judge(std::none_of(replies.begin(), replies.end(),
                                   [&](const shogi::Move& reply) { return is_mate(next.after_move(reply)); }));
            }
        } catch (const std::exception& error) {
            check.evidence = error.what();
        }
        return check;
    }
};

/* {
  "責務": "MaterialWorker: 駒得が最大の手を出す",
  "フィールド": {}
} */
class MaterialWorker final : public WorkerPolicy {
  public:
    std::optional<Proposal> propose(const std::string& position_key, const std::vector<std::string>& legal_moves,
                                    const std::set<std::string>& excluded) override {
        const auto position = shogi::Position::from_sfen(position_key);
        std::optional<Proposal> best;
        for (const std::string& move : legal_moves) {
            const auto parsed = shogi::move_from_usi(position, move);
            if (excluded.count(move) != 0 || !parsed)
                continue;
            const auto next = position.after_move(*parsed);
            const double value = is_mate(next) ? kMateValue : material(next, position.side_to_move());
            if (!best || value > best->value || (value == best->value && move < best->move))
                best = Proposal{move, value, 0.0, {}};
        }
        return best;
    }
};

/* {
  "責務": "PredicateExplainer: 合法性と被詰無しを必須claimとする述語の説明を作る",
  "フィールド": {}
} */
class PredicateExplainer final : public ExplainerPolicy {
  public:
    Explanation explain(const Proposal& /*proposal*/, const std::vector<CriticReport>& /*prior*/) override {
        Explanation explanation;
        explanation.representation = RepresentationKind::TacticalPredicates;
        explanation.claims = {{"legal", "合法手です", ClaimKind::RuleCheck, true, "legal"},
                              {"no_mate", "相手に1手詰がありません", ClaimKind::Tactical, true, "no_mate_reply"}};
        return explanation;
    }
};

/* {
  "責務": "ExchangeCritic: 応手と取り返しを読んで手を反証する",
  "フィールド": { "position_": "審理する局面" }
} */
class ExchangeCritic final : public CriticPolicy {
  public:
    explicit ExchangeCritic(const std::string& sfen) : position_(shogi::Position::from_sfen(sfen)) {}

    CriticReport attack(const Proposal& proposal, const Explanation& /*explanation*/,
                        const std::vector<ClaimCheck>& /*checks*/) override {
        const auto parsed = shogi::move_from_usi(position_, proposal.move);
        if (!parsed)
            return {CriticVerdict::MoveFlaw, "合法手ではありません", {}, proposal.move};
        const shogi::Color side = position_.side_to_move();
        const int before = material(position_, side);
        const auto next = position_.after_move(*parsed);
        for (const shogi::Move& reply : shogi::generate_legal_moves(next)) {
            const auto after_reply = next.after_move(reply);
            const std::string line = proposal.move + " " + shogi::move_to_usi(reply);
            if (is_mate(after_reply))
                return {CriticVerdict::MoveFlaw, "詰まされます: " + line, {"no_mate"}, shogi::move_to_usi(reply)};
            int score = material(after_reply, side);
            for (const shogi::Move& recapture : shogi::generate_legal_moves(after_reply)) {
                if (recapture.to == reply.to)
                    score = std::max(score, material(after_reply.after_move(recapture), side));
            }
            if (score < before)
                return {CriticVerdict::MoveFlaw, "駒損します: " + line, {}, shogi::move_to_usi(reply)};
        }
        return {};
    }

  private:
    shogi::Position position_;
};

} // namespace

std::vector<std::string> reference_legal_moves(const std::string& sfen) {
    std::vector<std::string> moves;
    for (const shogi::Move& move : shogi::generate_legal_moves(shogi::Position::from_sfen(sfen)))
        moves.push_back(shogi::move_to_usi(move));
    return moves;
}

std::unique_ptr<ToolRegistryVerifier> make_core_verifier() {
    auto registry = std::make_unique<ToolRegistryVerifier>();
    const auto core = std::make_shared<CoreVerifier>();
    registry->connect(VerificationTool::CoreRuleCheck, core);
    registry->connect(VerificationTool::TacticalSolver, core);
    return registry;
}

std::unique_ptr<WorkerPolicy> make_reference_worker() {
    return std::make_unique<MaterialWorker>();
}

std::unique_ptr<CriticPolicy> make_reference_critic(const std::string& sfen) {
    return std::make_unique<ExchangeCritic>(sfen);
}

/* {
  "責務": "make_pure_reference_controller: Pure/Reference の役割を組み立てる",
  "引数": { "sfen": "局面", "memory": "反例記憶" },
  "戻り値": "制御器",
  "副作用": "なし",
  "エラー": "Core の例外"
} */
std::unique_ptr<DebateController> make_pure_reference_controller(const std::string& sfen,
                                                                 CounterexampleMemory* memory) {
    DebateConfig config = make_pure_reference_config();
    // 合法手を順に反証できるように試行と予算を広げる。予算は仮の値 (#332)。
    config.max_worker_attempts = 600;
    config.budget_units = 6000; // 仮の値 (#332)
    return std::make_unique<DebateController>(config, make_reference_worker(), std::make_unique<PredicateExplainer>(),
                                              make_reference_critic(sfen), make_core_verifier(), memory);
}

} // namespace kadoka::wec
