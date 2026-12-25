#include "kadoka/hitomodoki/hitomodoki.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::hitomodoki {

namespace {

/*
{
  "責務": { "validate_config": "設定値が仕様の範囲内かを確かめ、外れていれば例外にする" },
  "処理": [
    "decay が (0, 1] の範囲外なら例外",
    "trend_weight_percent が負なら例外"
  ],
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "decay が (0, 1] の範囲外、または trend_weight_percent が負" }
}
*/
void validate_config(const HitomodokiConfig& config) {
    if (!(config.decay > 0.0 && config.decay <= 1.0)) {
        throw std::invalid_argument("hitomodoki decay must be in (0, 1]");
    }
    if (config.trend_weight_percent < 0) {
        throw std::invalid_argument("hitomodoki trend_weight_percent must not be negative");
    }
}

/*
{
  "責務": { "static_cp": "Core の固定評価（MaterialEvaluator）を、指定した手番の視点へ直す" },
  "処理": [
    "MaterialEvaluator は局面の手番側視点で返すため、視点が違えば符号を反転する"
  ],
  "引数": {
    "position": "評価する局面",
    "view": "評価を返す視点の手番"
  },
  "戻り値": { "cp": "view 視点の固定評価（cp）" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::int32_t static_cp(const Position& position, Color view) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const std::int32_t mover_view = evaluator.evaluate(position);
    return position.side_to_move() == view ? mover_view : -mover_view;
}

/*
{
  "責務": { "contains_position": "局面の列の中に、指定の局面と盤面・持ち駒・手番が一致するものがあるかを判定する" },
  "引数": {
    "positions": "比べる局面の列",
    "target": "探す局面"
  },
  "戻り値": { "found": "一致する局面があれば true" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
bool contains_position(std::span<const Position> positions, const Position& target) {
    return std::any_of(positions.begin(), positions.end(),
                       [&target](const Position& candidate) { return detail::same_position(candidate, target); });
}

} // namespace

/*
{
  "責務": { "tokenize_history": "履歴の連続する局面から因果的な手の記録の列を作る" },
  "処理": [
    "i 番目の token は history[i] から history[i + 1] への 1 手だけで作る",
    "gain_cp は、着手側の視点で、着手後と着手前の固定評価の差とする",
    "returns_to_seen は、着手後の局面が history[0..i] に既にあったかどうか"
  ],
  "引数": { "history": "初期局面から現在局面までの局面列" },
  "戻り値": { "tokens": "長さ history.size() - 1 以下の token 列。時系列順" },
  "副作用": { "なし": "履歴は変更しない" }
}
*/
std::vector<SequenceToken> tokenize_history(std::span<const Position> history) {
    std::vector<SequenceToken> tokens;
    if (history.size() < 2) {
        return tokens;
    }
    tokens.reserve(history.size() - 1);
    for (std::size_t index = 0; index + 1 < history.size(); ++index) {
        const Position& before = history[index];
        const Position& after = history[index + 1];
        SequenceToken token;
        token.mover = before.side_to_move();
        // 着手前は手番側視点、着手後は相手側視点なので、着手側の視点へそろえて差を取る
        token.gain_cp = static_cp(after, token.mover) - static_cp(before, token.mover);
        token.returns_to_seen = contains_position(history.first(index + 1), after);
        tokens.push_back(token);
    }
    return tokens;
}

/*
{
  "責務": { "sequence_trend_cp": "直近の token 列から、根の手番視点の評価推移を指数減衰の重みで平均する" },
  "処理": [
    "末尾から context_length 個の token を取り、新しいものほど重みが大きい（重みは decay の累乗）",
    "根側の手は +、相手側の手は - の符号で gain_cp を重み付けして足す",
    "重みの和で割る。token が無ければ 0"
  ],
  "引数": {
    "tokens": "時系列順の token 列",
    "config": "文脈窓と減衰の設定",
    "root": "根局面の手番"
  },
  "戻り値": { "trend_cp": "根視点の評価推移（cp）" },
  "副作用": { "なし": "token 列は変更しない" },
  "エラー": { "std::invalid_argument": "decay が (0, 1] の範囲外" }
}
*/
double sequence_trend_cp(const std::vector<SequenceToken>& tokens, const HitomodokiConfig& config, Color root) {
    if (!(config.decay > 0.0 && config.decay <= 1.0)) {
        throw std::invalid_argument("hitomodoki decay must be in (0, 1]");
    }
    const std::size_t count = std::min(config.context_length, tokens.size());
    double weight = 1.0;
    double weighted_sum = 0.0;
    double weight_total = 0.0;
    // 末尾（最新）から古い方へ向かって重みを減らす。未来の token は読まない
    for (std::size_t age = 0; age < count; ++age) {
        const SequenceToken& token = tokens[tokens.size() - 1 - age];
        const double sign = token.mover == root ? 1.0 : -1.0;
        weighted_sum += weight * sign * static_cast<double>(token.gain_cp);
        weight_total += weight;
        weight *= config.decay;
    }
    if (weight_total == 0.0) {
        return 0.0;
    }
    return weighted_sum / weight_total;
}

/*
{
  "責務": { "decide_hitomodoki": "履歴を因果的に読み、根の合法手を採点して最善手を決める判断本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "合法手は Core の generate_legal_moves だけを使う",
    "各手の着手後の局面を、根視点の固定評価で採点する",
    "文脈窓（末尾 context_length 局面）に既出の局面へ戻る手には repeat_penalty_cp を課す",
    "Value は根局面の固定評価に、文脈の評価推移を trend_weight_percent で加えた値",
    "採点が最大の手を返す。同点は列挙順で先頭の手"
  ],
  "引数": {
    "history": "実対局の局面履歴。末尾が探索対象の局面",
    "config": "文脈窓・減衰・減点・推移の設定"
  },
  "戻り値": { "decision": "手、Value、内訳、停止理由" },
  "副作用": { "なし": "履歴と局面は変更しない。乱数を使わないため同じ入力は同じ結果になる" },
  "エラー": { "std::invalid_argument": "履歴が空、decay が (0, 1] の範囲外、または trend_weight_percent が負" }
}
*/
HitomodokiDecision decide_hitomodoki(std::span<const Position> history, const HitomodokiConfig& config) {
    if (history.empty()) {
        throw std::invalid_argument("hitomodoki history must not be empty");
    }
    validate_config(config);
    const Position& position = history.back();
    const Color root = position.side_to_move();
    HitomodokiDecision decision;

    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        decision.stop = "terminal";
        decision.result.info = "hitomodoki stop=terminal";
        return decision;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        decision.stop = "no_legal_moves";
        decision.result.info = "hitomodoki stop=no_legal_moves";
        return decision;
    }

