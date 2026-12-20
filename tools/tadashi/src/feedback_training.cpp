#include "kadoka/tadashi/feedback_training.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::tadashi {

namespace {

// 升の番号は file-1 を 9 倍し rank-1 を足したもの（network 側と同じ規約）。
constexpr std::size_t kCellCount = 81;

/*
{
  "責務": { "uniform01": "[0, 1) の一様乱数を返す" },
  "引数": { "rng": "乱数生成器" },
  "戻り値": { "value": "[0, 1) の値" }
}
*/
float uniform01(std::mt19937_64& rng) {
    return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
}

/*
{
  "責務": { "uniform_index": "[0, count) の一様な添字を返す" },
  "引数": { "rng": "乱数生成器", "count": "個数。1 以上" },
  "戻り値": { "index": "添字" }
}
*/
std::size_t uniform_index(std::mt19937_64& rng, std::size_t count) {
    return std::uniform_int_distribution<std::size_t>(0, count - 1)(rng);
}

// 駒種の表記。SFEN の駒文字（成りは +）を Core の PieceType から作る。
/*
{
  "責務": { "piece_letter": "駒種と色を SFEN の1文字（成りは +付き）にする" },
  "引数": { "type": "駒種", "color": "色" },
  "戻り値": { "letter": "黒は大文字、白は小文字の表記" },
  "エラー": { "std::invalid_argument": "玉以外の未知の駒種" }
}
*/
std::string piece_letter(PieceType type, Color color) {
    std::string letter;
    switch (type) {
    case PieceType::Pawn:
        letter = "P";
        break;
    case PieceType::Lance:
        letter = "L";
        break;
    case PieceType::Knight:
        letter = "N";
        break;
    case PieceType::Silver:
        letter = "S";
        break;
    case PieceType::Gold:
        letter = "G";
        break;
    case PieceType::Bishop:
        letter = "B";
        break;
    case PieceType::Rook:
        letter = "R";
        break;
    case PieceType::King:
        letter = "K";
        break;
    case PieceType::ProPawn:
        letter = "+P";
        break;
    case PieceType::ProLance:
        letter = "+L";
        break;
    case PieceType::ProKnight:
        letter = "+N";
        break;
    case PieceType::ProSilver:
        letter = "+S";
        break;
    case PieceType::Horse:
        letter = "+B";
        break;
    case PieceType::Dragon:
        letter = "+R";
        break;
    default:
        throw std::invalid_argument("unknown piece type for SFEN");
    }
    if (color == Color::White) {
        for (char& c : letter) {
            if (c != '+') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
    }
    return letter;
}

// 持ち駒の並び。Hands の順（歩、香、桂、銀、金、角、飛）に合わせる。
constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

// 盤上の駒種（成らない7種）。
constexpr std::array<PieceType, 7> kBaseTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

// 生成中の盤面。SFEN の文字列を升ごとに持つ。
struct Builder {
    std::array<std::string, kCellCount> cells{};
    std::array<int, 7> hand_black{};
    std::array<int, 7> hand_white{};
};

// 升の番号。file と rank は 0 から 8 の添字。
constexpr std::size_t cell_index(int file, int rank) {
    return static_cast<std::size_t>(file) * 9 + static_cast<std::size_t>(rank);
}

/*
{
  "責務": { "allowed_rank": "行き所のない駒（歩・香は1段目、桂は1・2段目）を置かないよう、置ける段かを判定する" },
  "引数": { "type": "駒種", "color": "色", "rank": "段の添字（0 が1段目）" },
  "戻り値": { "allowed": "置けるなら true" }
}
*/
bool allowed_rank(PieceType type, Color color, int rank) {
    const bool black = color == Color::Black;
    if (type == PieceType::Pawn || type == PieceType::Lance) {
        return black ? rank >= 1 : rank <= 7;
    }
    if (type == PieceType::Knight) {
        return black ? rank >= 2 : rank <= 6;
    }
    return true;
}

/*
{
  "責務": { "place_piece": "条件を満たす空き升を乱数で探して駒を置く。見つからなければ何もしない" },
  "処理": [
    "最大50回、ランダムな升を選ぶ",
    "空きで、段の条件と受理条件を満たす升に置く"
  ],
  "引数": {
    "builder": "置く先の盤面",
    "rng": "乱数生成器",
    "color": "駒の色",
    "type": "駒種",
    "accept": "升 (file, rank) を受理するかの判定"
  },
  "戻り値": { "placed": "置けたら true" },
  "副作用": { "builder": "升が書き換わる" }
}
*/
bool place_piece(Builder& builder, std::mt19937_64& rng, Color color, PieceType type,
                 const std::function<bool(int, int)>& accept) {
    for (int attempt = 0; attempt < 50; ++attempt) {
        const int file = static_cast<int>(uniform_index(rng, 9));
        const int rank = static_cast<int>(uniform_index(rng, 9));
        if (!builder.cells[cell_index(file, rank)].empty() || !allowed_rank(type, color, rank) || !accept(file, rank)) {
            continue;
        }
        builder.cells[cell_index(file, rank)] = piece_letter(type, color);
        return true;
    }
    return false;
}

/*
{
  "責務": { "place_kings": "黒玉と白玉を、互いに隣接しない升へ置く" },
  "引数": { "builder": "置く先の盤面", "rng": "乱数生成器" },
  "副作用": { "builder": "玉が2枚書き込まれる" }
}
*/
void place_kings(Builder& builder, std::mt19937_64& rng) {
    for (;;) {
        const std::size_t black = uniform_index(rng, kCellCount);
        const std::size_t white = uniform_index(rng, kCellCount);
        const int bf = static_cast<int>(black / 9), br = static_cast<int>(black % 9);
        const int wf = static_cast<int>(white / 9), wr = static_cast<int>(white % 9);
        if (black == white || (std::abs(bf - wf) <= 1 && std::abs(br - wr) <= 1)) {
            continue;
        }
        builder.cells[black] = "K";
        builder.cells[white] = "k";
        return;
    }
}

/*
{
  "責務": { "to_sfen": "盤面と持ち駒を SFEN の文字列にする（手番は指定どおり、手数は 1）" },
  "引数": { "builder": "盤面", "black_to_move": "黒番なら true" },
  "戻り値": { "sfen": "SFEN 文字列" }
}
*/
std::string to_sfen(const Builder& builder, bool black_to_move) {
    std::ostringstream out;
    for (int rank = 0; rank < 9; ++rank) {
        int empty_run = 0;
        for (int file = 8; file >= 0; --file) {
            const std::string& cell = builder.cells[cell_index(file, rank)];
            if (cell.empty()) {
                ++empty_run;
                continue;
            }
            if (empty_run > 0) {
                out << empty_run;
                empty_run = 0;
            }
            out << cell;
        }
        if (empty_run > 0) {
            out << empty_run;
        }
        out << (rank == 8 ? "" : "/");
    }
    out << (black_to_move ? " b " : " w ");
    std::string hands;
    for (std::size_t i = 0; i < kHandTypes.size(); ++i) {
        const int black = builder.hand_black[i];
        const int white = builder.hand_white[i];
        if (black > 0) {
            hands += (black > 1 ? std::to_string(black) : std::string()) + piece_letter(kHandTypes[i], Color::Black);
        }
        if (white > 0) {
            hands += (white > 1 ? std::to_string(white) : std::string()) + piece_letter(kHandTypes[i], Color::White);
        }
    }
    out << (hands.empty() ? "-" : hands) << " 1";
    return out.str();
}

/*
{
  "責務": { "random_walk": "開始局面から Core の合法手をランダムに選んで指した局面を返す（環境側の生成）" },
  "処理": [
    "20 から 120 手の間の乱数の手数だけ、合法手からランダムに1手ずつ指す",
    "合法手が無くなったら、そこで止める"
  ],
  "引数": { "rng": "乱数生成器" },
  "戻り値": { "position": "到達した局面" }
}
*/
Position random_walk(std::mt19937_64& rng) {
    Position position = Position::startpos();
    const std::size_t steps = 20 + uniform_index(rng, 101);
    for (std::size_t i = 0; i < steps; ++i) {
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        position = position.after_move(moves[uniform_index(rng, moves.size())]);
    }
    return position;
}

// 合法性ヘッドの更新で使う作業領域。
struct LegalityScratch {
    std::vector<float> base;
    std::vector<float> pre;
    std::vector<float> dpre;
};

/*
{
  "責務": { "legality_step": "1つの（盤面, 行動, 合法bit）について、合法性ヘッドの重み付き二値交差エントロピーを SGD で1回更新する" },
  "処理": [
    "盤面特徴量と行動から隠れ前活性と合法 logit を求め、勾配 weight*(p-target) を作る",
    "合法性ヘッドの重みと、関与した盤面行・行動行・隠れ層の偏りだけを更新する（疎な更新）"
  ],
  "引数": {
    "net": "更新するネットワーク",
    "board": "board_features の結果",
    "action": "行動の番号",
    "legal": "環境の判定 bit",
    "weight": "この例の損失の重み",
    "learning_rate": "学習率",
    "scratch": "作業領域（隠れ層の幅の3本）"
  },
  "副作用": { "net": "パラメータが更新される" }
}
*/
void legality_step(LegalityNetwork& net, const std::vector<std::uint32_t>& board, ActionId action, bool legal,
                   float weight, float learning_rate, LegalityScratch& scratch) {
    const std::size_t hidden = net.parameters().hidden;
    scratch.base = net.base_hidden(board);
    net.action_preactivation(scratch.base, action, scratch.pre.data());
    const float probability = 1.0f / (1.0f + std::exp(-net.legal_logit(scratch.pre.data())));
    const float legal_grad = weight * (probability - (legal ? 1.0f : 0.0f));
    NetworkParameters& params = net.mutable_parameters();
    for (std::size_t k = 0; k < hidden; ++k) {
        scratch.dpre[k] = scratch.pre[k] > 0.0f ? legal_grad * params.legal_weights[k] : 0.0f;
        params.legal_weights[k] -= learning_rate * legal_grad * std::max(0.0f, scratch.pre[k]);
        params.hidden_bias[k] -= learning_rate * scratch.dpre[k];
    }
    params.legal_bias -= learning_rate * legal_grad;
    const auto update_row = [&](std::uint32_t feature) {
        float* row = params.feature_weights.data() + static_cast<std::size_t>(feature) * hidden;
        for (std::size_t k = 0; k < hidden; ++k) {
            row[k] -= learning_rate * scratch.dpre[k];
        }
    };
    for (std::uint32_t feature : board) {
        update_row(feature);
    }
    for (std::uint32_t feature : action_features(action)) {
        update_row(feature);
    }
    for (std::uint32_t feature : interaction_features(decode_board_map(board), action)) {
        update_row(feature);
    }
}

} // namespace

/*
{
  "責務": { "opponent_king_capturable": "手番でない側の玉が取られる状態（不正局面）かを判定する" },
  "処理": ["擬似合法手の中に、玉を取る手があるかを調べる"],
  "引数": { "position": "判定する局面" },
  "戻り値": { "capturable": "玉を取る手があれば true" }
}
*/
bool opponent_king_capturable(const Position& position) {
    for (const Move& move : generate_pseudo_legal_moves(position)) {
        if (!move.is_drop() && position.at(move.to).type == PieceType::King) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "build_stage_candidate": "段階に応じた候補局面を1つ作る。不正局面の判定は呼び出し側が行う" },
  "引数": { "stage": "局面の段階", "rng": "乱数生成器" },
  "戻り値": { "position": "候補の局面" }
}
*/
Position build_stage_candidate(CurriculumStage stage, std::mt19937_64& rng) {
    if (stage == CurriculumStage::FullGame) {
        return random_walk(rng);
    }
    Builder builder;
    place_kings(builder, rng);
    const auto any = [](int, int) { return true; };
    const auto random_color = [&rng]() { return uniform_index(rng, 2) == 0 ? Color::Black : Color::White; };
    const auto base_type = [&rng]() { return kBaseTypes[uniform_index(rng, kBaseTypes.size())]; };

    switch (stage) {
    case CurriculumStage::Sparse: {
        const std::size_t count = uniform_index(rng, 3);
        for (std::size_t i = 0; i < count; ++i) {
            place_piece(builder, rng, random_color(), base_type(), any);
        }
        break;
    }
    case CurriculumStage::SinglePiece:
        place_piece(builder, rng, random_color(), base_type(), any);
        break;
    case CurriculumStage::Capture: {
        // 隣接する敵の駒を1組置き、取り合いの局面を作る。
        for (int attempt = 0; attempt < 50; ++attempt) {
            const int file = static_cast<int>(uniform_index(rng, 9));
            const int rank = static_cast<int>(uniform_index(rng, 9));
            const int nfile = std::clamp(file + static_cast<int>(uniform_index(rng, 3)) - 1, 0, 8);
            const int nrank = std::clamp(rank + static_cast<int>(uniform_index(rng, 3)) - 1, 0, 8);
            const PieceType black_type = base_type();
            const PieceType white_type = base_type();
            if (builder.cells[cell_index(file, rank)].empty() && builder.cells[cell_index(nfile, nrank)].empty() &&
                (file != nfile || rank != nrank) && allowed_rank(black_type, Color::Black, rank) &&
                allowed_rank(white_type, Color::White, nrank)) {
                builder.cells[cell_index(file, rank)] = piece_letter(black_type, Color::Black);
                builder.cells[cell_index(nfile, nrank)] = piece_letter(white_type, Color::White);
                break;
            }
        }
        break;
    }
    case CurriculumStage::Promotion: {
        // 敵陣の手前（黒は3段目までの前、白は7段目までの前）に成れる駒を置く。
        const std::array<PieceType, 6> types{PieceType::Pawn,   PieceType::Lance,  PieceType::Knight,
                                             PieceType::Silver, PieceType::Bishop, PieceType::Rook};
        const std::size_t count = 1 + uniform_index(rng, 3);
        for (std::size_t i = 0; i < count; ++i) {
            const Color color = random_color();
            const PieceType type = types[uniform_index(rng, types.size())];
            const bool black = color == Color::Black;
            place_piece(builder, rng, color, type,
                        [black](int, int rank) { return black ? (rank >= 2 && rank <= 4) : (rank >= 4 && rank <= 6); });
        }
        break;
    }
    case CurriculumStage::Drop: {
        // 持ち駒を両者に置き、打つ手が生じる局面を作る。
        for (std::size_t type = 0; type < kHandTypes.size(); ++type) {
            builder.hand_black[type] = static_cast<int>(uniform_index(rng, 3));
            builder.hand_white[type] = static_cast<int>(uniform_index(rng, 3));
        }
        const std::size_t count = uniform_index(rng, 3);
        for (std::size_t i = 0; i < count; ++i) {
            place_piece(builder, rng, random_color(), base_type(), any);
        }
        break;
    }
    case CurriculumStage::Check: {
        // 盤面を混んだ形にし、王手と王手の回避が起きやすい局面を作る。
        const std::size_t count = 6 + uniform_index(rng, 5);
        for (std::size_t i = 0; i < count; ++i) {
            place_piece(builder, rng, random_color(), base_type(), any);
        }
        break;
    }
    case CurriculumStage::PawnRestriction: {
        // 歩を多く置き、二歩や行き所のない歩に関わる局面を作る。
        const std::size_t count = 4 + uniform_index(rng, 6);
        for (std::size_t i = 0; i < count; ++i) {
            place_piece(builder, rng, random_color(), PieceType::Pawn, any);
        }
        break;
    }
    case CurriculumStage::RareEdge: {
        // 端の升に成駒や持ち駒を置き、まれな局面を作る。
        const std::array<PieceType, 13> all{
            PieceType::Pawn,      PieceType::Lance, PieceType::Knight,  PieceType::Silver,   PieceType::Gold,
            PieceType::Bishop,    PieceType::Rook,  PieceType::ProPawn, PieceType::ProLance, PieceType::ProKnight,
            PieceType::ProSilver, PieceType::Horse, PieceType::Dragon};
        const auto edge = [](int file, int rank) { return file == 0 || file == 8 || rank == 0 || rank == 8; };
        const std::size_t count = 3 + uniform_index(rng, 4);
        for (std::size_t i = 0; i < count; ++i) {
            place_piece(builder, rng, random_color(), all[uniform_index(rng, all.size())], edge);
        }
        for (std::size_t type = 0; type < kHandTypes.size(); ++type) {
            builder.hand_black[type] = uniform_index(rng, 4) == 0 ? 1 : 0;
        }
        break;
    }
    case CurriculumStage::FullGame:
        break;
    }
    const bool black_to_move = uniform_index(rng, 2) == 0;
    return Position::from_sfen(to_sfen(builder, black_to_move));
}

/*
{
  "責務": { "generate_stage_position": "段階に応じた局面を1つ作る（環境側の手続き的生成）" },
  "処理": [
    "候補を作り、手番でない側の玉が取られる不正局面なら作り直す（最大100回）",
    "FullGame は開始局面から Core の合法手を使ってランダムに指した局面を返す（不正局面にならない）"
  ],
  "引数": { "stage": "局面の段階", "rng": "乱数生成器" },
  "戻り値": { "position": "生成した局面" },
  "エラー": { "std::runtime_error": "100回作り直しても有効な局面が得られない" }
}
*/
Position generate_stage_position(CurriculumStage stage, std::mt19937_64& rng) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        Position position = build_stage_candidate(stage, rng);
        if (!opponent_king_capturable(position)) {
            return position;
        }
    }
    throw std::runtime_error("could not generate a valid stage position");
}

