#include "kadoka/snail/snail_objective.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::snail {

namespace {

/*
{
  "責務": "値が0以上1以下の範囲にあるかを確かめる",
  "引数": { "value": "確かめる値" },
  "戻り値": { "inside": "範囲内なら true" },
  "処理": ["0以上1以下なら true を返す"]
}
*/
bool in_unit_range(double value) {
    return value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "局面の盤面・持ち駒・手番を表す表のキーを作る（sfen の手数を除く先頭3項目）",
  "引数": { "position": "局面" },
  "戻り値": { "key": "キー文字列" },
  "処理": ["sfen を空白で分け、先頭3項目を連結する"]
}
*/
std::string table_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    std::string key;
    std::size_t fields = 0;
    std::size_t start = 0;
    while (start < sfen.size() && fields < 3) {
        const std::size_t end = sfen.find(' ', start);
        const std::size_t stop = end == std::string::npos ? sfen.size() : end;
        key += sfen.substr(start, stop - start);
        key += '|';
        ++fields;
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return key;
}

} /* namespace */

/*
{
  "責務": "variant から使う項の組を作る",
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "mask": "その variant で有効な項" }
}
*/
TermMask terms_for(SnailVariant variant) {
    TermMask mask;
    switch (variant) {
    case SnailVariant::Full:
        break;
    case SnailVariant::LongWinDistance:
        mask.escape = false;
        mask.familiarity = false;
        mask.safe_delay = false;
        mask.progress = false;
        break;
    case SnailVariant::DomainEscape:
        mask.familiarity = false;
        mask.safe_delay = false;
        mask.progress = false;
        break;
    case SnailVariant::FamiliarityDecay:
        mask.escape = false;
        mask.safe_delay = false;
        mask.progress = false;
        break;
    case SnailVariant::SafeDelay:
        mask.escape = false;
        mask.familiarity = false;
        mask.progress = false;
        break;
    }
    return mask;
}

/*
{
  "責務": "SnailOptions の値が仕様の範囲にあるかを確かめる",
  "引数": { "options": "確かめる設定" },
  "戻り値": { "なし": "範囲外なら例外" },
  "エラー": { "std::invalid_argument": "範囲外の設定" }
}
*/
void validate_options(const SnailOptions& options) {
    if (!(options.alpha >= 0.0 && options.alpha < 1.0)) {
        throw std::invalid_argument("alpha must be in [0, 1) so that the long-game bonus cannot reverse win and loss");
    }
    if (!(options.tau_ply > 0.0)) {
        throw std::invalid_argument("tau_ply must be positive");
    }
    if (options.king_safety_max_drop < 0) {
        throw std::invalid_argument("king_safety_max_drop must be non-negative");
    }
    if (!(options.epsilon_win_cp >= 0.0) || !(options.advantage_max_drop_cp >= 0.0) || !(options.draw_penalty >= 0.0) ||
        !(options.escape_weight >= 0.0) || !(options.familiarity_weight >= 0.0)) {
        throw std::invalid_argument("epsilon, drop, penalty and weights must be non-negative");
    }
    if (!in_unit_range(options.progress_decay) || !in_unit_range(options.progress_min_ratio)) {
        throw std::invalid_argument("progress_decay and progress_min_ratio must be in [0, 1]");
    }
}

/*
{
  "責務": "LongGameBonus（飽和関数）を求める。無限長化を防ぎ、上限は alpha で抑える",
  "引数": { "ply": "対局の手数", "options": "調整値" },
  "戻り値": { "bonus": "0 以上 alpha 未満の値" }
}
*/
double long_game_bonus(std::uint32_t ply, const SnailOptions& options) {
    return options.alpha * (1.0 - std::exp(-static_cast<double>(ply) / options.tau_ply));
}

