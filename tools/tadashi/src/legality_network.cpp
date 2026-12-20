#include "kadoka/tadashi/legality_network.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::shogi::tadashi {

namespace {

// 盤面の升番号。Square の (file, rank) を 0 から 80 の番号へ写す。
constexpr std::size_t square_index(Square square) {
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

// 持ち駒の段階を頭打ちにする上限。段階数は5（0, 1, 2, 3, 4以上）。
constexpr std::uint32_t kHandCountCap = 4;
constexpr std::size_t kHandBins = kHandCountCap + 1;
// 盤面特徴量の内、持ち駒の範囲の先頭番号。
constexpr std::size_t kHandFeatureBase = kSquareCount * 28;
// 手番の特徴量の先頭番号。
constexpr std::size_t kSideFeatureBase = kHandFeatureBase + 14 * kHandBins;
// 行動特徴量の先頭番号。
constexpr std::size_t kActionFeatureBase = kBoardFeatureCount;

/*
{
  "責務": { "relu": "ReLU 活性化を適用する" },
  "引数": { "x": "入力値" },
  "戻り値": { "y": "max(0, x)" }
}
*/
inline float relu(float x) noexcept {
    return x > 0.0f ? x : 0.0f;
}

/*
{
  "責務": { "parse_float": "16進表記を含む浮動小数の文字列を strtof で読み、失敗を例外にする" },
  "引数": { "token": "読む文字列" },
  "戻り値": { "value": "読んだ値" },
  "エラー": { "std::invalid_argument": "全体を数値として読めない" }
}
*/
float parse_float(const std::string& token) {
    char* end = nullptr;
    errno = 0;
    const float value = std::strtof(token.c_str(), &end);
    if (end == token.c_str() || *end != '\0' || errno == ERANGE) {
        throw std::invalid_argument("invalid float token in legality checkpoint");
    }
    return value;
}

} // namespace

/*
{
  "責務": { "encode_action": "Move を行動語彙の番号へ写す。Core の型を教師として使わず、手の形だけを番号にする" },
  "処理": [
    "盤上の手は始点の升番号、打ちは81から始まる打ち駒番号を始点符号にする",
    "終点の升番号と成りの有無を合わせて 0 から kActionCount-1 の番号にする"
  ],
  "引数": { "move": "符号化する手" },
  "戻り値": { "id": "行動語彙の番号" },
  "エラー": { "std::invalid_argument": "打ち駒種が歩から飛車の範囲外、または升が不正" }
}
*/
ActionId encode_action(const Move& move) {
    if (!move.to.valid()) {
        throw std::invalid_argument("move destination is outside the board");
    }
    std::size_t from_code = 0;
    if (move.from.has_value()) {
        if (!move.from->valid()) {
            throw std::invalid_argument("move source is outside the board");
        }
        from_code = square_index(*move.from);
    } else {
        const auto drop = static_cast<std::size_t>(move.drop_piece);
        if (drop < 1 || drop > kDropTypeCount) {
            throw std::invalid_argument("drop piece is outside pawn..rook");
        }
        from_code = kSquareCount + (drop - 1);
    }
    const std::size_t value = (from_code * kSquareCount + square_index(move.to)) * 2 + (move.promote ? 1U : 0U);
    return static_cast<ActionId>(value);
}

/*
{
  "責務": { "decode_action": "行動語彙の番号を Move へ戻す。encode_action の逆写像" },
  "引数": { "id": "行動語彙の番号" },
  "戻り値": { "move": "対応する Move" },
  "エラー": { "std::out_of_range": "番号が語彙の範囲外" }
}
*/
Move decode_action(ActionId id) {
    if (id >= kActionCount) {
        throw std::out_of_range("action id is outside the vocabulary");
    }
    Move move{};
    const std::size_t promote = id % 2;
    const std::size_t rest = id / 2;
    const std::size_t to = rest % kSquareCount;
    const std::size_t from_code = rest / kSquareCount;
    move.to = Square{static_cast<std::uint8_t>(to / 9 + 1), static_cast<std::uint8_t>(to % 9 + 1)};
    move.promote = promote == 1;
    if (from_code < kSquareCount) {
        move.from = Square{static_cast<std::uint8_t>(from_code / 9 + 1), static_cast<std::uint8_t>(from_code % 9 + 1)};
    } else {
        move.drop_piece = static_cast<PieceType>(from_code - kSquareCount + 1);
    }
    return move;
}

/*
{
  "責務": { "board_features": "局面を盤面・持ち駒・手番の観測特徴量の有効な番号の列へ写す（Level 1 の object 表現）" },
  "処理": [
    "升ごとに駒の色と駒種を one-hot の番号にする。空の升は特徴量を持たない",
    "持ち駒は色と駒種ごとに、枚数を 0 から 4 で頭打ちにした段階の番号にする",
    "手番を黒か白かの番号にする"
  ],
  "引数": { "position": "観測する局面" },
  "戻り値": { "features": "有効な特徴量番号の列" }
}
*/
std::vector<std::uint32_t> board_features(const Position& position) {
    std::vector<std::uint32_t> features;
    features.reserve(64);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.empty()) {
                continue;
            }
            const std::size_t color_offset = piece.color == Color::Black ? 0 : 14;
            const std::size_t piece_offset = static_cast<std::size_t>(piece.type) - 1;
            features.push_back(static_cast<std::uint32_t>(square_index(square) * 28 + color_offset + piece_offset));
        }
    }
    for (std::size_t color = 0; color < 2; ++color) {
        for (std::size_t type = 0; type < 7; ++type) {
            const std::uint8_t count = color == 0 ? position.hands().black[type] : position.hands().white[type];
            const std::size_t bin = std::min<std::uint32_t>(count, kHandCountCap);
            features.push_back(static_cast<std::uint32_t>(kHandFeatureBase + (color * 7 + type) * kHandBins + bin));
        }
    }
    features.push_back(
        static_cast<std::uint32_t>(kSideFeatureBase + (position.side_to_move() == Color::Black ? 0 : 1)));
    return features;
}

