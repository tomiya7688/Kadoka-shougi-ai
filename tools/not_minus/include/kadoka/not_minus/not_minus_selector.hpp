#pragma once

/* {"責務": "ノットマイナスAIの選択器を提供する。合法手をseed付きランダム順に並べ、評価値0以上の最初の手を即採用する", "依存": ["kadoka_shogi_core（合法手の生成と局面遷移）", "kadoka_shogi_alpha_beta（候補ごとの評価探索と評価関数）"]} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::not_minus {

using shogi::Move;

/* {"責務": "NotMinusOptions: 候補評価の探索深さ・ノード上限・乱数seedを保持する", "フィールド": {"child_depth": "候補の着手後の局面をαβ探索する深さ（1以上64以下、既定2）", "node_limit": "候補1手あたりの探索ノード数の上限（1以上、既定1000000）", "seed": "候補順を決める乱数seed（同じseedなら同じ順で再現する。既定0）"}, "補足": "候補の評価は着手後の局面を child_depth の探索で評価した値の符号反転。探索の時間制限は持たない"} */
struct NotMinusOptions {
    int child_depth = 2;
    std::int64_t node_limit = 1000000;
    std::uint64_t seed = 0;
};

/* {"責務": "StopReason: 選択が止まった理由を表す", "値": {"Accepted": "評価値0以上の手を採用した", "AllNegativeFallback": "全候補の評価が確定し、すべて負のため最大評価の手を選んだ", "IncompleteFallback": "未完了の候補があり0以上の手が無かったため、完了した最大評価か順の先頭を選んだ", "NoLegalMove": "合法手が無い"}} */
enum class StopReason {
    Accepted,
    AllNegativeFallback,
    IncompleteFallback,
    NoLegalMove,
};

/* {"責務": "CandidateTrace: 評価した1候補の評価値と完了の有無を記録する", "フィールド": {"move": "候補手", "score": "手番側（根）の視点の評価値", "complete": "探索が完了して評価値を確定できたならtrue"}} */
struct CandidateTrace {
    Move move{};
    int score = 0;
    bool complete = false;
};

/* {"責務": "NotMinusResult: 1回の選択の結果と、再現・検証に使う記録（trace）を保持する", "フィールド": {"move": "選んだ手（合法手が無ければ空）", "reason": "停止理由", "order": "seed付きシャッフル後の合法手の順", "evaluated": "実際に評価した順の接頭辞", "accepted_index": "採用した手の order 上の添字（採用しなければ空）", "satisfaction_margin": "選んだ手の評価値から0を引いた値（根の視点）。合法手が無ければ0", "nodes": "評価に使った探索ノード数の合計"}} */
struct NotMinusResult {
    std::optional<Move> move{};
    StopReason reason = StopReason::NoLegalMove;
    std::vector<Move> order{};
    std::vector<CandidateTrace> evaluated{};
    std::optional<std::size_t> accepted_index{};
    int satisfaction_margin = 0;
    std::uint64_t nodes = 0;
};

/* {"責務": "ReanalysisResult: 全合法手を完全に再評価した結果（accepted-rank reanalysis）を保持する", "フィールド": {"all": "全合法手の評価（合法手の生成順）", "complete": "全候補の評価が確定したならtrue", "best_score": "確定した候補の最大評価（確定が無ければ0）", "selected_rank": "選んだ手の順位（1始まり。同点は同順位、確定した全候補でのみ定まる。無ければ空）", "regret": "最大評価から選んだ手の評価を引いた値（順位が定まる時のみ）", "positive_move_density": "確定した候補のうち評価値0以上の割合（PositiveMoveDensity）", "nodes": "再評価に使った探索ノード数の合計"}} */
struct ReanalysisResult {
    std::vector<CandidateTrace> all{};
    bool complete = true;
    int best_score = 0;
    std::optional<std::size_t> selected_rank{};
    std::optional<int> regret{};
    double positive_move_density = 0.0;
    std::uint64_t nodes = 0;
};

/* {"責務": "StabilityResult: 1手の評価が探索の深さを変えても0の同じ側に残るかの記録（threshold stability）を保持する", "フィールド": {"shallow_score": "child_depth での評価値（根の視点）", "deep_score": "child_depth+1 での評価値（根の視点）", "shallow_complete": "child_depth の評価が確定したならtrue", "deep_complete": "child_depth+1 の評価が確定したならtrue", "stable": "両方が確定し、0以上か否かが一致したならtrue", "zero_distance": "両方が確定した時の、0からの近い方の距離（|評価値|の小さい方）。確定しなければ空", "nodes": "2回の評価に使った探索ノード数の合計"}} */
struct StabilityResult {
    int shallow_score = 0;
    int deep_score = 0;
    bool shallow_complete = false;
    bool deep_complete = false;
    bool stable = false;
    std::optional<int> zero_distance{};
    std::uint64_t nodes = 0;
};