/*
{
  "責務": "対局結果から報酬 R を求める（勝ち: 1 + bonus、引き分け: 0、負け: -1）",
  "引数": { "outcome": "対局結果", "ply": "終局手数", "options": "調整値" },
  "戻り値": { "reward": "報酬" }
}
*/
double reward(Outcome outcome, std::uint32_t ply, const SnailOptions& options) {
    switch (outcome) {
    case Outcome::Win:
        return 1.0 + long_game_bonus(ply, options);
    case Outcome::Draw:
        return 0.0;
    case Outcome::Loss:
        return -1.0;
    }
    return 0.0;
}

/*
{
  "責務": "遅延の種類を分類する（Safe Delay classifier）",
  "引数": { "facts": "候補の判断材料", "options": "調整値" },
  "戻り値": { "klass": "遅延の種類" }
}
*/
DelayClass classify_delay(const CandidateFacts& facts, const SnailOptions& options) {
    if (facts.draw || facts.mate_postponed) {
        return DelayClass::Useless;
    }
    const bool escape = options.terms.escape && facts.escape > 0.0;
    const bool familiarity = options.terms.familiarity && facts.familiarity_drop > 0.0;
    const bool meaningful = facts.novel || facts.structure_changed || escape || familiarity;
    if (options.terms.progress && !meaningful) {
        return DelayClass::Useless;
    }
    if (escape || familiarity) {
        return DelayClass::Strategic;
    }
    return DelayClass::Neutral;
}

/*
{
  "責務": "AdvantageFloor（有利の維持）を満たすかを確かめる",
  "引数": { "root_cp": "根局面の評価値", "child_cp": "候補の評価値", "max_drop_cp": "許す最大の評価低下" },
  "戻り値": { "passes": "満たせば true" }
}
*/
bool passes_advantage_floor(int root_cp, int child_cp, double max_drop_cp) {
    if (root_cp <= 0) {
        return true;
    }
    return static_cast<double>(child_cp) >= static_cast<double>(root_cp) - max_drop_cp;
}

/*
{
  "責務": "候補の手の前後で、手番側の玉の安全度がどれだけ下がったかを求める（Advantage Preservation の玉の監視）",
  "処理": [
    "KingSafetyTerm は手番側の視点の差（手番側の玉安全点 - 相手側の玉安全点）を返す",
    "根局面の KingSafetyTerm と、候補局面（相手番）の KingSafetyTerm を足す",
    "KingSafetyTerm は（手番側 - 相手側）の差なので、和が手番側の玉の安全度の低下量になる（相手側の変化は含む）"
  ],
  "引数": { "root": "根局面（手番側が指す前）", "child": "候補の手を指した後の局面" },
  "戻り値": { "drop": "正なら手番側の玉の安全度が下がった量（点数）" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["味方の駒が玉の隣接8マスから1枚離れると 30 点下がる（KingSafetyTerm の既定の点数）"]
}
*/
int king_safety_drop(const shogi::Position& root, const shogi::Position& child) {
    /* KingSafetyTerm は手番側の視点の差。child は相手番なので、両局面の値の和が手番側の低下量になる */
    const alpha_beta::KingSafetyTerm term;
    return term.evaluate(root) + term.evaluate(child);
}

namespace {

/*
{
  "責務": "局面の駒の構成（盤上の駒種ごと・持ち駒ごとの枚数）を数える",
  "処理": [
    "盤面の81マスを走査し、駒の種類と色の組ごとに枚数を加える",
    "持ち駒は両色の基本の駒種（歩から飛まで）の枚数を加える"
  ],
  "引数": { "position": "数える局面" },
  "戻り値": { "counts": "駒の構成。要素は（色, 駒種, 枚数）の並び。持ち駒は盤上と区別するため成りを含まない" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::vector<int> structure_counts(const shogi::Position& position) {
    /* 盤上：色2 × 駒種（None を含め 16 種）、持ち駒：色2 × 基本の駒種 7 種 */
    std::vector<int> counts(2 * 16 + 2 * 7, 0);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece piece = position.at(shogi::Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const std::size_t color = piece.color == shogi::Color::Black ? 0 : 1;
            counts[color * 16 + static_cast<std::size_t>(piece.type)] += 1;
        }
    }
    constexpr std::size_t hand_base = 2 * 16;
    for (std::size_t color = 0; color < 2; ++color) {
        const shogi::Color side = color == 0 ? shogi::Color::Black : shogi::Color::White;
        for (std::size_t type = 1; type <= 7; ++type) {
            counts[hand_base + color * 7 + (type - 1)] = position.hand_count(side, static_cast<shogi::PieceType>(type));
        }
    }
    return counts;
}

} // namespace

