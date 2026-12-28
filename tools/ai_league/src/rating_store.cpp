#include "kadoka/league/rating_store.hpp"

#include "kadoka/best/manifest.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::league {
namespace {

// {
//   責務: [保存形式の1レコードが持つ最大field数。v2のG行（11 field）を基準にする]
// }
constexpr std::size_t max_record_fields = 11;

// {
//   責務: [is_participant_id: ParticipantIdがsha256固定表記か検査する]
//   引数: [value: 検査するID]
//   戻り値: [sha256:と小文字hex 64桁の形式ならtrue]
// }
bool is_participant_id(std::string_view value) {
    if (value.size() != 71 || value.substr(0, 7) != "sha256:")
        return false;
    for (const char character : value.substr(7)) {
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

// {
//   責務: [is_token_id: 対局ID・attempt ID・Pool IDが保存形式とhashの両方で安全な文字だけから成るか検査する]
//   引数: [value: 検査するID]
//   戻り値: [1〜128文字のASCII英数字と._:-だけならtrue]
// }
bool is_token_id(std::string_view value) {
    if (value.empty() || value.size() > 128)
        return false;
    for (const char character : value) {
        const bool allowed = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'z') ||
                             (character >= 'A' && character <= 'Z') || character == '.' || character == '_' ||
                             character == ':' || character == '-';
        if (!allowed)
            return false;
    }
    return true;
}

// {
//   責務: [result_name: GameResultを保存形式の名前へ変換する]
//   引数: [result: 変換する対局結果]
//   戻り値: [black_win / draw / white_winのいずれか]
// }
std::string_view result_name(GameResult result) noexcept {
    switch (result) {
    case GameResult::black_win:
        return "black_win";
    case GameResult::draw:
        return "draw";
    case GameResult::white_win:
        return "white_win";
    }
    return "invalid";
}

// {
//   責務: [parse_result: 保存形式の結果名をGameResultへ変換する]
//   引数: [value: 保存形式の結果名]
//   戻り値: [復元した結果]
// }
GameResult parse_result(std::string_view value) {
    if (value == "black_win")
        return GameResult::black_win;
    if (value == "draw")
        return GameResult::draw;
    if (value == "white_win")
        return GameResult::white_win;
    throw std::runtime_error("unknown rating result");
}

// {
//   責務: [legacy_match_id: v1履歴の連番から移行用の対局IDを決める（#546）]
//   引数: [sequence: v1履歴の連番]
//   戻り値: [legacy-v1-連番の形式の対局ID]
//   補足: [v1の各行は連番で一意なので、移行後も対局IDの重複は起きない]
// }
std::string legacy_match_id(std::uint64_t sequence) {
    return "legacy-v1-" + std::to_string(sequence);
}

// {
//   責務: [split_fields: 1行をtab区切りfieldへ分割し、上限を超える行を拒否する]
//   引数: [line: 分割する行]
//   戻り値: [空fieldを保持したfield一覧]
//   例外: [std::runtime_error: field数が上限を超える]
// }
std::vector<std::string_view> split_fields(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t separator = line.find('\t', start);
        if (separator == std::string_view::npos) {
            fields.push_back(line.substr(start));
            return fields;
        }
        if (fields.size() + 1 >= max_record_fields)
            throw std::runtime_error("too many rating fields");
        fields.push_back(line.substr(start, separator - start));
        start = separator + 1;
    }
}

// {
//   責務: [parse_unsigned: 数字field全体をuint64_tとして厳密に読み取る]
//   引数: [value: 読み取るfield]
//   戻り値: [読み取った整数]
// }
std::uint64_t parse_unsigned(std::string_view value) {
    std::uint64_t result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::runtime_error("invalid unsigned rating field");
    return result;
}

// {
//   責務: [parse_double: 数値field全体を有限doubleとして厳密に読み取る]
//   引数: [value: 読み取るfield]
//   戻り値: [読み取った有限double]
// }
double parse_double(std::string_view value) {
    double result = 0.0;
    const auto [end, error] =
        std::from_chars(value.data(), value.data() + value.size(), result, std::chars_format::general);
    if (error != std::errc{} || end != value.data() + value.size() || !std::isfinite(result))
        throw std::runtime_error("invalid finite rating field");
    return result;
}

// {
//   責務: [ratings_match: 異なる標準数学ライブラリ間の丸め差を許容して履歴値を照合する]
//   引数: [left: 再計算値] [right: 保存値]
//   戻り値: [相対誤差が1e-12以内ならtrue]
// }
bool ratings_match(double left, double right) {
    const double scale = std::max({1.0, std::abs(left), std::abs(right)});
    return std::abs(left - right) <= scale * 1e-12;
}

// {
//   責務: [format_double: doubleをround-trip可能な最短形式へ変換する]
//   引数: [value: 変換するrating値]
//   戻り値: [locale非依存の10進表記]
// }
std::string format_double(double value) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                            std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (error != std::errc{})
        throw std::runtime_error("could not format rating value");
    return {buffer.data(), end};
}

