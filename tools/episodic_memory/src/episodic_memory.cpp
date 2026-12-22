#include "kadoka/episodic_memory/episodic_memory.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::episodic_memory {

namespace {

/* {"責務": "kLetterDims: 駒字（A-Z と a-z）の次元数", "補足": "大文字（先手）は 0-25、小文字（後手）は 26-51"} */
constexpr std::size_t kLetterDims = 52;

/* {"責務": "kRankDims: 段ごとの駒数の次元数（将棋の盤は9段）", "補足": "駒字の次元の後に続く"} */
constexpr std::size_t kRankDims = 9;

/* {"責務": "kSideIndex: 手番（先手なら1）を入れる次元の位置", "補足": "駒字と段の次元の後の最後の1つ"} */
constexpr std::size_t kSideIndex = kLetterDims + kRankDims;

/* {"責務": "strip_sfen_prefix: sfen の先頭にある sfen 接頭辞を取り除く", "処理": ["1: 先頭が sfen と空白なら除く", "2: それ以外はそのまま返す"], "引数": {"text": "sfen 文字列"}, "戻り値": {"rest": "接頭辞を除いた文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string_view strip_sfen_prefix(std::string_view text) {
    constexpr std::string_view prefix = "sfen ";
    if (text.substr(0, prefix.size()) == prefix)
        return text.substr(prefix.size());
    return text;
}

/* {"責務": "cosine: 2つのベクトルの余弦類似度を求める", "処理": ["1: 次元が違えば0を返す", "2: 内積をノルムの積で割る", "3: ノルムが0なら0を返す"], "引数": {"a": "ベクトル", "b": "ベクトル"}, "戻り値": {"similarity": "余弦類似度（-1以上1以下）"}, "副作用": "なし", "エラー": "なし"} */
double cosine(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size() || a.empty())
        return 0.0;
    double dot = 0.0;
    double na = 0.0;
    double nb = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        dot += static_cast<double>(a[i]) * b[i];
        na += static_cast<double>(a[i]) * a[i];
        nb += static_cast<double>(b[i]) * b[i];
    }
    if (na <= 0.0 || nb <= 0.0)
        return 0.0;
    return dot / (std::sqrt(na) * std::sqrt(nb));
}

/* {"責務": "clamp01: 値を0以上1以下に収める", "処理": ["1: 0未満は0にする", "2: 1超は1にする"], "引数": {"value": "値"}, "戻り値": {"clamped": "収めた値"}, "副作用": "なし", "エラー": "なし"} */
double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

/* {"責務": "usefulness_ratio: 記憶の有用性の割合を（helpful+1）/（helpful+harmful+2）で求める（試行が無ければ0.5）", "処理": ["1: ラプラス平滑化で割合を求める"], "引数": {"entry": "記憶"}, "戻り値": {"ratio": "0より大きく1未満の割合"}, "副作用": "なし", "エラー": "なし"} */
double usefulness_ratio(const MemoryEntry& entry) {
    return (entry.helpful + 1.0) / (entry.helpful + entry.harmful + 2.0);
}

/* {"責務": "validate_query: 検索の条件が使える値か検査する", "処理": ["1: top_k が0なら例外にする", "2: min_similarity が -1 未満か 1 超なら例外にする"], "引数": {"query": "検索の条件"}, "戻り値": {}, "副作用": "なし", "エラー": "top_k が0、または min_similarity が範囲外なら invalid_argument"} */
void validate_query(const QueryOptions& query) {
    if (query.top_k == 0)
        throw std::invalid_argument("top_k must be 1 or more");
    if (query.min_similarity < -1.0 || query.min_similarity > 1.0)
        throw std::invalid_argument("min_similarity must be between -1 and 1");
}

/* {"責務": "validate_decision: 決定の設定が使える値か検査する", "処理": ["1: base_depth が1未満なら例外にする", "2: base_node_limit が1未満なら例外にする", "3: node_budget が負なら例外にする"], "引数": {"options": "決定の設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外なら invalid_argument"} */
void validate_decision(const DecisionOptions& options) {
    if (options.base_depth < 1)
        throw std::invalid_argument("base_depth must be 1 or more");
    if (options.base_node_limit < 1)
        throw std::invalid_argument("base_node_limit must be 1 or more");
    if (options.node_budget < 0)
        throw std::invalid_argument("node_budget must be 0 or more");
}

