#include "kadoka/diffusearch/model.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace kadoka::shogi::diffusearch {

namespace {

// 盤面 81 マス・持駒 14 枠・手番の埋め込み表の大きさ。
constexpr std::size_t kHandSlots = 14;

/*
{
  "責務": { "next_random": "64bit の状態から再現できる擬似乱数（splitmix64）を 1 つ進めて返す" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "乱数値" }
}
*/
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "uniform01": "状態を進めて [0,1) の一様乱数を返す" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "[0,1) の値" }
}
*/
double uniform01(std::uint64_t& state) {
    return static_cast<double>(next_random(state) >> 11) / 9007199254740992.0;
}

/*
{
  "責務": { "allowed_index": "種類の許容一覧の中でのトークンの位置を返す" },
  "引数": { "kind": "種類", "token": "トークン" },
  "戻り値": { "index": "位置。一覧に無ければ -1" }
}
*/
int allowed_index(TokenKind kind, Token token) {
    const std::span<const Token> allowed = allowed_tokens(kind);
    const std::size_t count = allowed.size() - 2;
    const Token base = allowed.front();
    if (token >= base && token < base + count) {
        return static_cast<int>(token - base);
    }
    if (token == kPadToken) {
        return static_cast<int>(count);
    }
    if (token == kTermToken) {
        return static_cast<int>(count) + 1;
    }
    return -1;
}

/*
{
  "責務": { "is_action_kind": "種類が着手のトークン（出発・到達・成り）かを返す" },
  "引数": { "kind": "種類" },
  "戻り値": { "action": "着手なら true" }
}
*/
bool is_action_kind(TokenKind kind) {
    return kind == TokenKind::Src || kind == TokenKind::To || kind == TokenKind::Promote;
}

/*
{
  "責務": { "write_u64": "64bit 整数をリトルエンディアンで文字列の末尾へ書く" },
  "引数": { "out": "書き込み先", "value": "値" }
}
*/
void write_u64(std::string& out, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

/*
{
  "責務": { "read_u64": "文字列の位置からリトルエンディアンの 64bit 整数を読む" },
  "引数": { "bytes": "文字列", "offset": "読み始め（読んだ分だけ進む）" },
  "戻り値": { "value": "値" },
  "エラー": { "std::invalid_argument": "長さが足りない" }
}
*/
std::uint64_t read_u64(std::string_view bytes, std::size_t& offset) {
    if (offset + 8 > bytes.size()) {
        throw std::invalid_argument("diffusearch model bytes are truncated");
    }
    std::uint64_t value = 0;
    for (int shift = 0; shift < 64; shift += 8) {
        value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[offset++])) << shift;
    }
    return value;
}

/*
{
  "責務": { "legal_token_sets": "学習系列の教師の未来を Core で進め、各着手スロットで合法なトークンの集合を作る" },
  "引数": { "record": "学習系列", "layout": "未来系列の配置" },
  "戻り値": { "sets": "スロットごとの合法トークン。着手スロット以外と終局後は空" },
  "補足": ["教師の未来は学習の教師側だけで使い、推論入力には渡さない"]
}
*/
std::vector<std::vector<Token>> legal_token_sets(const SequenceRecord& record, const FutureLayout& layout) {
    std::vector<std::vector<Token>> sets(layout.slot_count());
    Position current = decode_state(record.root);
    for (std::size_t ply = 0; ply < layout.horizon; ++ply) {
        const std::size_t action = layout.action_offset(ply);
        const std::optional<Move> move =
            decode_move(std::span<const Token>(record.future).subspan(action, kMoveTokens));
        if (!move) {
            break;
        }
        for (const Move& candidate : generate_legal_moves(current)) {
            const std::array<Token, kMoveTokens> tokens = encode_move(candidate);
            for (std::size_t part = 0; part < kMoveTokens; ++part) {
                sets[action + part].push_back(tokens[part]);
            }
        }
        current = current.after_move(*move);
    }
    return sets;
}

} // namespace

/*
{
  "責務": { "gpu_backend_available": "GPU 計算の裏側が組み込まれているかを返す" },
  "戻り値": { "available": "常に false（GPU 版の計算核は未実装、#444）" }
}
*/
bool gpu_backend_available() noexcept {
    return false;
}