/*
{
  "責務": { "generate_positions": "段階と件数から局面の列を作る。seed が同じなら同じ列になる" },
  "引数": { "stage": "局面の段階", "count": "作る件数", "seed": "乱数の種" },
  "戻り値": { "positions": "局面の列" }
}
*/
std::vector<Position> generate_positions(CurriculumStage stage, std::size_t count, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<Position> positions;
    positions.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        positions.push_back(generate_stage_position(stage, rng));
    }
    return positions;
}

/*
{
  "責務": { "legal_action_ids": "環境側の判定器として、局面の合法手を行動語彙の番号の昇順の列にする" },
  "処理": ["Core の generate_legal_moves を使い、各手を encode_action して昇順に並べる"],
  "引数": { "position": "判定する局面" },
  "戻り値": { "ids": "合法手の番号の昇順の列" }
}
*/
std::vector<ActionId> legal_action_ids(const Position& position) {
    std::vector<ActionId> ids;
    for (const Move& move : generate_legal_moves(position)) {
        ids.push_back(encode_action(move));
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

/*
{
  "責務": { "FeedbackTrainer": "ネットワークと設定を受けて学習器を作る" },
  "引数": { "net": "更新するネットワーク", "config": "学習の設定" },
  "エラー": { "std::invalid_argument": "温度が 0 以下、学習率が負、提案数が 0、または率が [0,1] の外" }
}
*/
FeedbackTrainer::FeedbackTrainer(LegalityNetwork& net, FeedbackConfig config)
    : net_(net), config_(config), rng_(config.seed) {
    if (!(config_.policy_temperature > 0.0f) || config_.learning_rate < 0.0f ||
        config_.max_proposals_per_position == 0 || config_.exploration_rate < 0.0f || config_.exploration_rate > 1.0f ||
        config_.baseline_rate < 0.0f || config_.baseline_rate > 1.0f) {
        throw std::invalid_argument("invalid feedback training config");
    }
}

/*
{
  "責務": { "train": "局面の列を順に使い、提案と判定と更新を行う" },
  "処理": [
    "各局面で、提案ヘッドの softmax（確率 exploration_rate で一様ランダム）から行動を1つ提案する",
    "環境の判定 bit を報酬 ±1 にし、合法性ヘッドは二値交差エントロピーで更新する",
    "提案が方策由来なら、報酬から移動平均を引いた値で提案ヘッドを REINFORCE で更新する",
    "合法が出たら次の局面へ。提案数の上限まで違法なら exhausted として次へ進む"
  ],
  "引数": { "positions": "学習に使う局面の列", "keep_telemetry": "提案の記録を残すか" },
  "戻り値": { "report": "学習の集計" },
  "副作用": { "net": "パラメータが更新される", "baseline_": "報酬の移動平均が更新される" }
}
*/
TrainingReport FeedbackTrainer::train(const std::vector<Position>& positions, bool keep_telemetry) {
    TrainingReport report;
    report.positions = positions.size();
    const std::size_t hidden = net_.parameters().hidden;
    std::vector<float> pre_all(kActionCount * hidden);
    std::vector<float> scaled_logits(kActionCount);
    std::vector<float> probabilities(kActionCount);
    std::vector<float> dpre(hidden);
    std::vector<float> base_gradient(hidden);
    NetworkParameters grads = net_.parameters();
    const float temperature = config_.policy_temperature;
    LegalityScratch scratch{std::vector<float>(hidden), std::vector<float>(hidden), std::vector<float>(hidden)};

    for (std::size_t index = 0; index < positions.size(); ++index) {
        const Position& position = positions[index];
        // 環境側だけが合法手の列を読む。学習器へは bit だけを返す。
        const std::vector<ActionId> legal = legal_action_ids(position);
        const std::vector<std::uint32_t> features = board_features(position);
        const std::vector<float> base = net_.base_hidden(features);
        bool accepted = false;
        for (std::size_t attempt = 0; attempt < config_.max_proposals_per_position && !accepted; ++attempt) {
            const bool from_policy =
                attempt < config_.policy_attempts_per_position && uniform01(rng_) >= config_.exploration_rate;
            ActionId action = 0;
            if (from_policy) {
                // 提案ヘッドの softmax を作り、累積確率で1つ引く。
                float max_logit = -std::numeric_limits<float>::infinity();
                for (std::size_t b = 0; b < kActionCount; ++b) {
                    float* pre = pre_all.data() + b * hidden;
                    net_.action_preactivation(base, static_cast<ActionId>(b), pre);
                    scaled_logits[b] = net_.proposal_logit(pre) / temperature;
                    max_logit = std::max(max_logit, scaled_logits[b]);
                }
                float total = 0.0f;
                for (std::size_t b = 0; b < kActionCount; ++b) {
                    probabilities[b] = std::exp(scaled_logits[b] - max_logit);
                    total += probabilities[b];
                }
                for (std::size_t b = 0; b < kActionCount; ++b) {
                    probabilities[b] /= total;
                }
                const float target = uniform01(rng_);
                float cumulative = 0.0f;
                action = static_cast<ActionId>(kActionCount - 1);
                for (std::size_t b = 0; b < kActionCount; ++b) {
                    cumulative += probabilities[b];
                    if (cumulative > target) {
                        action = static_cast<ActionId>(b);
                        break;
                    }
                }
            } else {
                action = static_cast<ActionId>(uniform_index(rng_, kActionCount));
            }

            // 環境の判定。bit だけが報酬になる。
            const bool is_legal = std::binary_search(legal.begin(), legal.end(), action);
            const float reward = legality_reward(is_legal);

            // 合法性ヘッドの更新（二値交差エントロピーの重み付き）。違法側は疎な行だけを更新する。
            const float weight = is_legal ? config_.legal_loss_weight : config_.illegal_loss_weight;
            legality_step(net_, features, action, is_legal, weight, config_.learning_rate, scratch);
            if (is_legal && config_.replay_capacity > 0) {
                // 合法の例を保存し、後で繰り返し学習する（経験の再利用。Issue #318）。
                if (replay_.size() < config_.replay_capacity) {
                    replay_.push_back(ReplayEntry{features, action});
                } else {
                    replay_[replay_cursor_ % config_.replay_capacity] = ReplayEntry{features, action};
                }
                ++replay_cursor_;
            }
            if (!replay_.empty()) {
                for (std::size_t r = 0; r < config_.replay_per_step; ++r) {
                    const ReplayEntry& entry = replay_[uniform_index(rng_, replay_.size())];
                    legality_step(net_, entry.board, entry.action, true, config_.legal_loss_weight,
                                  config_.learning_rate, scratch);
                }
            }

            if (from_policy) {
                std::fill(grads.feature_weights.begin(), grads.feature_weights.end(), 0.0f);
                std::fill(grads.hidden_bias.begin(), grads.hidden_bias.end(), 0.0f);
                std::fill(grads.legal_weights.begin(), grads.legal_weights.end(), 0.0f);
                std::fill(grads.proposal_weights.begin(), grads.proposal_weights.end(), 0.0f);
                grads.legal_bias = 0.0f;
                grads.proposal_bias = 0.0f;
                std::fill(base_gradient.begin(), base_gradient.end(), 0.0f);

                const NetworkParameters& params = net_.parameters();
                const BoardMap board_map = decode_board_map(features);
                const auto add_action_gradient = [&](ActionId id, const float* pre) {
                    for (std::size_t k = 0; k < hidden; ++k) {
                        dpre[k] = dpre[k] * (pre[k] > 0.0f ? 1.0f : 0.0f);
                        base_gradient[k] += dpre[k];
                    }
                    const auto add_row_gradient = [&](std::uint32_t feature) {
                        float* row = grads.feature_weights.data() + static_cast<std::size_t>(feature) * hidden;
                        for (std::size_t k = 0; k < hidden; ++k) {
                            row[k] += dpre[k];
                        }
                    };
                    for (std::uint32_t feature : action_features(id)) {
                        add_row_gradient(feature);
                    }
                    for (std::uint32_t feature : interaction_features(board_map, id)) {
                        add_row_gradient(feature);
                    }
                };

                // 報酬から移動平均を引いた値で REINFORCE する。提案の損失は -advantage * log pi(action)。
                const float advantage = reward - baseline_;
                baseline_ = (1.0f - config_.baseline_rate) * baseline_ + config_.baseline_rate * reward;
                for (std::size_t b = 0; b < kActionCount; ++b) {
                    const float indicator = b == action ? 1.0f : 0.0f;
                    const float gradient = -advantage * (indicator - probabilities[b]) / temperature;
                    if (gradient == 0.0f) {
                        continue;
                    }
                    const float* pre = pre_all.data() + b * hidden;
                    for (std::size_t k = 0; k < hidden; ++k) {
                        grads.proposal_weights[k] += gradient * std::max(0.0f, pre[k]);
                        dpre[k] = gradient * params.proposal_weights[k];
                    }
                    grads.proposal_bias += gradient;
                    add_action_gradient(static_cast<ActionId>(b), pre);
                }
                ++report.policy_proposals;

                // SGD 更新。勾配は更新前のパラメータで作ってある。
                NetworkParameters& mutable_params = net_.mutable_parameters();
                const float lr = config_.learning_rate;
                for (std::size_t i = 0; i < mutable_params.feature_weights.size(); ++i) {
                    mutable_params.feature_weights[i] -= lr * grads.feature_weights[i];
                }
                for (std::uint32_t feature : features) {
                    float* row = mutable_params.feature_weights.data() + static_cast<std::size_t>(feature) * hidden;
                    for (std::size_t k = 0; k < hidden; ++k) {
                        row[k] -= lr * base_gradient[k];
                    }
                }
                for (std::size_t k = 0; k < hidden; ++k) {
                    mutable_params.hidden_bias[k] -= lr * base_gradient[k];
                    mutable_params.proposal_weights[k] -= lr * grads.proposal_weights[k];
                }
                mutable_params.proposal_bias -= lr * grads.proposal_bias;
            }

            ++report.proposals;
            if (is_legal) {
                ++report.legal_proposals;
                accepted = true;
            } else {
                ++report.illegal_rejections;
            }
            if (keep_telemetry) {
                report.telemetry.push_back(ProposalRecord{index, action, is_legal, from_policy, reward});
            }
        }
        if (!accepted) {
            ++report.exhausted_positions;
        }
    }
    report.final_baseline = baseline_;
    return report;
}

} // namespace kadoka::shogi::tadashi