// {
//   責務: [append_field: tab区切りrecordの文字列fieldを追加する]
//   引数: [output: 書き込み先] [value: 追加する文字列]
// }
void append_field(std::string& output, std::string_view value) {
    output.append(value);
    output.push_back('\t');
}

// {
//   責務: [append_field: tab区切りrecordの整数fieldを追加する]
//   引数: [output: 書き込み先] [value: 追加する整数]
// }
void append_field(std::string& output, std::uint64_t value) {
    append_field(output, std::to_string(value));
}

// {
//   責務: [append_field: tab区切りrecordのdouble fieldを追加する]
//   引数: [output: 書き込み先] [value: 追加する数値]
// }
void append_field(std::string& output, double value) {
    append_field(output, format_double(value));
}

// {
//   責務: [glicko_update: Glicko-1の単局更新からratingとRDを計算する]
//   引数: [current: 更新する参加者snapshot] [opponent: 相手snapshot] [score: 0 / 0.5 / 1の結果]
//   戻り値: [更新後のratingとuncertainty]
// }
std::pair<double, double> glicko_update(const RatingSnapshot& current, const RatingSnapshot& opponent, double score) {
    constexpr double scale = 173.7178;
    constexpr double minimum_uncertainty = 30.0;
    constexpr double pi = 3.14159265358979323846;

    const double mu = (current.rating - 1500.0) / scale;
    const double opponent_mu = (opponent.rating - 1500.0) / scale;
    const double phi = current.uncertainty / scale;
    const double opponent_phi = opponent.uncertainty / scale;
    const double g = 1.0 / std::sqrt(1.0 + 3.0 * opponent_phi * opponent_phi / (pi * pi));
    const double exponent = -g * (mu - opponent_mu);
    const double expected =
        exponent >= 0.0 ? std::exp(-exponent) / (1.0 + std::exp(-exponent)) : 1.0 / (1.0 + std::exp(exponent));
    const double information = g * g * expected * (1.0 - expected);
    const double phi_squared = 1.0 / (1.0 / (phi * phi) + information);
    const double next_phi = std::sqrt(phi_squared);
    const double next_mu = mu + phi_squared * g * (score - expected);
    const double next_rating = 1500.0 + scale * next_mu;
    const double next_uncertainty = std::max(minimum_uncertainty, scale * next_phi);
    if (!std::isfinite(next_rating) || !std::isfinite(next_uncertainty))
        throw std::overflow_error("rating update produced a non-finite value");
    return {next_rating, next_uncertainty};
}

} // namespace

// {
//   責務: [rating_pool_id: 対局条件からrating PoolのIDを再現可能に計算する]
//   引数: [conditions: Poolを区別する対局条件]
//   戻り値: [sha256:接頭辞付きの小文字hex 64桁]
//   例外: [std::invalid_argument: 空の条件がある、または不正なUTF-8を含む]
// }
std::string rating_pool_id(const RatingPoolConditions& conditions) {
    if (conditions.rules_id.empty() || conditions.time_control_config_hash.empty() ||
        conditions.resource_config_hash.empty() || conditions.opening_config_hash.empty())
        throw std::invalid_argument("rating pool conditions must not be empty");
    return best::compute_config_hash({{"rules_id", conditions.rules_id},
                                      {"time_control_config_hash", conditions.time_control_config_hash},
                                      {"resource_config_hash", conditions.resource_config_hash},
                                      {"opening_config_hash", conditions.opening_config_hash}});
}

// {
//   責務: [game_result_hash: 対局ID・attempt ID・Pool ID・先後手・結果から確定結果のSHA-256 hashを計算する]
//   引数: [outcome: hashの対象となる確定結果]
//   戻り値: [sha256:接頭辞付きの小文字hex 64桁]
//   例外: [std::invalid_argument: 各種IDが不正な場合]
// }
std::string game_result_hash(const GameOutcome& outcome) {
    if (!is_token_id(outcome.match_id))
        throw std::invalid_argument("match ID must be 1-128 ASCII characters from A-Z a-z 0-9 . _ : -");
    if (!is_token_id(outcome.attempt_id) || !is_token_id(outcome.pool_id))
        throw std::invalid_argument("attempt ID and pool ID must be 1-128 ASCII characters from A-Z a-z 0-9 . _ : -");
    if (!is_participant_id(outcome.black.value) || !is_participant_id(outcome.white.value))
        throw std::invalid_argument("participant ID must be a lowercase SHA-256 identifier");
    return best::compute_config_hash({{"match_id", outcome.match_id},
                                      {"attempt_id", outcome.attempt_id},
                                      {"pool_id", outcome.pool_id},
                                      {"black", outcome.black.value},
                                      {"white", outcome.white.value},
                                      {"result", std::string(result_name(outcome.result))}});
}