/* {"責務": "BenchmarkSummary: 複数の局面で選択と再評価を行った集計（NotMinus方式の指標）を保持する", "フィールド": {"positions": "局面数", "mean_evaluated": "1局面あたりの平均評価候補数", "mean_search_savings": "SearchSavingsの平均", "all_negative_rate": "全候補が負になった局面の割合", "fallback_rate": "採用が無くfallbackになった局面の割合（全負と未完了の合計）", "incomplete_count": "完了した評価が1つも無い局面の数（合法手が無い局面を含む）。平均の満足の余裕から除外する", "mean_satisfaction_margin": "選んだ手の評価値の平均（完了した評価が1つも無い局面を除き、完了した評価がある局面数で割る。その局面が無ければ0）", "mean_positive_density": "PositiveMoveDensityの平均（再評価が確定した局面のみ。未確定の局面と合法手が無い局面は含めず、対象が無ければ0）", "ranked_positions": "選んだ手の順位が定まった局面数", "mean_selected_rank": "順位が定まった局面の選んだ手の順位の平均", "mean_regret": "順位が定まった局面の後悔（最大評価との差）の平均", "nodes": "全局面の探索ノード数の合計"}} */
struct BenchmarkSummary {
    std::size_t positions = 0;
    double mean_evaluated = 0.0;
    double mean_search_savings = 0.0;
    double all_negative_rate = 0.0;
    double fallback_rate = 0.0;
    std::size_t incomplete_count = 0;
    double mean_satisfaction_margin = 0.0;
    double mean_positive_density = 0.0;
    std::size_t ranked_positions = 0;
    double mean_selected_rank = 0.0;
    double mean_regret = 0.0;
    std::uint64_t nodes = 0;
};

/* {"責務": "CandidateEvaluation: 1候補の評価値を外から与える入力。強い評価器（#210の探索Strategy、#208の共通契約）はこの形で接続する", "引数": {"move": "評価する合法手"}, "戻り値": {"score": "着手側（根）の視点の確定した評価値。予算切れなどで評価が完了しなければ空（boundを確定値として返さない）"}, "補足": "ノード数などの評価器固有の記録は呼び出し側が持つ"} */
using CandidateEvaluation = std::function<std::optional<int>(const Move&)>;

/* {"責務": "select_with_evaluation: 外から与えた評価値で、ノットマイナスの規則（ランダム順・0以上で即採用・fallback）を適用する", "処理": ["1: 全合法手を列挙し、seedでシャッフルする", "2: 順に評価し、完了した評価値が0以上の最初の手を採用して止まる", "3: 採用が無く全候補が完了していれば、最大評価の手（同点は順の先）を選ぶ", "4: 未完了の候補があれば、完了した最大評価の手、完了が無ければ順の先頭を選ぶ"], "引数": {"position": "局面（変更しない）", "seed": "乱数源。候補順はこの値だけで決まる", "evaluate": "候補の評価入力"}, "戻り値": {"result": "選んだ手と記録（nodesは0）"}, "副作用": "evaluate を採用までの候補に順に1回ずつ呼ぶ", "エラー": "evaluate が空なら invalid_argument。evaluate の例外はそのまま伝える"} */
[[nodiscard]] NotMinusResult select_with_evaluation(const shogi::Position& position, std::uint64_t seed,
                                                    const CandidateEvaluation& evaluate);

/* {"責務": "NotMinusSelector: 候補順のシャッフル、逐次評価、0境界での即時採用、全負時の最善手、再評価と安定性の記録を行う選択器", "処理": ["1: 合法手をseedでシャッフルする", "2: 順に候補を評価し、根の視点で0以上なら即採用する", "3: 全候補が負なら最大評価の手を選ぶ", "4: 再評価・安定性・ベンチマークは評価を全候補または指定の2深さで行う"], "フィールド": {"evaluator_": "葉の評価に使う評価関数（参照。寿命は呼び出し側が保証する）"}} */
class NotMinusSelector {
  public:
    /* {"責務": "NotMinusSelector: 評価関数を参照して選択器を作る", "引数": {"evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "なし"} */
    explicit NotMinusSelector(const alpha_beta::Evaluator& evaluator);

    /* {"責務": "select: 局面からノットマイナスの方式で1手を選び、記録を返す", "処理": ["1: 設定を検証する", "2: 合法手をseed付きでシャッフルする", "3: 順に候補を評価し、評価値0以上の手を採用して止まる", "4: 採用が無ければ、全候補が評価済みなら最大評価の手を選ぶ", "5: 未完了の候補があれば完了した候補の最大か先頭を選ぶ"], "引数": {"position": "局面（変更しない）", "options": "深さ・ノード上限・seed"}, "戻り値": {"result": "選んだ手・停止理由・候補順と評価の記録"}, "副作用": "なし（局面は変更しない）", "エラー": "child_depth・node_limitが0以下ならinvalid_argument"} */
    [[nodiscard]] NotMinusResult select(const shogi::Position& position, const NotMinusOptions& options) const;

