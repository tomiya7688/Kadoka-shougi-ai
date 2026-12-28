#include "kadoka/weed/comparison.hpp"

#include "kadoka/weed/shared_schema.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace kadoka::weed {

using kadoka::shogi::Color;
using kadoka::shogi::Position;

namespace {

/*
{
  "責務": {"number": "値があれば数値、無ければ null の文字列にする"},
  "処理": ["1: %.10g で書式化する"],
  "引数": {"value": "値"},
  "戻り値": "JSON の値"
}
*/
std::string number(const std::optional<double>& value) {
    if (!value || !std::isfinite(*value))
        return "null";
    std::array<char, 32> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%.10g", *value);
    return buffer.data();
}

/*
{
  "責務": {"quoted": "文字列を JSON の文字列にする"},
  "処理": ["1: 引用符・逆斜線・制御文字を退避する"],
  "引数": {"text": "文字列"},
  "戻り値": "引用符つきの文字列"
}
*/
std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            std::array<char, 8> buffer{};
            std::snprintf(buffer.data(), buffer.size(), "\\u%04x", static_cast<unsigned>(ch));
            out += buffer.data();
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

/*
{
  "責務": {"play_game": "1局を指して勝者を返す"},
  "処理": ["1: 手番の側が着手する", "2: 終局なら価値の符号から勝者を決める", "3: 上限手数で引き分けにする"],
  "引数": {"black": "先手", "white": "後手", "sfen": "開始局面", "max_plies": "手数の上限"},
  "戻り値": "勝者。引き分けは無し"
}
*/
std::optional<Color> play_game(const MatchSide& black, const MatchSide& white, const std::string& sfen,
                               const uint32_t max_plies) {
    std::vector<Position> history{Position::from_sfen(sfen)};
    for (uint32_t ply = 0; ply <= max_plies; ++ply) {
        const Color turn = history.back().side_to_move();
        const MatchSide& side = turn == Color::Black ? black : white;
        const MoveResult result = choose_move(*side.model, history, side.mode, side.budget);
        if (!result.move) {
            if (result.value == 0.0)
                return std::nullopt;
            return result.value > 0.0 ? turn : kadoka::shogi::opposite(turn);
        }
        if (ply == max_plies)
            break;
        history.push_back(history.back().after_move(*result.move));
    }
    return std::nullopt;
}

} // namespace

std::optional<double> elo_from_score(const uint32_t wins, const uint32_t draws, const uint32_t losses) {
    const double games = static_cast<double>(wins) + draws + losses;
    if (games == 0.0)
        return std::nullopt;
    const double score = (wins + 0.5 * draws) / games;
    if (score <= 0.0 || score >= 1.0)
        return std::nullopt;
    return -400.0 * std::log10(1.0 / score - 1.0);
}

MatchScore run_paired_match(const MatchSide& candidate, const MatchSide& opponent,
                            std::span<const std::string> openings_sfen, const uint32_t max_plies) {
    if (candidate.model == nullptr || opponent.model == nullptr)
        throw std::invalid_argument("対局のモデルがありません");
    MatchScore score;
    for (const std::string& sfen : openings_sfen) {
        for (const Color color : {Color::Black, Color::White}) {
            const bool black = color == Color::Black;
            const auto winner = play_game(black ? candidate : opponent, black ? opponent : candidate, sfen, max_plies);
            if (!winner)
                ++score.draws;
            else if (*winner == color)
                ++score.wins;
            else
                ++score.losses;
        }
    }
    score.elo_delta = elo_from_score(score.wins, score.draws, score.losses);
    return score;
}

