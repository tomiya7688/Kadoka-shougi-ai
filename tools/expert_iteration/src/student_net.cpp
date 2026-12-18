#include "kadoka/expert_iteration/student_net.hpp"

#include <cmath>
#include <fstream>
#include <sstream>

namespace kadoka::expert_iteration {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   "責務": "升を 0 から 80 の番号にする（1一が0、9九が80）",
//   "引数": {"square": "升"},
//   "戻り値": "番号"
// }
int raw_index(const Square& square) {
    return (square.rank - 1) * 9 + (square.file - 1);
}

// {
//   "責務": "手番側の向きに揃えた升の番号を返す（後手番は盤を180度回す）",
//   "引数": {"color": "手番の色", "raw": "raw_index の番号"},
//   "戻り値": "揃えた番号"
// }
int oriented(Color color, int raw) {
    return color == Color::Black ? raw : 80 - raw;
}

// {
//   "責務": "重みファイルの1行（名前、件数、値の列）を読み、値を配列に入れる",
//   "処理": ["1: 名前と件数を読む", "2: 件数と値の数が合うか確かめる"],
//   "引数": {"line": "1行", "name": "期待する名前", "count": "期待する件数", "out": "出力先"},
//   "戻り値": "成功なら真"
// }
bool read_row(const std::string& line, const std::string& name, std::size_t count, std::vector<float>& out) {
    std::istringstream in(line);
    std::string tag;
    std::size_t n = 0;
    in >> tag >> n;
    if (tag != name || n != count) return false;
    out.assign(count, 0.0f);
    for (std::size_t i = 0; i < count; ++i) {
        if (!(in >> out[i])) return false;
    }
    return true;
}

// {
//   "責務": "GELU（誤差関数版）を計算する",
//   "引数": {"x": "入力"},
//   "戻り値": "GELU(x)"
// }
float gelu(float x) {
    return 0.5f * x * (1.0f + std::erf(x / std::sqrt(2.0f)));
}

}  // namespace

/*
{
  "責務": "将棋の局面を、手番側から見た固定長の特徴量（176 次元の 0/1）にする",
  "処理": ["1: 盤の升ごとに自駒と相手駒を立てる", "2: 持ち駒の枚数を自分と相手で並べる"],
  "引数": {"position": "局面"},
  "戻り値": "176 次元の特徴量"
}
*/
std::vector<float> position_features(const Position& position) {
    std::vector<float> f(kFeatureDim, 0.0f);
    const Color me = position.side_to_move();
    for (int raw = 0; raw < 81; ++raw) {
        const Square square{static_cast<std::uint8_t>(raw % 9 + 1), static_cast<std::uint8_t>(raw / 9 + 1)};
        const auto& piece = position.at(square);
        if (piece.empty()) continue;
        const int o = oriented(me, raw);
        f[(piece.color == me ? 0 : 81) + o] = 1.0f;
    }
    static constexpr PieceType kHand[7] = {PieceType::Pawn,   PieceType::Lance, PieceType::Knight, PieceType::Silver,
                                          PieceType::Gold,   PieceType::Bishop, PieceType::Rook};
    for (std::size_t k = 0; k < 7; ++k) {
        f[162 + k] = static_cast<float>(position.hand_count(me, kHand[k]));
        f[169 + k] = static_cast<float>(position.hand_count(kadoka::shogi::opposite(me), kHand[k]));
    }
    return f;
}

/*
{
  "責務": "移動先の升を、手番側から見た方策の番号にする",
  "処理": ["1: 後手番なら升を 180 度回す", "2: 0 から 80 の番号にする"],
  "引数": {"position": "局面", "to": "移動先の升"},
  "戻り値": "方策番号（範囲外は -1）"
}
*/
int policy_index_of(const Position& position, const Square& to) {
    if (!to.valid()) return -1;
    return oriented(position.side_to_move(), raw_index(to));
}

