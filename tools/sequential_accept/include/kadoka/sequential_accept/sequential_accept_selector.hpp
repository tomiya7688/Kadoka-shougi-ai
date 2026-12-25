#pragma once

/* {"責務": "順次受理（Sequential Accept/Reject）の選択器を提供する。合法手を規則の順に1つずつYES/NOで判定し、最初のYESの手を指す。全候補の評価を並べて最善手を選ぶことはしない", "依存": ["kadoka_shogi_core（合法手の生成と局面遷移）", "kadoka_shogi_alpha_beta（候補ごとの受理判定に使う評価探索と評価関数）"]} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace kadoka::sequential_accept {

using shogi::Move;

/* {"責務": "OrderMethod: 候補を質問する順序の作り方を表す", "値": {"Canonical": "stableな正準キー（移動元・移動先・成り・打つ駒）の昇順", "Reverse": "正準順の逆順", "Shuffled": "正準順をseedで決まる順に並べ替えた順（研究用の順序変更）"}} */
enum class OrderMethod {
    Canonical,
    Reverse,
    Shuffled,
};

/* {"責務": "StopReason: 選択が止まった理由を表す。Accepted以外はすべてfallbackで、通常のYES選択と記録上区別する", "値": {"Accepted": "YESを出した手を指した", "LapCapFallback": "max_laps 周しても全候補がNOだったため、正準順の先頭を指した", "QuestionCapFallback": "max_questions に達したため、正準順の先頭を指した", "BudgetFallback": "node_budget を使い切ったため、正準順の先頭を指した", "NoLegalMove": "合法手が無い"}} */
enum class StopReason {
    Accepted,
    LapCapFallback,
    QuestionCapFallback,
    BudgetFallback,
    NoLegalMove,
};

/* {"責務": "SequentialAcceptOptions: 受理判定・周回・停止上限・候補順の設定を保持する", "フィールド": {"child_depth": "候補の着手後の局面をαβ探索する深さ（1以上64以下、仮値 #322）", "node_limit": "候補1つあたりの探索ノード数の上限（1以上、仮値 #322）", "accept_threshold": "1周目で YES とする根の視点の評価の下限（仮値 #322。固定で、自動では変えない）", "lap_relaxation": "2周目以降、1周ごとに下限を下げる量（0以上。既定0で、下限は全周で同じ）", "max_laps": "最大の周回数（1以上、仮値 #322）", "max_questions": "質問の総数の上限（1以上、仮値 #322）", "node_budget": "局面全体の探索ノード数の上限。決定的な期限として使い、各質問の前に判定する（1以上、仮値 #322）", "order": "候補順の作り方", "seed": "OrderMethod::Shuffled の乱数seed"}, "補足": "数値はすべて設定値で、学習や実測から自動で変えない"} */
struct SequentialAcceptOptions {
    int child_depth = 2;
    std::int64_t node_limit = 1000000;
    int accept_threshold = 0;
    int lap_relaxation = 0;
    int max_laps = 3;
    std::size_t max_questions = 100000;
    std::int64_t node_budget = 10000000;
    OrderMethod order = OrderMethod::Canonical;
    std::uint64_t seed = 0;
};

/* {"責務": "QuestionRecord: 1回の質問（候補へのYES/NO）の記録（telemetry）を保持する", "フィールド": {"move": "質問された候補手", "index": "その周の中での候補の添字（0始まり）", "lap": "周回数（1始まり）", "score": "根の視点の評価値（評価できなかった時は0）", "known": "評価値が得られたならtrue。falseならNOとして扱った", "accepted": "YESとしたならtrue", "rejected_before": "この質問より前にNOとした手の数（拒否履歴の要約）", "nodes": "この質問で使った探索ノード数"}} */
struct QuestionRecord {
    Move move{};
    std::size_t index = 0;
    int lap = 1;
    int score = 0;
    bool known = false;
    bool accepted = false;
    std::size_t rejected_before = 0;
    std::uint64_t nodes = 0;
};

/* {"責務": "SequentialAcceptResult: 1回の選択の結果と記録（質問列）を保持する", "フィールド": {"move": "指した手（合法手が無ければ空）", "reason": "停止理由", "order": "使った候補順（正準順の並べ替え結果）", "questions": "質問の記録（順に並ぶ）", "laps": "使った周回数", "fallback": "fallbackで指したならtrue（通常のYESとは区別する）", "nodes": "探索ノード数の合計"}} */
struct SequentialAcceptResult {
    std::optional<Move> move{};
    StopReason reason = StopReason::NoLegalMove;
    std::vector<Move> order{};
    std::vector<QuestionRecord> questions{};
    int laps = 0;
    bool fallback = false;
    std::uint64_t nodes = 0;
};

/* {"責務": "OrderComparison: 同じ局面を3つの候補順で選んだ結果を並べ、順序への感度を示す（order sensitivity）", "フィールド": {"canonical": "正準順の結果", "reverse": "逆順の結果", "shuffled": "seed付き順の結果", "same_move": "3つの結果の指した手がすべて同じならtrue"}} */
struct OrderComparison {
    SequentialAcceptResult canonical{};
    SequentialAcceptResult reverse{};
    SequentialAcceptResult shuffled{};
    bool same_move = false;
};

