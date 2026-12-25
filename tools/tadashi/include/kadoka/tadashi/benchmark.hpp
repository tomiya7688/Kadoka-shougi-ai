#pragma once

#include "kadoka/position.hpp"
#include "kadoka/tadashi/legality_network.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::tadashi {

/*
{
  "責務": { "ConfusionCounts": "合法性の予測と Core の正解の対応表を保持し、precision と recall を求める" },
  "フィールド": {
    "tp": "合法と予測し、実際に合法",
    "fp": "合法と予測したが違法",
    "fn": "違法と予測したが合法",
    "tn": "違法と予測し、実際に違法"
  },
  "補足": ["予測は legal logit の sigmoid が 0.5 を超えるかで決める（暫定の閾値 #318）"]
}
*/
struct ConfusionCounts {
    std::size_t tp{0};
    std::size_t fp{0};
    std::size_t fn{0};
    std::size_t tn{0};

    /*
    {
      "責務": { "precision": "合法と予測した手のうち、実際に合法だった割合を返す" },
      "戻り値": { "precision": "tp / (tp + fp)。分母が 0 なら 0" }
    }
    */
    [[nodiscard]] double precision() const noexcept;

    /*
    {
      "責務": { "recall": "実際に合法な手のうち、合法と予測できた割合を返す（広く合法を認識できるかの指標）" },
      "戻り値": { "recall": "tp / (tp + fn)。分母が 0 なら 0" }
    }
    */
    [[nodiscard]] double recall() const noexcept;

    /*
    {
      "責務": { "illegal_rejection": "違法な手を違法と予測できた割合を返す" },
      "戻り値": { "rate": "tn / (tn + fp)。分母が 0 なら 0" }
    }
    */
    [[nodiscard]] double illegal_rejection() const noexcept;
};

/*
{
  "責務": { "EvaluationReport": "未学習の局面集合に対する合法性と提案の評価を保持する" },
  "フィールド": {
    "overall": "全行動語彙に対する合法性予測の対応表",
    "by_category": "手の種類（board_move、promotion、drop_pawn など）ごとの対応表",
    "positions": "評価した局面数",
    "proposal_draws": "提案ヘッドからの提案数（raw proposal。フォールバックを含まない）",
    "proposal_legal": "提案のうち合法だった数",
    "proposal_legality_rate": "proposal_legal / proposal_draws。合法率を水増ししない生の値",
    "expected_calibration_error": "合法性の確率の校正誤差（10段階の ECE）"
  }
}
*/
struct EvaluationReport {
    ConfusionCounts overall{};
    std::map<std::string, ConfusionCounts> by_category{};
    std::size_t positions{0};
    std::size_t proposal_draws{0};
    std::size_t proposal_legal{0};
    double proposal_legality_rate{0.0};
    double expected_calibration_error{0.0};
};

/*
{
  "責務": { "action_category": "局面と行動から、評価に使う手の種類の名前を決める。Core の判定は使わない" },
  "処理": [
    "始点が手番側の駒でなければ from_not_own",
    "成りなら promotion、成らない盤上の手なら board_move",
    "打ちは歩なら、同じ筋に手番側の成っていない歩があれば drop_pawn_nifu_file、無ければ drop_pawn",
    "それ以外の打ちは drop_other"
  ],
  "引数": { "position": "局面", "action": "行動語彙の番号" },
  "戻り値": { "category": "手の種類の名前" },
  "補足": ["種類は局面の見た目による分類であり、違法の理由（二歩など）を証明するものではない"]
}
*/
[[nodiscard]] std::string action_category(const Position& position, ActionId action);

/*
{
  "責務": { "evaluate_legality": "未学習の局面で、合法性の予測と提案ヘッドの生の合法率を測る" },
  "処理": [
    "各局面で全行動語彙に対する合法性の確率を作り、Core の合法手と照合する",
    "提案ヘッドの softmax から draws 回サンプルし、Core で合法かを判定する（フォールバックは入れない）"
  ],
  "引数": {
    "net": "評価するネットワーク（更新しない）",
    "positions": "評価局面",
    "draws": "局面ごとの提案のサンプル数",
    "seed": "サンプルの乱数の種",
    "temperature": "提案の softmax の温度（正）"
  },
  "戻り値": { "report": "評価の集計" },
  "エラー": { "std::invalid_argument": "温度が 0 以下" }
}
*/
[[nodiscard]] EvaluationReport evaluate_legality(const LegalityNetwork& net, const std::vector<Position>& positions,
                                                 std::size_t draws, std::uint64_t seed, float temperature);