bool material_structure_changed(const shogi::Position& root, const shogi::Position& child) {
    return structure_counts(root) != structure_counts(child);
}

/*
{
  "責務": "LongGameValue（長期戦の価値）を1手について求める",
  "引数": { "facts": "候補の判断材料", "options": "調整値", "context": "選択時の文脈" },
  "戻り値": { "value": "LongGameValue" }
}
*/
double long_game_value(const CandidateFacts& facts, const SnailOptions& options, const SelectionContext& context) {
    double value = 0.0;
    if (options.terms.escape) {
        value += options.escape_weight * facts.escape;
    }
    if (options.terms.familiarity) {
        value += options.familiarity_weight * facts.familiarity_drop;
    }
    if (options.terms.long_bonus) {
        double delay_weight = 1.0;
        if (options.terms.safe_delay) {
            switch (classify_delay(facts, options)) {
            case DelayClass::Strategic:
                delay_weight = 1.0;
                break;
            case DelayClass::Neutral:
                delay_weight = 0.5;
                break;
            case DelayClass::Useless:
                delay_weight = 0.0;
                break;
            }
        }
        double progress_factor = context.window_progress_factor;
        if (options.terms.progress && !facts.novel && !facts.structure_changed && !(facts.escape > 0.0) &&
            !(facts.familiarity_drop > 0.0)) {
            progress_factor *= options.progress_decay;
        }
        value += long_game_bonus(context.ply, options) * delay_weight * progress_factor;
    }
    if (facts.draw) {
        value -= options.draw_penalty;
    }
    return value;
}

/*
{
  "責務": "辞書式の目的で根の合法手を1つ選ぶ（Lexicographic long-game objective）",
  "引数": { "candidates": "根の合法手ごとの判断材料", "options": "調整値", "context": "選択時の文脈" },
  "戻り値": { "position": "選んだ候補の位置。無ければ nullopt" }
}
*/
std::optional<std::size_t> select_snail_move(const std::vector<CandidateFacts>& candidates, const SnailOptions& options,
                                             const SelectionContext& context) {
    if (candidates.empty()) {
        return std::nullopt;
    }

    /* 連続王手で負ける手を除く。全部がそうなら除かない */
    std::vector<std::size_t> pool;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!candidates[i].perpetual_loss) {
            pool.push_back(i);
        }
    }
    if (pool.empty()) {
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            pool.push_back(i);
        }
    }

    /* 引き分けでない手があれば、引き分けの手は Pwin の候補から外す */
    const bool any_non_draw = std::any_of(pool.begin(), pool.end(), [&](std::size_t i) { return !candidates[i].draw; });
    if (any_non_draw) {
        pool.erase(std::remove_if(pool.begin(), pool.end(), [&](std::size_t i) { return candidates[i].draw; }),
                   pool.end());
    }

    /* Primary: Pwin の代理（評価値）が最大から epsilon 以内の手を候補 C とする */
    int best_score = candidates[pool.front()].score_cp;
    for (const std::size_t i : pool) {
        best_score = std::max(best_score, candidates[i].score_cp);
    }
    std::vector<std::size_t> window;
    for (const std::size_t i : pool) {
        if (static_cast<double>(candidates[i].score_cp) >= static_cast<double>(best_score) - options.epsilon_win_cp) {
            window.push_back(i);
        }
    }

    /* AdvantageFloor を満たす手を残す。残らなければ C のまま使う */
    std::vector<std::size_t> floored;
    for (const std::size_t i : window) {
        const bool king_kept =
            candidates[i].root_cp <= 0 || candidates[i].king_safety_drop <= options.king_safety_max_drop;
        if (king_kept &&
            passes_advantage_floor(candidates[i].root_cp, candidates[i].score_cp, options.advantage_max_drop_cp)) {
            floored.push_back(i);
        }
    }
    const std::vector<std::size_t>& finalists = floored.empty() ? window : floored;

    /* Secondary: LongGameValue が最大の手。同点は評価値が大きい方、次に位置が小さい方 */
    std::size_t chosen = finalists.front();
    double chosen_value = long_game_value(candidates[chosen], options, context);
    for (const std::size_t i : finalists) {
        const double value = long_game_value(candidates[i], options, context);
        const bool better =
            value > chosen_value ||
            (value == chosen_value && (candidates[i].score_cp > candidates[chosen].score_cp ||
                                       (candidates[i].score_cp == candidates[chosen].score_cp && i < chosen)));
        if (better) {
            chosen = i;
            chosen_value = value;
        }
    }
    return chosen;
}

