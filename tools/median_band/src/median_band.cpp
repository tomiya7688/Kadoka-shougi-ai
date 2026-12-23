#include "kadoka/median_band/median_band.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::median_band {

namespace {

using Clock = std::chrono::steady_clock;

/*
{
  "責務": "kMateScoreValue: 詰みの評価値の絶対値（alpha-beta の詰み点と同じ基準）",
  "補足": ["詰みは深さによらず ±kMateScoreValue で表す（詰み手数による正規化はしない）"]
}
*/
constexpr int kMateScoreValue = kadoka::alpha_beta::kMateScore;

/*
{
  "責務": "kForcedThreshold: 強制勝ち・強制負けとみなす評価値の絶対値の下限",
  "補足": ["詰み点の半分を境界にする。探索の評価値は詰み点付近か通常の評価値の範囲に分かれるため"]
}
*/
constexpr int kForcedThreshold = kMateScoreValue / 2;

/*
{
  "責務": "kRepetitionMinHistory: 千日手（同一局面4回）の判定を始める最小の局面数",
  "補足": ["同一局面が4回出るには少なくとも13局面が要るため、それより短い履歴では判定を省く"]
}
*/
constexpr std::size_t kRepetitionMinHistory = 13;

/*
{
  "責務": "mix64: 64bit 値を splitmix64 の仕上げで混ぜる（小さな差も全ビットに広げる）",
  "処理": ["1: 乗算定数と xor-shift を 2 段かける"],
  "引数": { "value": "混ぜる値" },
  "戻り値": { "mixed": "混ぜた値" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/*
{
  "責務": "derive_seed: 設定の seed と手数から、その手の抽選に使う seed を作る",
  "処理": ["1: seed を混ぜる", "2: 手数を xor して、もう一度混ぜる"],
  "引数": { "seed": "設定の seed", "ply": "局面の手数" },
  "戻り値": { "seed": "抽選に使う seed" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["同じ seed でも手数が違えば別の抽選になる"]
}
*/
std::uint64_t derive_seed(std::uint64_t seed, std::uint64_t ply) {
    return mix64(mix64(seed) ^ ply);
}

/*
{
  "責務": "validate_options: 選択の設定が使える値か検査する",
  "処理": [
    "1: depth が 1 未満なら例外",
    "2: node_limit_per_move が 1 未満なら例外",
    "3: band_width が 0 なら例外",
    "4: time_limit が 1ms 未満なら例外",
    "5: total_node_limit が 0 なら例外"
  ],
  "引数": { "options": "検査する設定" },
  "戻り値": {},
  "副作用": "なし",
  "エラー": "上記のいずれかなら std::invalid_argument"
}
*/
void validate_options(const MedianBandOptions& options) {
    if (options.depth < 1)
        throw std::invalid_argument("depth must be 1 or more");
    if (options.node_limit_per_move < 1)
        throw std::invalid_argument("node_limit_per_move must be 1 or more");
    if (options.band_width < 1)
        throw std::invalid_argument("band_width must be 1 or more");
    if (options.time_limit && options.time_limit->count() < 1)
        throw std::invalid_argument("time_limit must be 1 ms or more");
    if (options.total_node_limit && *options.total_node_limit < 1)
        throw std::invalid_argument("total_node_limit must be 1 or more");
}

/*
{
  "責務": "terminal_score: Core の終局判定を、根の手番から見た評価値にする",
  "処理": [
    "1: 勝者があれば、勝者が根の手番なら +詰み、そうでなければ -詰み",
    "2: 敗者だけがあれば、敗者が根の手番なら -詰み、そうでなければ +詰み",
    "3: どちらも無ければ 0"
  ],
  "引数": { "terminal": "Core の終局判定", "root": "根局面の手番" },
  "戻り値": { "score": "根の手番から見た評価値" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
int terminal_score(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner)
        return *terminal.winner == root ? kMateScoreValue : -kMateScoreValue;
    if (terminal.loser)
        return *terminal.loser == root ? -kMateScoreValue : kMateScoreValue;
    return 0;
}

/*
{
  "責務": "repetition_score: Core の千日手判定を、根の手番から見た評価値にする",
  "処理": [
    "1: 引き分けは 0",
    "2: 連続王手の千日手で根の手番が負けるなら -詰み、勝つなら +詰み"
  ],
  "引数": { "status": "Core の千日手判定", "root": "根局面の手番" },
  "戻り値": { "score": "根の手番から見た評価値" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
int repetition_score(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -kMateScoreValue : kMateScoreValue;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -kMateScoreValue : kMateScoreValue;
    case RepetitionStatus::Draw:
    case RepetitionStatus::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": "set_score: 候補の評価値を確定し、勝ち・負けの印を付ける",
  "処理": ["1: 評価値と完了を入れる", "2: 閾値以上なら勝ち、以下なら負けの印を付ける"],
  "引数": { "eval": "書き換える候補", "score": "根の手番から見た評価値" },
  "戻り値": {},
  "副作用": "eval を書き換える",
  "エラー": "なし"
}
*/
void set_score(CandidateEval& eval, int score) {
    eval.score = score;
    eval.complete = true;
    eval.forced_win = score >= kForcedThreshold;
    eval.forced_loss = score <= -kForcedThreshold;
}

/*
{
  "責務": "over_time: 開始から時間上限を超えたかを判定する",
  "引数": { "started": "選択を始めた時刻", "limit": "時間上限。空なら上限なし" },
  "戻り値": { "over": "上限があり経過が上限以上なら true" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool over_time(Clock::time_point started, const std::optional<std::chrono::milliseconds>& limit) {
    return limit && Clock::now() - started >= *limit;
}

/*
{
  "責務": "evaluate_candidate: 1つの合法手を、終局・千日手（Core）と αβ 探索で評価する",
  "処理": [
    "1: 着手後の局面が終局なら Core の判定で確定する",
    "2: 履歴に足して千日手を Core で判定し、成立すれば確定する",
    "3: 残りのノード数と時間の上限を超えない予算で、同じ深さの αβ 探索を行う",
    "4: 指定の深さまで完了した時だけ確定し、評価値は根の手番から見た符号に直す"
  ],
  "引数": {
    "evaluator": "葉の評価に使う評価関数",
    "position": "根の局面",
    "path": "履歴（作業用。末尾に着手後の局面を足して戻す）",
    "move": "評価する合法手",
    "options": "深さ・予算の設定",
    "started": "選択を始めた時刻",
    "nodes": "使ったノード数を加算する先",
    "eval": "結果を書く候補"
  },
  "戻り値": {},
  "副作用": "path は一時的に変わるが元に戻る。nodes と eval を書き換える",
  "エラー": "なし"
}
*/
void evaluate_candidate(const kadoka::alpha_beta::Evaluator& evaluator, const Position& position,
                        std::vector<Position>& path, const Move& move, const MedianBandOptions& options,
                        Clock::time_point started, std::uint64_t& nodes, CandidateEval& eval) {
    const Color root = position.side_to_move();
    const Position child = position.after_move(move);

    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        set_score(eval, terminal_score(terminal, root));
        return;
    }