/*
{
  "責務": { "action_features": "行動語彙の番号を、ネットワークへ入る行動の one-hot 特徴量の番号へ写す" },
  "引数": { "id": "行動語彙の番号" },
  "戻り値": { "features": "始点、終点、成りの3つの特徴量番号" },
  "エラー": { "std::out_of_range": "番号が語彙の範囲外" }
}
*/
std::array<std::uint32_t, 3> action_features(ActionId id) {
    if (id >= kActionCount) {
        throw std::out_of_range("action id is outside the vocabulary");
    }
    const std::size_t promote = id % 2;
    const std::size_t rest = id / 2;
    const std::size_t to = rest % kSquareCount;
    const std::size_t from_code = rest / kSquareCount;
    return {
        static_cast<std::uint32_t>(kActionFeatureBase + from_code),
        static_cast<std::uint32_t>(kActionFeatureBase + kFromCodeCount + to),
        static_cast<std::uint32_t>(kActionFeatureBase + kFromCodeCount + kSquareCount + promote),
    };
}

/*
{
  "責務": { "LegalityNetwork": "設定に従い乱数で初期化したネットワークを作る" },
  "処理": [
    "重みは一様分布 [-init_scale, init_scale] で、バイアスは 0 で初期化する",
    "同じ seed と設定なら同じ重みになる"
  ],
  "引数": { "config": "隠れ層の幅と初期化の設定" },
  "エラー": { "std::invalid_argument": "隠れ層の幅が 0" }
}
*/
LegalityNetwork::LegalityNetwork(NetworkConfig config) {
    if (config.hidden == 0) {
        throw std::invalid_argument("hidden width must be positive");
    }
    std::mt19937_64 rng(config.seed);
    std::uniform_real_distribution<float> dist(-config.init_scale, config.init_scale);
    params_.hidden = config.hidden;
    params_.feature_weights.resize(kFeatureCount * config.hidden);
    for (float& weight : params_.feature_weights) {
        weight = dist(rng);
    }
    params_.hidden_bias.assign(config.hidden, 0.0f);
    params_.legal_weights.resize(config.hidden);
    for (float& weight : params_.legal_weights) {
        weight = dist(rng);
    }
    params_.proposal_weights.resize(config.hidden);
    for (float& weight : params_.proposal_weights) {
        weight = dist(rng);
    }
}

/*
{
  "責務": { "parameters": "学習器が読むためのパラメータ一式を返す" },
  "戻り値": { "params": "パラメータの参照" }
}
*/
const NetworkParameters& LegalityNetwork::parameters() const noexcept {
    return params_;
}

/*
{
  "責務": { "mutable_parameters": "学習器が直接更新するためのパラメータ一式を返す" },
  "戻り値": { "params": "パラメータの参照" }
}
*/
NetworkParameters& LegalityNetwork::mutable_parameters() noexcept {
    return params_;
}

/*
{
  "責務": { "base_hidden": "盤面特徴量だけの隠れ前活性（b1 + 盤面行の和）を作る" },
  "引数": { "board_features": "board_features の結果" },
  "戻り値": { "base": "長さ hidden の前活性" }
}
*/
std::vector<float> LegalityNetwork::base_hidden(const std::vector<std::uint32_t>& board_features) const {
    const std::size_t hidden = params_.hidden;
    std::vector<float> base = params_.hidden_bias;
    for (std::uint32_t feature : board_features) {
        const float* row = params_.feature_weights.data() + static_cast<std::size_t>(feature) * hidden;
        for (std::size_t k = 0; k < hidden; ++k) {
            base[k] += row[k];
        }
    }
    return base;
}

