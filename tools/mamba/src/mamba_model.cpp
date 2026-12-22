#include "kadoka/mamba/mamba_model.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/mamba/move_token.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kadoka::mamba {

namespace {

/*
{
  "責務": { "splitmix64": "シード値から決定的な 64 ビット乱数列を1つ進める" },
  "処理": ["状態に定数を足し、ビットを混ぜて返す"],
  "引数": { "state": "乱数の内部状態（呼び出しごとに進む）" },
  "戻り値": { "value": "64 ビットの乱数" },
  "副作用": { "state": "内部状態を1つ進める" },
  "エラー": {}
}
*/
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "uniform_symmetric": "[-scale, scale) の一様乱数を1つ作る" },
  "引数": {
    "state": "乱数の内部状態（進む）",
    "scale": "振幅"
  },
  "戻り値": { "value": "一様乱数" },
  "副作用": { "state": "内部状態を進める" },
  "エラー": {}
}
*/
float uniform_symmetric(std::uint64_t& state, double scale) {
    const double unit = static_cast<double>(splitmix64(state) >> 11) * (1.0 / 9007199254740992.0);
    return static_cast<float>((2.0 * unit - 1.0) * scale);
}

/*
{
  "責務": { "find_move_between": "連続する2つの局面を結ぶ合法手を、前の局面の合法手から探す" },
  "処理": [
    "前の局面の合法手を生成順に1つずつ指す",
    "指した結果が後の局面と盤面・持ち駒・手番で一致する手を返す"
  ],
  "引数": {
    "before": "前の局面",
    "after": "後の局面"
  },
  "戻り値": { "move": "一致する合法手。無ければ空" },
  "副作用": {},
  "エラー": {},
  "補足": ["手数（ply）は比べない。同じ局面を結ぶ手が複数ある時は生成順で先の手を使う"]
}
*/
std::optional<shogi::Move> find_move_between(const shogi::Position& before, const shogi::Position& after) {
    for (const shogi::Move& move : shogi::generate_legal_moves(before)) {
        if (shogi::detail::same_position(before.after_move(move), after)) {
            return move;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "make_step_token": "着手の特徴と局面の要約を連結し、1手分の SSM 入力にする" },
  "引数": {
    "move_part": "着手の特徴（大きさは kMoveTokenDim）",
    "board_part": "局面の要約（大きさは kBoardTokenDim）"
  },
  "戻り値": { "token": "連結した入力（大きさは kStepTokenDim）" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<float> make_step_token(std::span<const float> move_part, std::span<const float> board_part) {
    std::vector<float> token;
    token.reserve(move_part.size() + board_part.size());
    token.insert(token.end(), move_part.begin(), move_part.end());
    token.insert(token.end(), board_part.begin(), board_part.end());
    return token;
}

} // namespace

MambaModel::MambaModel(MambaConfig config)
    : config_(config), ssm_(SsmConfig{kStepTokenDim, config.channels, config.state_dim}, config.seed) {
    if (!(config.cp_scale > 0.0) || !std::isfinite(config.cp_scale)) {
        throw std::invalid_argument("cp_scale must be a finite positive value");
    }

    // Policy の双線形の重みは入力の大きさで桁を揃える（仮の値 #550）
    std::uint64_t rng = config.seed ^ 0x5DEECE66DULL;
    const double policy_scale = 1.0 / std::sqrt(static_cast<double>(kMoveTokenDim));
    w_policy_.resize(config.channels * kMoveTokenDim);
    for (float& value : w_policy_) {
        value = uniform_symmetric(rng, policy_scale);
    }

    // WDL の重み（仮の値 #550）
    const double wdl_scale = 1.0 / std::sqrt(static_cast<double>(config.channels));
    w_wdl_.resize(3 * config.channels);
    for (float& value : w_wdl_) {
        value = uniform_symmetric(rng, wdl_scale);
    }
    for (float& value : b_wdl_) {
        value = 0.0f;
    }
}

ReplayResult MambaModel::replay(std::span<const shogi::Position> positions) const {
    if (positions.empty()) {
        throw std::invalid_argument("history must not be empty");
    }

    SsmState state = ssm_.initial_state();
    // 先頭の局面は着手が無いので、着手の特徴を 0 にして局面の要約だけを入れる
    const std::vector<float> zero_move(kMoveTokenDim, 0.0f);
    const std::vector<float> first_board = encode_board_token(positions.front());
    std::vector<float> output = ssm_.step(state, make_step_token(zero_move, first_board));

    // 以降は連続する局面の対から着手を復元し、因果的に1手ずつ進める
    for (std::size_t index = 1; index < positions.size(); ++index) {
        const std::optional<shogi::Move> move = find_move_between(positions[index - 1], positions[index]);
        if (!move) {
            throw std::invalid_argument("consecutive history positions are not linked by a legal move");
        }
        const std::vector<float> move_token = encode_move_token(positions[index - 1], *move);
        const std::vector<float> board_token = encode_board_token(positions[index]);
        output = ssm_.step(state, make_step_token(move_token, board_token));
    }
    return ReplayResult{std::move(state), std::move(output)};
}

float MambaModel::policy_logit(std::span<const float> output, const shogi::Position& position,
                               const shogi::Move& move) const {
    if (output.size() != config_.channels) {
        throw std::invalid_argument("policy output size mismatch");
    }
    const std::vector<float> token = encode_move_token(position, move);

    // logit = Σ_c y[c] × Σ_j M[c][j] φ(m)[j]（双線形形式）
    float logit = 0.0f;
    for (std::size_t c = 0; c < config_.channels; ++c) {
        float projected = 0.0f;
        const float* row = w_policy_.data() + c * kMoveTokenDim;
        for (std::size_t j = 0; j < kMoveTokenDim; ++j) {
            projected += row[j] * token[j];
        }
        logit += output[c] * projected;
    }
    return logit;
}

WdlOutput MambaModel::wdl(std::span<const float> output) const {
    if (output.size() != config_.channels) {
        throw std::invalid_argument("wdl output size mismatch");
    }

    // 3 つの線形値を作り、最大値を引いてから指数を取って正規化する
    std::array<float, 3> logits{};
    for (std::size_t k = 0; k < 3; ++k) {
        float sum = b_wdl_[k];
        for (std::size_t c = 0; c < config_.channels; ++c) {
            sum += w_wdl_[k * config_.channels + c] * output[c];
        }
        logits[k] = sum;
    }
    const float peak = std::max({logits[0], logits[1], logits[2]});
    std::array<float, 3> weights{};
    float total = 0.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        weights[k] = std::exp(logits[k] - peak);
        total += weights[k];
    }
    return WdlOutput{weights[0] / total, weights[1] / total, weights[2] / total};
}

std::int32_t MambaModel::score_cp(const WdlOutput& wdl) const {
    // NaN や無限大の確率は lround で不定値になるため、丸める前に拒否する
    if (!std::isfinite(wdl.win) || !std::isfinite(wdl.loss) || !std::isfinite(wdl.draw)) {
        throw std::invalid_argument("wdl must be finite");
    }
    return static_cast<std::int32_t>(std::lround(config_.cp_scale * static_cast<double>(wdl.win - wdl.loss)));
}

} // namespace kadoka::mamba