/*
{
  "責務": { "select_compute_device": "希望と GPU の可否から、学習に使う装置とスレッド数を自動で決める" },
  "引数": { "request": "希望", "gpu_available": "GPU が使えるか", "hardware_threads": "論理コア数", "requested_workers": "スレッド数の指定" },
  "戻り値": { "selection": "選択結果" }
}
*/
DeviceSelection select_compute_device(ComputeRequest request, bool gpu_available, unsigned hardware_threads,
                                      unsigned requested_workers) {
    DeviceSelection selection;
    const unsigned automatic = hardware_threads == 0 ? 1U : hardware_threads;
    selection.workers = std::clamp<unsigned>(requested_workers == 0 ? automatic : requested_workers, 1U, 16U);
    if (request == ComputeRequest::Cpu) {
        selection.reason = "cpu requested";
    } else if (gpu_available) {
        selection.kind = ComputeKind::Gpu;
        selection.reason = request == ComputeRequest::Gpu ? "gpu requested" : "auto: gpu available";
    } else if (request == ComputeRequest::Gpu) {
        selection.fell_back = true;
        selection.reason = "gpu requested but unavailable; fell back to cpu";
    } else {
        selection.reason = "auto: gpu unavailable; using cpu";
    }
    return selection;
}

/*
{
  "責務": { "absorbing_transition_probability": "吸収型 categorical diffusion の遷移確率を返す" },
  "引数": { "from": "遷移前", "to": "遷移後", "beta": "破損確率" },
  "戻り値": { "probability": "遷移確率" },
  "エラー": { "std::invalid_argument": "beta が [0,1] の外" }
}
*/
double absorbing_transition_probability(Token from, Token to, double beta) {
    if (beta < 0.0 || beta > 1.0) {
        throw std::invalid_argument("diffusearch beta must be within [0,1]");
    }
    if (from == kMaskToken) {
        return to == kMaskToken ? 1.0 : 0.0;
    }
    if (to == kMaskToken) {
        return beta;
    }
    return to == from ? 1.0 - beta : 0.0;
}

/*
{
  "責務": { "DiffusionModel::DiffusionModel": "構成から重みを初期化したモデルを作る" },
  "処理": ["各表のオフセットを決める", "埋め込み・出力は ±0.1、混合行列は ±0.1/sqrt(d) の一様乱数、バイアスは 0 で初期化する"],
  "引数": { "config": "構成" },
  "エラー": { "std::invalid_argument": "hidden が 4 未満、または horizon が 0" }
}
*/
DiffusionModel::DiffusionModel(DiffusionModelConfig config) : config_(config) {
    if (config_.hidden < 4) {
        throw std::invalid_argument("diffusearch hidden width must be at least 4");
    }
    const std::size_t d = config_.hidden;
    const std::size_t slots = config_.layout.slot_count();
    off_state_ = 0;
    off_hand_ = off_state_ + 81 * kPieceKinds * d;
    off_turn_ = off_hand_ + kHandSlots * kCountKinds * d;
    off_token_ = off_turn_ + 2 * d;
    off_pos_ = off_token_ + kVocabSize * d;
    off_mix_ = off_pos_ + slots * d;
    off_out_ = off_mix_ + d * d;
    off_bias_ = off_out_ + kVocabSize * d;
    // 履歴の位置埋め込みは末尾に置き、K=0 の並びと保存形式を変えない
    if (config_.history_moves > 64) {
        throw std::invalid_argument("diffusearch history_moves must be at most 64");
    }
    off_history_ = off_bias_ + kVocabSize;
    params_.assign(off_history_ + config_.history_moves * kMoveTokens * d, 0.0F);
    std::uint64_t state = config_.seed * 0x2545F4914F6CDD1DULL + 12345ULL;
    const auto fill = [&](std::size_t begin, std::size_t end, float scale) {
        for (std::size_t index = begin; index < end; ++index) {
            params_[index] = static_cast<float>((uniform01(state) * 2.0 - 1.0) * scale);
        }
    };
    fill(off_state_, off_pos_ + slots * d, 0.1F);
    fill(off_mix_, off_out_, 0.1F / std::sqrt(static_cast<float>(d)));
    fill(off_out_, off_bias_, 0.1F);
    fill(off_history_, params_.size(), 0.1F);
}