// {
//   責務: [RatingStore: Registry内の全参加者を初期ratingで登録する]
//   引数: [registry: rating対象のParticipantRegistry] [pool_id: このStoreが扱うPool ID]
//   例外: [std::invalid_argument: IDが不正]
// }
RatingStore::RatingStore(const best::ParticipantRegistry& registry, std::string pool_id)
    : RatingStore(
          [&registry] {
              std::vector<best::ParticipantId> ids;
              ids.reserve(registry.participants().size());
              for (const auto& [id, participant] : registry.participants()) {
                  (void)id;
                  ids.push_back(participant.id);
              }
              return ids;
          }(),
          std::move(pool_id)) {}

// {
//   責務: [RatingStore: ID一覧から初期ratingを構成する]
//   引数: [participants: rating対象の一意なParticipantId一覧] [pool_id: このStoreが扱うPool ID]
//   例外: [std::invalid_argument: IDが不正または重複]
// }
RatingStore::RatingStore(const std::vector<best::ParticipantId>& participants, std::string pool_id)
    : pool_id_(std::move(pool_id)) {
    if (!is_token_id(pool_id_))
        throw std::invalid_argument("pool ID must be 1-128 ASCII characters from A-Z a-z 0-9 . _ : -");
    for (const best::ParticipantId& participant : participants) {
        if (!is_participant_id(participant.value))
            throw std::invalid_argument("participant ID must be a lowercase SHA-256 identifier");
        const auto [entry, inserted] =
            participants_.emplace(participant.value, RatingSnapshot{participant, 1500.0, 350.0, 0});
        (void)entry;
        if (!inserted)
            throw std::invalid_argument("duplicate participant ID in rating store");
    }
}

// {
//   責務: [pool_id: このStoreが扱うPool IDを参照する]
//   戻り値: [Pool ID]
// }
const std::string& RatingStore::pool_id() const noexcept {
    return pool_id_;
}

// {
//   責務: [find: ParticipantIdから最新rating snapshotを検索する]
//   引数: [participant: 検索する個体ID]
//   戻り値: [登録済みsnapshot、または未登録ならnullptr]
// }
const RatingSnapshot* RatingStore::find(const best::ParticipantId& participant) const noexcept {
    const auto found = participants_.find(participant.value);
    return found == participants_.end() ? nullptr : &found->second;
}

// {
//   責務: [participants: 登録済みratingを安定ID順で参照する]
//   戻り値: [ParticipantIdをkeyにしたrating map]
// }
const std::map<std::string, RatingSnapshot>& RatingStore::participants() const noexcept {
    return participants_;
}

// {
//   責務: [history: 対局IDのcommit順に追加されたrating更新履歴を参照する]
//   戻り値: [追記専用のrating履歴一覧]
// }
const std::vector<RatingHistoryEntry>& RatingStore::history() const noexcept {
    return history_;
}