    path.push_back(child);
    RepetitionResult repetition;
    if (path.size() >= kRepetitionMinHistory)
        repetition = adjudicate_repetition(path);
    path.pop_back();
    if (repetition.status != RepetitionStatus::None) {
        set_score(eval, repetition_score(repetition.status, root));
        return;
    }

    /* 候補の予算は、1手のノード上限と残りの総ノード数の小さい方にする */
    std::int64_t node_limit = options.node_limit_per_move;
    if (options.total_node_limit) {
        const std::uint64_t remaining = *options.total_node_limit - nodes;
        node_limit = std::min<std::int64_t>(node_limit, static_cast<std::int64_t>(remaining));
    }

    kadoka::alpha_beta::SearchOptions search_options;
    search_options.max_depth = options.depth;
    search_options.node_limit = node_limit;
    if (options.time_limit) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
        const auto remaining = *options.time_limit - elapsed;
        /* 残りが 1ms 未満でも探索は 1ms 与える（0 は探索器の検査で拒否されるため） */
        search_options.time_limit_ms = std::max<std::int64_t>(1, remaining.count());
    }

    const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
    const kadoka::alpha_beta::SearchResult found = searcher.search(child, search_options);
    nodes += found.nodes;
    eval.nodes = found.nodes;
    /* 指定の深さまで完了した時だけ確定する。途中で切れた値は使わない */
    if (found.depth_reached == options.depth)
        set_score(eval, -found.score);
}

