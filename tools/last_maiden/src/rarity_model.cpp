#include "kadoka/last_maiden/rarity_model.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::last_maiden {

namespace {

/*
{
  "責務": { "fnv1a_append": "文字列を FNV-1a 64bit の畳み込みへ追加する" },
  "処理": ["各バイトを XOR してから素数倍する"],
  "引数": { "hash": "現在の畳み込み値", "text": "追加する文字列" },
  "戻り値": { "hash": "追加後の畳み込み値" }
}
*/
std::uint64_t fnv1a_append(std::uint64_t hash, std::string_view text) {
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  "責務": { "require_key": "空のキーを拒否する" },
  "引数": { "key": "検査する文字列", "name": "エラー文に使う項目名" },
  "処理": ["空なら invalid_argument を送出する"],
  "戻り値": { "なし": "空" },
  "エラー": { "std::invalid_argument": "key が空" }
}
*/
void require_key(std::string_view key, const char* name) {
    if (key.empty()) {
        throw std::invalid_argument(std::string(name) + " must not be empty");
    }
}

} // namespace

/*
{
  "責務": { "FrequencyTable::observe_assigned": "割当棋譜で観測された着手を件数に加える" },
  "処理": ["キーを検査する", "局面の着手件数と文脈件数へ加える"],
  "引数": { "position_key": "局面キー", "move_key": "着手キー", "context_key": "文脈キー", "count": "件数" },
  "副作用": { "positions_": "件数が増える", "context_": "件数が増える" },
  "エラー": { "std::invalid_argument": "キーが空、または count が 0" }
}
*/
void FrequencyTable::observe_assigned(std::string_view position_key, std::string_view move_key,
                                      std::string_view context_key, std::uint64_t count) {
    require_key(position_key, "position_key");
    require_key(move_key, "move_key");
    require_key(context_key, "context_key");
    if (count == 0) {
        throw std::invalid_argument("count must be at least 1");
    }
    positions_[std::string(position_key)][std::string(move_key)].assigned += count;
    context_[std::string(context_key)] += count;
}

/*
{
  "責務": { "FrequencyTable::observe_self": "自己生成の着手を1件、頻度に加える" },
  "処理": ["キーを検査する", "局面の self 件数と文脈件数を1増やす"],
  "引数": { "position_key": "局面キー", "move_key": "着手キー", "context_key": "文脈キー" },
  "副作用": { "positions_": "self が1増える", "context_": "1増える" },
  "エラー": { "std::invalid_argument": "キーが空" }
}
*/
void FrequencyTable::observe_self(std::string_view position_key, std::string_view move_key,
                                  std::string_view context_key) {
    require_key(position_key, "position_key");
    require_key(move_key, "move_key");
    require_key(context_key, "context_key");
    positions_[std::string(position_key)][std::string(move_key)].self += 1;
    context_[std::string(context_key)] += 1;
}

/*
{
  "責務": { "FrequencyTable::move_count": "割当棋譜での着手件数を返す" },
  "処理": ["局面と着手を引き、割当件数を返す。無ければ 0"],
  "引数": { "position_key": "局面キー", "move_key": "着手キー" },
  "戻り値": { "count": "割当件数" }
}
*/
std::uint64_t FrequencyTable::move_count(std::string_view position_key, std::string_view move_key) const {
    const auto position = positions_.find(position_key);
    if (position == positions_.end()) {
        return 0;
    }
    const auto move = position->second.find(move_key);
    return move == position->second.end() ? 0 : move->second.assigned;
}

/*
{
  "責務": { "FrequencyTable::self_count": "自己生成の着手件数を返す" },
  "処理": ["局面と着手を引き、self 件数を返す。無ければ 0"],
  "引数": { "position_key": "局面キー", "move_key": "着手キー" },
  "戻り値": { "count": "自己生成件数" }
}
*/
std::uint64_t FrequencyTable::self_count(std::string_view position_key, std::string_view move_key) const {
    const auto position = positions_.find(position_key);
    if (position == positions_.end()) {
        return 0;
    }
    const auto move = position->second.find(move_key);
    return move == position->second.end() ? 0 : move->second.self;
}

