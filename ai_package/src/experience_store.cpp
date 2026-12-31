#include "kadoka/ai_package/experience_store.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::ai_package {

namespace {

// チェックポイントの先頭識別子（ExperienceStore 専用）
constexpr std::string_view kMagic{"KPE\0", 4};
// 現在の保存形式の版番号
constexpr std::uint64_t kFormatVersion = 1;

// 8byteの符号なし整数を big-endian で追記する
void append_u64(std::string& out, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
}

// 長さ8byte付きの文字列を追記する（区切り文字を含んでも切り分けを誤らない）
void append_string(std::string& out, std::string_view text) {
    append_u64(out, text.size());
    out.append(text.data(), text.size());
}

// 浮動小数点数をビット列のまま8byteで追記する
void append_double(std::string& out, double value) {
    append_u64(out, std::bit_cast<std::uint64_t>(value));
}

// 保存データを先頭から読む。範囲外の読み取りは不正データとして拒否する
class Reader {
  public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    std::uint64_t read_u64() {
        require(8);
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            value = (value << 8) | static_cast<unsigned char>(bytes_[offset_ + i]);
        }
        offset_ += 8;
        return value;
    }

    std::string read_string() {
        const std::uint64_t length = read_u64();
        if (length > bytes_.size() - offset_) {
            throw std::invalid_argument("経験ストアの文字列長が不正です");
        }
        std::string text(bytes_.substr(offset_, static_cast<std::size_t>(length)));
        offset_ += static_cast<std::size_t>(length);
        return text;
    }

    double read_double() {
        const double value = std::bit_cast<double>(read_u64());
        if (!std::isfinite(value)) {
            throw std::invalid_argument("経験ストアの数値が有限ではありません");
        }
        return value;
    }

    [[nodiscard]] bool at_end() const noexcept {
        return offset_ == bytes_.size();
    }

  private:
    void require(std::size_t count) const {
        if (bytes_.size() - offset_ < count) {
            throw std::invalid_argument("経験ストアのデータが途中で切れています");
        }
    }

    std::string_view bytes_;
    std::size_t offset_ = 0;
};

// 値が期待値の範囲 [-1, 1] に入るかを確認する
void require_unit_range(double value) {
    if (value < -1.0 || value > 1.0) {
        throw std::invalid_argument("経験ストアの期待値が [-1, 1] の外にあります");
    }
}

} // namespace

void validate_visit_input(const std::vector<std::string>& legal_actions, std::string_view selected_action) {
    if (legal_actions.empty()) {
        throw std::invalid_argument("合法手が空の局面は記録できません");
    }
    for (std::size_t i = 0; i < legal_actions.size(); ++i) {
        if (legal_actions[i].empty()) {
            throw std::invalid_argument("空の合法手は記録できません");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (legal_actions[j] == legal_actions[i]) {
                throw std::invalid_argument("合法手に重複があります");
            }
        }
    }
    if (std::find(legal_actions.begin(), legal_actions.end(), selected_action) == legal_actions.end()) {
        throw std::invalid_argument("選択された手が合法手に含まれません");
    }
}

void ExperienceStore::record_visit(const PositionKey& key, const std::vector<std::string>& legal_actions,
                                   std::string_view selected_action, ExperienceSource source) {
    // 変更前に全ての入力を検証する（途中で失敗して統計が壊れないようにする）
    validate_visit_input(legal_actions, selected_action);

    // 局面は未登録なら作り、合法手は未試行の統計を0で登録する
    PositionStats& stats = positions_[key.value()];
    stats.visit_count += 1;
    if (source == ExperienceSource::self_play) {
        stats.self_play_visits += 1;
    } else {
        stats.external_visits += 1;
    }
    for (const std::string& action : legal_actions) {
        stats.actions.try_emplace(action);
    }
    stats.actions[std::string(selected_action)].visit_count += 1;
}

const PositionStats* ExperienceStore::find(const PositionKey& key) const noexcept {
    const auto found = positions_.find(key.value());
    return found == positions_.end() ? nullptr : &found->second;
}

PositionStats* ExperienceStore::find_mutable(const PositionKey& key) noexcept {
    const auto found = positions_.find(key.value());
    return found == positions_.end() ? nullptr : &found->second;
}

void ExperienceStore::advance_learning_version() noexcept {
    learning_version_ += 1;
}

std::uint64_t ExperienceStore::learning_version() const noexcept {
    return learning_version_;
}

std::size_t ExperienceStore::size() const noexcept {
    return positions_.size();
}

std::string ExperienceStore::serialize() const {
    std::string out;
    out.append(kMagic.data(), kMagic.size());
    append_u64(out, kFormatVersion);
    append_u64(out, learning_version_);
    append_u64(out, positions_.size());
    // std::map は鍵順なので、同じ内容なら同じバイト列になる
    for (const auto& [key, stats] : positions_) {
        append_string(out, key);
        append_u64(out, stats.visit_count);
        append_u64(out, stats.self_play_visits);
        append_u64(out, stats.external_visits);
        append_double(out, stats.value);
        append_u64(out, stats.actions.size());
        for (const auto& [action, action_stats] : stats.actions) {
            append_string(out, action);
            append_u64(out, action_stats.visit_count);
            append_double(out, action_stats.q_value);
        }
    }
    return out;
}

ExperienceStore deserialize_experience_store(std::string_view bytes) {
    if (bytes.size() < kMagic.size() || bytes.substr(0, kMagic.size()) != kMagic) {
        throw std::invalid_argument("経験ストアの識別子が不正です");
    }
    Reader reader(bytes.substr(kMagic.size()));
    if (reader.read_u64() != kFormatVersion) {
        throw std::invalid_argument("未知の経験ストア版です");
    }
    ExperienceStore store;
    const std::uint64_t learning_version = reader.read_u64();
    const std::uint64_t position_count = reader.read_u64();
    std::string previous_key;
    for (std::uint64_t p = 0; p < position_count; ++p) {
        const std::string key = reader.read_string();
        // 保存キーは正準形でなければならず、昇順に並ぶ必要がある（重複の検出）
        if (PositionKey::from_sfen(key).value() != key || (p > 0 && key <= previous_key)) {
            throw std::invalid_argument("経験ストアの局面キーが不正です");
        }
        previous_key = key;

        PositionStats stats;
        stats.visit_count = reader.read_u64();
        stats.self_play_visits = reader.read_u64();
        stats.external_visits = reader.read_u64();
        if (stats.self_play_visits + stats.external_visits != stats.visit_count) {
            throw std::invalid_argument("局面の到達数と出所別の数が一致しません");
        }
        stats.value = reader.read_double();
        require_unit_range(stats.value);

        const std::uint64_t action_count = reader.read_u64();
        std::string previous_action;
        for (std::uint64_t a = 0; a < action_count; ++a) {
            const std::string action = reader.read_string();
            if (action.empty() || (a > 0 && action <= previous_action)) {
                throw std::invalid_argument("経験ストアの手の並びが不正です");
            }
            previous_action = action;
            ActionStats action_stats;
            action_stats.visit_count = reader.read_u64();
            action_stats.q_value = reader.read_double();
            require_unit_range(action_stats.q_value);
            stats.actions.emplace(action, action_stats);
        }
        store.positions_.emplace(key, std::move(stats));
    }
    if (!reader.at_end()) {
        throw std::invalid_argument("経験ストアの末尾に余分なデータがあります");
    }
    store.learning_version_ = learning_version;
    return store;
}

} // namespace kadoka::shogi::ai_package