/*
{
  "責務": "テキストの重みファイルを読み込む（ヘッダ、次元、各行の名前と値）",
  "処理": ["1: ヘッダと次元を読む", "2: 各配列の行を順に読む", "3: 全行が揃えば読込済みにする"],
  "引数": {"path": "重みファイル", "error": "失敗理由の出力先"},
  "戻り値": "成功なら真"
}
*/
bool PolicyValueNet::load(const std::string& path, std::string* error) {
    auto fail = [error](const char* reason) {
        if (error) *error = reason;
        return false;
    };
    std::ifstream in(path);
    if (!in) return fail("open_failed");
    std::string line;
    if (!std::getline(in, line) || line != "KADOKA_EXIT_NET_V1") return fail("bad_header");
    if (!std::getline(in, line)) return fail("missing_dims");
    std::istringstream dims(line);
    std::string tag;
    std::size_t depth = 0;
    dims >> tag >> in_dim_ >> width_ >> policy_dim_ >> depth;
    if (tag != "dims" || in_dim_ == 0 || width_ == 0 || policy_dim_ == 0) return fail("bad_dims");

    auto next = [&](const char* name, std::size_t count, std::vector<float>& out) {
        if (!std::getline(in, line)) return false;
        return read_row(line, name, count, out);
    };
    if (!next("inp_w", width_ * in_dim_, inp_w_) || !next("inp_b", width_, inp_b_)) return fail("bad_input_layer");
    blocks_.assign(depth, Block{});
    for (Block& b : blocks_) {
        if (!next("ln_w", width_, b.ln_w) || !next("ln_b", width_, b.ln_b) ||
            !next("w1", width_ * width_, b.w1) || !next("b1", width_, b.b1) ||
            !next("w2", width_ * width_, b.w2) || !next("b2", width_, b.b2)) {
            return fail("bad_block");
        }
    }
    std::vector<float> val_b;
    if (!next("pol_w", policy_dim_ * width_, pol_w_) || !next("pol_b", policy_dim_, pol_b_) ||
        !next("val_w", width_, val_w_) || !next("val_b", 1, val_b) || !next("end", 0, val_b)) {
        return fail("bad_head");
    }
    val_b_ = val_b[0];
    loaded_ = true;
    return true;
}

/*
{
  "責務": "特徴量から方策の logits と価値（-1から1）を求める",
  "処理": ["1: 入力層を通す", "2: 残差ブロックを順に通す（LayerNorm、Linear、GELU、Linear、残差）", "3: 方策と価値のヘッドを通す"],
  "引数": {"features": "特徴量", "logits": "出力先", "value": "出力先"},
  "戻り値": "なし"
}
*/
void PolicyValueNet::forward(const std::vector<float>& features, std::vector<float>& logits, float& value) const {
    const std::size_t W = width_;
    std::vector<float> h(W), a(W), t(W);
    for (std::size_t i = 0; i < W; ++i) {
        float s = inp_b_[i];
        for (std::size_t j = 0; j < in_dim_; ++j) s += inp_w_[i * in_dim_ + j] * features[j];
        h[i] = s;
    }
    for (const Block& b : blocks_) {
        float mean = 0.0f;
        for (float v : h) mean += v;
        mean /= static_cast<float>(W);
        float var = 0.0f;
        for (float v : h) var += (v - mean) * (v - mean);
        var /= static_cast<float>(W);
        const float inv = 1.0f / std::sqrt(var + 1e-5f);
        for (std::size_t i = 0; i < W; ++i) a[i] = (h[i] - mean) * inv * b.ln_w[i] + b.ln_b[i];
        for (std::size_t i = 0; i < W; ++i) {
            float s = b.b1[i];
            for (std::size_t j = 0; j < W; ++j) s += b.w1[i * W + j] * a[j];
            t[i] = gelu(s);
        }
        for (std::size_t i = 0; i < W; ++i) {
            float s = b.b2[i];
            for (std::size_t j = 0; j < W; ++j) s += b.w2[i * W + j] * t[j];
            h[i] += s;
        }
    }
    logits.assign(policy_dim_, 0.0f);
    for (std::size_t p = 0; p < policy_dim_; ++p) {
        float s = pol_b_[p];
        for (std::size_t j = 0; j < W; ++j) s += pol_w_[p * W + j] * h[j];
        logits[p] = s;
    }
    float v = val_b_;
    for (std::size_t j = 0; j < W; ++j) v += val_w_[j] * h[j];
    value = std::tanh(v);
}

}  // namespace kadoka::expert_iteration