/*
{
  "責務": { "FrequencyTable::position_total": "局面の全着手件数（割当と自己生成の和）を返す" },
  "処理": ["局面の全着手を足し合わせる"],
  "引数": { "position_key": "局面キー" },
  "戻り値": { "total": "合計件数" }
}
*/
std::uint64_t FrequencyTable::position_total(std::string_view position_key) const {
    const auto position = positions_.find(position_key);
    if (position == positions_.end()) {
        return 0;
    }
    std::uint64_t total = 0;
    for (const auto& [move, count] : position->second) {
        total += count.assigned + count.self;
    }
    return total;
}

/*
{
  "責務": { "FrequencyTable::context_count": "文脈キーの件数を返す" },
  "処理": ["文脈表を引く。無ければ 0"],
  "引数": { "context_key": "文脈キー" },
  "戻り値": { "count": "件数" }
}
*/
std::uint64_t FrequencyTable::context_count(std::string_view context_key) const {
    const auto found = context_.find(context_key);
    return found == context_.end() ? 0 : found->second;
}

/*
{
  "責務": { "FrequencyTable::context_total": "全文脈の件数の合計を返す" },
  "処理": ["文脈表の件数を足し合わせる"],
  "戻り値": { "total": "合計件数" }
}
*/
std::uint64_t FrequencyTable::context_total() const {
    std::uint64_t total = 0;
    for (const auto& [key, count] : context_) {
        total += count;
    }
    return total;
}

/*
{
  "責務": { "FrequencyTable::grand_total": "表全体の着手件数（全局面の割当と自己生成の和）を返す" },
  "処理": ["全局面の全着手の割当件数と自己生成件数を足し合わせる"],
  "戻り値": { "total": "合計件数。空の表なら 0" }
}
*/
std::uint64_t FrequencyTable::grand_total() const {
    std::uint64_t total = 0;
    for (const auto& [position_key, moves] : positions_) {
        for (const auto& [move_key, count] : moves) {
            total += count.assigned + count.self;
        }
    }
    return total;
}

/*
{
  "責務": { "FrequencyTable::move_count_anywhere": "着手キーの件数を全局面で合計する（global 頻度の分子）" },
  "処理": ["各局面で着手キーを引き、見つかった件数（割当と自己生成）を足す"],
  "引数": { "move_key": "着手キー" },
  "戻り値": { "count": "全局面での件数の和。未観測は 0" }
}
*/
std::uint64_t FrequencyTable::move_count_anywhere(std::string_view move_key) const {
    std::uint64_t count = 0;
    for (const auto& [position_key, moves] : positions_) {
        const auto move = moves.find(move_key);
        if (move != moves.end()) {
            count += move->second.assigned + move->second.self;
        }
    }
    return count;
}

/*
{
  "責務": { "FrequencyTable::moves_at": "局面に観測された着手の件数表を返す" },
  "処理": ["局面を引き、見つかれば件数表への参照を返す"],
  "引数": { "position_key": "局面キー" },
  "戻り値": { "moves": "件数表。未観測なら nullptr" }
}
*/
const std::map<std::string, MoveCount, std::less<>>* FrequencyTable::moves_at(std::string_view position_key) const {
    const auto position = positions_.find(position_key);
    return position == positions_.end() ? nullptr : &position->second;
}

/*
{
  "責務": { "FrequencyTable::most_common_move": "局面で最も多く観測された着手を返す" },
  "処理": [
    "件数表を辞書順に走査し、件数（割当と自己生成の和）が厳密に大きい手で更新する",
    "同数は先に出た辞書順の手を残す"
  ],
  "引数": { "position_key": "局面キー" },
  "戻り値": { "move": "着手キー。観測が無ければ空" }
}
*/
std::optional<std::string> FrequencyTable::most_common_move(std::string_view position_key) const {
    const auto* moves = moves_at(position_key);
    if (moves == nullptr) {
        return std::nullopt;
    }
    std::optional<std::string> best;
    std::uint64_t best_count = 0;
    for (const auto& [move, count] : *moves) {
        const std::uint64_t total = count.assigned + count.self;
        if (total > best_count) {
            best_count = total;
            best = move;
        }
    }
    return best;
}