/* {"責務": "kFullNodeBudget / kReducedNodeBudget / kHotNodeBudget: 縮退段階の境界となるノード予算（#314 の仮の値。実測していない）", "補足": "予算がこれ以上なら Full、以上なら ReducedTopK、以上なら HotOnly、それ未満は Off"} */
constexpr std::int64_t kFullNodeBudget = 1000000;   // #314 仮の値
constexpr std::int64_t kReducedNodeBudget = 100000; // #314 仮の値
constexpr std::int64_t kHotNodeBudget = 10000;      // #314 仮の値

/* {"責務": "pick_degradation: ノード予算と索引の状態から縮退段階を決める", "処理": ["1: 索引が使えなければ Off", "2: 予算で段階を決める"], "引数": {"options": "決定の設定"}, "戻り値": {"level": "縮退段階"}, "副作用": "なし", "エラー": "なし"} */
Degradation pick_degradation(const DecisionOptions& options) {
    if (!options.index_available)
        return Degradation::Off;
    if (options.node_budget >= kFullNodeBudget)
        return Degradation::Full;
    if (options.node_budget >= kReducedNodeBudget)
        return Degradation::ReducedTopK;
    if (options.node_budget >= kHotNodeBudget)
        return Degradation::HotOnly;
    return Degradation::Off;
}

/* {"責務": "vote_of: USI の手の寄与を票の一覧から探す", "処理": ["1: 一致する票を探す", "2: 無ければ0を返す"], "引数": {"votes": "票", "usi": "手のUSI"}, "戻り値": {"contribution": "寄与（無ければ0）"}, "副作用": "なし", "エラー": "なし"} */
double vote_of(const std::vector<Vote>& votes, const std::string& usi) {
    for (const Vote& vote : votes) {
        if (vote.move_usi == usi)
            return vote.contribution;
    }
    return 0.0;
}

} // namespace

/* {"責務": "capacity_of: メモリの段階ごとの最大件数を返す", "処理": ["1: 段階を件数へ対応づける"], "引数": {"budget": "メモリの段階"}, "戻り値": {"capacity": "最大件数"}, "副作用": "なし", "エラー": "なし"} */
std::size_t capacity_of(Budget budget) {
    switch (budget) {
    case Budget::Tiny:
        return 1024; // #314 仮の値
    case Budget::Standard:
        return 65536; // #314 仮の値
    case Budget::Strong:
        return 1048576; // #314 仮の値
    case Budget::Experimental:
        return 4194304; // #314 仮の値
    }
    return 65536; // #314 仮の値
}

/* {"責務": "encode_position_v1: sfen から v1 の局面埋め込み（単位ベクトル）を作る。駒字の数・段ごとの駒数・手番を使う", "処理": ["1: sfen の先頭の sfen 接頭辞を除く", "2: 盤面欄と手番欄を読む", "3: 駒字（大文字は先手、小文字は後手）の数と持ち駒の字数を数える", "4: 段ごとの駒数を数える", "5: 手番を1つの値にする", "6: L2 ノルムで割る"], "引数": {"sfen": "sfen 文字列"}, "戻り値": {"embedding": "kEmbeddingDim 次元の単位ベクトル（駒が無ければ零ベクトル）"}, "副作用": "なし", "エラー": "空、盤面の段が9でない、手番が b / w でないならinvalid_argument"} */
std::vector<float> encode_position_v1(const std::string& sfen) {
    const std::string_view text = strip_sfen_prefix(sfen);
    if (text.empty())
        throw std::invalid_argument("sfen must not be empty");

    std::vector<float> features(kEmbeddingDim, 0.0f);
    int field = 0;
    std::size_t rank = 0;
    std::size_t slashes = 0;
    bool side_seen = false;
    for (const char c : text) {
        if (c == ' ') {
            ++field;
            continue;
        }
        if (field == 0) {
            if (c == '/') {
                ++slashes;
                ++rank;
                continue;
            }
            if (std::isalpha(static_cast<unsigned char>(c)) != 0) {
                const std::size_t index = std::isupper(static_cast<unsigned char>(c)) != 0
                                              ? static_cast<std::size_t>(c - 'A')
                                              : 26 + static_cast<std::size_t>(c - 'a');
                features[index] += 1.0f;
                if (rank < kRankDims)
                    features[kLetterDims + rank] += 1.0f;
            }
        } else if (field == 1) {
            if (c == 'b') {
                features[kSideIndex] = 1.0f;
                side_seen = true;
            } else if (c == 'w') {
                side_seen = true;
            } else {
                throw std::invalid_argument("side to move must be b or w");
            }
        } else if (field == 2) {
            if (std::isalpha(static_cast<unsigned char>(c)) != 0) {
                const std::size_t index = std::isupper(static_cast<unsigned char>(c)) != 0
                                              ? static_cast<std::size_t>(c - 'A')
                                              : 26 + static_cast<std::size_t>(c - 'a');
                features[index] += 1.0f;
            }
        }
    }
    if (slashes != kRankDims - 1 || rank != kRankDims - 1)
        throw std::invalid_argument("board must have 9 ranks");
    if (!side_seen)
        throw std::invalid_argument("side to move is missing");

    double norm = 0.0;
    for (const float value : features)
        norm += static_cast<double>(value) * value;
    if (norm > 0.0) {
        const auto scale = static_cast<float>(1.0 / std::sqrt(norm));
        for (float& value : features)
            value *= scale;
    }
    return features;
}

