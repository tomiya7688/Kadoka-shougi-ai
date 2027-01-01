#pragma once

/* {"責務": "図書委員のリンネの Active Research Scheduler の純粋関数（ResearchPriority の計算、調査候補の順位付け、Raw/Library/Full の棋力差の計算）を提供する", "依存": "標準ライブラリのみ（rinne_library.hpp に依存しない）", "補足": "#406 の Active Research Scheduler の式と Raw/Library/Full の定義だけを実装する。候補の要素（uncertainty 等）を求める処理、実対局による Rating 測定、探索連携は未実装（#406 仕様不足・依存先未達）"} */

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::rinne_library {

/* {"責務": "ResearchFactors: 再調査候補1件の ResearchPriority の要素。呼び出し側が与える", "フィールド": {"position_key": "局面キー（順位が同じ時の並び順に使う）", "uncertainty": "不確かさ（0以上1以下）", "importance": "重要度（0以上1以下）", "novelty": "新しさ（0以上1以下）", "expected_reuse": "再利用の見込み（0以上1以下）", "disagreement": "評価器・探索の不一致（0以上1以下）", "expected_compute": "見込み計算量（有限で0より大きい。単位は呼び出し側が統一する）"}, "補足": "各要素の求め方は #406 で未定義のため、ここでは範囲の検査だけを行う"} */
struct ResearchFactors {
    std::string position_key;
    double uncertainty = 0.0;
    double importance = 0.0;
    double novelty = 0.0;
    double expected_reuse = 0.0;
    double disagreement = 0.0;
    double expected_compute = 1.0;
};

/* {"責務": "validate_research_factors: 調査候補の要素が式に使える範囲かを確かめる", "処理": ["1: position_key が空でなく制御文字・空白を含まないかを確かめる", "2: uncertainty・importance・novelty・expected_reuse・disagreement が有限かつ0以上1以下かを確かめる", "3: expected_compute が有限かつ0より大きいかを確かめる"], "引数": {"factors": "検査する要素"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外や不正な値なら invalid_argument"} */
void validate_research_factors(const ResearchFactors& factors);

/* {"責務": "research_priority: ResearchPriority = uncertainty * importance * novelty * expected_reuse * disagreement / expected_compute を求める", "処理": ["1: validate_research_factors で要素を検査する", "2: 5つの要素の積を求める", "3: expected_compute で割る"], "引数": {"factors": "調査候補の要素"}, "戻り値": {"priority": "優先度（0以上。大きいほど先に調べる）"}, "副作用": "なし", "エラー": "要素が不正なら invalid_argument"} */
double research_priority(const ResearchFactors& factors);

/* {"責務": "select_research_frontier: 調査候補を優先度の高い順に並べ、上位 limit 件を返す（同じ優先度は局面キーの昇順）", "処理": ["1: 全候補を検査し、優先度を求める", "2: 優先度の降順、同じなら局面キーの昇順に並べる", "3: 先頭から limit 件を返す"], "引数": {"candidates": "調査候補の一覧", "limit": "返す件数の上限（0なら空を返す）"}, "戻り値": {"frontier": "優先度の高い順の調査候補"}, "副作用": "なし", "エラー": "いずれかの候補が不正なら invalid_argument"} */
std::vector<ResearchFactors> select_research_frontier(std::vector<ResearchFactors> candidates, std::size_t limit);

/* {"責務": "ModeRatings: Raw・Library・Full の Rating の組。同じ時点・同じ対局条件で測ったものとする", "フィールド": {"raw": "Evaluator のみの Rating", "library": "Evaluator と Library（minimal search）の Rating", "full": "Evaluator と Library と strong search の Rating"}} */
struct ModeRatings {
    double raw = 0.0;
    double library = 0.0;
    double full = 0.0;
};

/* {"責務": "ModeGains: Raw・Library・Full の差。Library の寄与と探索の寄与を分けて示す", "フィールド": {"library_gain": "LibraryGain = Rating(Library) - Rating(Raw)", "search_gain": "SearchGain = Rating(Full) - Rating(Library)"}} */
struct ModeGains {
    double library_gain = 0.0;
    double search_gain = 0.0;
};

/* {"責務": "compute_mode_gains: Raw・Library・Full の Rating から LibraryGain と SearchGain を求める", "処理": ["1: 3つの Rating が有限かを確かめる", "2: LibraryGain を求める", "3: SearchGain を求める"], "引数": {"ratings": "Raw・Library・Full の Rating"}, "戻り値": {"gains": "LibraryGain と SearchGain"}, "副作用": "なし", "エラー": "Rating が有限でなければ invalid_argument"} */
ModeGains compute_mode_gains(const ModeRatings& ratings);

} // namespace kadoka::rinne_library