/*
{
  "責務": { "DiffusionModel::config": "構成を返す" },
  "戻り値": { "config": "構成の参照" }
}
*/
const DiffusionModelConfig& DiffusionModel::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "DiffusionModel::parameters": "パラメータ配列を返す（変更可）" },
  "戻り値": { "params": "全パラメータ" }
}
*/
std::vector<float>& DiffusionModel::parameters() noexcept {
    return params_;
}

/*
{
  "責務": { "DiffusionModel::parameters": "パラメータ配列を返す（読み取り専用）" },
  "戻り値": { "params": "全パラメータ" }
}
*/
const std::vector<float>& DiffusionModel::parameters() const noexcept {
    return params_;
}

/*
{
  "責務": { "DiffusionModel::forward": "現在局面と未来系列から各スロットの中間値を計算する" },
  "引数": { "root": "現在局面の 96 トークン", "tokens": "未来系列", "cache": "結果の格納先" },
  "副作用": { "cache": "上書きされる" },
  "エラー": { "std::invalid_argument": "個数が違う、または範囲外のトークンを含む" }
}
*/
void DiffusionModel::forward(std::span<const Token> root, std::span<const Token> tokens, ForwardCache& cache) const {
    const std::size_t d = config_.hidden;
    const std::size_t n = config_.layout.slot_count();
    const std::size_t history_slots = config_.history_moves * kMoveTokens;
    if (root.size() != kStateTokens + history_slots || tokens.size() != n) {
        throw std::invalid_argument("diffusearch forward input has the wrong length");
    }
    cache.slots = n;
    cache.context.assign(d, 0.0F);
    // 現在局面の文脈ベクトル。盤面・持駒・手番の埋め込みの和
    const auto add_row = [&](std::size_t offset) {
        for (std::size_t a = 0; a < d; ++a) {
            cache.context[a] += params_[offset + a];
        }
    };
    for (std::size_t square = 0; square < 81; ++square) {
        const Token token = root[square];
        if (token < kPieceBase || token >= kPieceBase + kPieceKinds) {
            throw std::invalid_argument("diffusearch root has an invalid piece token");
        }
        add_row(off_state_ + (square * kPieceKinds + (token - kPieceBase)) * d);
    }
    for (std::size_t slot = 0; slot < kHandSlots; ++slot) {
        const Token token = root[81 + slot];
        if (token < kCountBase || token >= kCountBase + kCountKinds) {
            throw std::invalid_argument("diffusearch root has an invalid hand token");
        }
        add_row(off_hand_ + (slot * kCountKinds + (token - kCountBase)) * d);
    }
    if (root[95] != kTurnBase && root[95] != kTurnBase + 1) {
        throw std::invalid_argument("diffusearch root has an invalid turn token");
    }
    add_row(off_turn_ + static_cast<std::size_t>(root[95] - kTurnBase) * d);
    // 直近の着手は、トークン埋め込みと履歴位置の埋め込みの和を文脈へ足す
    for (std::size_t index = 0; index < history_slots; ++index) {
        const Token token = root[kStateTokens + index];
        if (token >= kVocabSize) {
            throw std::invalid_argument("diffusearch history has an out-of-vocabulary token");
        }
        add_row(off_token_ + static_cast<std::size_t>(token) * d);
        add_row(off_history_ + index * d);
    }

    cache.sum_embedding.assign(d, 0.0F);
    for (std::size_t slot = 0; slot < n; ++slot) {
        if (tokens[slot] >= kVocabSize) {
            throw std::invalid_argument("diffusearch future has an out-of-vocabulary token");
        }
        const float* embedding = &params_[off_token_ + static_cast<std::size_t>(tokens[slot]) * d];
        for (std::size_t a = 0; a < d; ++a) {
            cache.sum_embedding[a] += embedding[a];
        }
    }
    cache.pre.assign(n * d, 0.0F);
    cache.hidden.assign(n * d, 0.0F);
    const float inverse = 1.0F / static_cast<float>(n - 1);
    std::vector<float> mixed(d);
    for (std::size_t slot = 0; slot < n; ++slot) {
        const float* embedding = &params_[off_token_ + static_cast<std::size_t>(tokens[slot]) * d];
        // 他の全スロットの埋め込みの平均（自分を除く）。双方向の混合
        for (std::size_t b = 0; b < d; ++b) {
            mixed[b] = (cache.sum_embedding[b] - embedding[b]) * inverse;
        }
        for (std::size_t a = 0; a < d; ++a) {
            float value = cache.context[a] + params_[off_pos_ + slot * d + a] + embedding[a];
            const float* row = &params_[off_mix_ + a * d];
            for (std::size_t b = 0; b < d; ++b) {
                value += row[b] * mixed[b];
            }
            cache.pre[slot * d + a] = value;
            cache.hidden[slot * d + a] = value > 0.0F ? value : 0.0F;
        }
    }
}