/* {"責務": "state_key_of: 局面の手数を除いた状態キーを返す（完全一致の判定に使う）", "処理": ["1: to_sfen の出力から先頭の sfen 接頭辞を除く", "2: 3つ目の空白より後（手数）を除く"], "引数": {"position": "局面（変更しない）"}, "戻り値": {"key": "状態キー"}, "副作用": "なし", "エラー": "なし"} */
std::string state_key_of(const shogi::Position& position) {
    const std::string full = position.to_sfen();
    const std::string_view text = strip_sfen_prefix(full);
    std::size_t spaces = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') {
            ++spaces;
            if (spaces == 3)
                return std::string(text.substr(0, i));
        }
    }
    return std::string(text);
}

/* {"責務": "make_entry: 局面と結果から記憶の1件を作る（埋め込み・状態キー・合法手を含む）", "処理": ["1: 状態キーと v1 埋め込みを作る", "2: 局面の合法手をUSIにする", "3: 引数の結果と由来を入れる"], "引数": {"position": "保存する局面", "played_usi": "指した手（USI）", "candidate_usi": "候補手（USI）", "final_result": "+1 / 0 / -1", "source_game": "由来の対局ID", "created_seq": "作成順の連番", "model_version": "モデルの版", "confidence": "由来の信頼度"}, "戻り値": {"entry": "作った記憶"}, "副作用": "なし", "エラー": "encode_position_v1 と同じ条件でinvalid_argument"} */
MemoryEntry make_entry(const shogi::Position& position, const std::string& played_usi,
                       const std::vector<std::string>& candidate_usi, int final_result, const std::string& source_game,
                       std::int64_t created_seq, const std::string& model_version, double confidence) {
    MemoryEntry entry;
    entry.state_key = state_key_of(position);
    entry.embedding = encode_position_v1(position.to_sfen());
    entry.embedding_version = kEncoderVersion;
    for (const shogi::Move& move : shogi::generate_legal_moves(position))
        entry.legal_actions.push_back(shogi::move_to_usi(move));
    entry.played_action = played_usi;
    entry.candidate_actions = candidate_usi;
    entry.final_result = std::clamp(final_result, -1, 1);
    entry.source_game = source_game;
    entry.created_seq = created_seq;
    entry.model_version = model_version;
    entry.confidence = clamp01(confidence);
    return entry;
}

/* {"責務": "importance_score: 6つの信号から重要度（0以上1以下）を求める。重要度 = 重み付き和（novelty・future・severity・uncertainty・1-coverage）- 重み × redundancy", "処理": ["1: 正の信号の重み付き和を求める", "2: redundancy の減点を引く", "3: 0以上1以下に収める"], "引数": {"signals": "信号", "config": "重みと閾値"}, "戻り値": {"score": "重要度"}, "副作用": "なし", "エラー": "なし"} */
double importance_score(const WriterSignals& signals, const WriterConfig& config) {
    const double positive =
        config.w_novelty * clamp01(signals.novelty) + config.w_future * clamp01(signals.future_usefulness) +
        config.w_severity * clamp01(signals.severity) + config.w_uncertainty * clamp01(signals.uncertainty) +
        config.w_coverage * (1.0 - clamp01(signals.coverage));
    const double penalty = config.w_redundancy * clamp01(signals.redundancy);
    return clamp01(positive - penalty);
}

