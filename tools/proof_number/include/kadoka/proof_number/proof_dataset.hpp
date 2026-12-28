#pragma once

/* {"責務": "checker 確認済みの証明だけから由来つきの教師を作り、誤証明を昇格させない判定を提供する（Issue #436）", "依存": ["kadoka/proof_number/proof_checker.hpp"], "補足": ["未証明の局面と、証跡で選ばなかった手は負例にしない", "Champion の切替・rollback・リーグ登録は登録側の接続で、本ヘッダは持たない（#498）"]} */

#include "kadoka/proof_number/proof_checker.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "TeacherRecord: 証明済み局面の教師1件", "フィールド": {"state_key": "履歴を含む局面キー", "witness": "根側の手番で証跡が選んだ手。相手側の手番と終局では空（方策の教師にしない）", "distance": "この証跡で終局までの最大手数", "proposition_key": "命題キー", "checker_version": "検証した checker の版", "certificate_hash": "元の証跡のハッシュ"}} */
template <typename Move> struct TeacherRecord {
    std::string state_key;
    std::optional<Move> witness;
    std::uint32_t distance = 0;
    std::string proposition_key;
    std::string checker_version;
    std::uint64_t certificate_hash = 0;
};

namespace detail {

/* {"責務": "collect_records: 検証済みの証跡を辿って教師を集める", "処理": ["1: 子を再帰する", "2: 自節点の手数と選択手を記録する"], "引数": {"game": "審判（key を持つ）", "state": "局面", "node": "証跡", "out": "出力"}, "戻り値": {"distance": "終局までの最大手数"}, "副作用": "out へ追加する", "エラー": "審判の例外を伝える"} */
template <typename Game>
std::uint32_t collect_records(const Game& game, const typename Game::State& state,
                              const CertificateNode<typename Game::Move>& node,
                              std::vector<TeacherRecord<typename Game::Move>>& out) {
    std::uint32_t distance = 0;
    for (const auto& child : node.children) {
        const auto below = collect_records(game, game.apply(state, *child.move), child, out) + 1;
        distance = below > distance ? below : distance;
    }
    TeacherRecord<typename Game::Move> record;
    record.state_key = game.key(state);
    if (game.root_to_move(state) && !node.children.empty())
        record.witness = node.children.front().move;
    record.distance = distance;
    out.push_back(std::move(record));
    return distance;
}

} // namespace detail

/* {"責務": "make_teacher_records: 証跡を再検証し、通った時だけ教師を作る", "処理": ["1: checker で検証し、失敗なら空を返す", "2: 全節点の教師を集める", "3: 局面キー列の FNV-1a ハッシュと由来を付ける"], "引数": {"game": "審判（key を持つ）", "root": "証明の根", "certificate": "証跡", "horizon": "手数上限", "proposition": "命題キー", "checker_version": "checker の版"}, "戻り値": {"records": "教師。未検証なら空"}, "副作用": "なし", "エラー": "審判の例外を伝える"} */
template <typename Game>
std::vector<TeacherRecord<typename Game::Move>>
make_teacher_records(const Game& game, const typename Game::State& root,
                     const CertificateNode<typename Game::Move>& certificate, std::optional<std::uint32_t> horizon,
                     const std::string& proposition, const std::string& checker_version) {
    std::vector<TeacherRecord<typename Game::Move>> records;
    if (!check_certificate(game, root, certificate, horizon).ok)
        return records;
    detail::collect_records(game, root, certificate, records);
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto& record : records) {
        for (const unsigned char byte : record.state_key) {
            hash ^= byte;
            hash *= 1099511628211ULL;
        }
    }
    for (auto& record : records) {
        record.proposition_key = proposition;
        record.checker_version = checker_version;
        record.certificate_hash = hash;
    }
    return records;
}

/* {"責務": "PromotionEvidence: 昇格判定に使う測定値", "フィールド": {"false_proofs": "誤証明の件数", "games": "先後交換の対局数", "score_lower_bound": "得点率の信頼区間の下限", "holdout_leaked": "holdout の証明が学習へ混入した場合 true"}} */
struct PromotionEvidence {
    std::uint64_t false_proofs = 0;
    std::uint64_t games = 0;
    double score_lower_bound = 0.0;
    bool holdout_leaked = false;
};

/* {"責務": "PromotionThresholds: pilot 後に固定する閾値。既定値は置かない", "フィールド": {"min_games": "必要な対局数", "min_score_lower_bound": "超える必要がある下限"}} */
struct PromotionThresholds {
    std::uint64_t min_games;
    double min_score_lower_bound;
};

/* {"責務": "PromotionDecision: 昇格判定", "値": {"Promote": "昇格", "Hold": "証拠不足か改善不足", "Reject": "誤証明か holdout 混入で不可"}} */
enum class PromotionDecision {
    Promote,
    Hold,
    Reject,
};

/* {"責務": "judge_promotion: 誤証明と混入を先に拒否し、次に対局数と下限を判定する", "処理": ["1: 誤証明か混入があれば Reject", "2: 対局数が足り下限が閾値を超えれば Promote", "3: それ以外は Hold"], "引数": {"evidence": "測定値", "thresholds": "閾値"}, "戻り値": {"decision": "判定"}, "副作用": "なし", "エラー": "なし"} */
inline PromotionDecision judge_promotion(const PromotionEvidence& evidence, const PromotionThresholds& thresholds) {
    if (evidence.false_proofs != 0 || evidence.holdout_leaked)
        return PromotionDecision::Reject;
    if (evidence.games >= thresholds.min_games && evidence.score_lower_bound > thresholds.min_score_lower_bound)
        return PromotionDecision::Promote;
    return PromotionDecision::Hold;
}

} // namespace kadoka::proof_number