/*
{
  "責務": { "action_preactivation": "盤面の前活性に行動の行を足し、行動ごとの隠れ前活性を作る" },
  "引数": { "base": "base_hidden の結果", "action": "行動語彙の番号", "pre": "長さ hidden の出力先" },
  "副作用": { "pre": "上書きされる" }
}
*/
void LegalityNetwork::action_preactivation(const std::vector<float>& base, ActionId action, float* pre) const {
    const std::size_t hidden = params_.hidden;
    std::copy(base.begin(), base.begin() + static_cast<std::ptrdiff_t>(hidden), pre);
    for (std::uint32_t feature : action_features(action)) {
        const float* row = params_.feature_weights.data() + static_cast<std::size_t>(feature) * hidden;
        for (std::size_t k = 0; k < hidden; ++k) {
            pre[k] += row[k];
        }
    }
}

/*
{
  "責務": { "legal_logit": "隠れ前活性から合法性ヘッドの logit を求める" },
  "引数": { "pre": "長さ hidden の前活性" },
  "戻り値": { "logit": "合法の logit" }
}
*/
float LegalityNetwork::legal_logit(const float* pre) const noexcept {
    float sum = params_.legal_bias;
    for (std::size_t k = 0; k < params_.hidden; ++k) {
        sum += params_.legal_weights[k] * relu(pre[k]);
    }
    return sum;
}

/*
{
  "責務": { "proposal_logit": "隠れ前活性から提案ヘッドの選好 logit を求める" },
  "引数": { "pre": "長さ hidden の前活性" },
  "戻り値": { "logit": "行動の選好 logit" }
}
*/
float LegalityNetwork::proposal_logit(const float* pre) const noexcept {
    float sum = params_.proposal_bias;
    for (std::size_t k = 0; k < params_.hidden; ++k) {
        sum += params_.proposal_weights[k] * relu(pre[k]);
    }
    return sum;
}

/*
{
  "責務": { "serialize": "パラメータを text 形式へ書き出す（浮動小数は %a で完全に復元する）" },
  "処理": [
    "ヘッダ行に版、隠れ層の幅、重みの個数を書く",
    "続けて全パラメータを %a の16進表記で書く"
  ],
  "戻り値": { "text": "チェックポイントの本文" }
}
*/
std::string LegalityNetwork::serialize() const {
    std::ostringstream out;
    out << "TADASHI_LEGALITY_V1 hidden " << params_.hidden << " features " << kFeatureCount << "\n";
    auto write_block = [&out](const std::vector<float>& values) {
        char buffer[64];
        for (float value : values) {
            std::snprintf(buffer, sizeof(buffer), "%a", static_cast<double>(value));
            out << buffer << "\n";
        }
    };
    write_block(params_.feature_weights);
    write_block(params_.hidden_bias);
    write_block(params_.legal_weights);
    write_block({params_.legal_bias});
    write_block(params_.proposal_weights);
    write_block({params_.proposal_bias});
    return out.str();
}

/*
{
  "責務": { "deserialize": "serialize の出力を読み戻す" },
  "引数": { "text": "チェックポイントの本文" },
  "戻り値": { "network": "復元したネットワーク" },
  "エラー": { "std::invalid_argument": "ヘッダ、次元、または数値が不正" }
}
*/
LegalityNetwork LegalityNetwork::deserialize(const std::string& text) {
    std::istringstream in(text);
    std::string magic;
    std::string hidden_key;
    std::string features_key;
    std::size_t hidden = 0;
    std::size_t features = 0;
    if (!(in >> magic >> hidden_key >> hidden >> features_key >> features) || magic != "TADASHI_LEGALITY_V1" ||
        hidden_key != "hidden" || features_key != "features" || hidden == 0 || features != kFeatureCount) {
        throw std::invalid_argument("invalid legality checkpoint header");
    }
    LegalityNetwork network(NetworkConfig{hidden, 1, 0.0f});
    NetworkParameters& params = network.mutable_parameters();
    auto read_block = [&in](std::vector<float>& values) {
        for (float& value : values) {
            std::string token;
            if (!(in >> token)) {
                throw std::invalid_argument("legality checkpoint is truncated");
            }
            value = parse_float(token);
        }
    };
    read_block(params.feature_weights);
    read_block(params.hidden_bias);
    read_block(params.legal_weights);
    std::vector<float> legal_bias(1);
    read_block(legal_bias);
    params.legal_bias = legal_bias[0];
    read_block(params.proposal_weights);
    std::vector<float> proposal_bias(1);
    read_block(proposal_bias);
    params.proposal_bias = proposal_bias[0];
    std::string trailing;
    if (in >> trailing) {
        throw std::invalid_argument("legality checkpoint has trailing data");
    }
    return network;
}

} // namespace kadoka::shogi::tadashi