/*
{
  "責務": { "DiffusionModel::slot_probabilities": "1 スロットのトークン分布を返す" },
  "引数": { "cache": "forward の結果", "slot": "スロット番号", "probs": "出力" },
  "副作用": { "probs": "上書きされる" }
}
*/
void DiffusionModel::slot_probabilities(const ForwardCache& cache, std::size_t slot, std::vector<float>& probs) const {
    const std::size_t d = config_.hidden;
    const std::span<const Token> allowed = allowed_tokens(config_.layout.slot_kind(slot));
    probs.resize(allowed.size());
    const float* hidden = &cache.hidden[slot * d];
    float peak = -1e30F;
    for (std::size_t k = 0; k < allowed.size(); ++k) {
        const std::size_t token = allowed[k];
        float logit = params_[off_bias_ + token];
        const float* row = &params_[off_out_ + token * d];
        for (std::size_t a = 0; a < d; ++a) {
            logit += row[a] * hidden[a];
        }
        probs[k] = logit;
        peak = std::max(peak, logit);
    }
    float total = 0.0F;
    for (float& value : probs) {
        value = std::exp(value - peak);
        total += value;
    }
    for (float& value : probs) {
        value /= total;
    }
}

/*
{
  "責務": { "DiffusionModel::accumulate_gradient": "MASK を復元する損失とパラメータの勾配を加算する" },
  "処理": ["順伝播する", "MASK かつ重みが正のスロットで重み付き交差エントロピーを足し、出力層から文脈・位置・埋め込み・混合行列へ逆伝播する"],
  "引数": { "root": "現在局面", "noisy": "破損した系列", "target": "正解の系列", "slot_weight": "スロットの重み", "cache": "作業領域", "grad": "勾配の加算先" },
  "戻り値": { "loss": "重み付き損失の合計" },
  "エラー": { "std::invalid_argument": "長さが違う、または target が種類の語彙に無い" }
}
*/
double DiffusionModel::accumulate_gradient(std::span<const Token> root, std::span<const Token> noisy,
                                           std::span<const Token> target, std::span<const float> slot_weight,
                                           ForwardCache& cache, std::vector<float>& grad,
                                           std::span<const std::vector<Token>> legal, float consistency_weight) const {
    const std::size_t d = config_.hidden;
    const std::size_t n = config_.layout.slot_count();
    if (target.size() != n || slot_weight.size() != n || grad.size() != params_.size()) {
        throw std::invalid_argument("diffusearch gradient input has the wrong length");
    }
    forward(root, noisy, cache);
    std::vector<float> dz(n * d, 0.0F);
    std::vector<std::uint8_t> active(n, 0);
    std::vector<float> probs;
    std::vector<float> dh(d);
    double loss = 0.0;
    for (std::size_t slot = 0; slot < n; ++slot) {
        if (noisy[slot] != kMaskToken || slot_weight[slot] <= 0.0F) {
            continue;
        }
        const TokenKind kind = config_.layout.slot_kind(slot);
        const int expected = allowed_index(kind, target[slot]);
        if (expected < 0) {
            throw std::invalid_argument("diffusearch target token is not allowed in its slot");
        }
        slot_probabilities(cache, slot, probs);
        const std::span<const Token> allowed = allowed_tokens(kind);
        loss -= static_cast<double>(slot_weight[slot]) *
                std::log(std::max(probs[static_cast<std::size_t>(expected)], 1e-12F));
        // 整合性 loss: 合法な着手トークンの確率の和を大きくする
        float legal_mass = 0.0F;
        const std::vector<Token>* legal_set = nullptr;
        if (consistency_weight > 0.0F && slot < legal.size() && !legal[slot].empty()) {
            legal_set = &legal[slot];
            for (std::size_t k = 0; k < allowed.size(); ++k) {
                if (std::find(legal_set->begin(), legal_set->end(), allowed[k]) != legal_set->end()) {
                    legal_mass += probs[k];
                }
            }
            legal_mass = std::max(legal_mass, 1e-12F);
            loss -= static_cast<double>(slot_weight[slot] * consistency_weight) * std::log(legal_mass);
        }
        std::fill(dh.begin(), dh.end(), 0.0F);
        const float* hidden = &cache.hidden[slot * d];
        for (std::size_t k = 0; k < allowed.size(); ++k) {
            const std::size_t token = allowed[k];
            float delta = slot_weight[slot] * (probs[k] - (static_cast<int>(k) == expected ? 1.0F : 0.0F));
            if (legal_set != nullptr) {
                const bool inside = std::find(legal_set->begin(), legal_set->end(), allowed[k]) != legal_set->end();
                delta += slot_weight[slot] * consistency_weight * (probs[k] - (inside ? probs[k] / legal_mass : 0.0F));
            }
            grad[off_bias_ + token] += delta;
            for (std::size_t a = 0; a < d; ++a) {
                grad[off_out_ + token * d + a] += delta * hidden[a];
                dh[a] += delta * params_[off_out_ + token * d + a];
            }
        }
        for (std::size_t a = 0; a < d; ++a) {
            dz[slot * d + a] = cache.pre[slot * d + a] > 0.0F ? dh[a] : 0.0F;
        }
        active[slot] = 1;
    }
    // 活性化前の値 z から、文脈・位置・埋め込み・混合行列へ戻す
    std::vector<float> dcontext(d, 0.0F);
    std::vector<float> dsum(d, 0.0F);
    std::vector<float> mixed(d);
    std::vector<float> dmixed(d);
    const float inverse = 1.0F / static_cast<float>(n - 1);
    for (std::size_t slot = 0; slot < n; ++slot) {
        if (active[slot] == 0) {
            continue;
        }
        const std::size_t token = noisy[slot];
        const float* dzi = &dz[slot * d];
        const float* embedding = &params_[off_token_ + token * d];
        for (std::size_t b = 0; b < d; ++b) {
            mixed[b] = (cache.sum_embedding[b] - embedding[b]) * inverse;
            dmixed[b] = 0.0F;
        }
        for (std::size_t a = 0; a < d; ++a) {
            dcontext[a] += dzi[a];
            grad[off_pos_ + slot * d + a] += dzi[a];
            grad[off_token_ + token * d + a] += dzi[a];
            for (std::size_t b = 0; b < d; ++b) {
                grad[off_mix_ + a * d + b] += dzi[a] * mixed[b];
                dmixed[b] += params_[off_mix_ + a * d + b] * dzi[a];
            }
        }
        for (std::size_t b = 0; b < d; ++b) {
            dsum[b] += dmixed[b] * inverse;
            grad[off_token_ + token * d + b] -= dmixed[b] * inverse;
        }
    }
    for (std::size_t slot = 0; slot < n; ++slot) {
        const std::size_t token = noisy[slot];
        for (std::size_t a = 0; a < d; ++a) {
            grad[off_token_ + token * d + a] += dsum[a];
        }
    }
    for (std::size_t square = 0; square < 81; ++square) {
        const std::size_t row = off_state_ + (square * kPieceKinds + (root[square] - kPieceBase)) * d;
        for (std::size_t a = 0; a < d; ++a) {
            grad[row + a] += dcontext[a];
        }
    }
    for (std::size_t slot = 0; slot < kHandSlots; ++slot) {
        const std::size_t row = off_hand_ + (slot * kCountKinds + (root[81 + slot] - kCountBase)) * d;
        for (std::size_t a = 0; a < d; ++a) {
            grad[row + a] += dcontext[a];
        }
    }
    const std::size_t turn_row = off_turn_ + static_cast<std::size_t>(root[95] - kTurnBase) * d;
    for (std::size_t a = 0; a < d; ++a) {
        grad[turn_row + a] += dcontext[a];
    }
    for (std::size_t index = 0; index < config_.history_moves * kMoveTokens; ++index) {
        const std::size_t token = root[kStateTokens + index];
        for (std::size_t a = 0; a < d; ++a) {
            grad[off_token_ + token * d + a] += dcontext[a];
            grad[off_history_ + index * d + a] += dcontext[a];
        }
    }
    return loss;
}

