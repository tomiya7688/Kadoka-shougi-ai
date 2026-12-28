#pragma once

/* {"責務": "勝利・非敗北・敗北の各命題を、審判の視点変換だけで強制勝利の探索と独立 checker に載せ、checker 確認済みの証明だけから勝敗引分を分類する（Issue #436）", "依存": ["kadoka/proof_number/proof_search.hpp"], "補足": ["反証（dn=0）には証跡が無いため分類の根拠にしない。引分は両側の非敗北を証明した時だけ確定する", "手数上限の打切りはどの命題でも証明にしない（非敗北も期限内に勝ちか引分の終局へ到達できることを要する）"]} */

#include "kadoka/proof_number/proof_search.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "Claim: 分類に使う命題の種類", "値": {"RootWins": "根側の強制勝利", "RootLoses": "根側の強制敗北（相手側の強制勝利）", "RootNonLoss": "根側は負けを避けられる", "OpponentNonLoss": "相手側は負けを避けられる"}} */
enum class Claim {
    RootWins,
    RootLoses,
    RootNonLoss,
    OpponentNonLoss,
};

/* {"責務": "PropositionView: 命題を証明する側を根側とみなすように、終局結果と手番を読み替える審判", "フィールド": {"base_": "元の審判（参照）", "claim_": "証明する命題"}, "補足": ["合法手と着手の適用は元の審判のまま使う"]} */
template <typename Game> class PropositionView {
  public:
    using State = typename Game::State;
    using Move = typename Game::Move;

    /* {"責務": "PropositionView: 元の審判と命題を固定する", "処理": ["1: 参照と命題を保持する"], "引数": {"base": "元の審判（寿命は呼び出し側が保証する）", "claim": "命題"}, "戻り値": {}, "副作用": "なし", "エラー": "なし"} */
    PropositionView(const Game& base, Claim claim) : base_(base), claim_(claim) {}

    /* {"責務": "legal_moves: 元の審判の合法手を返す", "処理": ["1: 委譲する"], "引数": {"state": "局面"}, "戻り値": {"moves": "合法手"}, "副作用": "なし", "エラー": "元の審判に従う"} */
    std::vector<Move> legal_moves(const State& state) const {
        return base_.legal_moves(state);
    }

    /* {"責務": "apply: 元の審判で着手を適用する", "処理": ["1: 委譲する"], "引数": {"state": "局面", "move": "着手"}, "戻り値": {"state": "次の局面"}, "副作用": "なし", "エラー": "元の審判に従う"} */
    State apply(const State& state, const Move& move) const {
        return base_.apply(state, move);
    }

    /* {"責務": "root_to_move: 証明する側の手番かを返す", "処理": ["1: 相手側を証明する命題では手番を反転する"], "引数": {"state": "局面"}, "戻り値": {"prover": "証明する側の手番なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool root_to_move(const State& state) const {
        return base_.root_to_move(state) != for_opponent();
    }

    /* {"責務": "terminal: 終局を命題の成否へ読み替える。RootWin は命題の成立を表す", "処理": ["1: 非終局はそのまま返す", "2: 引分は非敗北の命題でだけ成立とする", "3: 勝敗は証明する側の勝ちを成立とする"], "引数": {"state": "局面"}, "戻り値": {"outcome": "読み替えた終局。非終局なら空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Outcome> terminal(const State& state) const {
        const auto outcome = base_.terminal(state);
        if (!outcome.has_value())
            return std::nullopt;
        if (*outcome == Outcome::Draw) {
            const bool non_loss = claim_ == Claim::RootNonLoss || claim_ == Claim::OpponentNonLoss;
            return non_loss ? Outcome::RootWin : Outcome::Draw;
        }
        const bool prover_won = (*outcome == Outcome::RootWin) != for_opponent();
        return prover_won ? Outcome::RootWin : Outcome::RootLoss;
    }

  private:
    /* {"責務": "for_opponent: 相手側を証明する側とする命題かを返す", "処理": ["1: 命題を判定する"], "引数": {}, "戻り値": {"opponent": "相手側なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool for_opponent() const {
        return claim_ == Claim::RootLoses || claim_ == Claim::OpponentNonLoss;
    }

    const Game& base_;
    Claim claim_;
};

/* {"責務": "prove_claim: 1つの命題を PN 探索し、独立 checker が確認できた時だけ成立とする", "処理": ["1: 視点を変えた審判で強制勝利を探索する", "2: 証跡を checker で再検証する"], "引数": {"game": "審判", "root": "局面", "claim": "命題", "budget": "展開回数の上限", "horizon": "手数上限。無ければ空"}, "戻り値": {"proven": "checker 確認済みなら true。false は未証明であり、偽の意味ではない"}, "副作用": "なし", "エラー": "審判の例外を伝える"} */
template <typename Game>
bool prove_claim(const Game& game, const typename Game::State& root, Claim claim, std::uint64_t budget,
                 std::optional<std::uint32_t> horizon) {
    const PropositionView<Game> view(game, claim);
    PropositionSpec spec;
    spec.predicate_id = "claim";
    spec.horizon_plies = horizon;
    ProofSearch<PropositionView<Game>> search(view, root, spec);
    search.run(budget);
    return search.confirm().ok;
}

/* {"責務": "Verdict: 確認済みの証明から分かる根側の勝敗", "値": {"Unknown": "未確定", "Win": "勝ち", "Draw": "引分", "Loss": "負け", "AtLeastDraw": "負けは避けられる（勝ちは未確定）", "AtMostDraw": "勝ちは相手が防げる（負けは未確定）"}} */
enum class Verdict {
    Unknown,
    Win,
    Draw,
    Loss,
    AtLeastDraw,
    AtMostDraw,
};

/* {"責務": "classify_outcome: 4命題の証明だけを使い、勝・引分・敗・未確定を区別する", "処理": ["1: 強制勝利、強制敗北の順に証明を試みる", "2: どちらも未証明なら両側の非敗北を証明する", "3: 両側が成立すれば引分、片側だけなら限定的な結果とする"], "引数": {"game": "審判", "root": "局面", "budget_per_claim": "命題ごとの展開回数の上限", "horizon": "手数上限。無ければ空"}, "戻り値": {"verdict": "分類結果"}, "副作用": "なし", "エラー": "審判の例外を伝える"} */
template <typename Game>
Verdict classify_outcome(const Game& game, const typename Game::State& root, std::uint64_t budget_per_claim,
                         std::optional<std::uint32_t> horizon) {
    if (prove_claim(game, root, Claim::RootWins, budget_per_claim, horizon))
        return Verdict::Win;
    if (prove_claim(game, root, Claim::RootLoses, budget_per_claim, horizon))
        return Verdict::Loss;
    const bool root_safe = prove_claim(game, root, Claim::RootNonLoss, budget_per_claim, horizon);
    const bool opponent_safe = prove_claim(game, root, Claim::OpponentNonLoss, budget_per_claim, horizon);
    if (root_safe && opponent_safe)
        return Verdict::Draw;
    if (root_safe)
        return Verdict::AtLeastDraw;
    return opponent_safe ? Verdict::AtMostDraw : Verdict::Unknown;
}

} // namespace kadoka::proof_number
