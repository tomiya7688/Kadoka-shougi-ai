#include "kadoka/tadashi/tadashi_engine.hpp"

#include "kadoka/tadashi/feedback_training.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::tadashi {

namespace {

/*
{
  "責務": { "sample_proposal": "提案ヘッドの softmax から行動を1つ引く" },
  "処理": [
    "全行動語彙の選好 logit を温度で割り、最大値を引いて指数を取る",
    "正規化した累積確率で乱数を1回引く"
  ],
  "引数": {
    "network": "ネットワーク",
    "base": "盤面の前活性",
    "temperature": "softmax の温度（正）",
    "rng": "乱数生成器"
  },
  "戻り値": { "action": "サンプルした行動の番号" }
}
*/
ActionId sample_proposal(const LegalityNetwork& network, const std::vector<float>& base, float temperature,
                         std::mt19937_64& rng) {
    const std::size_t hidden = network.parameters().hidden;
    std::vector<float> pre(hidden);
    std::vector<float> logits(kActionCount);
    float max_logit = -std::numeric_limits<float>::infinity();
    for (std::size_t a = 0; a < kActionCount; ++a) {
        network.action_preactivation(base, static_cast<ActionId>(a), pre.data());
        logits[a] = network.proposal_logit(pre.data()) / temperature;
        max_logit = std::max(max_logit, logits[a]);
    }
    float total = 0.0f;
    for (float& logit : logits) {
        logit = std::exp(logit - max_logit);
        total += logit;
    }
    const float target = std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
    float cumulative = 0.0f;
    for (std::size_t a = 0; a < kActionCount; ++a) {
        cumulative += logits[a] / total;
        if (cumulative > target) {
            return static_cast<ActionId>(a);
        }
    }
    return static_cast<ActionId>(kActionCount - 1);
}

/*
{
  "責務": { "position_seed": "局面の SFEN と設定の seed から、その局面専用の乱数の種を作る" },
  "引数": { "position": "局面", "seed": "設定の seed" },
  "戻り値": { "seed": "乱数の種" }
}
*/
std::uint64_t position_seed(const Position& position, std::uint64_t seed) {
    std::uint64_t hash = 14695981039346656037ULL ^ seed;
    for (char c : position.to_sfen()) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

} // namespace

/*
{
  "責務": { "fingerprint": "テキストの FNV-1a 64bit の指紋を16進で返す" },
  "引数": { "text": "指紋を取る本文" },
  "戻り値": { "hex": "16進16桁の文字列" }
}
*/
std::string fingerprint(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (char c : text) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
    return buffer;
}

/*
{
  "責務": { "TadashiEngine": "学習済みネットワークと設定から Engine を作る" },
  "引数": { "network": "学習済みネットワーク", "config": "方式・予算・乱数" },
  "エラー": { "std::invalid_argument": "retry_budget が 0、または温度が 0 以下" }
}
*/
TadashiEngine::TadashiEngine(LegalityNetwork network, TadashiEngineConfig config)
    : network_(std::move(network)), config_(config) {
    if (config_.retry_budget == 0 || !(config_.temperature > 0.0f)) {
        throw std::invalid_argument("tadashi engine needs a positive retry budget and temperature");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_legality_learning_v1" }
}
*/
std::string TadashiEngine::name() const {
    return std::string(kTadashiRegistryId);
}

/*
{
  "責務": { "search": "設定の方式で1手を提案して返す" },
  "処理": [
    "局面から決まる乱数で、提案ヘッドの softmax からサンプルする",
    "RawLegality は1回の提案をそのまま返す（違法でも返す。判定は runtime が行う）",
    "SafeFallback は合法が出るまで retry_budget 回まで再提案し、予算超過時だけ合法手の先頭を返す"
  ],
  "引数": { "position": "探索対象の局面", "limits": "使わない（提案数は retry_budget で決まる）" },
  "戻り値": { "result": "best_move が提案手。nodes は提案数。info は方式と結果" },
  "副作用": { "telemetry_": "提案と判定の記録が増える" }
}
*/
SearchResult TadashiEngine::search(const Position& position, const SearchLimits& limits) {
    (void)limits;
    ++telemetry_.searches;
    const std::vector<float> base = network_.base_hidden(board_features(position));
    std::mt19937_64 rng(position_seed(position, config_.seed));

    SearchResult result;
    if (config_.mode == LegalityMode::RawLegality) {
        const ActionId action = sample_proposal(network_, base, config_.temperature, rng);
        ++telemetry_.proposals;
        ++telemetry_.first_proposals;
        result.best_move = decode_action(action);
        result.nodes = 1;
        result.info = "raw_proposal";
        return result;
    }

    // SafeFallback: 環境の合法/違法の bit だけで再提案する。
    const std::vector<ActionId> legal = legal_action_ids(position);
    if (legal.empty()) {
        result.info = "no_legal_moves";
        return result;
    }
    for (std::size_t attempt = 0; attempt < config_.retry_budget; ++attempt) {
        const ActionId action = sample_proposal(network_, base, config_.temperature, rng);
        const bool is_legal = std::binary_search(legal.begin(), legal.end(), action);
        ++telemetry_.proposals;
        ++result.nodes;
        if (attempt == 0) {
            ++telemetry_.first_proposals;
            if (is_legal) {
                ++telemetry_.first_proposal_legal;
            }
        }
        if (is_legal) {
            result.best_move = decode_action(action);
            result.info = attempt == 0 ? "safe_accepted_first" : "safe_accepted_retry";
            return result;
        }
        ++telemetry_.illegal_proposals;
    }
    // 予算超過の fallback。telemetry の fallbacks で別に記録し、raw の合法率には入れない。
    ++telemetry_.fallbacks;
    result.best_move = decode_action(legal.front());
    result.info = "safe_fallback";
    return result;
}

/*
{
  "責務": { "telemetry": "提案の記録を読み取り専用で返す" },
  "戻り値": { "telemetry": "記録の参照" }
}
*/
const EngineTelemetry& TadashiEngine::telemetry() const noexcept {
    return telemetry_;
}

/*
{
  "責務": { "make_tadashi_participant": "設定とネットワークの指紋から ParticipantRegistry の個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 experimental・層 raw にする",
    "方式・予算・seed・温度・ネットワークの指紋を hash に入れ、個体 ID を作る"
  ],
  "引数": { "config": "個体の設定", "network_fingerprint": "チェックポイントの指紋" },
  "戻り値": { "participant": "ID を設定した個体" }
}
*/
best::Participant make_tadashi_participant(const TadashiEngineConfig& config, const std::string& network_fingerprint) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kTadashiRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kTadashiRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"mode", config.mode == LegalityMode::RawLegality ? "raw_legality" : "safe_fallback"},
        {"retry_budget", std::to_string(config.retry_budget)},
        {"seed", std::to_string(config.seed)},
        {"temperature", std::to_string(config.temperature)},
        {"network_fingerprint", network_fingerprint},
        {"reward", "legality_only"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_tadashi_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の Registry", "config": "個体の設定", "network_fingerprint": "チェックポイントの指紋" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_tadashi_participant(best::ParticipantRegistry& registry, const TadashiEngineConfig& config,
                                               const std::string& network_fingerprint) {
    best::Participant participant = make_tadashi_participant(config, network_fingerprint);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "tadashi_official_manifest": "公式AI『タダシサノウタ』の宣言を返す" },
  "処理": ["入力は盤面・持ち駒・手番の観測のみ。ルール記述・合法手・違法理由・勝敗・評価値は禁止する"],
  "戻り値": { "manifest": "宣言の参照（静的な値）" }
}
*/
const OfficialManifest& tadashi_official_manifest() {
    static const OfficialManifest manifest{
        "tadashi_sanouta_v1",
        "タダシサノウタ",
        "Tomiya",
        "#318",
        {"board_object_observation", "hands", "side_to_move", "action_vocabulary"},
        {"explicit_movement_rule", "legal_move_list", "illegality_reason", "game_result", "evaluation_score",
         "opponent_best_move", "opening_book"},
        "legal=+1, illegal=-1 only",
    };
    return manifest;
}

} // namespace kadoka::shogi::tadashi