/*
{
  "責務": { "DiffusionModel::serialize": "構成と重みを文字列へ保存する" },
  "戻り値": { "bytes": "保存形式（先頭 4 文字 KDSM、版、構成、重み）" }
}
*/
std::string DiffusionModel::serialize() const {
    std::string out = "KDSM";
    // K=0 は版 1（従来と同じ指紋）、K>0 は版 2 で K を追加する
    write_u64(out, config_.history_moves == 0 ? 1 : 2);
    write_u64(out, static_cast<std::uint64_t>(config_.layout.variant));
    write_u64(out, config_.layout.horizon);
    write_u64(out, config_.hidden);
    write_u64(out, config_.seed);
    if (config_.history_moves != 0) {
        write_u64(out, config_.history_moves);
    }
    write_u64(out, params_.size());
    for (const float value : params_) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        for (int shift = 0; shift < 32; shift += 8) {
            out.push_back(static_cast<char>((bits >> shift) & 0xFFU));
        }
    }
    return out;
}

/*
{
  "責務": { "DiffusionModel::deserialize": "保存形式からモデルを復元する" },
  "引数": { "bytes": "保存形式" },
  "戻り値": { "model": "復元したモデル" },
  "エラー": { "std::invalid_argument": "形式・長さが不正" }
}
*/
DiffusionModel DiffusionModel::deserialize(std::string_view bytes) {
    if (bytes.size() < 4 || bytes.substr(0, 4) != "KDSM") {
        throw std::invalid_argument("diffusearch model bytes have a bad header");
    }
    std::size_t offset = 4;
    const std::uint64_t version = read_u64(bytes, offset);
    if (version != 1 && version != 2) {
        throw std::invalid_argument("diffusearch model bytes have an unknown version");
    }
    DiffusionModelConfig config;
    const std::uint64_t variant = read_u64(bytes, offset);
    if (variant > 2) {
        throw std::invalid_argument("diffusearch model bytes have an unknown variant");
    }
    config.layout.variant = static_cast<SequenceVariant>(variant);
    config.layout.horizon = static_cast<std::uint32_t>(read_u64(bytes, offset));
    config.hidden = static_cast<std::uint32_t>(read_u64(bytes, offset));
    config.seed = read_u64(bytes, offset);
    if (version == 2) {
        config.history_moves = static_cast<std::uint32_t>(read_u64(bytes, offset));
    }
    const std::uint64_t count = read_u64(bytes, offset);
    DiffusionModel model(config);
    if (count != model.params_.size() || bytes.size() != offset + count * 4) {
        throw std::invalid_argument("diffusearch model bytes have a wrong parameter count");
    }
    for (float& value : model.params_) {
        std::uint32_t bits = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            bits |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset++])) << shift;
        }
        std::memcpy(&value, &bits, sizeof(bits));
    }
    return model;
}