/* {"責務": "should_write: 重要度が閾値以上なら記憶に書くと決める（Memory Writer）", "処理": ["1: importance_score を求める", "2: 閾値以上か比べる"], "引数": {"signals": "信号", "config": "重みと閾値"}, "戻り値": {"write": "書くならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool should_write(const WriterSignals& signals, const WriterConfig& config) {
    return importance_score(signals, config) >= config.write_threshold;
}

/* {"責務": "validate_votes: 検索結果を現在局面で検証し、手ごとの票にまとめる（Retrieval Validator）", "処理": ["1: 結果が +1 の記憶は推奨、-1 の記憶は回避として扱い、0 は捨てる", "2: 指した手が現在局面の合法手でなければ捨てる", "3: 類似度・経路の一致・由来の有用性・版の古さで寄与を減衰する", "4: 手ごとに寄与を合計し、検索結果の件数で割って一致度を反映する", "5: 絶対値が min_contribution 未満の票は捨てる"], "引数": {"position": "現在の局面", "retrieved": "検索結果", "query": "検索の条件（経路・版・連番の比較に使う）", "config": "検証の係数"}, "戻り値": {"votes": "寄与の絶対値の大きい順の票"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Vote> validate_votes(const shogi::Position& position, const std::vector<Retrieved>& retrieved,
                                 const QueryOptions& query, const ValidatorConfig& config) {
    std::map<std::string, double> sums;
    std::map<std::string, std::size_t> supports;
    std::size_t valid_total = 0;

    for (const Retrieved& found : retrieved) {
        const MemoryEntry& entry = found.entry;
        if (entry.final_result == 0 || entry.played_action.empty())
            continue;
        if (!shogi::move_from_usi(position, entry.played_action).has_value())
            continue; // 現在局面で合法でない手は根拠にしない

        const double history =
            (entry.history_key.empty() || query.history_key.empty() || entry.history_key == query.history_key)
                ? 1.0
                : config.history_mismatch_factor;
        double staleness = 1.0;
        if (entry.model_version != query.model_version)
            staleness *= config.stale_factor;
        if (query.now_seq - entry.created_seq > query.max_age)
            staleness *= config.stale_factor;

        const double raw =
            clamp01(found.similarity) * history * clamp01(entry.confidence) * usefulness_ratio(entry) * staleness;
        const double signed_raw = entry.final_result > 0 ? raw : -raw;
        sums[entry.played_action] += signed_raw;
        supports[entry.played_action] += 1;
        ++valid_total;
    }

    std::vector<Vote> votes;
    if (valid_total == 0)
        return votes;
    for (const auto& [usi, sum] : sums) {
        const double contribution = sum / static_cast<double>(retrieved.size());
        if (std::abs(contribution) < config.min_contribution)
            continue;
        votes.push_back(Vote{usi, contribution, supports[usi]});
    }
    std::sort(votes.begin(), votes.end(), [](const Vote& a, const Vote& b) {
        if (std::abs(a.contribution) != std::abs(b.contribution))
            return std::abs(a.contribution) > std::abs(b.contribution);
        return a.move_usi < b.move_usi;
    });
    return votes;
}

/* {"責務": "EpisodicStore: 段階と隠し情報の扱いを決めて空の索引を作る", "引数": {"budget": "メモリの段階", "deploy_only": "trueなら隠し情報を含む記憶を拒否する"}, "戻り値": {"store": "作った索引"}, "副作用": "なし", "エラー": "なし"} */
EpisodicStore::EpisodicStore(Budget budget, bool deploy_only) : budget_(budget), deploy_only_(deploy_only) {}