/*
{
  "責務": { "FrequencyTable::fingerprint": "表の内容から再現可能な指紋を作る" },
  "処理": [
    "局面キー・着手キー・件数の順に、キー順の全件を連結して FNV-1a で畳み込む",
    "文脈表も同じ方法で畳み込む"
  ],
  "戻り値": { "fingerprint": "16桁の16進文字列" }
}
*/
std::string FrequencyTable::fingerprint() const {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto& [position, moves] : positions_) {
        hash = fnv1a_append(hash, position);
        for (const auto& [move, count] : moves) {
            hash = fnv1a_append(hash, move);
            hash = fnv1a_append(hash, std::to_string(count.assigned));
            hash = fnv1a_append(hash, std::to_string(count.self));
        }
    }
    for (const auto& [context, count] : context_) {
        hash = fnv1a_append(hash, context);
        hash = fnv1a_append(hash, std::to_string(count));
    }
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
    return buffer;
}

/*
{
  "責務": { "estimate_rarity": "割当データだけから1手の希少度を推定する" },
  "処理": [
    "合法手数が0なら例外を送出する",
    "局面の合計が min_samples 以上なら Exact の Dirichlet 平滑化確率を使う",
    "文脈表が空でなければ Context の比を使う",
    "どちらも無ければ一様確率 1/合法手数を Unobserved として使う",
    "rarity は -log(確率 + epsilon)"
  ],
  "引数": {
    "table": "頻度表",
    "config": "平滑化と閾値",
    "position_key": "局面キー",
    "move_key": "着手キー",
    "context_key": "文脈キー",
    "legal_count": "合法手数"
  },
  "戻り値": { "estimate": "確率・希少度・根拠" },
  "エラー": { "std::invalid_argument": "合法手数が0、または平滑化の疑似件数が0以下" }
}
*/
RarityEstimate estimate_rarity(const FrequencyTable& table, const RarityConfig& config, std::string_view position_key,
                               std::string_view move_key, std::string_view context_key, std::size_t legal_count) {
    if (legal_count == 0) {
        throw std::invalid_argument("legal_count must be at least 1");
    }
    if (!(config.prior_alpha > 0.0)) {
        throw std::invalid_argument("prior_alpha must be positive");
    }
    const double alpha = config.prior_alpha;
    const auto legal = static_cast<double>(legal_count);

    RarityEstimate estimate;
    const std::uint64_t total = table.position_total(position_key);
    const std::uint64_t self = table.self_count(position_key, move_key);
    const std::uint64_t assigned = table.move_count(position_key, move_key);
    estimate.total = total;
    estimate.self_count = self;
    estimate.assigned_count = assigned;

    if (total >= config.min_samples) {
        estimate.basis = Basis::Exact;
        estimate.count = assigned + self;
        estimate.probability =
            (static_cast<double>(estimate.count) + alpha) / (static_cast<double>(total) + alpha * legal);
    } else if (table.context_total() > 0) {
        const std::uint64_t context_total = table.context_total();
        estimate.basis = Basis::Context;
        estimate.count = table.context_count(context_key);
        estimate.total = context_total;
        estimate.probability =
            (static_cast<double>(estimate.count) + alpha) / (static_cast<double>(context_total) + alpha * legal);
    } else {
        estimate.basis = Basis::Unobserved;
        estimate.count = 0;
        estimate.total = 0;
        estimate.probability = 1.0 / legal;
    }
    if (estimate.probability > 1.0) {
        estimate.probability = 1.0;
    }
    estimate.rarity = -std::log(estimate.probability + config.epsilon);
    return estimate;
}

/*
{
  "責務": { "FrequencyTable::position_keys": "表に観測された局面キーを辞書順で返す" },
  "戻り値": { "keys": "局面キーの一覧。空の表なら空" },
  "補足": ["positions_ が std::map のため、戻り値は辞書順になる"]
}
*/
std::vector<std::string> FrequencyTable::position_keys() const {
    std::vector<std::string> keys;
    keys.reserve(positions_.size());
    for (const auto& entry : positions_) {
        keys.push_back(entry.first);
    }
    return keys;
}

/*
{
  "責務": { "global_move_frequency": "着手キーの表全体での出現割合を返す（局面を問わない global 頻度）" },
  "処理": ["move_count_anywhere と grand_total から割合を作る", "total が 0 なら share は 0"],
  "引数": { "table": "割当データの頻度表", "move_key": "着手キー" },
  "戻り値": { "frequency": "件数・合計・割合" }
}
*/
GlobalFrequency global_move_frequency(const FrequencyTable& table, std::string_view move_key) {
    GlobalFrequency frequency;
    frequency.count = table.move_count_anywhere(move_key);
    frequency.total = table.grand_total();
    if (frequency.total > 0) {
        frequency.share = static_cast<double>(frequency.count) / static_cast<double>(frequency.total);
    }
    return frequency;
}