/*
{
  "責務": { "CounterfactualReport": "局面差分で合法性が反転する手に対する予測の正答率を保持する" },
  "フィールド": {
    "pairs": "作った局面対の数",
    "flipped_actions": "基準局面と編集後で合法性が反転した行動の数",
    "correct": "両局面で正しく予測できた数",
    "accuracy": "correct / flipped_actions。分母が 0 なら 0"
  }
}
*/
struct CounterfactualReport {
    std::size_t pairs{0};
    std::size_t flipped_actions{0};
    std::size_t correct{0};
    double accuracy{0.0};
};

/*
{
  "責務": { "counterfactual_suite": "ほぼ同一の局面対（1枚の駒を足す）で合法性が反転する手に対する予測を検査する" },
  "処理": [
    "各基準局面に、空いた升へ手番側の歩を1枚足した編集後の局面を作る",
    "両局面の Core の合法手の差（反転した手）を求め、両局面の予測が両方とも正しいかを数える"
  ],
  "引数": { "net": "評価するネットワーク", "bases": "基準局面の列", "seed": "編集位置の乱数の種" },
  "戻り値": { "report": "反転の集計" }
}
*/
[[nodiscard]] CounterfactualReport counterfactual_suite(const LegalityNetwork& net, const std::vector<Position>& bases,
                                                        std::uint64_t seed);

/*
{
  "責務": { "counterfactual_hand_suite": "ほぼ同一の局面対（手番側の歩を持ち駒へ1枚足す）で合法性が反転する手に対する予測を検査する" },
  "処理": [
    "各基準局面の持ち駒に手番側の歩を1枚足した編集後の局面を作る",
    "両局面の Core の合法手の差（反転した手）を求め、両局面の予測が両方とも正しいかを数える"
  ],
  "引数": { "net": "評価するネットワーク", "bases": "基準局面の列" },
  "戻り値": { "report": "反転の集計" }
}
*/
[[nodiscard]] CounterfactualReport counterfactual_hand_suite(const LegalityNetwork& net,
                                                             const std::vector<Position>& bases);

/*
{
  "責務": { "RareRuleCoverage": "まれな規則に当たる局面が集合に何件あるかを数える" },
  "フィールド": {
    "counts": "規則名（promotion_legal、drop_pawn_legal、nifu_blocked、dead_piece_blocked など）ごとの局面数",
    "covered": "1件以上ある規則の数",
    "total": "数える規則の数"
  }
}
*/
struct RareRuleCoverage {
    std::map<std::string, std::size_t> counts{};
    std::size_t covered{0};
    std::size_t total{0};
};

/*
{
  "責務": { "rare_rule_coverage": "局面集合に、成り・歩打ち・二歩・行き所のない駒の打ち候補が現れるかを数える" },
  "引数": { "positions": "数える局面の列" },
  "戻り値": { "coverage": "規則ごとの局面数と被覆数" },
  "補足": ["局面の見た目による候補の検出であり、Core の判定を教師にしない"]
}
*/
[[nodiscard]] RareRuleCoverage rare_rule_coverage(const std::vector<Position>& positions);

/*
{
  "責務": { "PlayMetrics": "1局の棋譜から、強さではなく振る舞いの指標（観測のみ、報酬にしない）を保持する" },
  "フィールド": {
    "plies": "指した手数",
    "captures": "駒を取った手の数",
    "promotions": "成った手の数",
    "drops": "打った手の数",
    "king_moves": "玉を動かした手の数",
    "repeated_positions": "同じ局面（手数を除く SFEN）が2回以上現れた回数",
    "capture_rate": "captures / plies。手数が 0 なら 0"
  }
}
*/
struct PlayMetrics {
    std::size_t plies{0};
    std::size_t captures{0};
    std::size_t promotions{0};
    std::size_t drops{0};
    std::size_t king_moves{0};
    std::size_t repeated_positions{0};
    double capture_rate{0.0};
};

/*
{
  "責務": { "summarize_play": "開始局面と指し手の列から振る舞いの指標を数える" },
  "処理": [
    "各手について、取る・成る・打つ・玉を動かすを判定し、適用して次の局面へ進む",
    "各局面の SFEN から手数の欄を除き、同じ局面の出現回数を数える"
  ],
  "引数": { "start": "開始局面", "moves": "指された手の列（合法であること）" },
  "戻り値": { "metrics": "振る舞いの指標" },
  "補足": ["この集計は観測専用。学習の報酬や Elo の入力には使わない（Issue #318）"]
}
*/
[[nodiscard]] PlayMetrics summarize_play(const Position& start, const std::vector<Move>& moves);

} // namespace kadoka::shogi::tadashi