/* {"責務": "add: 記憶を1件追加する。容量を超えたら有用性が最も低い記憶を1件捨てる", "処理": ["1: deploy_only で隠し情報なら拒否する", "2: 末尾に追加する", "3: 容量を超えたら有用性（helpful+1）/（helpful+harmful+2）が最小、同点なら古い記憶を捨てる"], "引数": {"entry": "追加する記憶"}, "戻り値": {}, "副作用": "索引の内容が変わる（格納位置も変わる）", "エラー": "隠し情報を deploy-only の索引へ入れるとinvalid_argument"} */
void EpisodicStore::add(MemoryEntry entry) {
    if (deploy_only_ && entry.visibility == Visibility::HiddenInformation)
        throw std::invalid_argument("hidden information is not allowed in a deploy-only store");
    entries_.push_back(std::move(entry));
    if (entries_.size() <= capacity_of(budget_))
        return;

    std::size_t victim = 0;
    for (std::size_t i = 1; i < entries_.size(); ++i) {
        const double ratio_i = usefulness_ratio(entries_[i]);
        const double ratio_v = usefulness_ratio(entries_[victim]);
        if (ratio_i < ratio_v || (ratio_i == ratio_v && entries_[i].created_seq < entries_[victim].created_seq))
            victim = i;
    }
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(victim));
}

/* {"責務": "query: 現在局面に関係する記憶を検索する（完全一致と近似一致）", "処理": ["1: top_k が0ならエラー", "2: 条件に合う記憶を選ぶ（hot_only なら新しい hot_window 件だけ）", "3: 状態キーが一致したものは完全一致（類似度1）、他は埋め込みの cosine を求め min_similarity 未満を捨てる", "4: 完全一致・類似度の高い順に top_k 件返す"], "引数": {"position": "現在の局面", "options": "検索の条件"}, "戻り値": {"found": "検索結果"}, "副作用": "なし", "エラー": "top_k が0ならinvalid_argument"} */
std::vector<Retrieved> EpisodicStore::query(const shogi::Position& position, const QueryOptions& options) const {
    validate_query(options);
    const std::string key = state_key_of(position);
    const std::vector<float> embedding = encode_position_v1(position.to_sfen());

    std::size_t begin = 0;
    if (options.hot_only && entries_.size() > options.hot_window)
        begin = entries_.size() - options.hot_window;

    std::vector<Retrieved> found;
    for (std::size_t i = begin; i < entries_.size(); ++i) {
        const MemoryEntry& entry = entries_[i];
        if (entry.game != options.game)
            continue;
        if (entry.visibility != Visibility::DeployAccessible)
            continue;
        if (entry.embedding_version != options.embedding_version)
            continue;
        if (!options.exclude_source_game.empty() && entry.source_game == options.exclude_source_game)
            continue;

        const bool exact = entry.state_key == key;
        const double similarity = exact ? 1.0 : cosine(embedding, entry.embedding);
        if (!exact && similarity < options.min_similarity)
            continue;
        found.push_back(Retrieved{entry, similarity, exact, i});
    }

    std::sort(found.begin(), found.end(), [](const Retrieved& a, const Retrieved& b) {
        if (a.exact != b.exact)
            return a.exact;
        if (a.similarity != b.similarity)
            return a.similarity > b.similarity;
        return a.index < b.index;
    });
    if (found.size() > options.top_k)
        found.resize(options.top_k);
    return found;
}

/* {"責務": "record_outcome: 記憶を使った結果を記録する（positive / negative retrieval の有用性履歴）", "処理": ["1: 格納位置を確かめる", "2: Helped なら helpful を、Harmed なら harmful を1増やす"], "引数": {"index": "格納位置", "outcome": "結果"}, "戻り値": {}, "副作用": "記憶の有用性履歴が変わる", "エラー": "索引が範囲外ならout_of_range"} */
void EpisodicStore::record_outcome(std::size_t index, Outcome outcome) {
    if (index >= entries_.size())
        throw std::out_of_range("memory index is out of range");
    if (outcome == Outcome::Helped)
        ++entries_[index].helpful;
    else
        ++entries_[index].harmful;
}

