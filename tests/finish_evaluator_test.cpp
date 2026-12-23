#include "kadoka/finish/finish_evaluator.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::finish::finish_score;
using kadoka::finish::FinishCandidate;
using kadoka::finish::FinishFeatures;
using kadoka::finish::FinishWeights;
using kadoka::finish::ProofState;
using kadoka::finish::select_finish_move;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_move: 行先のマスだけで区別できる指し手を作る",
  "処理": ["1: 行先の筋と段を設定する"],
  "引数": {
    "file": "行先の筋",
    "rank": "行先の段"
  },
  "戻り値": "作った指し手",
  "副作用": "なし",
  "エラー": "なし"
} */
Move make_move(const std::uint8_t file, const std::uint8_t rank) {
    Move move{};
    move.from = Square{7, 7};
    move.to = Square{file, rank};
    return move;
}

/* {
  "責務": "make_candidate: 手・証明状態・特徴量から候補を作る",
  "処理": ["1: 組にして返す"],
  "引数": {
    "file": "行先の筋",
    "proof": "証明状態",
    "features": "寄せ特徴量"
  },
  "戻り値": "候補手",
  "副作用": "なし",
  "エラー": "なし"
} */
FinishCandidate make_candidate(const std::uint8_t file, const ProofState proof, const FinishFeatures& features) {
    FinishCandidate candidate{};
    candidate.move = make_move(file, 5);
    candidate.proof = proof;
    candidate.features = features;
    return candidate;
}

/* {
  "責務": "features: 寄せ特徴量を並べて作る",
  "処理": ["1: 逃走先・受け・脅威・到達・距離の順に設定する"],
  "引数": {
    "escape": "相手玉の逃走先の数",
    "defense": "有効な受けの数",
    "threat": "独立した脅威の数",
    "reach": "攻め駒の到達数",
    "distance": "推定寄せ距離（nullopt なら不明）"
  },
  "戻り値": "寄せ特徴量",
  "副作用": "なし",
  "エラー": "なし"
} */
FinishFeatures features(const std::uint16_t escape, const std::uint16_t defense, const std::uint16_t threat,
                        const std::uint16_t reach, const std::optional<std::uint16_t> distance) {
    FinishFeatures result{};
    result.king_escape_count = escape;
    result.valid_defense_count = defense;
    result.independent_threat_count = threat;
    result.attacker_reach_count = reach;
    result.estimated_distance = distance;
    return result;
}

/* {
  "責務": "file_of: 選ばれた手の行先の筋を返す（比較を読みやすくする）",
  "処理": ["1: 行先の筋を返す"],
  "引数": {
    "move": "指し手"
  },
  "戻り値": "行先の筋",
  "副作用": "なし",
  "エラー": "なし"
} */
int file_of(const Move& move) {
    return move.to.file;
}