/*
{
  "責務": "変種の中から教師に使う1つを選ぶ。長いことではなく勝ちを保った長期化を選ぶ",
  "引数": { "variants": "同じ根局面からの変種" },
  "戻り値": { "position": "選んだ変種の位置。無ければ nullopt" }
}
*/
std::optional<std::size_t> relabel_counterfactual(const std::vector<RelabelVariant>& variants) {
    std::optional<std::size_t> chosen;
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const RelabelVariant& variant = variants[i];
        if (!variant.win || variant.draw || !variant.advantage_kept) {
            continue;
        }
        if (!chosen || variant.plies > variants[*chosen].plies) {
            chosen = i;
        }
    }
    return chosen;
}

/*
{
  "責務": "相手の領域・知識の既定の親和性（0）を返す",
  "引数": { "position": "局面（使わない）" },
  "戻り値": { "affinity": "0" }
}
*/
double NeutralKnowledgeModel::affinity(const shogi::Position& /*position*/) const {
    return 0.0;
}

/*
{
  "責務": "局面の既知度の既定値（0）を返す",
  "引数": { "position": "局面（使わない）" },
  "戻り値": { "familiarity": "0" }
}
*/
double NeutralKnowledgeModel::familiarity(const shogi::Position& /*position*/) const {
    return 0.0;
}

/*
{
  "責務": "局面に値を登録する",
  "引数": { "position": "登録する局面", "affinity": "領域親和性", "familiarity": "既知度" },
  "戻り値": { "なし": "" },
  "副作用": { "table_": "1件追加または上書き" },
  "エラー": { "std::invalid_argument": "値が0から1の範囲外" }
}
*/
void TableKnowledgeModel::set(const shogi::Position& position, double affinity, double familiarity) {
    if (!in_unit_range(affinity) || !in_unit_range(familiarity)) {
        throw std::invalid_argument("affinity and familiarity must be in [0, 1]");
    }
    table_[table_key(position)] = std::make_pair(affinity, familiarity);
}

/*
{
  "責務": "局面の領域親和性を返す（未登録は0）",
  "引数": { "position": "局面" },
  "戻り値": { "affinity": "0以上1以下" }
}
*/
double TableKnowledgeModel::affinity(const shogi::Position& position) const {
    const auto found = table_.find(table_key(position));
    return found == table_.end() ? 0.0 : found->second.first;
}

/*
{
  "責務": "局面の既知度を返す（未登録は0）",
  "引数": { "position": "局面" },
  "戻り値": { "familiarity": "0以上1以下" }
}
*/
double TableKnowledgeModel::familiarity(const shogi::Position& position) const {
    const auto found = table_.find(table_key(position));
    return found == table_.end() ? 0.0 : found->second.second;
}

/*
{
  "責務": "Opponent Knowledge Exhaustion を求める（初期の既知度 - 現在の既知度）",
  "引数": { "initial_familiarity": "着手前の既知度", "current_familiarity": "現在の既知度" },
  "戻り値": { "exhaustion": "正なら相手の知識が減った量" }
}
*/
double knowledge_exhaustion(double initial_familiarity, double current_familiarity) {
    return initial_familiarity - current_familiarity;
}