/*
{
  "責務": { "DiffusionModel::fingerprint": "構成と重みの指紋を返す" },
  "戻り値": { "fingerprint": "FNV-1a の 16 桁の 16 進" }
}
*/
std::string DiffusionModel::fingerprint() const {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char ch : serialize()) {
        hash = (hash ^ static_cast<unsigned char>(ch)) * 1099511628211ULL;
    }
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int index = 15; index >= 0; --index) {
        text[static_cast<std::size_t>(index)] = kDigits[hash & 0xFU];
        hash >>= 4;
    }
    return text;
}

/*
{
  "責務": { "train_model": "系列を吸収型の離散拡散で破損させ、復元損失でモデルを学習する" },
  "引数": { "model": "学習するモデル", "records": "系列", "indices": "学習に使う添字", "config": "設定" },
  "戻り値": { "report": "学習の記録" },
  "副作用": { "model": "重みが更新される" },
  "エラー": { "std::invalid_argument": "indices が空、系列が配置と合わない、または設定が不正" }
}
*/
TrainReport train_model(DiffusionModel& model, std::span<const SequenceRecord> records,
                        std::span<const std::size_t> indices, const TrainConfig& config) {
    if (indices.empty() || config.epochs == 0 || config.batch_size == 0 || config.chunk_size == 0 ||
        !(config.learning_rate > 0.0F) || !(config.min_mask_ratio > 0.0) || config.min_mask_ratio > 1.0) {
        throw std::invalid_argument("diffusearch train config or indices are invalid");
    }
    const FutureLayout layout = model.config().layout;
    const std::size_t slots = layout.slot_count();
    for (const std::size_t index : indices) {
        if (index >= records.size() || records[index].future.size() != slots) {
            throw std::invalid_argument("diffusearch record does not match the model layout");
        }
    }
    // 整合性 loss を使う時だけ、教師の未来を Core で進めて各着手スロットの合法トークン集合を作る
    std::vector<std::vector<std::vector<Token>>> legal(records.size());
    if (config.consistency_weight > 0.0F) {
        for (const std::size_t index : indices) {
            legal[index] = legal_token_sets(records[index], layout);
        }
    }
    const std::size_t history_slots = model.config().history_moves * kMoveTokens;
    TrainReport report;
    report.device = select_compute_device(config.compute, gpu_backend_available(), std::thread::hardware_concurrency(),
                                          config.workers);
    report.samples = indices.size();

    std::vector<float> base_weight(slots, 1.0F);
    double total_weight = 0.0;
    for (std::size_t slot = 0; slot < slots; ++slot) {
        if (is_action_kind(layout.slot_kind(slot))) {
            base_weight[slot] = config.action_weight;
        }
        total_weight += base_weight[slot];
    }
    const std::size_t param_count = model.parameters().size();
    std::vector<float> adam_m(param_count, 0.0F);
    std::vector<float> adam_v(param_count, 0.0F);
    std::vector<float> total_grad(param_count);
    const std::size_t max_chunks = (config.batch_size + config.chunk_size - 1) / config.chunk_size;
    std::vector<std::vector<float>> chunk_grad(max_chunks, std::vector<float>(param_count));
    std::vector<double> chunk_loss(max_chunks);
    std::vector<std::size_t> order(indices.begin(), indices.end());
    std::uint64_t adam_step = 0;

    for (std::uint32_t epoch = 0; epoch < config.epochs; ++epoch) {
        // エポックごとに seed 付きで並べ替える（Fisher-Yates）
        std::uint64_t shuffle_state = config.seed * 0x100000001B3ULL + epoch;
        for (std::size_t i = order.size(); i > 1; --i) {
            std::swap(order[i - 1], order[static_cast<std::size_t>(next_random(shuffle_state) % i)]);
        }
        double epoch_loss = 0.0;
        for (std::size_t start = 0; start < order.size(); start += config.batch_size) {
            const std::size_t batch_end = std::min<std::size_t>(order.size(), start + config.batch_size);
            const std::size_t batch = batch_end - start;
            const std::size_t chunks = (batch + config.chunk_size - 1) / config.chunk_size;
            // 1 つの塊の勾配を計算する。塊ごとに独立した領域へ書くので並列に実行できる
            const auto run_chunk = [&](std::size_t chunk) {
                std::vector<float>& grad = chunk_grad[chunk];
                std::fill(grad.begin(), grad.end(), 0.0F);
                double loss = 0.0;
                ForwardCache cache;
                std::vector<Token> noisy(slots);
                std::vector<float> weight(slots);
                const std::size_t first = start + chunk * config.chunk_size;
                const std::size_t last = std::min(batch_end, first + config.chunk_size);
                for (std::size_t position = first; position < last; ++position) {
                    const std::size_t record_index = order[position];
                    const SequenceRecord& record = records[record_index];
                    std::uint64_t rng = config.seed ^
                                        ((static_cast<std::uint64_t>(epoch) + 1) * 0x9E3779B97F4A7C15ULL) ^
                                        ((static_cast<std::uint64_t>(record_index) + 1) * 0xC2B2AE3D27D4EB4FULL);
                    // 破損率 t を引き、未来の各トークンを確率 t で MASK にする。現在局面は破損しない
                    const double t = config.min_mask_ratio + (1.0 - config.min_mask_ratio) * uniform01(rng);
                    std::size_t masked = 0;
                    for (std::size_t slot = 0; slot < slots; ++slot) {
                        if (uniform01(rng) < t) {
                            noisy[slot] = kMaskToken;
                            ++masked;
                        } else {
                            noisy[slot] = record.future[slot];
                        }
                    }
                    if (masked == 0) {
                        const std::size_t slot = static_cast<std::size_t>(next_random(rng) % slots);
                        noisy[slot] = kMaskToken;
                    }
                    const float scale = static_cast<float>((config.inverse_t_weight ? 1.0 / t : 1.0) / total_weight);
                    for (std::size_t slot = 0; slot < slots; ++slot) {
                        weight[slot] = base_weight[slot] * scale;
                    }
                    std::vector<Token> condition(record.root.begin(), record.root.end());
                    condition.insert(condition.end(), record.history.begin(), record.history.end());
                    condition.resize(kStateTokens + history_slots, kPadToken);
                    loss += model.accumulate_gradient(condition, noisy, record.future, weight, cache, grad,
                                                      legal[record_index], config.consistency_weight);
                }
                chunk_loss[chunk] = loss;
            };
            const unsigned workers = static_cast<unsigned>(std::min<std::size_t>(report.device.workers, chunks));
            if (workers <= 1) {
                for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
                    run_chunk(chunk);
                }
            } else {
                std::atomic<std::size_t> next_chunk{0};
                std::vector<std::thread> threads;
                for (unsigned worker = 0; worker < workers; ++worker) {
                    threads.emplace_back([&] {
                        for (std::size_t chunk = next_chunk.fetch_add(1); chunk < chunks;
                             chunk = next_chunk.fetch_add(1)) {
                            run_chunk(chunk);
                        }
                    });
                }
                for (std::thread& thread : threads) {
                    thread.join();
                }
            }
            // 塊の順に足して、スレッド数に依らず同じ和にする
            std::fill(total_grad.begin(), total_grad.end(), 0.0F);
            for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
                for (std::size_t p = 0; p < param_count; ++p) {
                    total_grad[p] += chunk_grad[chunk][p];
                }
                epoch_loss += chunk_loss[chunk];
            }
            const float inverse_batch = 1.0F / static_cast<float>(batch);
            double norm_sq = 0.0;
            for (float& value : total_grad) {
                value *= inverse_batch;
                norm_sq += static_cast<double>(value) * value;
            }
            float clip_scale = 1.0F;
            const double norm = std::sqrt(norm_sq);
            if (config.gradient_clip > 0.0F && norm > config.gradient_clip) {
                clip_scale = static_cast<float>(config.gradient_clip / norm);
            }
            // Adam の更新
            ++adam_step;
            const float beta1 = 0.9F;
            const float beta2 = 0.999F;
            const float correction1 = 1.0F - std::pow(beta1, static_cast<float>(adam_step));
            const float correction2 = 1.0F - std::pow(beta2, static_cast<float>(adam_step));
            std::vector<float>& params = model.parameters();
            for (std::size_t p = 0; p < param_count; ++p) {
                const float g = total_grad[p] * clip_scale;
                adam_m[p] = beta1 * adam_m[p] + (1.0F - beta1) * g;
                adam_v[p] = beta2 * adam_v[p] + (1.0F - beta2) * g * g;
                params[p] -=
                    config.learning_rate * (adam_m[p] / correction1) / (std::sqrt(adam_v[p] / correction2) + 1e-8F);
            }
            ++report.steps;
        }
        report.epoch_loss.push_back(epoch_loss / static_cast<double>(order.size()));
    }
    return report;
}

} // namespace kadoka::shogi::diffusearch