// {
//   責務: [record_result: 1局を対局IDで冪等にcommitし、新規なら両者のGlicko rating/RDを更新する]
//   引数: [outcome: 対局ID・attempt ID・Pool ID・先後手・確定結果]
//   戻り値: [applied: 新規に反映した / duplicate: 同一結果が既にcommit済みで無視した]
//   例外: [std::invalid_argument: 不正な入力、Poolの不一致、または同じ対局IDで内容が異なる競合]
//   副作用: [applied の時だけ履歴と対局IDの索引を追加する。例外時は状態を変えない]
// }
CommitStatus RatingStore::record_result(const GameOutcome& outcome) {
    if (!is_token_id(outcome.match_id))
        throw std::invalid_argument("match ID must be 1-128 ASCII characters from A-Z a-z 0-9 . _ : -");
    const auto black_entry = participants_.find(outcome.black.value);
    const auto white_entry = participants_.find(outcome.white.value);
    if (black_entry == participants_.end() || white_entry == participants_.end())
        throw std::invalid_argument("rating result references an unknown participant");
    if (outcome.black.value == outcome.white.value)
        throw std::invalid_argument("a participant cannot play against itself");
    if (result_name(outcome.result) == "invalid")
        throw std::invalid_argument("rating result is invalid");
    if (outcome.pool_id != pool_id_)
        throw std::invalid_argument("rating result belongs to a different rating pool");

    // 同じ対局IDは一度だけ適用する。結果が同じなら再送として無視し、違えば競合として拒否する
    const std::string hash = game_result_hash(outcome);
    if (const auto committed = committed_results_.find(outcome.match_id); committed != committed_results_.end()) {
        if (committed->second == hash)
            return CommitStatus::duplicate;
        throw std::invalid_argument("match ID already has a different committed result");
    }

    if (black_entry->second.games == std::numeric_limits<std::uint64_t>::max() ||
        white_entry->second.games == std::numeric_limits<std::uint64_t>::max() ||
        (!history_.empty() && history_.back().sequence == std::numeric_limits<std::uint64_t>::max()))
        throw std::overflow_error("rating game count or history sequence overflow");

    const double black_score =
        outcome.result == GameResult::black_win ? 1.0 : (outcome.result == GameResult::draw ? 0.5 : 0.0);
    const double white_score = 1.0 - black_score;
    const auto [black_rating, black_uncertainty] = glicko_update(black_entry->second, white_entry->second, black_score);
    const auto [white_rating, white_uncertainty] = glicko_update(white_entry->second, black_entry->second, white_score);
    const std::uint64_t sequence = history_.empty() ? 1 : history_.back().sequence + 1;
    history_.push_back({sequence, outcome.match_id, outcome.attempt_id, hash, outcome.black, outcome.white,
                        outcome.result, black_rating, black_uncertainty, white_rating, white_uncertainty});
    committed_results_.emplace(outcome.match_id, hash);
    black_entry->second.rating = black_rating;
    black_entry->second.uncertainty = black_uncertainty;
    ++black_entry->second.games;
    white_entry->second.rating = white_rating;
    white_entry->second.uncertainty = white_uncertainty;
    ++white_entry->second.games;
    return CommitStatus::applied;
}

// {
//   責務: [record_results: 並列に完了した結果の集合を対局ID順に決定的な順序で一括commitする]
//   引数: [outcomes: 到着順が不定な確定結果の一覧]
//   戻り値: [新規に反映された対局数（重複は除く）]
//   例外: [std::invalid_argument: 1件でも不正または競合があれば全体を拒否する]
//   処理: [1: 対局IDで安定ソートする 2: 複製を作って順に適用する 3: 全件成功時だけ差し替える]
// }
std::size_t RatingStore::record_results(std::vector<GameOutcome> outcomes) {
    // 到着順に依らず、対局IDの順に適用する。Glicko更新は順序依存のため、この規則で結果を決定させる
    std::stable_sort(outcomes.begin(), outcomes.end(),
                     [](const GameOutcome& left, const GameOutcome& right) { return left.match_id < right.match_id; });
    RatingStore next = *this;
    std::size_t applied = 0;
    for (const GameOutcome& outcome : outcomes) {
        if (next.record_result(outcome) == CommitStatus::applied)
            ++applied;
    }
    *this = std::move(next);
    return applied;
}

// {
//   責務: [serialize_rating_store: snapshotと再生可能な対局履歴をversion付き形式へ変換する]
//   引数: [store: 保存するRatingStore]
//   戻り値: [UTF-8のkadoka.rating_store.v2文書]
// }
std::string serialize_rating_store(const RatingStore& store) {
    std::string output = "kadoka.rating_store.v2\nC\t" + store.pool_id() + "\n";
    for (const auto& [id, snapshot] : store.participants()) {
        (void)snapshot;
        output += "P\t" + id + "\n";
    }
    for (const RatingHistoryEntry& entry : store.history()) {
        output += "G\t";
        append_field(output, entry.sequence);
        append_field(output, entry.match_id);
        append_field(output, entry.attempt_id);
        append_field(output, entry.black.value);
        append_field(output, entry.white.value);
        append_field(output, result_name(entry.result));
        append_field(output, entry.black_rating_after);
        append_field(output, entry.black_uncertainty_after);
        append_field(output, entry.white_rating_after);
        output += format_double(entry.white_uncertainty_after);
        output.push_back('\n');
    }
    return output;
}