/*
{
  "責務": "長期化の報酬を1件記録する",
  "引数": { "family": "相手の系統", "ply": "終局手数", "reward_value": "報酬" },
  "戻り値": { "なし": "" },
  "副作用": { "stats_": "1件加算" }
}
*/
void OpponentBenefitLedger::record(const std::string& family, std::uint32_t ply, double reward_value) {
    Stats& stats = stats_[family];
    if (ply >= long_threshold_ply_) {
        stats.long_sum += reward_value;
        ++stats.long_count;
    } else {
        stats.short_sum += reward_value;
        ++stats.short_count;
    }
}

/*
{
  "責務": "相手の系統に対する長期化 bonus の重み（0 か 1）を返す",
  "引数": { "family": "相手の系統" },
  "戻り値": { "weight": "0 または 1" }
}
*/
double OpponentBenefitLedger::weight(const std::string& family) const {
    const auto found = stats_.find(family);
    if (found == stats_.end() || found->second.long_count == 0 || found->second.short_count == 0) {
        return 1.0;
    }
    const Stats& stats = found->second;
    const double long_mean = stats.long_sum / static_cast<double>(stats.long_count);
    const double short_mean = stats.short_sum / static_cast<double>(stats.short_count);
    return long_mean >= short_mean ? 1.0 : 0.0;
}

/*
{
  "責務": "同じ条件での Snail と基準の比較判定（matched WinRate の条件式）",
  "引数": {
    "snail_win_rate": "Snail の勝率",
    "baseline_win_rate": "基準の勝率",
    "tolerance": "勝率の許容差",
    "snail_useful_win_length": "Snail の有益な勝ちの平均手数",
    "baseline_useful_win_length": "基準の有益な勝ちの平均手数"
  },
  "戻り値": { "passes": "両方の条件を満たせば true" }
}
*/
bool passes_matched_win_gate(double snail_win_rate, double baseline_win_rate, double tolerance,
                             double snail_useful_win_length, double baseline_useful_win_length) {
    return snail_win_rate >= baseline_win_rate - tolerance && snail_useful_win_length > baseline_useful_win_length;
}

SpecialistEscapeSummary summarize_specialist_escape(const std::vector<SpecialistEscapeRecord>& records) {
    if (records.empty()) {
        throw std::invalid_argument("specialist escape records must not be empty");
    }
    SpecialistEscapeSummary summary;
    summary.games = records.size();
    std::size_t exited_count = 0;
    double drop_sum = 0.0;
    for (const SpecialistEscapeRecord& record : records) {
        if (!std::isfinite(record.distance) || record.distance < 0.0 || !std::isfinite(record.advantage_before_cp) ||
            !std::isfinite(record.advantage_after_cp)) {
            throw std::invalid_argument("specialist escape record has a value out of range");
        }
        if (record.exited) {
            ++exited_count;
        }
        drop_sum += record.advantage_before_cp - record.advantage_after_cp;
    }
    const auto count = static_cast<double>(records.size());
    summary.escape_rate = static_cast<double>(exited_count) / count;
    summary.mean_advantage_drop_cp = drop_sum / count;

    // 距離と有利の減少の Pearson 相関。件数が2未満、または分散が0なら求まらない
    if (records.size() >= 2) {
        double mean_distance = 0.0;
        for (const SpecialistEscapeRecord& record : records) {
            mean_distance += record.distance;
        }
        mean_distance /= count;
        double covariance = 0.0;
        double variance_distance = 0.0;
        double variance_drop = 0.0;
        for (const SpecialistEscapeRecord& record : records) {
            const double dx = record.distance - mean_distance;
            const double dy = (record.advantage_before_cp - record.advantage_after_cp) - summary.mean_advantage_drop_cp;
            covariance += dx * dy;
            variance_distance += dx * dx;
            variance_drop += dy * dy;
        }
        if (variance_distance > 0.0 && variance_drop > 0.0) {
            summary.distance_drop_correlation = covariance / std::sqrt(variance_distance * variance_drop);
        }
    }
    return summary;
}

} /* namespace kadoka::snail */