/* {"責務": "SequentialAcceptSelector: 合法手を順に受理判定し、最初のYESで止まる選択器", "処理": ["1: 合法手を候補順に並べる", "2: 候補を1つずつ評価し、下限以上なら YES として即座に指す", "3: 全候補がNOなら先頭へ戻り、周回数を増やす", "4: 上限に達したら正準順の先頭を fallback として指す"], "フィールド": {"evaluator_": "候補の評価に使う評価関数（参照。寿命は呼び出し側が保証する）"}} */
class SequentialAcceptSelector {
  public:
    /* {"責務": "SequentialAcceptSelector: 評価関数を参照して選択器を作る", "引数": {"evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "なし"} */
    explicit SequentialAcceptSelector(const alpha_beta::Evaluator& evaluator);

    /* {"責務": "select: 局面から順次受理の方式で1手を選び、質問の記録を返す", "処理": ["1: 設定を検証する", "2: 合法手を設定の順に並べる", "3: 質問ごとに上限を確かめ、候補を評価して YES/NO を決める", "4: YES の手を指して止まる。周回の上限や予算に達したら正準順の先頭を fallback にする"], "引数": {"position": "局面（変更しない）", "options": "設定"}, "戻り値": {"result": "選んだ手・停止理由・質問の記録"}, "副作用": "なし（局面は変更しない）", "エラー": "設定が不正ならinvalid_argument"} */
    [[nodiscard]] SequentialAcceptResult select(const shogi::Position& position,
                                                const SequentialAcceptOptions& options) const;

    /* {"責務": "compare_orders: 同じ局面と設定で、正準順・逆順・seed付き順の3つの選択を行い、順序への感度を求める", "処理": ["1: 候補順だけを変えた設定を3つ作る", "2: 各設定で select する", "3: 指した手が3つとも同じかを求める"], "引数": {"position": "局面（変更しない）", "options": "設定（order と seed は3つの比較で上書きする）"}, "戻り値": {"comparison": "3つの結果と一致の有無"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument"} */
    [[nodiscard]] OrderComparison compare_orders(const shogi::Position& position,
                                                 const SequentialAcceptOptions& options) const;

  private:
    /* {"責務": "judge_candidate: 1候補の着手後の局面をαβ探索し、根の視点の評価値と評価が得られたかを求める", "処理": ["1: 相手に合法手が無ければ詰みとして評価を確定する", "2: 指定の深さまで探索し、1手でも深さが得られたら評価値を使う"], "引数": {"position": "根の局面", "move": "評価する合法手", "options": "設定", "nodes": "使ったノード数を加算する先"}, "戻り値": {"judged": "評価値（根の視点）と、評価が得られたかの組"}, "副作用": "nodesに探索ノード数を加算する", "エラー": "なし"} */
    [[nodiscard]] std::pair<int, bool> judge_candidate(const shogi::Position& position, const Move& move,
                                                       const SequentialAcceptOptions& options,
                                                       std::uint64_t& nodes) const;

    const alpha_beta::Evaluator& evaluator_;
};

/* {"責務": "canonical_key: 指し手の正準キーを返す（stableな並べ替えの基準）", "処理": ["1: 移動元の位置（打ちは100で最後）、移動先の位置、成りの有無（不成が先、成りが後）、打つ駒の種類の順のタプルにする"], "引数": {"move": "指し手"}, "戻り値": {"key": "移動元・移動先・成り・打つ駒のタプル"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::tuple<int, int, int, int> canonical_key(const Move& move);

/* {"責務": "canonical_order: 合法手を正準キーの昇順へ並べ替える", "処理": ["1: canonical_key で昇順に安定ソートする"], "引数": {"moves": "並べ替える合法手（変更される）"}, "戻り値": {}, "副作用": "movesの順が変わる", "エラー": "なし"} */
void canonical_order(std::vector<Move>& moves);

/* {"責務": "order_moves: 合法手を指定の方式で並べる", "処理": ["1: 正準順に並べる", "2: Reverseなら逆順にする", "3: Shuffledならseedで Fisher-Yates の並べ替えをする"], "引数": {"moves": "合法手", "method": "候補順の方式", "seed": "Shuffled の乱数seed"}, "戻り値": {"ordered": "並べた候補順"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<Move> order_moves(std::vector<Move> moves, OrderMethod method, std::uint64_t seed);

/* {"責務": "stop_reason_name: 停止理由の表示名（記録用）を返す", "処理": ["1: 列挙値を英小文字の名前へ変換する"], "引数": {"reason": "停止理由"}, "戻り値": {"name": "英小文字の名前"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string stop_reason_name(StopReason reason);

/* {"責務": "trace_to_json: 選択の記録を可視化用のJSON文字列にする", "処理": ["1: 停止理由・指した手・周回数・fallbackの有無・ノード数を並べる", "2: 質問の記録を順に並べる"], "引数": {"result": "select が返した記録"}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string trace_to_json(const SequentialAcceptResult& result);

/* {"責務": "kPureName: 純粋版（Pure/Reference）の名前。正準順・固定の下限・学習なしの方式を指す", "補足": "学習を含む公式版とは別の名前で扱う（#322 の公式版は未実装）"} */
inline constexpr char kPureName[] = "pure_sequential_accept_reject_v1";

/* {"責務": "pure_options: 純粋版の設定（既定値）を返す", "処理": ["1: 既定の SequentialAcceptOptions を返す（正準順、下限0、周回と質問と予算は仮値（#322 で確定）)"], "引数": {}, "戻り値": {"options": "純粋版の既定設定"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] SequentialAcceptOptions pure_options();

} // namespace kadoka::sequential_accept