LatencyReport measure_latency(const BoardConvNeXtModel& model, const uint32_t iterations,
                              const std::function<double()>& now_ms) {
    if (iterations == 0)
        throw std::invalid_argument("測定回数は1以上にします");
    /*
    {
      "責務": {"now": "現在時刻をミリ秒で返す"},
      "処理": ["1: 指定の時計か steady_clock を読む"],
      "引数": {},
      "戻り値": "ミリ秒"
    }
    */
    const auto now = [&now_ms] {
        if (now_ms)
            return now_ms();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    const std::vector<float> planes(static_cast<std::size_t>(model.spec().input_planes) * kBoardSquares, 0.0f);
    std::vector<double> times;
    double total = 0.0;
    for (uint32_t i = 0; i < iterations; ++i) {
        const double start = now();
        const PolicyValueOutput output = model.infer(planes);
        const double elapsed = now() - start;
        if (output.policy_logits.empty())
            throw std::logic_error("推論結果が空です");
        times.push_back(elapsed);
        total += elapsed;
    }
    std::sort(times.begin(), times.end());
    const double median = (times[(times.size() - 1) / 2] + times[times.size() / 2]) / 2.0;
    return {median, total > 0.0 ? 1000.0 * iterations / total : 0.0, iterations};
}

uint32_t find_channels_for_latency_budget(const BoardConvNeXtSpec& base, const double target_ms,
                                          const std::function<double(const BoardConvNeXtSpec&)>& measure_ms,
                                          const uint32_t max_channels) {
    if (!(target_ms > 0.0) || max_channels == 0 || !measure_ms)
        throw std::invalid_argument("遅延の探索の引数が不正です");
    /*
    {
      "責務": {"latency": "channels を差し替えた構成の遅延を返す"},
      "処理": ["1: 構成を検査して測る"],
      "引数": {"channels": "チャネル数"},
      "戻り値": "遅延（ミリ秒）"
    }
    */
    const auto latency = [&](const uint32_t channels) {
        BoardConvNeXtSpec spec = base;
        spec.channels = channels;
        validate_spec(spec);
        return measure_ms(spec);
    };
    if (latency(max_channels) < target_ms)
        throw std::invalid_argument("上限の channels でも目標の遅延に届きません");
    uint32_t low = 1;
    uint32_t high = max_channels;
    while (low < high) {
        const uint32_t mid = low + (high - low) / 2;
        if (latency(mid) < target_ms)
            low = mid + 1;
        else
            high = mid;
    }
    if (low > 1 && target_ms - latency(low - 1) <= latency(low) - target_ms)
        return low - 1;
    return low;
}

std::size_t crystal_parameter_count(const uint32_t width, const uint32_t depth) {
    const std::size_t w = width;
    const std::size_t cells = kBoardSquares;
    const std::size_t stem = kFeaturePlanes * w * 9;
    const std::size_t blocks = static_cast<std::size_t>(depth) * (4 * w + 18 * w * w);
    const std::size_t final_norm = 2 * w;
    // 8・4・64 は #397 の head の仮の値（#398 で統合後に確認する）
    const std::size_t policy = (w * 8 + 8) + (8 * cells * kPolicyActions + kPolicyActions);
    const std::size_t value = (w * 4 + 4) + (4 * cells * 64 + 64) + (64 * 3 + 3);
    return stem + blocks + final_norm + policy + value;
}

std::vector<BoardConvNeXtSpec> kernel_ablation_specs(const BoardConvNeXtSpec& base) {
    std::vector<BoardConvNeXtSpec> specs;
    for (const uint32_t kernel : {3u, 5u, 7u}) {
        BoardConvNeXtSpec spec = base;
        spec.kernel_size = kernel;
        validate_spec(spec);
        specs.push_back(spec);
    }
    return specs;
}

std::span<const PureEntry> pure_entries() {
    static constexpr std::array<PureEntry, 6> entries{{
        {"pure_convnext_policy_v1", PlayMode::kRaw, false},
        {"pure_convnext_value_v1", PlayMode::kValueOnly, false},
        {"pure_convnext_policy_value_v1", PlayMode::kIntegrated, false},
        {"pure_board_convnext_v1", PlayMode::kRaw, false},
        {"pure_board_convnext_grn_v1", PlayMode::kRaw, true},
        {"pure_convnext_guided_search_v1", PlayMode::kFull, false},
    }};
    return entries;
}

const PureEntry& find_pure_entry(const std::string_view id) {
    for (const PureEntry& entry : pure_entries()) {
        if (entry.id == id)
            return entry;
    }
    throw std::invalid_argument("未登録の Pure/Reference です");
}

std::string dashboard_json(const DashboardEntry& entry) {
    const BoardConvNeXtSpec& s = entry.spec;
    validate_spec(s);
    std::string out = "{\"name\":" + quoted(entry.name);
    out += ",\"width\":" + std::to_string(s.channels) + ",\"blocks\":" + std::to_string(s.blocks);
    out += ",\"kernel\":" + std::to_string(s.kernel_size);
    out += ",\"expansion_ratio\":" + std::to_string(s.expansion_ratio);
    out += std::string(",\"grn\":") + (s.use_grn ? "true" : "false");
    out += ",\"params\":" + std::to_string(count_parameters(s));
    out += ",\"macs\":" + std::to_string(estimate_inference_macs(s));
    out +=
        ",\"cpu_latency_ms\":" + number(entry.latency ? std::optional<double>(entry.latency->median_ms) : std::nullopt);
    out += ",\"cpu_evals_per_second\":" +
           number(entry.latency ? std::optional<double>(entry.latency->evals_per_second) : std::nullopt);
    out += ",\"vram_mb\":" + number(entry.vram_mb);
    out += ",\"raw_elo\":" + number(entry.raw_elo);
    out += ",\"integrated_elo\":" + number(entry.integrated_elo);
    out += ",\"full_elo\":" + number(entry.full_elo);
    out += ",\"weed_minus_crystal_elo\":" + number(entry.crystal_delta);
    out += ",\"v1_v2_elo_delta\":" + number(entry.v1_v2_delta);
    out += ",\"kernel_ablation\":[";
    for (std::size_t i = 0; i < entry.kernel_deltas.size(); ++i) {
        out += std::string(i == 0 ? "" : ",") + "{\"kernel\":" + std::to_string(entry.kernel_deltas[i].first) +
               ",\"elo_delta\":" + number(entry.kernel_deltas[i].second) + "}";
    }
    out += "],\"checkpoints\":[";
    for (std::size_t i = 0; i < entry.checkpoints.size(); ++i)
        out += std::string(i == 0 ? "" : ",") + quoted(entry.checkpoints[i]);
    return out + "]}";
}

} // namespace kadoka::weed
