#include "kadoka/tsumeru/root_scoring.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <limits>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "tier_score": "層と駒の価値の差から、探索に使う評価値を作る" },
  "処理": [
    "駒の価値の差を ±(kTierWidth/2 - 1) に clamp する",
    "層 × kTierWidth に clamp 後の差を足す"
  ],
  "引数": {
    "tier": "根の手の層",
    "material_delta": "手番側から見た駒の価値の差"
  },
  "戻り値": { "score": "評価値（層が高いほど大きい）" },
  "副作用": "なし",
  "エラー": "なし"
} */
int tier_score(const ScoreTier tier, const int material_delta) {
    constexpr int kLimit = kTierWidth / 2 - 1;
    const int clamped = std::clamp(material_delta, -kLimit, kLimit);
    return static_cast<int>(tier) * kTierWidth + clamped;
}

/* {
  "責務": { "make_tsumeru_scorer": "証明の層と駒の価値から RootScorer を作る" },
  "処理": [
    "prove_after_move で根の手の全防御応手に対する N 手詰みを調べ、証明できれば Proven",
    "証明できなければ、防御側をパスさせた局面で prove_mate_in を調べ、証明できれば MateThreat",
    "それ以外は Unproven。駒の価値は手番側の視点で、evaluator の値を反転して使う",
    "層と駒の価値を tier_score で合成して返す"
  ],
  "引数": {
    "config": "詰みまでの手数と証明の予算",
    "evaluator": "駒の価値の評価関数（呼び出し中は寿命が尽きないこと）"
  },
  "戻り値": { "scorer": "search_root に渡す RootScorer" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、または予算が 0（評価時に投げる）" }
} */
RootScorer make_tsumeru_scorer(const ScoringConfig config, const alpha_beta::Evaluator& evaluator) {
    return [config, &evaluator](const shogi::Position& root, const shogi::Move& move,
                                const shogi::Position& after) -> std::optional<int> {
        ScoreTier tier = ScoreTier::Unproven;
        const MoveProofResult proven = prove_after_move(root, move, config.mate_moves, config.budget);
        if (proven.status == ProofStatus::Proved) {
            tier = ScoreTier::Proven;
        } else if (proven.status == ProofStatus::NoMateWithinDepth &&
                   !shogi::is_in_check(after, after.side_to_move())) {
            // 防御側が王手されている局面はパスできないため、詰めろは判定しない
            const MateSearchResult threat = prove_mate_in(null_move(after), config.mate_moves, config.budget);
            if (threat.status == ProofStatus::Proved) {
                tier = ScoreTier::MateThreat;
            }
        }
        int material = 0;
        switch (config.material_mode) {
        case MaterialMode::None:
            break;
        case MaterialMode::AfterMove:
            // after の手番は防御側なので、その視点の値を反転して根の手番側の値にする
            material = -evaluator.evaluate(after);
            break;
        case MaterialMode::WorstReply: {
            // 防御側の各応手の後の局面を攻め側の視点で評価し、最も不利な値を使う（応手が無ければ1手先の値）
            material = -evaluator.evaluate(after);
            const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
            if (!replies.empty()) {
                int worst = std::numeric_limits<int>::max();
                for (const shogi::Move& reply : replies) {
                    worst = std::min(worst, evaluator.evaluate(after.after_move(reply)));
                }
                material = worst;
            }
            break;
        }
        }
        return tier_score(tier, material);
    };
}

} // namespace kadoka::tsumeru