/*
{
  "責務": "quantile: 昇順の評価値の列から線形補間で分位点を求める",
  "処理": ["1: 位置 p×(n-1) を求める", "2: 前後の値を比例配分する"],
  "引数": { "sorted": "昇順の評価値（1つ以上）", "p": "0以上1以下の分位" },
  "戻り値": { "value": "分位点" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
double quantile(const std::vector<int>& sorted, double p) {
    const double position = p * static_cast<double>(sorted.size() - 1);
    const auto low = static_cast<std::size_t>(std::floor(position));
    const std::size_t high = std::min(low + 1, sorted.size() - 1);
    const double fraction = position - static_cast<double>(low);
    return static_cast<double>(sorted[low]) +
           fraction * (static_cast<double>(sorted[high]) - static_cast<double>(sorted[low]));
}

/*
{
  "責務": "opt_int_text: 任意の整数を JSON の値の文字列にする（空なら null）",
  "引数": { "value": "整数（空可）" },
  "戻り値": { "text": "数値の文字列、または null" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string opt_int_text(const std::optional<int>& value) {
    return value ? std::to_string(*value) : std::string("null");
}

} /* namespace */

/*
{
  "責務": "extract_band: 評価値の列から中央帯の添字を、順位の順に取り出す",
  "処理": [
    "1: 評価値の降順に並べる（同点は入力の順）",
    "2: Rank は順位の中央（下側）を中心に K 手の窓を取り、範囲外に出ないようずらす",
    "3: Score は評価値の中央値に近い順（同距離は順位の上）に K 手を選び、順位の順に並べ直す"
  ],
  "引数": {
    "scores": "候補の評価値（入力の順が同点の決め順）",
    "band_width": "中央帯の手数 K（K が候補数を超えれば全候補）",
    "center": "中心の種類"
  },
  "戻り値": { "band": "中央帯の入力上の添字（順位の順）。候補が無い、または K が 0 なら空" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::vector<std::size_t> extract_band(const std::vector<int>& scores, std::size_t band_width, BandCenter center) {
    const std::size_t count = scores.size();
    if (count == 0 || band_width == 0)
        return {};

    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&scores](std::size_t lhs, std::size_t rhs) { return scores[lhs] > scores[rhs]; });

    const std::size_t width = std::min(band_width, count);
    if (center == BandCenter::Rank) {
        /* 偶数個では下側の中央を中心にする。(count-1)/2 は width 以上の添字なので減算は安全 */
        const std::size_t center_index = (count - 1) / 2;
        const std::size_t start = std::min(center_index - (width - 1) / 2, count - width);
        return {order.begin() + static_cast<std::ptrdiff_t>(start),
                order.begin() + static_cast<std::ptrdiff_t>(start + width)};
    }

    /* Score: 降順の並びの中央（偶数個なら中央2つの平均）を中心にする */
    const double median =
        count % 2 == 1
            ? static_cast<double>(scores[order[count / 2]])
            : (static_cast<double>(scores[order[count / 2 - 1]]) + static_cast<double>(scores[order[count / 2]])) / 2.0;
    std::vector<std::size_t> positions(count);
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    std::stable_sort(positions.begin(), positions.end(), [&](std::size_t lhs, std::size_t rhs) {
        return std::fabs(static_cast<double>(scores[order[lhs]]) - median) <
               std::fabs(static_cast<double>(scores[order[rhs]]) - median);
    });
    positions.resize(width);
    std::sort(positions.begin(), positions.end());
    std::vector<std::size_t> band;
    band.reserve(width);
    for (std::size_t position : positions)
        band.push_back(order[position]);
    return band;
}

