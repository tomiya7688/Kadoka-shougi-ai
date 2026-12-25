#include "kadoka/rinne_library/rinne_library.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::rinne_library {
namespace {

/* {"責務": "kFieldSep・kCandidateSep: entry の保存で項目と候補を区切る制御文字（指し手や局面キーには含まれない）", "補足": "タブと改行は保存の行区切りに使うため、entry の中では使わない"} */
constexpr char kFieldSep = '\x1f';
constexpr char kCandidateSep = '\x1e';
constexpr const char* kHeader = "rinne_library\tv1";

/* {"責務": "require: 条件が偽なら不正な入力として例外にする", "引数": {"condition": "満たすべき条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽ならinvalid_argument"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {"責務": "is_unit: 値が0以上1以下の有限値かを調べる", "引数": {"value": "調べる値"}, "戻り値": {"ok": "範囲内なら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_unit(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {"責務": "is_safe_token: 文字列が保存と照合に使える識別子か（空でなく、制御文字・空白・カンマを含まない）を調べる", "引数": {"token": "調べる文字列"}, "戻り値": {"ok": "使えるなら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_safe_token(const std::string& token) {
    if (token.empty())
        return false;
    for (const unsigned char c : token) {
        if (c < 0x20 || c == 0x7f || c == ' ' || c == ',')
            return false;
    }
    return true;
}

/* {"責務": "identity_of: 資料の識別子（局面キー・特徴量版・ルール版）を作る", "引数": {"entry": "資料"}, "戻り値": {"id": "識別子"}, "副作用": "なし", "エラー": "なし"} */
std::tuple<std::string, std::string, std::string> identity_of(const LibraryEntry& entry) {
    return {entry.position_key, entry.feature_schema, entry.ruleset};
}

/* {"責務": "normalize_entry: 候補を評価値の降順（同点は手の文字列順）に並べ、top-K に絞って順位と best_move と value を設定する", "処理": ["1: 評価値が有限かを確かめる", "2: 並べ替える", "3: top-K に切り詰める", "4: 順位を1から振り直す", "5: best_move と value を先頭候補から設定する"], "引数": {"entry": "資料", "top_k": "候補の上限"}, "戻り値": {"normalized": "整えた資料"}, "副作用": "なし", "エラー": "候補が空または評価値が非有限なら invalid_argument"} */
LibraryEntry normalize_entry(LibraryEntry entry, const std::size_t top_k) {
    require(!entry.candidates.empty(), "candidates が空です");
    for (const CandidateEvidence& candidate : entry.candidates)
        require(std::isfinite(candidate.score), "候補の評価値が有限ではありません");
    std::stable_sort(entry.candidates.begin(), entry.candidates.end(),
                     [](const CandidateEvidence& a, const CandidateEvidence& b) {
                         if (a.score != b.score)
                             return a.score > b.score;
                         return a.move < b.move;
                     });
    if (entry.candidates.size() > top_k)
        entry.candidates.resize(top_k);
    for (std::size_t i = 0; i < entry.candidates.size(); ++i)
        entry.candidates[i].rank = static_cast<int>(i + 1);
    entry.best_move = entry.candidates.front().move;
    entry.value = entry.candidates.front().score;
    return entry;
}

/* {"責務": "format_double: 実数を往復して同じ値に戻る十進表記にする", "引数": {"value": "変換する値"}, "戻り値": {"text": "表記"}, "副作用": "なし", "エラー": "なし"} */
std::string format_double(const double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", value);
    return buffer;
}

/* {"責務": "join: 文字列の列を区切り文字で連結する", "引数": {"parts": "文字列の列", "sep": "区切り文字"}, "戻り値": {"text": "連結した文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string join(const std::vector<std::string>& parts, const char sep) {
    std::string text;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0)
            text += sep;
        text += parts[i];
    }
    return text;
}

/* {"責務": "split: 区切り文字で文字列を分ける（空の項目も残す）", "引数": {"text": "分ける文字列", "sep": "区切り文字"}, "戻り値": {"parts": "分けた項目"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::string> split(const std::string& text, const char sep) {
    std::vector<std::string> parts;
    std::string current;
    for (const char c : text) {
        if (c == sep) {
            parts.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    parts.push_back(current);
    return parts;
}

/* {"責務": "parse_double: 有限の実数の表記を読む", "引数": {"text": "表記"}, "戻り値": {"value": "読んだ値"}, "副作用": "なし", "エラー": "形式が不正または非有限なら invalid_argument"} */
double parse_double(const std::string& text) {
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    require(!text.empty() && end == text.c_str() + text.size() && std::isfinite(value), "実数の表記が不正です");
    return value;
}

/* {"責務": "parse_integer: 符号付きの整数の表記を読む", "引数": {"text": "表記"}, "戻り値": {"value": "読んだ値"}, "副作用": "なし", "エラー": "形式が不正なら invalid_argument"} */
long long parse_integer(const std::string& text) {
    const std::size_t digits_start = (!text.empty() && text[0] == '-') ? 1 : 0;
    require(text.size() > digits_start, "整数の表記が不正です");
    for (std::size_t i = digits_start; i < text.size(); ++i)
        require(text[i] >= '0' && text[i] <= '9', "整数の表記が不正です");
    return std::strtoll(text.c_str(), nullptr, 10);
}

/* {"責務": "parse_unsigned: 0以上の整数の表記を読む", "引数": {"text": "表記"}, "戻り値": {"value": "読んだ値"}, "副作用": "なし", "エラー": "形式が不正なら invalid_argument"} */
std::uint64_t parse_unsigned(const std::string& text) {
    require(!text.empty(), "整数の表記が空です");
    for (const char c : text)
        require(c >= '0' && c <= '9', "整数の表記が不正です");
    return std::strtoull(text.c_str(), nullptr, 10);
}

/* {"責務": "parse_flag: 0か1の真偽値の表記を読む", "引数": {"text": "表記"}, "戻り値": {"value": "真偽値"}, "副作用": "なし", "エラー": "0と1以外なら invalid_argument"} */
bool parse_flag(const std::string& text) {
    require(text == "0" || text == "1", "真偽値の表記が不正です");
    return text == "1";
}

/* {"責務": "serialize_candidate: 候補証拠を1つの文字列へ変換する（項目はカンマ区切り、PVは空白区切り、無い境界は -）", "引数": {"candidate": "候補証拠"}, "戻り値": {"text": "表記"}, "副作用": "なし", "エラー": "なし"} */
std::string serialize_candidate(const CandidateEvidence& candidate) {
    std::string pv_text;
    for (std::size_t i = 0; i < candidate.pv.size(); ++i) {
        if (i > 0)
            pv_text += ' ';
        pv_text += candidate.pv[i];
    }
    const std::vector<std::string> fields = {
        candidate.move,
        format_double(candidate.score),
        std::to_string(candidate.rank),
        std::to_string(candidate.depth),
        std::to_string(candidate.nodes),
        format_double(candidate.confidence),
        candidate.lower_bound ? format_double(*candidate.lower_bound) : "-",
        candidate.upper_bound ? format_double(*candidate.upper_bound) : "-",
        candidate.terminal ? "1" : "0",
        candidate.tactical ? "1" : "0",
        pv_text,
    };
    return join(fields, ',');
}

/* {"責務": "parse_candidate: 候補証拠の表記を読み、形式を確かめる", "引数": {"text": "表記"}, "戻り値": {"candidate": "候補証拠"}, "副作用": "なし", "エラー": "項目数や値が不正なら invalid_argument"} */
CandidateEvidence parse_candidate(const std::string& text) {
    const std::vector<std::string> fields = split(text, ',');
    require(fields.size() == 11, "候補の項目数が不正です");
    CandidateEvidence candidate;
    candidate.move = fields[0];
    candidate.score = parse_double(fields[1]);
    candidate.rank = static_cast<int>(parse_integer(fields[2]));
    candidate.depth = static_cast<int>(parse_integer(fields[3]));
    candidate.nodes = parse_unsigned(fields[4]);
    candidate.confidence = parse_double(fields[5]);
    if (fields[6] != "-")
        candidate.lower_bound = parse_double(fields[6]);
    if (fields[7] != "-")
        candidate.upper_bound = parse_double(fields[7]);
    candidate.terminal = parse_flag(fields[8]);
    candidate.tactical = parse_flag(fields[9]);
    if (!fields[10].empty())
        candidate.pv = split(fields[10], ' ');
    return candidate;
}

/* {"責務": "fnv1a64: 文字列の FNV-1a 64bit hash を求める", "引数": {"text": "対象の文字列"}, "戻り値": {"hash": "hash値"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

/* {"責務": "is_valid_resolution: revision の解決の種類が既知か調べる", "引数": {"resolution": "解決の種類"}, "戻り値": {"ok": "既知なら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_valid_resolution(const std::string& resolution) {
    return resolution == "replaced_by_deeper" || resolution == "kept_existing_deeper";
}

} // namespace

std::string shelf_name(const Shelf shelf) {
    switch (shelf) {
    case Shelf::kVerified:
        return "verified";
    case Shelf::kStrong:
        return "strong";
    case Shelf::kWorkingNotes:
        return "working_notes";
    }
    return "unknown";
}

void validate_entry(const LibraryEntry& entry) {
    require(entry.schema_version == kSchemaVersion, "schema_version が対応外です");
    require(is_safe_token(entry.position_key), "position_key が空または区切り文字を含みます");
    require(is_safe_token(entry.feature_schema), "feature_schema が空または区切り文字を含みます");
    require(is_safe_token(entry.ruleset), "ruleset が空または区切り文字を含みます");
    require(is_safe_token(entry.evaluator), "evaluator が空または区切り文字を含みます");
    require(is_safe_token(entry.search_config_hash), "search_config_hash が空または区切り文字を含みます");
    require(!entry.candidates.empty(), "candidates が空です");
    require(entry.depth >= 0, "depth が負です");
    require(is_unit(entry.confidence), "confidence は0以上1以下の有限値である必要があります");
    require(std::isfinite(entry.value), "value が有限ではありません");

    require(entry.best_move == entry.candidates.front().move, "best_move が先頭候補と一致しません");
    require(entry.value == entry.candidates.front().score, "value が先頭候補と一致しません");

    std::set<std::string> moves;
    for (std::size_t i = 0; i < entry.candidates.size(); ++i) {
        const CandidateEvidence& candidate = entry.candidates[i];
        require(is_safe_token(candidate.move), "候補の手が空または区切り文字を含みます");
        require(moves.insert(candidate.move).second, "候補の手が重複しています");
        require(candidate.rank == static_cast<int>(i + 1), "候補の順位が1始まりの連番ではありません");
        require(std::isfinite(candidate.score), "候補の評価値が有限ではありません");
        require(candidate.depth >= 0, "候補の depth が負です");
        require(is_unit(candidate.confidence), "候補の confidence は0以上1以下の有限値である必要があります");
        if (candidate.lower_bound)
            require(std::isfinite(*candidate.lower_bound), "lower_bound が有限ではありません");
        if (candidate.upper_bound)
            require(std::isfinite(*candidate.upper_bound), "upper_bound が有限ではありません");
        if (candidate.lower_bound && candidate.upper_bound)
            require(*candidate.lower_bound <= *candidate.upper_bound, "lower_bound が upper_bound を超えています");
        for (const std::string& move : candidate.pv)
            require(is_safe_token(move), "PV の手が空または区切り文字を含みます");
    }
}

std::string serialize_entry(const LibraryEntry& entry) {
    std::vector<std::string> candidates;
    candidates.reserve(entry.candidates.size());
    for (const CandidateEvidence& candidate : entry.candidates)
        candidates.push_back(serialize_candidate(candidate));
    const std::vector<std::string> fields = {
        std::to_string(entry.schema_version),
        entry.position_key,
        entry.feature_schema,
        entry.ruleset,
        entry.best_move,
        format_double(entry.value),
        std::to_string(entry.depth),
        std::to_string(entry.nodes),
        format_double(entry.confidence),
        format_double(entry.quality_score),
        entry.evaluator,
        entry.search_config_hash,
        std::to_string(entry.created_at),
        entry.proven ? "1" : "0",
        join(candidates, kCandidateSep),
    };
    return join(fields, kFieldSep);
}

LibraryEntry parse_entry(const std::string& text) {
    const std::vector<std::string> fields = split(text, kFieldSep);
    require(fields.size() == 15, "entry の項目数が不正です");
    LibraryEntry entry;
    entry.schema_version = static_cast<int>(parse_integer(fields[0]));
    entry.position_key = fields[1];
    entry.feature_schema = fields[2];
    entry.ruleset = fields[3];
    entry.best_move = fields[4];
    entry.value = parse_double(fields[5]);
    entry.depth = static_cast<int>(parse_integer(fields[6]));
    entry.nodes = parse_unsigned(fields[7]);
    entry.confidence = parse_double(fields[8]);
    entry.quality_score = parse_double(fields[9]);
    entry.evaluator = fields[10];
    entry.search_config_hash = fields[11];
    entry.created_at = parse_unsigned(fields[12]);
    entry.proven = parse_flag(fields[13]);
    for (const std::string& candidate_text : split(fields[14], kCandidateSep))
        entry.candidates.push_back(parse_candidate(candidate_text));
    validate_entry(entry);
    return entry;
}

QualityJudge::QualityJudge(QualityPolicy policy) : policy_(policy) {
    const QualityWeights& w = policy_.weights;
    for (const double weight : {w.confidence, w.search_strength, w.novelty, w.decision_importance, w.reuse_potential,
                                w.contradiction_risk, w.storage_cost})
        require(std::isfinite(weight) && weight >= 0.0, "品質の重みは0以上の有限値である必要があります");
    require(is_unit(policy_.accept_threshold), "accept_threshold は0以上1以下である必要があります");
    require(is_unit(policy_.strong_threshold), "strong_threshold は0以上1以下である必要があります");
    require(policy_.accept_threshold <= policy_.strong_threshold,
            "accept_threshold が strong_threshold を超えています");
}

double QualityJudge::score(const QualityFactors& f) const {
    for (const double factor : {f.confidence, f.search_strength, f.novelty, f.decision_importance, f.reuse_potential,
                                f.contradiction_risk, f.storage_cost})
        require(is_unit(factor), "品質の要素は0以上1以下の有限値である必要があります");
    const QualityWeights& w = policy_.weights;
    const double positive = w.confidence * f.confidence + w.search_strength * f.search_strength +
                            w.novelty * f.novelty + w.decision_importance * f.decision_importance +
                            w.reuse_potential * f.reuse_potential;
    const double penalty = w.contradiction_risk * f.contradiction_risk + w.storage_cost * f.storage_cost;
    return positive - penalty;
}

std::optional<Shelf> QualityJudge::shelf(const double score, const bool proven) const {
    if (!std::isfinite(score) || score < policy_.accept_threshold)
        return std::nullopt;
    if (proven)
        return Shelf::kVerified;
    if (score >= policy_.strong_threshold)
        return Shelf::kStrong;
    return Shelf::kWorkingNotes;
}

const QualityPolicy& QualityJudge::policy() const {
    return policy_;
}

LibraryStore::LibraryStore(QualityPolicy policy, const std::size_t top_k) : judge_(policy), top_k_(top_k) {
    require(top_k_ >= 1, "top_k は1以上である必要があります");
}

PutResult LibraryStore::put(LibraryEntry entry, const JudgeFactors& factors) {
    require(is_unit(factors.decision_importance), "decision_importance は0以上1以下の有限値である必要があります");
    require(is_unit(factors.reuse_potential), "reuse_potential は0以上1以下の有限値である必要があります");
    require(is_unit(factors.storage_cost), "storage_cost は0以上1以下の有限値である必要があります");

    entry = normalize_entry(std::move(entry), top_k_);
    validate_entry(entry);

    const auto id = identity_of(entry);
    const auto found = active_.find(id);
    const bool exists = found != active_.end();

    double novelty = 1.0;
    double contradiction_risk = 0.0;
    bool duplicate = false;
    bool contradicts = false;
    double disagreement = 0.0;
    if (exists) {
        const LibraryEntry& old = found->second.entry;
        disagreement = std::fabs(old.value - entry.value);
        if (old.best_move == entry.best_move && disagreement <= kValueTolerance) {
            duplicate = true;
            novelty = 0.0;
        } else {
            contradicts = true;
            novelty = kNoveltyOfContradiction;
            contradiction_risk = kContradictionRisk;
        }
    }

    if (contradicts && entry.depth <= found->second.entry.depth) {
        KnowledgeRevision revision{found->second.entry, entry, disagreement, "kept_existing_deeper"};
        revisions_.push_back(std::move(revision));
        return PutResult{false, std::nullopt, true, "kept_existing_deeper"};
    }

    QualityFactors quality;
    quality.confidence = entry.confidence;
    quality.search_strength = std::min(1.0, static_cast<double>(entry.depth) / static_cast<double>(kReferenceDepth));
    quality.novelty = novelty;
    quality.decision_importance = factors.decision_importance;
    quality.reuse_potential = factors.reuse_potential;
    quality.contradiction_risk = contradiction_risk;
    quality.storage_cost = factors.storage_cost;
    entry.quality_score = judge_.score(quality);

    const std::optional<Shelf> shelf = judge_.shelf(entry.quality_score, entry.proven);
    if (!shelf)
        return PutResult{false, std::nullopt, false, "quality_below_threshold"};

    if (!exists) {
        active_.emplace(id, StoredEntry{entry, *shelf});
        return PutResult{true, shelf, false, "accepted"};
    }
    if (contradicts) {
        KnowledgeRevision revision{found->second.entry, entry, disagreement, "replaced_by_deeper"};
        revisions_.push_back(std::move(revision));
        active_[id] = StoredEntry{entry, *shelf};
        return PutResult{true, shelf, true, "replaced_by_deeper"};
    }
    if (duplicate && entry.quality_score > found->second.entry.quality_score) {
        active_[id] = StoredEntry{entry, *shelf};
        return PutResult{true, shelf, false, "replaced_by_higher_quality"};
    }
    return PutResult{false, std::nullopt, false, "duplicate_kept"};
}

std::optional<StoredEntry> LibraryStore::find_exact(const std::string& position_key, const std::string& feature_schema,
                                                    const std::string& ruleset) const {
    const auto found = active_.find(Identity{position_key, feature_schema, ruleset});
    if (found == active_.end())
        return std::nullopt;
    return found->second;
}

std::size_t LibraryStore::size() const {
    return active_.size();
}

const std::vector<KnowledgeRevision>& LibraryStore::revisions() const {
    return revisions_;
}

LibraryDashboard LibraryStore::dashboard() const {
    LibraryDashboard board;
    board.total_entries = active_.size();
    for (const auto& item : active_) {
        switch (item.second.shelf) {
        case Shelf::kVerified:
            ++board.verified;
            break;
        case Shelf::kStrong:
            ++board.strong;
            break;
        case Shelf::kWorkingNotes:
            ++board.working_notes;
            break;
        }
    }
    board.revision_count = revisions_.size();
    for (const KnowledgeRevision& revision : revisions_) {
        if (revision.resolution == "replaced_by_deeper")
            ++board.archive_count;
        else if (revision.resolution == "kept_existing_deeper")
            ++board.kept_existing_count;
    }
    board.storage_bytes = serialize().size();
    board.snapshot_id = snapshot_id();
    return board;
}

std::string LibraryStore::serialize() const {
    std::string text = std::string(kHeader) + "\n";
    for (const auto& item : active_)
        text += "E\t" + serialize_entry(item.second.entry) + "\n";
    for (const KnowledgeRevision& revision : revisions_) {
        text += "V\t" + revision.resolution + "\t" + format_double(revision.disagreement) + "\t" +
                serialize_entry(revision.old_entry) + "\t" + serialize_entry(revision.new_entry) + "\n";
    }
    return text;
}

std::string LibraryStore::snapshot_id() const {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(fnv1a64(serialize())));
    return buffer;
}

void LibraryStore::save(const std::string& path) const {
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("保存先を開けません: " + temporary);
        out << serialize();
        out.flush();
        if (!out)
            throw std::runtime_error("保存に失敗しました: " + temporary);
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0)
        throw std::runtime_error("保存先の名前を変えられません: " + path);
}

LibraryStore LibraryStore::load(const std::string& path, QualityPolicy policy, const std::size_t top_k) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("読込先を開けません: " + path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::vector<std::string> lines = split(buffer.str(), '\n');

    if (lines.empty() || lines.front() != kHeader)
        throw std::runtime_error("蔵書のヘッダが不正です: " + path);

    LibraryStore store(policy, top_k);
    try {
        for (std::size_t i = 1; i < lines.size(); ++i) {
            const std::string& line = lines[i];
            if (line.empty()) {
                require(i + 1 == lines.size(), "空行が途中にあります");
                continue;
            }
            const std::vector<std::string> parts = split(line, '\t');
            if (parts[0] == "E") {
                require(parts.size() == 2, "E 行の項目数が不正です");
                LibraryEntry entry = parse_entry(parts[1]);
                const auto id = identity_of(entry);
                require(store.active_.find(id) == store.active_.end(), "同じ識別子の資料が重複しています");
                const std::optional<Shelf> shelf = store.judge_.shelf(entry.quality_score, entry.proven);
                require(shelf.has_value(), "保存済み資料が収蔵閾値を下回っています");
                store.active_.emplace(id, StoredEntry{std::move(entry), *shelf});
            } else if (parts[0] == "V") {
                require(parts.size() == 5, "V 行の項目数が不正です");
                require(is_valid_resolution(parts[1]), "revision の解決の種類が不正です");
                KnowledgeRevision revision;
                revision.resolution = parts[1];
                revision.disagreement = parse_double(parts[2]);
                revision.old_entry = parse_entry(parts[3]);
                revision.new_entry = parse_entry(parts[4]);
                store.revisions_.push_back(std::move(revision));
            } else {
                throw std::invalid_argument("未知の行種別です");
            }
        }
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("蔵書の読込に失敗しました: ") + error.what());
    }
    return store;
}

/* {"責務": "unexplored_moves: 既知の資料の候補に無い合法手を、与えた順のまま limit 件まで返す", "処理": ["1: 合法手を検査し、重複を拒否する", "2: 候補手の集合を作る", "3: 候補に無い手を順に集め、limit 件で打ち切る"], "引数": {"entry": "既知の資料", "legal_moves": "合法手", "limit": "上限"}, "戻り値": {"moves": "未探索の合法手"}, "副作用": "なし", "エラー": "不正な手または重複で invalid_argument"} */
std::vector<std::string> unexplored_moves(const LibraryEntry& entry, const std::vector<std::string>& legal_moves,
                                          const std::size_t limit) {
    std::set<std::string> seen;
    for (const auto& move : legal_moves) {
        if (!is_safe_token(move))
            throw std::invalid_argument("合法手の表記が不正です");
        if (!seen.insert(move).second)
            throw std::invalid_argument("合法手に重複があります");
    }
    std::set<std::string> explored;
    for (const auto& candidate : entry.candidates)
        explored.insert(candidate.move);

    std::vector<std::string> moves;
    for (const auto& move : legal_moves) {
        if (moves.size() >= limit)
            break;
        if (explored.count(move) == 0)
            moves.push_back(move);
    }
    return moves;
}

} // namespace kadoka::rinne_library
