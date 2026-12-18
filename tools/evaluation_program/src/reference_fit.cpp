#include "kadoka/evaluation_program/reference_fit.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::evaluation_program {

namespace {

// 駒種別の特徴量の名前（own と opp の組の基礎名）。hand_total は持ち駒の総数。
const std::vector<std::string> kPieceNames = {"pawn",   "lance", "knight",   "silver",    "gold",
                                              "bishop", "rook",  "promoted", "hand_total"};

} // namespace

/* {
  "責務": {"make_piece_count_reference": "駒種別の数の重み付き差 sum_i c_i * (own_i - opp_i) の式を作る"},
  "処理": ["係数の数を検査する", "各駒種の差に係数を掛ける", "項を左から足し合わせる"],
  "引数": {"library": "特徴量表", "coefficients": "9 個の整数係数"},
  "戻り値": {"reference": "式の根"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "係数の数が9でない、または特徴量の名前が無い"},
  "補足": ["係数は fit_piece_count_coefficients で学習局面から決める（#319）"]
} */
Node make_piece_count_reference(const FeatureLibrary& library, const std::vector<int>& coefficients) {
    if (coefficients.size() != kPieceCountTermCount)
        throw std::invalid_argument("参照の係数の数が9ではありません");
    Node sum;
    for (std::size_t i = 0; i < kPieceNames.size(); ++i) {
        const auto own = library.index_of("own_" + kPieceNames[i]);
        const auto opp = library.index_of("opp_" + kPieceNames[i]);
        if (!own || !opp)
            throw std::invalid_argument("参照の特徴量が特徴量表にありません: " + kPieceNames[i]);
        Node difference = make_op(OpKind::Sub, {make_feature(*own), make_feature(*opp)});
        Node term = make_op(OpKind::Mul, {make_const(coefficients[i]), std::move(difference)});
        sum = (i == 0) ? std::move(term) : make_op(OpKind::Add, {std::move(sum), std::move(term)});
    }
    return sum;
}

/* {
  "責務": {"fit_piece_count_coefficients": "学習局面の対局得点を最大にする駒種別の係数を座標探索で求める"},
  "処理": ["係数を全て1で始める", "各係数を 0・2・3 に変えて対局得点を測る", "得点が上回った時だけ変える", "1 回だけ回す"],
  "引数": {"library": "特徴量表", "settings": "学習局面と対局の条件（相手は MaterialEvaluator）"},
  "戻り値": {"coefficients": "9 個の整数係数"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "開始局面が空など対局の条件が不正"},
  "補足": ["同点は先に見つけた係数を残す（決定的）", "保留局面は使わない（#319）"]
} */
std::vector<int> fit_piece_count_coefficients(const FeatureLibrary& library, const MatchSettings& settings) {
    const alpha_beta::MaterialEvaluator material;
    std::vector<int> best(kPieceCountTermCount, 1);
    const auto score_of = [&](const std::vector<int>& coefficients) {
        const ProgramEvaluator evaluator(make_piece_count_reference(library, coefficients), library, ProgramLimits{});
        return match_score(evaluator, material, settings);
    };
    double best_score = score_of(best);
    // 座標ごとに、今の係数以外の候補（0・2・3）を試す。上回った時だけ採る。
    for (std::size_t i = 0; i < kPieceCountTermCount; ++i) {
        for (const int candidate : {0, 2, 3}) {
            if (best[i] == candidate)
                continue;
            std::vector<int> trial = best;
            trial[i] = candidate;
            const double score = score_of(trial);
            if (score > best_score) {
                best_score = score;
                best = trial;
            }
        }
    }
    return best;
}

} // namespace kadoka::evaluation_program