    // 文脈窓は末尾の context_length 局面（現在局面を含む）。0 なら現在局面のみを読む
    const std::size_t window_size = std::min(config.context_length, history.size());
    const std::span<const Position> window = history.last(window_size);
    const std::vector<SequenceToken> tokens = tokenize_history(history);
    decision.trend_cp = sequence_trend_cp(tokens, config, root);

    decision.arms.reserve(moves.size());
    std::size_t best = 0;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const Position next = position.after_move(moves[index]);
        HitomodokiArm arm;
        arm.move = moves[index];
        arm.static_cp = static_cp(next, root);
        arm.repeated = window_size > 0 && contains_position(window, next);
        arm.score_cp = arm.static_cp - (arm.repeated ? config.repeat_penalty_cp : 0);
        if (index == 0 || arm.score_cp > decision.arms[best].score_cp) {
            best = index;
        }
        decision.arms.push_back(arm);
    }

    const double trend_part = decision.trend_cp * static_cast<double>(config.trend_weight_percent) / 100.0;
    decision.value_cp = static_cp(position, root) + static_cast<std::int32_t>(std::lround(trend_part));

    decision.result.best_move = decision.arms[best].move;
    decision.result.score_cp = decision.arms[best].score_cp;
    decision.result.nodes = decision.arms.size();
    decision.result.depth = 1;
    decision.stop = "none";
    decision.result.info = "hitomodoki stop=none";
    return decision;
}