/* {
  "責務": "test_proven_win_beats_high_unknown: 証明済み勝ちを未証明の高得点より優先する",
  "処理": ["1: 証明済み勝ちの低得点の手と、未証明の高得点の手を比べる", "2: 証明済み勝ちの手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_proven_win_beats_high_unknown() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Unknown, features(0, 0, 9, 9, 1)),
        make_candidate(2, ProofState::ProvenWin, features(5, 5, 0, 0, 20)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 2, "証明済み勝ちが未証明より優先されない");
}

/* {
  "責務": "test_check_spam_loses_to_quiet_squeeze: 王手の連発で玉が逃げる手より、逃走先の少ない手を選ぶ",
  "処理": ["1: 王手が多いが逃走先の多い手と、王手が少なく逃走先の少ない手を比べる", "2: 後者が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_check_spam_loses_to_quiet_squeeze() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Unknown, features(6, 3, 4, 2, 3)),
        make_candidate(2, ProofState::Unknown, features(1, 1, 2, 2, 5)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 2, "王手の連発で逃がす手が選ばれた");
}

/* {
  "責務": "test_quiet_squeeze_without_check: 非王手の寄せ（脅威は少なく逃走先も少ない）が選ばれることを確かめる",
  "処理": ["1: 王手で脅威が多いが逃走先が多い手と、非王手で逃走先が無い手を比べる", "2: 非王手の手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_quiet_squeeze_without_check() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(3, ProofState::Unknown, features(3, 2, 3, 1, 4)),
        make_candidate(4, ProofState::Unknown, features(0, 0, 0, 3, 4)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 4, "非王手の寄せが選ばれなかった");
}

/* {
  "責務": "test_sacrifice_is_not_scored: 駒捨てと駒得は入力に無いため、寄せ特徴量が同じなら並び順で選ばれることを確かめる",
  "処理": ["1: 同じ寄せ特徴量の2手を並べる", "2: 先の手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_sacrifice_is_not_scored() {
    const auto same = features(1, 1, 1, 1, 3);
    const std::vector<FinishCandidate> candidates{
        make_candidate(5, ProofState::Unknown, same),
        make_candidate(6, ProofState::Unknown, same),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 5, "同じ特徴量で先の手が選ばれなかった");
}

/* {
  "責務": "test_initial_position_and_ties: 初期局面（特徴量が全て0）と同点で、並び順の先頭が選ばれることを確かめる",
  "処理": ["1: 全て0の特徴量の候補を並べる", "2: 先頭が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_initial_position_and_ties() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(7, ProofState::Unknown, features(0, 0, 0, 0, std::nullopt)),
        make_candidate(8, ProofState::Unknown, features(0, 0, 0, 0, std::nullopt)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 7, "同点で先頭が選ばれなかった");
}

/* {
  "責務": "test_all_unknown_prefers_higher_score: 全候補が未証明のとき、点数の高い手を選ぶことを確かめる",
  "処理": ["1: 未証明の3手を並べる", "2: 点数の最も高い手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_all_unknown_prefers_higher_score() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Unknown, features(2, 2, 1, 1, 6)),
        make_candidate(2, ProofState::Unknown, features(0, 1, 1, 1, 2)),
        make_candidate(3, ProofState::Unknown, features(1, 0, 1, 1, 4)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 2, "全候補未証明で点数の高い手が選ばれなかった");
}

/* {
  "責務": "test_disproved_and_empty: 不詰の手は選ばず、対象が無ければ nullopt を返すことを確かめる",
  "処理": ["1: 不詰の手だけの列と空の列を渡す", "2: どちらも nullopt になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_disproved_and_empty() {
    const std::vector<FinishCandidate> only_disproved{
        make_candidate(1, ProofState::Disproved, features(0, 0, 9, 9, 0)),
    };
    require(!select_finish_move(only_disproved, FinishWeights{}).has_value(), "不詰の手が選ばれた");
    require(!select_finish_move(std::span<const FinishCandidate>{}, FinishWeights{}).has_value(), "空の列で値が返った");
}

/* {
  "責務": "test_disproved_is_skipped: 不詰の手は点数が高くても対象外になり、残りの手から選ばれることを確かめる",
  "処理": ["1: 不詰で点数の高い手と未証明の低い手を並べる", "2: 未証明の手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_disproved_is_skipped() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Disproved, features(0, 0, 9, 9, 0)),
        make_candidate(2, ProofState::Unknown, features(5, 5, 0, 0, 9)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 2, "不詰の手が対象から外れなかった");
}

/* {
  "責務": "test_unknown_distance_uses_cap: 推定寄せ距離が不明な手は、既知の距離より不利に扱うことを確かめる",
  "処理": ["1: 距離不明の手と距離1の手を並べる", "2: 距離1の手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_unknown_distance_uses_cap() {
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Unknown, features(0, 0, 0, 0, std::nullopt)),
        make_candidate(2, ProofState::Unknown, features(0, 0, 0, 0, 1)),
    };
    const auto selected = select_finish_move(candidates, FinishWeights{});
    require(selected.has_value() && file_of(*selected) == 2, "距離不明の手が有利に扱われた");
}

/* {
  "責務": "test_score_values_and_weights: 点数の計算と重みの効きを確かめる",
  "処理": ["1: 既定の重みで点数を求める", "2: 逃走先の重みを0にすると、逃走先の多い手が選ばれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "失敗時 runtime_error"
} */
void test_score_values_and_weights() {
    const FinishWeights defaults{};
    require(finish_score(features(6, 3, 4, 2, 3), defaults) == -6, "既定の重みの点数が一致しない");
    require(finish_score(features(0, 0, 0, 0, std::nullopt), defaults) == -32, "距離不明の代用値が一致しない");

    FinishWeights no_escape_penalty{};
    no_escape_penalty.king_escape = 0;
    const std::vector<FinishCandidate> candidates{
        make_candidate(1, ProofState::Unknown, features(0, 3, 0, 0, 1)),
        make_candidate(2, ProofState::Unknown, features(9, 0, 0, 0, 1)),
    };
    const auto selected = select_finish_move(candidates, no_escape_penalty);
    require(selected.has_value() && file_of(*selected) == 2, "重みを変えても選択が変わらない");
}

} /* namespace */

int main() {
    try {
        test_proven_win_beats_high_unknown();
        test_check_spam_loses_to_quiet_squeeze();
        test_quiet_squeeze_without_check();
        test_sacrifice_is_not_scored();
        test_initial_position_and_ties();
        test_all_unknown_prefers_higher_score();
        test_disproved_and_empty();
        test_disproved_is_skipped();
        test_unknown_distance_uses_cap();
        test_score_values_and_weights();
    } catch (const std::exception& error) {
        std::cerr << "finish_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "finish_evaluator_test passed\n";
    return 0;
}