/* {"責務": "migrate_embeddings: 古い版の埋め込みを現在の版で再計算する（版の移行）", "処理": ["1: 目的の版が既知か確かめる", "2: 版が違う記憶の状態キーから埋め込みを作り直す", "3: 版を上げる"], "引数": {"target_version": "移行先の版（kEncoderVersion のみ）"}, "戻り値": {"migrated": "再計算した件数"}, "副作用": "埋め込みと版が変わる", "エラー": "未知の版はinvalid_argument"} */
std::size_t EpisodicStore::migrate_embeddings(int target_version) {
    if (target_version != kEncoderVersion)
        throw std::invalid_argument("unknown encoder version");
    std::size_t migrated = 0;
    for (MemoryEntry& entry : entries_) {
        if (entry.embedding_version == target_version)
            continue;
        entry.embedding = encode_position_v1(entry.state_key);
        entry.embedding_version = target_version;
        ++migrated;
    }
    return migrated;
}

/* {"責務": "negative_examples: 害になった回数が役に立った回数を上回る記憶の格納位置を返す（何を検索してはいけないかの学習対象）", "処理": ["1: harmful > helpful の記憶の位置を集める"], "引数": {}, "戻り値": {"indices": "格納位置の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::size_t> EpisodicStore::negative_examples() const {
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].harmful > entries_[i].helpful)
            indices.push_back(i);
    }
    return indices;
}

/* {"責務": "size: 記憶の件数を返す", "引数": {}, "戻り値": {"size": "件数"}, "副作用": "なし", "エラー": "なし"} */
std::size_t EpisodicStore::size() const noexcept {
    return entries_.size();
}

/* {"責務": "at: 格納位置の記憶を返す", "引数": {"index": "格納位置"}, "戻り値": {"entry": "記憶（参照）"}, "副作用": "なし", "エラー": "範囲外ならout_of_range"} */
const MemoryEntry& EpisodicStore::at(std::size_t index) const {
    if (index >= entries_.size())
        throw std::out_of_range("memory index is out of range");
    return entries_[index];
}

/* {"責務": "adopt_retrieval: 記憶あり方式を採用してよいかを、対局数と得点率の差で判定する（採用は人が決める。自動では切り替えない）", "処理": ["1: 対局数が min_games 未満なら採用しない", "2: 得点率（勝ち＋引き分けの半分）の差（記憶あり − Base）が min_score_margin 以上なら採用する"], "引数": {"summary": "対局結果", "gate": "採用条件"}, "戻り値": {"adopt": "採用してよいならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool adopt_retrieval(const AbSummary& summary, const AdoptionGate& gate) {
    const std::size_t games = summary.base_wins + summary.retrieval_wins + summary.draws;
    if (games == 0 || games < gate.min_games)
        return false;
    const double total = static_cast<double>(games);
    const double base_score = (summary.base_wins + 0.5 * summary.draws) / total;
    const double retrieval_score = (summary.retrieval_wins + 0.5 * summary.draws) / total;
    return retrieval_score - base_score >= gate.min_score_margin;
}

/* {"責務": "choose_move: 現在局面の手を決める。Base の αβ 探索を必ず行い、検索が使えて予算があれば記憶の票を1手読みの評価へ融合する", "処理": ["1: 設定を検証する", "2: Base の αβ 探索で最善手を求める（合法手が無ければ終わる）", "3: 索引が使えず、予算が足りなければ Base の手を返す", "4: 検索と検証で票を得る。票が無ければ Base の手", "5: 票のある手と Base の手だけを、1手読みの評価に寄与を加えて比べる。基準手より guard_cp 以上悪い手は採らない", "6: 検索で例外が出たら Base の手に戻す"], "引数": {"position": "現在の局面（変更しない）", "store": "記憶の索引（変更しない）", "options": "決定の設定"}, "戻り値": {"decision": "決定結果と理由"}, "副作用": "なし", "エラー": "base_depth・base_node_limit・node_budgetが不正ならinvalid_argument"} */
Decision choose_move(const shogi::Position& position, const EpisodicStore& store, const DecisionOptions& options) {
    validate_decision(options);

    const alpha_beta::MaterialEvaluator evaluator{};
    const alpha_beta::AlphaBetaSearch search(evaluator);
    alpha_beta::SearchOptions base_options;
    base_options.max_depth = options.base_depth;
    base_options.node_limit = options.base_node_limit;
    const alpha_beta::SearchResult base = search.search(position, base_options);

    Decision decision;
    decision.degradation = pick_degradation(options);
    if (!base.best_move.has_value()) {
        decision.reason = DecisionReason::NoLegalMove;
        return decision;
    }
    decision.base_usi = shogi::move_to_usi(*base.best_move);
    decision.move = base.best_move;
    decision.move_usi = decision.base_usi;

    if (decision.degradation == Degradation::Off) {
        decision.reason = options.index_available ? DecisionReason::Deadline : DecisionReason::IndexUnavailable;
        return decision;
    }

    QueryOptions query = options.query;
    if (decision.degradation == Degradation::ReducedTopK)
        query.top_k = std::max<std::size_t>(1, query.top_k / 2);
    if (decision.degradation == Degradation::HotOnly)
        query.hot_only = true;

    std::vector<Retrieved> retrieved;
    std::vector<Vote> votes;
    try {
        retrieved = store.query(position, query);
        votes = validate_votes(position, retrieved, query, options.validator);
    } catch (const std::exception&) {
        decision.reason = DecisionReason::IndexUnavailable;
        decision.move = base.best_move;
        decision.move_usi = decision.base_usi;
        return decision;
    }
    decision.retrieved_count = retrieved.size();
    decision.votes = votes;
    if (votes.empty()) {
        decision.reason = DecisionReason::NoVotes;
        return decision;
    }

    // 1手読みの評価（手番側の視点）。基準手と票のある手だけを比べる。
    const int base_raw = -evaluator.evaluate(position.after_move(*base.best_move));
    double best_adjusted = base_raw + options.fusion.bonus_cp * vote_of(votes, decision.base_usi);
    shogi::Move best = *base.best_move;
    std::string best_usi = decision.base_usi;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        const std::string usi = shogi::move_to_usi(move);
        if (usi == decision.base_usi)
            continue;
        const double contribution = vote_of(votes, usi);
        if (contribution == 0.0)
            continue; // 記憶が触れていない手は、記憶の効果を測るため動かさない
        const int raw = -evaluator.evaluate(position.after_move(move));
        if (raw < base_raw - options.fusion.guard_cp)
            continue;
        const double adjusted = raw + options.fusion.bonus_cp * contribution;
        if (adjusted > best_adjusted) {
            best_adjusted = adjusted;
            best = move;
            best_usi = usi;
        }
    }

    decision.move = best;
    decision.move_usi = best_usi;
    decision.reason = best_usi == decision.base_usi ? DecisionReason::BaseKept : DecisionReason::MemoryAdopted;
    return decision;
}