/*
{
  "責務": { "discovery_eligible": "自己発見の初期数回に限り発見 credit を与えてよいかを返す" },
  "処理": ["自己生成件数が 1 以上かつ discovery_credit_limit 以下なら true"],
  "引数": { "self_count": "自己生成件数", "config": "閾値" },
  "戻り値": { "eligible": "与えてよいなら true" }
}
*/
bool discovery_eligible(std::uint64_t self_count, const RarityConfig& config) {
    return self_count >= 1 && self_count <= config.discovery_credit_limit;
}

/*
{
  "責務": { "is_unplayed_candidate": "exact 文脈で件数 0 の合法手を UnplayedCandidate（完全な Virgin）と判定する（#350）" },
  "処理": [
    "局面の合計が 0、または unplayed_min_samples 未満なら false",
    "着手の割当件数と自己生成件数の和が 0 なら true"
  ],
  "引数": {
    "table": "割当データの頻度表",
    "config": "閾値",
    "position_key": "局面キー",
    "move_key": "着手キー"
  },
  "戻り値": { "unplayed": "UnplayedCandidate なら true" },
  "補足": ["件数 0 だけの判定や全リーグ DB の参照は行わない（退けた案）"]
}
*/
bool is_unplayed_candidate(const FrequencyTable& table, const RarityConfig& config, std::string_view position_key,
                           std::string_view move_key) {
    const std::uint64_t total = table.position_total(position_key);
    if (total == 0 || total < config.unplayed_min_samples) {
        return false;
    }
    return table.move_count(position_key, move_key) + table.self_count(position_key, move_key) == 0;
}

/*
{
  "責務": { "classify_coverage": "希少度の推定と子局面の標本から被覆状態を決める" },
  "処理": [
    "自己生成があり割当件数が colonized_threshold 以上なら COLONIZED",
    "自己生成だけなら DISCOVERED",
    "根拠が未観測なら VIRGIN",
    "exact 根拠で件数 0 かつ局面の合計が unplayed_min_samples 以上なら、子が未観測なら DEEP_VIRGIN、それ以外は VIRGIN（#350）",
    "確率で COMMON・UNCOMMON・RARE を決める"
  ],
  "引数": { "estimate": "希少度の推定", "child_unobserved": "着手後の局面が未観測か", "config": "閾値" },
  "戻り値": { "state": "被覆状態" },
  "補足": ["標本が少ない局面の件数 0 は VIRGIN にしない。確率の分類に回す（完全な Virgin の判定。#350）"]
}
*/
CoverageState classify_coverage(const RarityEstimate& estimate, bool child_unobserved, const RarityConfig& config) {
    if (estimate.self_count > 0 && estimate.assigned_count >= config.colonized_threshold) {
        return CoverageState::Colonized;
    }
    if (estimate.self_count > 0 && estimate.assigned_count == 0) {
        return CoverageState::Discovered;
    }
    if (estimate.basis == Basis::Unobserved) {
        return CoverageState::Virgin;
    }
    if (estimate.basis == Basis::Exact && estimate.count == 0 && estimate.total >= config.unplayed_min_samples) {
        return child_unobserved ? CoverageState::DeepVirgin : CoverageState::Virgin;
    }
    if (estimate.probability >= config.common_probability) {
        return CoverageState::Common;
    }
    if (estimate.probability >= config.rare_probability) {
        return CoverageState::Uncommon;
    }
    return CoverageState::Rare;
}

/*
{
  "責務": { "coverage_state_name": "被覆状態を保存用の固定名にする" },
  "引数": { "state": "被覆状態" },
  "戻り値": { "name": "固定名" }
}
*/
const char* coverage_state_name(CoverageState state) {
    switch (state) {
    case CoverageState::Common:
        return "common";
    case CoverageState::Uncommon:
        return "uncommon";
    case CoverageState::Rare:
        return "rare";
    case CoverageState::Virgin:
        return "virgin";
    case CoverageState::DeepVirgin:
        return "deep_virgin";
    case CoverageState::Discovered:
        return "discovered";
    case CoverageState::Colonized:
        return "colonized";
    }
    return "unknown";
}