    /* {"責務": "reanalyze: 全合法手を打ち切らずに評価し、選んだ手の順位・後悔・PositiveMoveDensityを求める（accepted-rank reanalysis）", "処理": ["1: 設定を検証する", "2: 全合法手を child_depth で評価する", "3: 全候補が確定した時だけ、最大評価と選んだ手の順位（1+より大きい評価の数）と後悔を求める"], "引数": {"position": "局面（変更しない）", "options": "深さ・ノード上限（seedは使わない）", "selected": "順位を求める手。空なら順位を求めない"}, "戻り値": {"result": "全候補の評価と順位・後悔・密度"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument。selectedが合法手でなければinvalid_argument"} */
    [[nodiscard]] ReanalysisResult reanalyze(const shogi::Position& position, const NotMinusOptions& options,
                                             const std::optional<Move>& selected) const;

    /* {"責務": "stability: 1手の評価が探索の深さを1つ増やしても0の同じ側に残るかを記録する（threshold stability）", "処理": ["1: 設定と手の合法性を検証する", "2: child_depth と child_depth+1 で評価する", "3: 両方が確定し、0以上か否かが一致すればstableにする"], "引数": {"position": "局面（変更しない）", "move": "評価する合法手", "options": "深さ・ノード上限"}, "戻り値": {"result": "2深さの評価と安定性の記録"}, "副作用": "なし", "エラー": "設定が不正、または手が合法でなければinvalid_argument"} */
    [[nodiscard]] StabilityResult stability(const shogi::Position& position, const Move& move,
                                            const NotMinusOptions& options) const;

    /* {"責務": "benchmark: 複数の局面でselectと再評価を行い、ノットマイナスの指標を集計する", "処理": ["1: 各局面で select する", "2: 同じ局面を reanalyze し、選んだ手の順位と後悔を得る", "3: 指標を平均と割合にまとめる"], "引数": {"positions": "評価する局面の列（変更しない）", "options": "深さ・ノード上限・seed"}, "戻り値": {"summary": "局面ごとの指標の集計"}, "副作用": "なし", "エラー": "設定が不正ならinvalid_argument"} */
    [[nodiscard]] BenchmarkSummary benchmark(std::span<const shogi::Position> positions,
                                             const NotMinusOptions& options) const;

  private:
    /* {"責務": "evaluate_candidate: 1候補の着手後の局面をαβ探索し、根の視点の評価値と完了の有無を求める", "処理": ["1: 相手に合法手が無ければ詰みとして確定する", "2: 指定の深さで探索し、深さに届いた時だけ確定する"], "引数": {"position": "根の局面", "move": "評価する合法手", "depth": "子局面の探索深さ", "node_limit": "探索ノード数の上限", "nodes": "使ったノード数を加算する先"}, "戻り値": {"trace": "候補の評価値と完了の有無"}, "副作用": "nodesに探索ノード数を加算する", "エラー": "なし"} */
    [[nodiscard]] CandidateTrace evaluate_candidate(const shogi::Position& position, const Move& move, int depth,
                                                    std::int64_t node_limit, std::uint64_t& nodes) const;

    const alpha_beta::Evaluator& evaluator_;
};

/* {"責務": "shuffled_order: 合法手の列をseedで決まる順へ並べ替える（Fisher-Yatesで重複なし）", "処理": ["1: 乱数生成器をseedで作る", "2: 末尾から順に、剰余 % i による近似の添字（0以上i未満）と交換する。一様ではないが、64bit の乱数では偏りは約 i/2^64 で、影響は無視できる大きさ"], "引数": {"moves": "並べ替える合法手（変更される）", "seed": "乱数seed"}, "戻り値": {}, "副作用": "movesの順が変わる", "エラー": "なし"} */
void shuffled_order(std::vector<Move>& moves, std::uint64_t seed);