/*
{
  "責務": "sample_uniform_index: seed から 0 以上 count 未満の一様な添字を決める",
  "処理": [
    "1: mt19937_64 を seed で作る（出力は規格で決まり、処理系に依らない）",
    "2: 2^64 を count で割り切れる上限で棄却し、剰余の偏りを無くす",
    "3: 残った値を count で割った余りを返す"
  ],
  "引数": { "count": "候補数", "seed": "乱数 seed" },
  "戻り値": { "index": "0 以上 count 未満の添字。count が 0 なら 0" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t sample_uniform_index(std::size_t count, std::uint64_t seed) {
    if (count == 0)
        return 0;
    std::mt19937_64 generator(seed);
    const auto divisor = static_cast<std::uint64_t>(count);
    const std::uint64_t limit = (std::numeric_limits<std::uint64_t>::max() / divisor) * divisor;
    std::uint64_t value = generator();
    while (value >= limit)
        value = generator();
    return static_cast<std::size_t>(value % divisor);
}

/*
{
  "責務": "score_distribution: 評価値の列から分布の要約を作る",
  "処理": ["1: 昇順に並べ、最大・最小を取る", "2: 四分位と中央値を線形補間で求める", "3: 平均・母分散・歪度を求める"],
  "引数": { "scores": "評価値の列（根の手番から見た値）" },
  "戻り値": { "distribution": "要約。評価値が無ければ空" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::optional<ScoreDistribution> score_distribution(const std::vector<int>& scores) {
    if (scores.empty())
        return std::nullopt;
    std::vector<int> sorted = scores;
    std::sort(sorted.begin(), sorted.end());

    ScoreDistribution distribution;
    distribution.best = sorted.back();
    distribution.worst = sorted.front();
    distribution.q1 = quantile(sorted, 0.25);
    distribution.median = quantile(sorted, 0.5);
    distribution.q3 = quantile(sorted, 0.75);

    const auto count = static_cast<double>(sorted.size());
    double sum = 0.0;
    for (int score : sorted)
        sum += static_cast<double>(score);
    distribution.mean = sum / count;

    double second = 0.0;
    double third = 0.0;
    for (int score : sorted) {
        const double diff = static_cast<double>(score) - distribution.mean;
        second += diff * diff;
        third += diff * diff * diff;
    }
    distribution.variance = second / count;
    if (distribution.variance > 0.0)
        distribution.skew = (third / count) / std::pow(distribution.variance, 1.5);
    return distribution;
}

/*
{
  "責務": "band_stability: 深さを変えた2回の選択の中央帯の一致度を求める",
  "処理": [
    "1: どちらかが未完了の候補を含むなら空を返す（未確定の帯は比べない）",
    "2: 手の USI 文字列で、帯の共通部分と和集合を数える",
    "3: 浅い帯のうち残った割合と、和集合のうち共通の割合を求める"
  ],
  "引数": { "shallow": "浅い深さの選択結果", "deep": "深い深さの選択結果" },
  "戻り値": { "stability": "一致度。未確定なら空" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::optional<BandStability> band_stability(const MedianBandOutcome& shallow, const MedianBandOutcome& deep) {
    if (shallow.budget_interrupted || deep.budget_interrupted)
        return std::nullopt;

    std::set<std::string> shallow_band;
    for (std::size_t index : shallow.band)
        shallow_band.insert(shogi::move_to_usi(shallow.candidates[index].move));
    std::set<std::string> deep_band;
    for (std::size_t index : deep.band)
        deep_band.insert(shogi::move_to_usi(deep.candidates[index].move));

    std::size_t common = 0;
    for (const std::string& move : shallow_band) {
        if (deep_band.count(move) > 0)
            ++common;
    }
    const std::size_t united = shallow_band.size() + deep_band.size() - common;

    BandStability stability;
    if (!shallow_band.empty())
        stability.membership_stability = static_cast<double>(common) / static_cast<double>(shallow_band.size());
    if (united > 0)
        stability.median_confidence = static_cast<double>(common) / static_cast<double>(united);
    return stability;
}

/*
{
  "責務": "registry_id_for: 設定から Registry 上の個体 ID を決める",
  "処理": [
    "1: 研究 preset（Score）なら pure_median_score_random_v1 を返す",
    "2: SAFE_MEDIAN なら pure_median_band_safe_v1 を返す",
    "3: それ以外は公式の pure_median_band_k5_v1 を返す"
  ],
  "引数": { "options": "個体の設定" },
  "戻り値": { "id": "Registry 上の ID" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["K・seed などの違いは search_config_hash に入るため、ID は系統だけを表す"]
}
*/
std::string registry_id_for(const MedianBandOptions& options) {
    if (options.center == BandCenter::Score)
        return "pure_median_score_random_v1";
    if (options.safe_median)
        return "pure_median_band_safe_v1";
    return "pure_median_band_k5_v1";
}