/*
{
  "責務": { "summarize_table_coverage": "頻度表の全局面を走査し、局面と辺の密度の件数を返す（#350 Coverage Map の局面全体）" },
  "処理": [
    "position_keys の各局面について、合計が min_samples 未満なら sparse_positions を増やす",
    "moves_at の各辺について、件数の和が 1 なら singleton_edges を、assigned が 0 なら self_only_edges を増やす",
    "局面数と辺数を数える"
  ],
  "引数": { "table": "割当データの頻度表", "config": "閾値（min_samples を使う）" },
  "戻り値": { "coverage": "局面と辺の件数。空の表なら全て 0" },
  "補足": ["局面全体の地図の観測部分。未観測の合法手の件数は含まない"]
}
*/
TableCoverage summarize_table_coverage(const FrequencyTable& table, const RarityConfig& config) {
    TableCoverage coverage;
    for (const std::string& position_key : table.position_keys()) {
        ++coverage.positions;
        if (table.position_total(position_key) < config.min_samples) {
            ++coverage.sparse_positions;
        }
        const auto* moves = table.moves_at(position_key);
        if (moves == nullptr) {
            continue;
        }
        for (const auto& [move, count] : *moves) {
            ++coverage.edges;
            if (count.assigned + count.self == 1) {
                ++coverage.singleton_edges;
            }
            if (count.assigned == 0 && count.self > 0) {
                ++coverage.self_only_edges;
            }
        }
    }
    return coverage;
}

/*
{
  "責務": { "legal_move_keys": "局面キーから合法手を Core で列挙し、USI の一覧を返す（#350 Coverage Map の合法手）" },
  "処理": [
    "局面キーに手数 1 を足して SFEN を作り、Position を復元する",
    "generate_legal_moves で合法手を列挙し、move_to_usi で文字列にする"
  ],
  "引数": { "position_key": "局面キー（SFEN の先頭3欄）" },
  "戻り値": { "moves": "合法手の USI 一覧" },
  "エラー": { "std::invalid_argument": "局面キーの SFEN が不正な時（Position::from_sfen の例外をそのまま送る）" },
  "補足": ["終局の局面でも合法手を返す（終局判定は行わない）"]
}
*/
std::vector<std::string> legal_move_keys(std::string_view position_key) {
    // 手数は局面キーに含まれないため、合法手の生成に影響しない値 1 を足す。
    const Position position = Position::from_sfen(std::string(position_key) + " 1");
    std::vector<std::string> moves;
    for (const Move& move : generate_legal_moves(position)) {
        moves.push_back(move_to_usi(move));
    }
    return moves;
}

/*
{
  "責務": { "summarize_full_coverage": "頻度表の全局面を走査し、合法手と未観測の合法手を数える（#350 Coverage Map の全局面）" },
  "処理": [
    "summarize_table_coverage で観測部分を求める",
    "表の各局面について list_legal で合法手を得る",
    "観測された着手のうち合法手に無いものを mismatched_moves に数える",
    "合法手のうち表に無いものを unobserved_legal_moves に数え、is_unplayed_candidate なら unplayed_candidates にも数える"
  ],
  "引数": {
    "table": "割当データの頻度表",
    "config": "閾値",
    "list_legal": "局面キーから合法手の USI 一覧を得る関数"
  },
  "戻り値": { "coverage": "全局面の集計。空の表なら全て 0" },
  "補足": ["表に現れない局面の合法手は数えない"]
}
*/
FullCoverage summarize_full_coverage(const FrequencyTable& table, const RarityConfig& config,
                                     const LegalMoveLister& list_legal) {
    FullCoverage coverage;
    coverage.observed = summarize_table_coverage(table, config);
    for (const std::string& position_key : table.position_keys()) {
        const std::vector<std::string> legal_list = list_legal(position_key);
        const std::set<std::string> legal(legal_list.begin(), legal_list.end());
        coverage.legal_moves += legal.size();

        const auto* moves = table.moves_at(position_key);
        std::set<std::string> observed;
        if (moves != nullptr) {
            for (const auto& entry : *moves) {
                observed.insert(entry.first);
                if (legal.count(entry.first) == 0) {
                    ++coverage.mismatched_moves;
                }
            }
        }
        for (const std::string& move_key : legal) {
            if (observed.count(move_key) == 0) {
                ++coverage.unobserved_legal_moves;
                if (is_unplayed_candidate(table, config, position_key, move_key)) {
                    ++coverage.unplayed_candidates;
                }
            }
        }
    }
    return coverage;
}

} // namespace kadoka::shogi::last_maiden