/* {"責務": "derive_seed: 大域seed・参加者・対局・手数から候補順用のseedを作る", "処理": ["1: 大域seedを splitmix64 で混ぜ、参加者・対局・手数を順に混ぜ込む（加算だと入れ替えた組が同じ seed になるため）"], "引数": {"global_seed": "大域seed", "participant_id": "参加者番号", "game_id": "対局番号", "ply": "手数"}, "戻り値": {"seed": "候補順に使うseed"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::uint64_t derive_seed(std::uint64_t global_seed, std::uint64_t participant_id, std::uint64_t game_id,
                                        std::uint64_t ply);

/* {"責務": "positive_move_density: 評価値のうち0以上の割合を返す（PositiveMoveDensity）", "処理": ["1: 0以上の評価値の個数を数える", "2: 評価値の個数で割る"], "引数": {"scores": "評価値の一覧（根の視点）"}, "戻り値": {"density": "0以上の割合。評価値が無ければ0"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double positive_move_density(std::span<const int> scores);

/* {"責務": "search_savings: 評価を省略できた割合を返す（SearchSavings）", "処理": ["1: 合法手が0なら0を返す", "2: 1から評価した候補数÷合法手数を引く（0未満は0）"], "引数": {"evaluated": "実際に評価した候補数", "legal": "合法手の数"}, "戻り値": {"savings": "省略した割合（0以上1以下）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double search_savings(std::size_t evaluated, std::size_t legal);

/* {"責務": "BoundVerdict: 評価値の区間が0の境界に対して言える判定を表す（閾値証明の判定結果）", "値": {"Accept": "区間の下限が0以上なので、どの確定値でも0以上（採用できる）", "Reject": "区間の上限が0未満なので、どの確定値でも負（棄却できる）", "Undecided": "区間が0をまたぐので判定できない（より深く読む必要がある）"}} */
enum class BoundVerdict {
    Accept,
    Reject,
    Undecided,
};

/* {"責務": "ScoreBound: 候補の評価値が入る閉区間（根の視点の下限と上限）を表す", "フィールド": {"lower": "評価値の下限", "upper": "評価値の上限（lower以上であること）"}, "補足": "確定した評価は lower == upper の区間。未確定の候補は区間で表す（確定値として扱わない）"} */
struct ScoreBound {
    int lower = 0;
    int upper = 0;
};

/* {"責務": "exact_bound: 確定した評価値を、下限と上限が同じ値の区間として表す", "処理": ["1: 評価値を下限と上限の両方に入れる"], "引数": {"score": "確定した評価値（根の視点）"}, "戻り値": {"bound": "同じ値の区間"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] ScoreBound exact_bound(int score);

/* {"責務": "classify_bound: 区間が0の境界に対してどの判定になるかを返す（閾値証明の判定。探索はしない）", "処理": ["1: lowerがupperより大きければ不正として例外にする", "2: 下限が0以上ならAccept", "3: 上限が0未満ならReject", "4: どちらでもなければUndecided"], "引数": {"bound": "評価値の区間（lower <= upper）"}, "戻り値": {"verdict": "判定"}, "副作用": "なし", "エラー": "lowerがupperより大きい場合 std::invalid_argument"} */
[[nodiscard]] BoundVerdict classify_bound(const ScoreBound& bound);

/* {"責務": "accept_with_margin: 評価値から余裕を引いた値が0以上かで採用するかを判定する（安全版の判定。余裕0は公式の score >= 0 と同じ）", "処理": ["1: 余裕が0未満なら不正として例外にする", "2: 評価値から余裕を64bitで引き、0以上なら採用する"], "引数": {"score": "評価値（根の視点）", "margin": "0からの余裕（0以上。公式の既定は0）"}, "戻り値": {"accepted": "採用するならtrue"}, "副作用": "なし", "エラー": "marginが負なら std::invalid_argument"} */
[[nodiscard]] bool accept_with_margin(int score, int margin);

/* {"責務": "stop_reason_name: 停止理由の表示名（ログと記録用）を返す", "処理": ["1: 列挙値を対応する英小文字の名前へ変換する"], "引数": {"reason": "停止理由"}, "戻り値": {"name": "英小文字の名前"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string stop_reason_name(StopReason reason);

/* {"責務": "trace_to_json: 選択の記録を#323の可視化が読むJSON文字列にする", "処理": ["1: 停止理由・採用した手・採用添字・満足の余裕・ノード数を並べる", "2: 候補順と評価した接頭辞を、USI文字列と評価値の配列にする"], "引数": {"result": "select が返した記録"}, "戻り値": {"json": "1行のJSON文字列（キー: reason, move, accepted_index, satisfaction_margin, nodes, order, evaluated）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string trace_to_json(const NotMinusResult& result);

/* {"責務": "kPureReferenceName: 参照版（Pure/Reference）の名前。既定の設定で動く方式を指す", "補足": "pure_random_order_satisficing_v1 等の別名は同じ方式の別名ではなく、v1 では実装していない（Issue #358 の状態表を参照）"} */
inline constexpr char kPureReferenceName[] = "pure_first_nonnegative_v1";

/* {"責務": "pure_reference_options: 参照版の設定（既定値）を返す", "処理": ["1: 既定の NotMinusOptions を返す"], "引数": {}, "戻り値": {"options": "参照版の既定設定"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] NotMinusOptions pure_reference_options();

} // namespace kadoka::not_minus