/*
{
  "責務": "trace_to_json: 選択の記録を #323 の可視化が読む JSON 文字列にする",
  "処理": [
    "1: 停止理由・選んだ手・中央帯・順位を USI と評価値で並べる",
    "2: 指標（後悔・余裕・帯の幅・分布）を並べる"
  ],
  "引数": { "outcome": "select が返した記録" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string trace_to_json(const MedianBandOutcome& outcome) {
    std::string out = "{\"reason\":\"" + outcome.reason + "\"";
    out += ",\"move\":" + (outcome.move ? "\"" + shogi::move_to_usi(*outcome.move) + "\"" : std::string("null"));
    out += ",\"selected\":" + (outcome.selected ? std::to_string(*outcome.selected) : std::string("null"));
    out += std::string(",\"saturated\":") + (outcome.saturated ? "true" : "false");
    out += std::string(",\"budget_interrupted\":") + (outcome.budget_interrupted ? "true" : "false");
    out += ",\"nodes\":" + std::to_string(outcome.nodes);
    out += ",\"seed\":" + std::to_string(outcome.seed);

    out += ",\"band\":[";
    for (std::size_t i = 0; i < outcome.band.size(); ++i) {
        const CandidateEval& eval = outcome.candidates[outcome.band[i]];
        if (i > 0)
            out += ',';
        out += "{\"move\":\"" + shogi::move_to_usi(eval.move) + "\",\"score\":" + std::to_string(eval.score) + "}";
    }
    out += "],\"ranking\":[";
    for (std::size_t i = 0; i < outcome.ranking.size(); ++i) {
        const CandidateEval& eval = outcome.candidates[outcome.ranking[i]];
        if (i > 0)
            out += ',';
        out += "{\"move\":\"" + shogi::move_to_usi(eval.move) + "\",\"score\":" + std::to_string(eval.score) + "}";
    }
    out += "]";

    out += ",\"median_regret\":" + opt_int_text(outcome.median_regret);
    out += ",\"worst_gap\":" + opt_int_text(outcome.worst_gap);
    out += ",\"band_spread\":" + opt_int_text(outcome.band_spread);
    if (outcome.distribution) {
        const ScoreDistribution& d = *outcome.distribution;
        out += ",\"distribution\":{\"best\":" + std::to_string(d.best) + ",\"q1\":" + std::to_string(d.q1) +
               ",\"median\":" + std::to_string(d.median) + ",\"q3\":" + std::to_string(d.q3) +
               ",\"worst\":" + std::to_string(d.worst) + ",\"mean\":" + std::to_string(d.mean) +
               ",\"variance\":" + std::to_string(d.variance) + ",\"skew\":" + std::to_string(d.skew) + "}";
    } else {
        out += ",\"distribution\":null";
    }
    out += "}";
    return out;
}

/*
{
  "責務": "MedianBandSelector: 評価関数を参照して選択器を作る",
  "引数": { "evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
MedianBandSelector::MedianBandSelector(const kadoka::alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

/*
{
  "責務": "select: 局面から中央帯の1手を選び、記録を返す",
  "処理": [
    "1: 設定を検証する",
    "2: 合法手を生成し、無ければ no_legal_move を返す",
    "3: 全合法手を生成順に評価する。中断・時間・総ノードの上限に達した候補は未完了にする",
    "4: 完了した候補を順位付けする（SAFE_MEDIAN は勝ちの手・強制負けを除いた集合を使う）",
    "5: 中央帯を取り、seed で一様に1手を選ぶ",
    "6: 完了した候補が1つも無ければ、生成順の中央帯から seed で選ぶ（incomplete_fallback）"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "history": "初期局面から局面までの履歴。空なら局面だけを履歴とする",
    "options": "深さ・予算・帯の設定",
    "cancel": "中断旗。立っていれば未評価の候補を未完了にする（空なら中断なし）"
  },
  "戻り値": { "outcome": "選んだ手・帯・順位・指標の記録" },
  "副作用": "なし（局面と履歴は変更しない）",
  "エラー": "設定が不正なら std::invalid_argument"
}
*/
MedianBandOutcome MedianBandSelector::select(const Position& position, std::span<const Position> history,
                                             const MedianBandOptions& options, const std::atomic<bool>* cancel) const {
    validate_options(options);
    MedianBandOutcome outcome;
    outcome.seed = options.seed;

    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        outcome.reason = "no_legal_move";
        return outcome;
    }

    std::vector<Position> path;
    if (history.empty())
        path.push_back(position);
    else
        path.assign(history.begin(), history.end());

    const Clock::time_point started = Clock::now();
    outcome.candidates.reserve(legal.size());
    for (const Move& move : legal) {
        CandidateEval eval;
        eval.move = move;
        const bool cancelled = cancel != nullptr && cancel->load(std::memory_order_relaxed);
        const bool nodes_used_up = options.total_node_limit && outcome.nodes >= *options.total_node_limit;
        if (!cancelled && !over_time(started, options.time_limit) && !nodes_used_up)
            evaluate_candidate(evaluator_, position, path, move, options, started, outcome.nodes, eval);
        if (!eval.complete)
            outcome.budget_interrupted = true;
        outcome.candidates.push_back(eval);
    }
    outcome.saturated = legal.size() <= options.band_width;

    std::vector<std::size_t> complete;
    for (std::size_t i = 0; i < outcome.candidates.size(); ++i) {
        if (outcome.candidates[i].complete)
            complete.push_back(i);
    }

    /* 完了した候補が無い時は、評価値を使わずに生成順の中央帯から選ぶ（時間切れでも合法手を返す） */
    if (complete.empty()) {
        const std::vector<int> zeros(legal.size(), 0);
        outcome.band = extract_band(zeros, options.band_width, BandCenter::Rank);
        outcome.reason = "incomplete_fallback";
        outcome.selected = outcome.band[sample_uniform_index(outcome.band.size(), options.seed)];
        outcome.move = outcome.candidates[*outcome.selected].move;
        return outcome;
    }

    std::vector<std::size_t> eligible = complete;
    bool keep_all_wins = false;
    outcome.reason = outcome.budget_interrupted ? "median_band_partial" : "median_band";
    if (options.safe_median) {
        std::vector<std::size_t> wins;
        std::vector<std::size_t> safe;
        for (std::size_t index : complete) {
            const CandidateEval& eval = outcome.candidates[index];
            if (eval.forced_win)
                wins.push_back(index);
            else if (!eval.forced_loss)
                safe.push_back(index);
        }
        if (!wins.empty()) {
            /* 詰みの手があれば、その手をすべて候補にする（mate in 1 を外さない） */
            eligible = wins;
            keep_all_wins = true;
            outcome.reason = "safe_forced_win";
        } else if (!safe.empty()) {
            eligible = safe;
            outcome.reason = "safe_median";
        } else {
            outcome.reason = "safe_all_forced_loss";
        }
    }

    std::vector<int> eligible_scores;
    eligible_scores.reserve(eligible.size());
    for (std::size_t index : eligible)
        eligible_scores.push_back(outcome.candidates[index].score);

    /* 順位の全体（記録用）と、中央帯（抽選の対象）を取る */
    const std::vector<std::size_t> full_order = extract_band(eligible_scores, eligible.size(), BandCenter::Rank);
    for (std::size_t position_index : full_order)
        outcome.ranking.push_back(eligible[position_index]);

    const std::vector<std::size_t> band_positions =
        keep_all_wins ? full_order : extract_band(eligible_scores, options.band_width, options.center);
    for (std::size_t position_index : band_positions)
        outcome.band.push_back(eligible[position_index]);

    outcome.selected = outcome.band[sample_uniform_index(outcome.band.size(), options.seed)];
    outcome.move = outcome.candidates[*outcome.selected].move;

    /* 指標は完了した候補全体を基準にする（最善・最悪は完了した候補から求める） */
    std::vector<int> complete_scores;
    complete_scores.reserve(complete.size());
    for (std::size_t index : complete)
        complete_scores.push_back(outcome.candidates[index].score);
    outcome.distribution = score_distribution(complete_scores);
    const int selected_score = outcome.candidates[*outcome.selected].score;
    if (outcome.distribution) {
        outcome.median_regret = outcome.distribution->best - selected_score;
        outcome.worst_gap = selected_score - outcome.distribution->worst;
    }
    int band_max = selected_score;
    int band_min = selected_score;
    for (std::size_t index : outcome.band) {
        band_max = std::max(band_max, outcome.candidates[index].score);
        band_min = std::min(band_min, outcome.candidates[index].score);
    }
    outcome.band_spread = band_max - band_min;
    return outcome;
}

