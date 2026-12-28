#include "kadoka/search_evidence/search_evidence.hpp"

#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::search_evidence::SearchEvidence;
using kadoka::search_evidence::validate_search_evidence;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Square;

/* {
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": { "std::runtime_error": "条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "expect_invalid": "探索結果が invalid_argument で拒否されることを確かめる" },
  "処理": ["validate_search_evidence を呼ぶ", "invalid_argument が出ない場合は失敗にする"],
  "引数": {
    "evidence": "拒否されるはずの探索結果",
    "label": "失敗時に表示する検査名"
  },
  "戻り値": [],
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
} */
void expect_invalid(const SearchEvidence& evidence, const std::string& label) {
    try {
        validate_search_evidence(evidence);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(label + " was not rejected");
}

/* {
  "責務": { "normal_move": "通常の盤上の移動1手を作る" },
  "処理": ["from と to を設定する"],
  "引数": {
    "from": "移動元の升",
    "to": "移動先の升"
  },
  "戻り値": { "move": "盤上の移動の手" },
  "副作用": { "なし": "状態を変えない" }
} */
Move normal_move(const Square from, const Square to) {
    Move move;
    move.from = from;
    move.to = to;
    return move;
}

/* {
  "責務": { "drop_move": "駒打ちの手を作る" },
  "処理": ["from を空にし、駒種と to を設定する"],
  "引数": {
    "piece": "打つ駒種",
    "to": "打つ升"
  },
  "戻り値": { "move": "駒打ちの手" },
  "副作用": { "なし": "状態を変えない" }
} */
Move drop_move(const PieceType piece, const Square to) {
    Move move;
    move.drop_piece = piece;
    move.to = to;
    return move;
}

/* {
  "責務": { "test_valid_evidence_passes": "妥当な探索結果（読み筋あり・読み筋なし・完了なし）が通ることを確かめる" },
  "処理": ["読み筋ありの結果を検査する", "深さ0・読み筋なし・完了なしの結果を検査する"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "妥当な結果が拒否されたとき" }
} */
void test_valid_evidence_passes() {
    SearchEvidence evidence;
    evidence.depth = 6;
    evidence.score_cp = -120;
    evidence.nodes = 123456;
    evidence.pv = {normal_move(Square{7, 7}, Square{7, 6}), drop_move(PieceType::Pawn, Square{5, 5})};
    evidence.complete = true;
    evidence.uncertainty = 0.25;
    validate_search_evidence(evidence);

    // 探索が始まる前の空の結果は、完了していない結果として扱える
    SearchEvidence empty;
    validate_search_evidence(empty);
}

/* {
  "責務": { "test_negative_depth_rejected": "負の深さが拒否されることを確かめる" },
  "処理": ["depth=-1 の結果を検査し、拒否されることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
} */
void test_negative_depth_rejected() {
    SearchEvidence evidence;
    evidence.depth = -1;
    expect_invalid(evidence, "negative depth");
}

/* {
  "責務": { "test_bad_uncertainty_rejected": "NaN・無限大・負の不確実性が拒否されることを確かめる" },
  "処理": [
    "NaN の結果を検査する",
    "正の無限大の結果を検査する",
    "負の値の結果を検査する",
    "0 は受け入れられることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待と違う判定になったとき" }
} */
void test_bad_uncertainty_rejected() {
    SearchEvidence nan_case;
    nan_case.uncertainty = std::numeric_limits<double>::quiet_NaN();
    expect_invalid(nan_case, "NaN uncertainty");

    SearchEvidence inf_case;
    inf_case.uncertainty = std::numeric_limits<double>::infinity();
    expect_invalid(inf_case, "infinite uncertainty");

    SearchEvidence negative_case;
    negative_case.uncertainty = -0.001;
    expect_invalid(negative_case, "negative uncertainty");

    // 0 は不確実性が無いという意味で有効
    SearchEvidence zero_case;
    zero_case.uncertainty = 0.0;
    validate_search_evidence(zero_case);
}

/* {
  "責務": { "test_pv_drop_without_piece_rejected": "駒種が無い駒打ちを読み筋に含む結果が拒否されることを確かめる" },
  "処理": ["駒種 None の駒打ちを読み筋に入れて検査する", "通常の手だけの読み筋は通ることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待と違う判定になったとき" }
} */
void test_pv_drop_without_piece_rejected() {
    SearchEvidence evidence;
    evidence.pv = {normal_move(Square{1, 1}, Square{1, 2}), drop_move(PieceType::None, Square{5, 5})};
    expect_invalid(evidence, "drop without piece in pv");

    SearchEvidence normal_only;
    normal_only.pv = {normal_move(Square{1, 1}, Square{1, 2})};
    validate_search_evidence(normal_only);
}

/* {
  "責務": { "test_validation_does_not_modify": "検査が探索結果を変えないことを確かめる" },
  "処理": ["検査の前後で各フィールドを比べる"],
  "引数": {},
  "戻り値": [],
  "副作用": { "なし": "検査対象は変えない" },
  "エラー": { "std::runtime_error": "値が変わったとき" }
} */
void test_validation_does_not_modify() {
    SearchEvidence evidence;
    evidence.depth = 3;
    evidence.score_cp = 42;
    evidence.nodes = 9;
    evidence.pv = {normal_move(Square{2, 2}, Square{2, 3})};
    evidence.complete = true;
    evidence.uncertainty = 1.5;

    validate_search_evidence(evidence);

    require(evidence.depth == 3, "depth changed");
    require(evidence.score_cp == 42, "score_cp changed");
    require(evidence.nodes == 9, "nodes changed");
    require(evidence.pv.size() == 1, "pv size changed");
    require(evidence.complete, "complete changed");
    require(evidence.uncertainty == 1.5, "uncertainty changed");
}

} // namespace

int main() {
    try {
        test_valid_evidence_passes();
        test_negative_depth_rejected();
        test_bad_uncertainty_rejected();
        test_pv_drop_without_piece_rejected();
        test_validation_does_not_modify();
    } catch (const std::exception& error) {
        std::cerr << "search_evidence_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