/* {"責務": "build_expert_report: 票と検索結果からメリースライムの Memory Expert への返却内容を作る", "処理": ["1: 寄与の大きい順の推奨手を並べる", "2: 最大の正の寄与と、検索の最大の類似度を求める", "3: 新規性（1 - 最大類似度）と見込みの得点を求める", "4: 検索された記憶のタグを重複なしで集める"], "引数": {"votes": "票", "retrieved": "検索結果", "bonus_cp": "寄与1の票が加える点（cp）"}, "戻り値": {"report": "返却内容"}, "副作用": "なし", "エラー": "なし"} */
ExpertReport build_expert_report(const std::vector<Vote>& votes, const std::vector<Retrieved>& retrieved,
                                 int bonus_cp) {
    ExpertReport report;
    std::vector<Vote> sorted = votes;
    std::sort(sorted.begin(), sorted.end(), [](const Vote& a, const Vote& b) {
        if (a.contribution != b.contribution)
            return a.contribution > b.contribution;
        return a.move_usi < b.move_usi;
    });
    for (const Vote& vote : sorted) {
        report.candidate_moves.push_back(vote.move_usi);
        report.memory_value = std::max(report.memory_value, vote.contribution);
    }

    double max_similarity = 0.0;
    bool any = false;
    std::set<std::string> seen;
    for (const Retrieved& found : retrieved) {
        if (!any || found.similarity > max_similarity)
            max_similarity = found.similarity;
        any = true;
        for (const std::string& tag : found.entry.tags) {
            if (seen.insert(tag).second)
                report.motifs.push_back(tag);
        }
    }
    report.retrieval_confidence = any ? max_similarity : 0.0;
    report.novelty = any ? 1.0 - max_similarity : 1.0;
    report.estimated_gain_cp = report.memory_value * bonus_cp;
    return report;
}

} // namespace kadoka::episodic_memory