/*
{
  "責務": "run_depth_sweep: 同じ局面を深さの列で選び直し、深さごとの記録を返す（探索予算の掃引）",
  "処理": ["1: 深さごとに options の深さだけ変えて select する", "2: 深さの順に記録を並べる"],
  "引数": {
    "position": "局面",
    "history": "履歴（空なら局面だけ）",
    "options": "基準の設定（depth は各要素で上書きする）",
    "depths": "掃引する深さの列"
  },
  "戻り値": { "sweep": "深さと記録の組の列" },
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
}
*/
std::vector<std::pair<int, MedianBandOutcome>> run_depth_sweep(const Position& position,
                                                               std::span<const Position> history,
                                                               const MedianBandOptions& options,
                                                               std::span<const int> depths) {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    std::vector<std::pair<int, MedianBandOutcome>> sweep;
    sweep.reserve(depths.size());
    for (int depth : depths) {
        MedianBandOptions per_depth = options;
        per_depth.depth = depth;
        sweep.emplace_back(depth, selector.select(position, history, per_depth));
    }
    return sweep;
}

/*
{
  "責務": "MedianBandEngine: 設定を受けて Engine を作る",
  "引数": { "options": "個体の設定。既定は公式の Rank・K=5" },
  "副作用": "なし",
  "エラー": "なし（設定の検証は探索時に行う）"
}
*/
MedianBandEngine::MedianBandEngine(MedianBandOptions options) : options_(options) {}