/*
{
  "責務": { "select_config_from_league": "リーグ対局の得点から、現在の設定より勝率の高い設定を手動で選ぶ" },
  "処理": [
    "対局数が min_games 以上の記録だけを候補にする",
    "候補の得点率（points / games）が最大の設定を探す",
    "現在の設定の得点率より高い候補が無ければ、現在の設定をそのまま返す",
    "同点の候補は先頭のものを選ぶ"
  ],
  "引数": {
    "current": "今使っている設定",
    "records": "リーグ対局で試した設定の記録",
    "min_games": "候補にするために必要な最少の対局数（1 以上）"
  },
  "戻り値": { "selected": "選ばれた設定。変わらなければ current と同じ" },
  "副作用": { "なし": "current や記録は変更しない。エンジンからは呼ばれず、自動では設定を変えない" },
  "エラー": {
    "std::invalid_argument": "min_games が 0、記録の得点が負または対局数を超える、または current の設定が不正"
  }
}
*/
HitomodokiConfig select_config_from_league(const HitomodokiConfig& current,
                                           std::span<const HitomodokiLeagueRecord> records, std::uint32_t min_games) {
    if (min_games == 0) {
        throw std::invalid_argument("hitomodoki min_games must be at least 1");
    }
    validate_config(current);
    for (const HitomodokiLeagueRecord& record : records) {
        if (record.points < 0.0 || record.points > static_cast<double>(record.games)) {
            throw std::invalid_argument("hitomodoki league points must be between 0 and games");
        }
    }
    auto same_config = [](const HitomodokiConfig& lhs, const HitomodokiConfig& rhs) {
        return lhs.context_length == rhs.context_length && lhs.decay == rhs.decay &&
               lhs.repeat_penalty_cp == rhs.repeat_penalty_cp && lhs.trend_weight_percent == rhs.trend_weight_percent;
    };
    // 現在の設定に十分な記録が無ければ比べられないため、そのまま使う（安全側）
    const HitomodokiLeagueRecord* current_record = nullptr;
    for (const HitomodokiLeagueRecord& record : records) {
        if (record.games >= min_games && same_config(record.config, current)) {
            current_record = &record;
            break;
        }
    }
    if (current_record == nullptr) {
        return current;
    }
    const double current_rate = current_record->points / static_cast<double>(current_record->games);
    const HitomodokiLeagueRecord* best = nullptr;
    double best_rate = current_rate;
    for (const HitomodokiLeagueRecord& record : records) {
        if (record.games < min_games) {
            continue;
        }
        const double rate = record.points / static_cast<double>(record.games);
        if (rate > best_rate) {
            best = &record;
            best_rate = rate;
        }
    }
    return best == nullptr ? current : best->config;
}

/*
{
  "責務": { "HitomodokiEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "文脈と採点の設定。既定値は #315 の暫定値" },
  "エラー": { "std::invalid_argument": "decay が (0, 1] の範囲外、または trend_weight_percent が負" }
}
*/
HitomodokiEngine::HitomodokiEngine(HitomodokiConfig config) : config_(config) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "hitomodoki" }
}
*/
std::string HitomodokiEngine::name() const {
    return "hitomodoki";
}

/*
{
  "責務": { "search": "履歴なしの探索。現在局面だけを履歴とみなす（現在局面のみの退化）" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult HitomodokiEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    const std::vector<Position> history{position};
    return decide_hitomodoki(history, config_).result;
}

/*
{
  "責務": { "history_aware": "履歴を読むため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool HitomodokiEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する" },
  "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult HitomodokiEngine::search(const SearchRequest& request) {
    const std::span<const Position> history = request.history.positions;
    if (history.empty() || !detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return decide_hitomodoki(history, config_).result;
}

} // namespace kadoka::shogi::hitomodoki