// {
//   責務: [deserialize_rating_store: participant一覧と結果履歴からratingを再計算して復元する]
//   引数: [serialized: 読み込むrating文書（v2、またはv1からの移行読み込み）]
//     [legacy_pool_id: 条件を持たないv1文書に割り当てるPool ID。v2では使わない]
//   戻り値: [復元したRatingStore]
//   例外: [std::runtime_error: 保存形式または保存内容が不正（重複する対局IDを含む）]
// }
RatingStore deserialize_rating_store(std::string_view serialized, std::string_view legacy_pool_id) {
    constexpr std::string_view header_v1 = "kadoka.rating_store.v1\n";
    constexpr std::string_view header_v2 = "kadoka.rating_store.v2\n";
    // v1は対局IDを持たない旧形式。連番から移行用IDを付けて同じ再計算に通す（#546）
    bool legacy = false;
    std::string_view remaining;
    if (serialized.starts_with(header_v2)) {
        remaining = serialized.substr(header_v2.size());
    } else if (serialized.starts_with(header_v1)) {
        legacy = true;
        remaining = serialized.substr(header_v1.size());
    } else {
        throw std::runtime_error("unsupported rating store format");
    }
    // v1のG行は9 field、v2のG行は対局IDとattempt IDを足した11 fieldである
    const std::size_t game_field_count = legacy ? 9 : 11;

    std::vector<best::ParticipantId> ids;
    // v2はP行より前のC行でPool IDを1回だけ指定する。v1は呼び出し側の指定を使う
    std::string pool_id = legacy ? std::string(legacy_pool_id) : std::string();
    bool reading_games = false;
    std::size_t games_offset = serialized.size();
    while (!remaining.empty()) {
        const std::size_t newline = remaining.find('\n');
        if (newline == std::string_view::npos)
            throw std::runtime_error("rating record must end with a newline");
        std::string_view line = remaining.substr(0, newline);
        remaining.remove_prefix(newline + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (line.empty())
            throw std::runtime_error("rating record must not be empty");
        const auto fields = split_fields(line);
        if (fields[0] == "C") {
            if (legacy || !pool_id.empty() || !ids.empty() || reading_games || fields.size() != 2 || fields[1].empty())
                throw std::runtime_error("invalid rating pool record");
            pool_id = fields[1];
        } else if (fields[0] == "P") {
            if (reading_games || fields.size() != 2 || !is_participant_id(fields[1]))
                throw std::runtime_error("invalid participant rating record");
            ids.push_back({std::string(fields[1])});
        } else if (fields[0] == "G") {
            reading_games = true;
            if (fields.size() != game_field_count)
                throw std::runtime_error("rating game record has an unexpected number of fields");
            if (games_offset == serialized.size())
                games_offset = static_cast<std::size_t>(line.data() - serialized.data());
        } else {
            throw std::runtime_error("unknown rating record type");
        }
    }

    if (pool_id.empty() && !legacy)
        throw std::runtime_error("rating pool record is missing");
    RatingStore result = [&ids, &pool_id] {
        try {
            return RatingStore(ids, pool_id);
        } catch (const std::invalid_argument& error) {
            throw std::runtime_error(std::string("invalid rating store: ") + error.what());
        }
    }();
    // v2は fields[2] が対局ID、fields[3] がattempt ID。v1は両方が無いので後続の位置が2つずれる
    const std::size_t shift = legacy ? 0 : 2;
    remaining = serialized.substr(games_offset);
    while (!remaining.empty()) {
        const std::size_t newline = remaining.find('\n');
        std::string_view line = remaining.substr(0, newline);
        remaining.remove_prefix(newline + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        const auto fields = split_fields(line);
        const std::uint64_t sequence = parse_unsigned(fields[1]);
        const GameResult game_result = parse_result(fields[4 + shift]);
        if (sequence != result.history().size() + 1)
            throw std::runtime_error("rating history sequence is not contiguous");
        const std::string match_id = legacy ? legacy_match_id(sequence) : std::string(fields[2]);
        const std::string attempt_id(legacy ? legacy_attempt_id : fields[3]);
        GameOutcome outcome{
            match_id,   attempt_id, pool_id, {std::string(fields[2 + shift])}, {std::string(fields[3 + shift])},
            game_result};
        try {
            if (result.record_result(outcome) != CommitStatus::applied)
                throw std::runtime_error("duplicate match ID in stored rating history");
        } catch (const std::invalid_argument& error) {
            throw std::runtime_error(std::string("invalid rating game: ") + error.what());
        }
        const RatingHistoryEntry& actual = result.history().back();
        if (!ratings_match(actual.black_rating_after, parse_double(fields[5 + shift])) ||
            !ratings_match(actual.black_uncertainty_after, parse_double(fields[6 + shift])) ||
            !ratings_match(actual.white_rating_after, parse_double(fields[7 + shift])) ||
            !ratings_match(actual.white_uncertainty_after, parse_double(fields[8 + shift])))
            throw std::runtime_error("stored rating history does not match replayed result");
    }
    return result;
}

} // namespace kadoka::league