/*
{
  "責務": "name: Registry 上の個体 ID を返す",
  "戻り値": { "name": "設定に対応する ID" }
}
*/
std::string MedianBandEngine::name() const {
    return registry_id_for(options_);
}

/*
{
  "責務": "search: 履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す",
  "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
  "戻り値": { "result": "選んだ手と info" },
  "エラー": "設定が不正なら std::invalid_argument"
}
*/
SearchResult MedianBandEngine::search(const Position& position, const SearchLimits& limits) {
    return run(position, {}, limits);
}

/*
{
  "責務": "history_aware: 千日手判定に履歴を使うため true を返す",
  "戻り値": { "aware": "true" }
}
*/
bool MedianBandEngine::history_aware() const {
    return true;
}

/*
{
  "責務": "search: 履歴つきの探索要求を処理し、千日手判定に実対局の履歴を渡す",
  "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
  "戻り値": { "result": "選んだ手と info" },
  "エラー": "履歴が空、または末尾が局面と一致しないなら std::invalid_argument"
}
*/
SearchResult MedianBandEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty())
        throw std::invalid_argument("search request history must not be empty");
    if (!detail::same_position(request.history.positions.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    return run(request.position, request.history.positions, request.limits);
}

/*
{
  "責務": "request_cancel: 実行中または次の探索へ中断を要求する",
  "副作用": { "cancel_": "true になる。clear_cancel まで未評価の候補は未完了になる" }
}
*/
void MedianBandEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": "clear_cancel: 中断要求を取り消す",
  "副作用": { "cancel_": "false になる" }
}
*/
void MedianBandEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": "cancel_requested: 中断要求が立っているかを返す",
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool MedianBandEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": "run: 局面と履歴から、上限を反映した選択を行い、探索結果へ変換する",
  "処理": [
    "1: 時間と総ノード数の上限を、設定と探索要求のうち小さい方にする",
    "2: seed を設定と手数から決める",
    "3: 選択し、手・評価値・ノード数と info を返す"
  ],
  "引数": { "position": "局面", "history": "履歴（空可）", "limits": "上限" },
  "戻り値": { "result": "探索結果" },
  "副作用": "cancel_ の状態を読む",
  "エラー": "設定が不正なら std::invalid_argument"
}
*/
SearchResult MedianBandEngine::run(const Position& position, std::span<const Position> history,
                                   const SearchLimits& limits) {
    MedianBandOptions options = options_;
    if (limits.time_limit)
        options.time_limit = options.time_limit ? std::min(*options.time_limit, *limits.time_limit)
                                                : std::optional<std::chrono::milliseconds>(*limits.time_limit);
    if (limits.node_limit)
        options.total_node_limit = options.total_node_limit ? std::min(*options.total_node_limit, *limits.node_limit)
                                                            : std::optional<std::uint64_t>(*limits.node_limit);
    options.seed = derive_seed(options_.seed, position.ply());

    const MedianBandSelector selector(evaluator_);
    const MedianBandOutcome outcome = selector.select(position, history, options, &cancel_);

    SearchResult result;
    result.nodes = outcome.nodes;
    result.depth = static_cast<unsigned>(options.depth);
    if (outcome.move && outcome.selected) {
        result.best_move = *outcome.move;
        result.score_cp = outcome.candidates[*outcome.selected].score;
    }
    result.info = name() + " reason=" + outcome.reason + " legal=" + std::to_string(outcome.candidates.size()) +
                  " band=" + std::to_string(outcome.band.size()) + " nodes=" + std::to_string(outcome.nodes);
    return result;
}

} /* namespace kadoka::shogi::median_band */
