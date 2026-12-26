#undef NDEBUG
#include "kadoka/diffusearch/denoise.hpp"
#include "kadoka/diffusearch/model.hpp"
#include "kadoka/diffusearch/sequence.hpp"
#include "kadoka/diffusearch/tokenizer.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::diffusearch;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [contains: 着手の一覧に指定の着手があるかを返す],
//   引数: [moves: 着手の一覧] [move: 探す着手],
//   戻り値: [found: あれば true]
// }
bool contains(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
            candidate.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [make_move: 盤上の移動の着手を作る],
//   引数: [ff: 出発の筋] [fr: 出発の段] [tf: 到達の筋] [tr: 到達の段],
//   戻り値: [move: 着手]
// }
Move make_move(int ff, int fr, int tf, int tr) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(ff), static_cast<std::uint8_t>(fr)};
    move.to = Square{static_cast<std::uint8_t>(tf), static_cast<std::uint8_t>(tr)};
    return move;
}

// {
//   責務: [small_model: 試験用の小さなモデルを作る],
//   引数: [variant: 系列の構成] [horizon: 先読み手数] [hidden: 隠れ幅],
//   戻り値: [model: 初期化済みのモデル]
// }
DiffusionModel small_model(SequenceVariant variant, std::uint32_t horizon, std::uint32_t hidden = 8) {
    DiffusionModelConfig config;
    config.layout = FutureLayout{variant, horizon};
    config.hidden = hidden;
    config.seed = 3;
    return DiffusionModel(config);
}

// {
//   責務: [test_token_roundtrip: 盤面・持駒・手番・着手のトークン化が可逆で、特殊トークンが区別されることを確かめる],
//   処理: [1: 開始局面と成駒・持駒つき局面の往復 2: 移動・打ち・成りの着手の往復 3: PAD/MASK/TERM が別 4: 価値の量子化]
// }
void test_token_roundtrip() {
    const std::vector<std::string> sfens = {
        Position::startpos().to_sfen(),
        "l6nl/5+P1gk/2np1S3/p1p4Pp/3P2Sp1/1PPb2P1P/P5GS1/R8/LN4bKL w RGgsn5p 1",
        "4r3k/9/9/9/9/9/9/4G4/4K4 b 2P3p 1",
    };
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const std::array<Token, kStateTokens> tokens = encode_state(position);
        const Position restored = decode_state(tokens);
        assert(detail::same_position(position, restored));
        assert(encode_state(restored) == tokens);
    }
    Move drop;
    drop.drop_piece = PieceType::Bishop;
    drop.to = Square{5, 5};
    Move promote = make_move(8, 3, 8, 2);
    promote.promote = true;
    for (const Move& move : {make_move(7, 7, 7, 6), drop, promote}) {
        const std::array<Token, kMoveTokens> tokens = encode_move(move);
        const std::optional<Move> restored = decode_move(tokens);
        assert(restored && restored->from == move.from && restored->to == move.to &&
               restored->drop_piece == move.drop_piece && restored->promote == move.promote);
    }
    assert(kPadToken != kMaskToken && kMaskToken != kTermToken && kPadToken != kTermToken);
    const std::array<Token, kMoveTokens> masked = {kMaskToken, kMaskToken, kMaskToken};
    assert(!decode_move(masked).has_value());
    std::array<Token, kStateTokens> broken = encode_state(Position::startpos());
    broken[3] = kMaskToken;
    expect_throws([&] { (void)decode_state(broken); });
    expect_throws([&] { (void)decode_state(std::span<const Token>(broken.data(), 10)); });
    assert(dequantize_value(quantize_value(0)) == 0);
    assert(dequantize_value(quantize_value(100000)) == 1600 && dequantize_value(quantize_value(-100000)) == -1600);
    assert(!dequantize_value(kMaskToken).has_value());
    for (const std::uint32_t horizon : {2U, 4U, 8U, 16U}) {
        const FutureLayout asa{SequenceVariant::StateAction, horizon};
        assert(asa.slot_count() == horizon * 3 + (horizon - 1) * 96);
        const FutureLayout asv{SequenceVariant::StateActionValue, horizon};
        assert(asv.slot_count() == asa.slot_count() + 1 && asv.slot_kind(asv.slot_count() - 1) == TokenKind::Value);
        const FutureLayout aaa{SequenceVariant::ActionOnly, horizon};
        assert(aaa.slot_count() == horizon * 3);
        assert(asa.slot_kind(0) == TokenKind::Src && asa.slot_kind(asa.state_offset(1)) == TokenKind::Piece);
    }
    expect_throws([] { (void)FutureLayout{SequenceVariant::StateAction, 0}.slot_count(); });
}

// {
//   責務: [test_replay_diagnostics: 生成した未来を Core で再生し、合法性・成り・王手放置・盤面不一致を診断することを確かめる],
//   処理: [1: 正しい系列は不整合なし 2: 空き升の移動は基本規則違反 3: 王手放置は別種別 4: MASK は復元不能 5: 盤面トークンの不一致を数える 6: TERM は終局宣言]
// }
void test_replay_diagnostics() {
    const FutureLayout layout{SequenceVariant::StateAction, 2};
    const Position root = Position::startpos();
    std::vector<Move> good = {make_move(7, 7, 7, 6), make_move(3, 3, 3, 4)};
    SequenceRecord meta;
    const SequenceRecord record = build_record_from_moves(root, good, layout, meta);
    const Position single[1] = {root};
    FutureReplay replay = replay_future(root, single, record.future, layout);
    assert(replay.failure == ReplayFailure::None && replay.legal_prefix == 2 && replay.state_mismatch == 0);
    assert(replay.state_compared == kStateTokens);

    std::vector<Token> broken = record.future;
    broken[layout.state_offset(1) + 4] = kPieceBase;
    replay = replay_future(root, single, broken, layout);
    assert(replay.state_mismatch == 1);

    std::vector<Token> empty_move = record.future;
    const std::array<Token, kMoveTokens> from_empty = encode_move(make_move(5, 5, 5, 4));
    std::copy(from_empty.begin(), from_empty.end(), empty_move.begin());
    replay = replay_future(root, single, empty_move, layout);
    assert(replay.failure == ReplayFailure::NotPseudoLegal && replay.legal_prefix == 0 && replay.failure_ply == 0);

    std::vector<Token> masked = record.future;
    masked[0] = kMaskToken;
    assert(replay_future(root, single, masked, layout).failure == ReplayFailure::Malformed);

    const Position pinned = Position::from_sfen("4r3k/9/9/9/9/9/9/4G4/4K4 b - 1");
    const FutureLayout aaa{SequenceVariant::ActionOnly, 1};
    std::vector<Token> exposing(aaa.slot_count());
    const std::array<Token, kMoveTokens> side = encode_move(make_move(5, 8, 6, 8));
    std::copy(side.begin(), side.end(), exposing.begin());
    const Position pinned_history[1] = {pinned};
    assert(replay_future(pinned, pinned_history, exposing, aaa).failure == ReplayFailure::KingInCheck);

    // 歩を 1 二に打つと白玉 1 一に王手がかかる。2 一・2 二は金（3 二）、1 二は金（2 三）が守り、玉は逃げられない（打ち歩詰め）
    const Position pawn_mate = Position::from_sfen("8k/6G2/7G1/9/9/9/9/9/4K4 b P 1");
    const Position pawn_mate_history[1] = {pawn_mate};
    std::vector<Token> pawn_drop(aaa.slot_count());
    Move pawn_drop_move;
    pawn_drop_move.drop_piece = PieceType::Pawn;
    pawn_drop_move.to = Square{1, 2};
    const std::array<Token, kMoveTokens> drop_tokens = encode_move(pawn_drop_move);
    std::copy(drop_tokens.begin(), drop_tokens.end(), pawn_drop.begin());
    assert(replay_future(pawn_mate, pawn_mate_history, pawn_drop, aaa).failure == ReplayFailure::PawnDropMate);

    // 基本規則違反の個別区分（二歩・持駒不足・行き所のない駒・成りの違反）を、1 手だけの系列で確かめる
    const auto single_move_failure = [&](const Position& pos, const Move& move) {
        std::vector<Token> future(aaa.slot_count());
        const std::array<Token, kMoveTokens> tokens = encode_move(move);
        std::copy(tokens.begin(), tokens.end(), future.begin());
        const Position history[1] = {pos};
        return replay_future(pos, history, future, aaa).failure;
    };
    // 5 七に自分の歩があるので、5 五への歩打ちは二歩
    Move nifu_drop;
    nifu_drop.drop_piece = PieceType::Pawn;
    nifu_drop.to = Square{5, 5};
    assert(single_move_failure(Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b P 1"), nifu_drop) ==
           ReplayFailure::NifuPawnDrop);
    // 持駒に金が無いのに金を打つのは持駒不足
    Move gold_drop;
    gold_drop.drop_piece = PieceType::Gold;
    gold_drop.to = Square{5, 5};
    assert(single_move_failure(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), gold_drop) ==
           ReplayFailure::DropWithoutPiece);
    // 1 一（一段目）への歩打ちは行き所のない駒
    Move dead_drop;
    dead_drop.drop_piece = PieceType::Pawn;
    dead_drop.to = Square{1, 1};
    assert(single_move_failure(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1"), dead_drop) ==
           ReplayFailure::DeadRankDrop);
    // 1 二の歩を成らずに 1 一へ動かすのは、成るべき駒の不成
    assert(single_move_failure(Position::from_sfen("4k4/8P/9/9/9/9/9/9/4K4 b - 1"), make_move(1, 2, 1, 1)) ==
           ReplayFailure::IllegalPromotion);
    // 金は成れないので、5 四から 5 三へ成りの指定で動かすのは成りの違反
    Move gold_promote = make_move(5, 4, 5, 3);
    gold_promote.promote = true;
    assert(single_move_failure(Position::from_sfen("4k4/9/9/4G4/9/9/9/9/4K4 b - 1"), gold_promote) ==
           ReplayFailure::IllegalPromotion);
    // 空き升からの移動は個別区分に当たらないので、従来どおり NotPseudoLegal
    assert(single_move_failure(Position::from_sfen("4k4/9/9/4G4/9/9/9/9/4K4 b - 1"), make_move(5, 5, 5, 4)) ==
           ReplayFailure::NotPseudoLegal);

    // 1 手しか無い系列は 2 手目を TERM、盤面を TERM で埋める
    const std::vector<Move> short_moves = {make_move(7, 7, 7, 6)};
    const SequenceRecord shortened = build_record_from_moves(root, short_moves, layout, meta);
    assert(shortened.future[layout.action_offset(1)] == kTermToken);
    replay = replay_future(root, single, shortened.future, layout);
    assert(replay.failure == ReplayFailure::None && replay.terminated_by_token);
    const std::vector<Move> bad = {make_move(7, 7, 7, 5)};
    expect_throws([&] { (void)build_record_from_moves(root, bad, layout, meta); });
    expect_throws([&] { (void)replay_future(root, single, std::span<const Token>(record.future.data(), 5), layout); });
}

// {
//   責務: [test_absorbing_transition: 吸収型の遷移行列の行の総和が 1 で、MASK が吸収状態であることを確かめる]
// }
void test_absorbing_transition() {
    for (const double beta : {0.0, 0.3, 1.0}) {
        for (const Token from : {kPieceBase, kFromBase, kMaskToken, kTermToken}) {
            double total = 0.0;
            for (std::size_t to = 0; to < kVocabSize; ++to) {
                total += absorbing_transition_probability(from, static_cast<Token>(to), beta);
            }
            assert(std::abs(total - 1.0) < 1e-12);
        }
    }
    assert(absorbing_transition_probability(kMaskToken, kMaskToken, 0.4) == 1.0);
    assert(absorbing_transition_probability(kFromBase, kMaskToken, 0.4) == 0.4);
    expect_throws([] { (void)absorbing_transition_probability(kFromBase, kMaskToken, 1.5); });
}

// {
//   責務: [test_dataset_and_split: 教師 PV の系列が Core で全て再生でき、出典が残り、対局単位の分割に漏洩が無いことを確かめる],
//   処理: [1: 固定 seed で再現 2: 全系列が再生可能 3: 応答 2 位の別系列がある 4: 分割の漏洩検査]
// }
std::vector<SequenceRecord> test_dataset_and_split() {
    const MaterialTeacher teacher(1, 500);
    TeacherDatasetOptions options;
    options.games = 8;
    options.plies_per_game = 6;
    options.layout = FutureLayout{SequenceVariant::StateAction, 2};
    const std::vector<SequenceRecord> records = generate_teacher_dataset(teacher, options);
    const std::vector<SequenceRecord> again = generate_teacher_dataset(teacher, options);
    assert(records.size() > 30 && records.size() == again.size());
    bool has_alt = false;
    for (std::size_t index = 0; index < records.size(); ++index) {
        const SequenceRecord& record = records[index];
        assert(record.future == again[index].future && record.root == again[index].root);
        assert(record.source == DataSource::TeacherPv && record.synthetic && !record.teacher_id.empty());
        assert(!record.teacher_budget.empty());
        const Position root = decode_state(record.root);
        const Position single[1] = {root};
        const FutureReplay replay = replay_future(root, single, record.future, options.layout);
        assert(replay.failure == ReplayFailure::None && replay.state_mismatch == 0);
        has_alt = has_alt || record.variant_label == "alt_reply";
    }
    assert(has_alt);
    const DatasetSplit split = split_by_game(records, 20, 20, 5);
    assert(split.train.size() + split.validation.size() + split.holdout.size() == records.size());
    assert(!splits_share_game(records, split));
    assert(!split.train.empty());
    DatasetSplit leaked = split;
    if (!split.train.empty()) {
        leaked.holdout.push_back(split.train.front());
    }
    assert(splits_share_game(records, leaked));
    expect_throws([&] { (void)split_by_game(records, 60, 50, 1); });
    TeacherDatasetOptions bad = options;
    bad.pick_top = 0;
    expect_throws([&] { (void)generate_teacher_dataset(teacher, bad); });
    assert(std::string(data_source_name(DataSource::ObservedGame)) == "observed_game");
    return records;
}

// {
//   責務: [test_device_selection: 計算装置が自動で選ばれ、GPU が無ければ CPU に戻ることを確かめる]
// }
void test_device_selection() {
    const DeviceSelection auto_cpu = select_compute_device(ComputeRequest::Auto, false, 4, 0);
    assert(auto_cpu.kind == ComputeKind::Cpu && !auto_cpu.fell_back && auto_cpu.workers == 4);
    const DeviceSelection auto_gpu = select_compute_device(ComputeRequest::Auto, true, 4, 2);
    assert(auto_gpu.kind == ComputeKind::Gpu && auto_gpu.workers == 2);
    const DeviceSelection wanted = select_compute_device(ComputeRequest::Gpu, false, 0, 0);
    assert(wanted.kind == ComputeKind::Cpu && wanted.fell_back && wanted.workers == 1);
    const DeviceSelection forced = select_compute_device(ComputeRequest::Cpu, true, 8, 100);
    assert(forced.kind == ComputeKind::Cpu && forced.workers == 16);
    assert(!gpu_backend_available());
}

// {
//   責務: [test_training: 学習で損失が下がり、スレッド数に依らず同じ重みになり、保存・復元が一致することを確かめる],
//   引数: [records: 教師系列]
// }
void test_training(const std::vector<SequenceRecord>& records) {
    std::vector<std::size_t> indices(records.size());
    for (std::size_t index = 0; index < indices.size(); ++index) {
        indices[index] = index;
    }
    TrainConfig config;
    config.epochs = 6;
    config.batch_size = 16;
    config.learning_rate = 0.02F;
    DiffusionModel serial = small_model(SequenceVariant::StateAction, 2);
    config.workers = 1;
    const TrainReport first = train_model(serial, records, indices, config);
    assert(first.epoch_loss.size() == 6 && first.epoch_loss.back() < first.epoch_loss.front());
    assert(first.device.kind == ComputeKind::Cpu && first.samples == records.size());
    DiffusionModel parallel = small_model(SequenceVariant::StateAction, 2);
    config.workers = 3;
    config.compute = ComputeRequest::Gpu;
    const TrainReport second = train_model(parallel, records, indices, config);
    assert(second.device.fell_back && second.device.kind == ComputeKind::Cpu);
    assert(serial.parameters() == parallel.parameters() && serial.fingerprint() == parallel.fingerprint());
    const DiffusionModel restored = DiffusionModel::deserialize(serial.serialize());
    assert(restored.parameters() == serial.parameters() && restored.fingerprint() == serial.fingerprint());
    expect_throws([&] { (void)DiffusionModel::deserialize("KDSM"); });
    expect_throws([&] { (void)DiffusionModel::deserialize(serial.serialize().substr(0, 100)); });
    const std::vector<std::size_t> none;
    expect_throws([&] { (void)train_model(serial, records, none, config); });
    DiffusionModel wrong = small_model(SequenceVariant::ActionOnly, 2);
    expect_throws([&] { (void)train_model(wrong, records, indices, config); });
    expect_throws([] { (void)small_model(SequenceVariant::StateAction, 2, 2); });
}

// {
//   責務: [test_denoise_behaviour: 反復 denoise の合法性・再現・停止・未来情報の寄与を確かめる],
//   処理: [1: 合法手のみ 2: 同 seed で同じ結果 3: node/time/cancel の停止と fallback 4: 終局と合法手なし 5: 未来遮断で 1 手方策と一致 6: s-asv の価値]
// }
void test_denoise_behaviour() {
    const DiffusionModel model = small_model(SequenceVariant::StateAction, 2);
    const Position root = Position::startpos();
    const Position single[1] = {root};
    const std::atomic<bool> never{false};
    InferenceConfig config;
    config.passes = 3;
    const DenoiseOutcome a = run_denoise(model, root, single, SearchLimits{}, config, never);
    const DenoiseOutcome b = run_denoise(model, root, single, SearchLimits{}, config, never);
    assert(a.stop == "completed" && a.passes_done == 3 && a.trace.size() == 3 && a.samples_done == 1);
    assert(a.best_index == b.best_index && a.root_probs == b.root_probs && a.future == b.future);
    assert(contains(generate_legal_moves(root), a.legal_moves[a.best_index]));
    double total = 0.0;
    for (const double value : a.root_probs) {
        total += value;
    }
    assert(std::abs(total - 1.0) < 1e-9);
    assert(a.replay_valid && a.future.size() == model.config().layout.slot_count());
    // 現在手スロットは選んだ手のトークンで埋まる
    assert(decode_move(std::span<const Token>(a.future.data(), 3)).has_value());

    SearchLimits one;
    one.node_limit = 1;
    const DenoiseOutcome limited = run_denoise(model, root, single, one, config, never);
    assert(limited.stop == "node_limit" && limited.passes_done == 1 && !limited.replay_valid);
    assert(contains(generate_legal_moves(root), limited.legal_moves[limited.best_index]));
    SearchLimits zero;
    zero.node_limit = 0;
    const DenoiseOutcome none = run_denoise(model, root, single, zero, config, never);
    assert(none.passes_done == 0 && none.best_index == 0 && none.stop == "node_limit");
    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    assert(run_denoise(model, root, single, expired, config, never).stop == "time_limit");
    const std::atomic<bool> cancelled{true};
    const DenoiseOutcome stopped = run_denoise(model, root, single, SearchLimits{}, config, cancelled);
    assert(stopped.stop == "cancel" && stopped.best_index == 0 && stopped.passes_done == 0);

    const Position mated = Position::from_sfen("9/9/9/9/9/9/9/9/k8 b - 1");
    (void)mated;
    expect_throws([&] { (void)run_denoise(model, root, std::span<const Position>(), SearchLimits{}, config, never); });
    const Position other = root.after_move(make_move(7, 7, 7, 6));
    expect_throws([&] { (void)run_denoise(model, other, single, SearchLimits{}, config, never); });
    InferenceConfig bad = config;
    bad.passes = 0;
    expect_throws([&] { (void)run_denoise(model, root, single, SearchLimits{}, bad, never); });

    // 未来情報の寄与: 遮断すると 1 手方策と一致し、遮断しなければ復元した未来で現在手の分布が変わる
    InferenceConfig one_step = config;
    one_step.passes = 1;
    InferenceConfig blocked = config;
    blocked.ablation = FutureAblation::BlockFuture;
    const DenoiseOutcome baseline = run_denoise(model, root, single, SearchLimits{}, one_step, never);
    const DenoiseOutcome cut = run_denoise(model, root, single, SearchLimits{}, blocked, never);
    assert(cut.root_probs == baseline.root_probs);
    assert(a.root_probs != baseline.root_probs);
    InferenceConfig shuffled = config;
    shuffled.ablation = FutureAblation::ShuffleFuture;
    const DenoiseOutcome mixed = run_denoise(model, root, single, SearchLimits{}, shuffled, never);
    assert(contains(generate_legal_moves(root), mixed.legal_moves[mixed.best_index]));

    InferenceConfig many = config;
    many.samples = 3;
    const DenoiseOutcome multi = run_denoise(model, root, single, SearchLimits{}, many, never);
    assert(multi.samples_done == 3 && multi.passes_done == 9);

    const DiffusionModel value_model = small_model(SequenceVariant::StateActionValue, 2);
    const DenoiseOutcome with_value = run_denoise(value_model, root, single, SearchLimits{}, config, never);
    assert(with_value.value_cp.has_value());

    // 終局局面（手番側に合法手が無い）では指さずに理由だけ返す
    const Position mate = Position::from_sfen("k8/GG7/9/9/9/9/9/9/K8 w - 1");
    const DenoiseOutcome ended =
        run_denoise(model, mate, std::span<const Position>(&mate, 1), SearchLimits{}, config, never);
    assert(ended.legal_moves.empty() && (ended.stop == "terminal" || ended.stop == "no_legal_moves"));

    // 生成した未来がすべて不整合でも、現在手は合法手から選ばれる
    for (const char* sfen : {"l6nl/5+P1gk/2np1S3/p1p4Pp/3P2Sp1/1PPb2P1P/P5GS1/R8/LN4bKL w RGgsn5p 1",
                             "4r3k/9/9/9/9/9/9/4G4/4K4 b 2P3p 1"}) {
        const Position position = Position::from_sfen(sfen);
        const Position history[1] = {position};
        const DenoiseOutcome outcome = run_denoise(model, position, history, SearchLimits{}, config, never);
        // 未来が再生され、再生が不整合を検出していること（全仮説無効の状況を実際に作る）（#444）
        assert(outcome.replay_valid && outcome.replay.failure != ReplayFailure::None);
        assert(contains(generate_legal_moves(position), outcome.legal_moves[outcome.best_index]));
    }
}

// {
//   責務: [test_tie_breaking: 確率が同点の合法手が並ぶとき、現在手は同点の先頭の添字を選び、同じ入力では同じ手を返すことを確かめる],
//   処理: [1: 全パラメータを 0 にして一様な分布を作る 2: 最大値が複数あることを確かめる 3: 1 順伝播の結果は同点の先頭を選ぶ 4: 3 順伝播でも同じ入力なら同じ手を返す],
//   補足: [同点の扱いは argmax_first（同点は先頭）に従う。学習済みでない模型の一様分布に依存するため、重みの値を変えると試験の前提を見直す]
// }
void test_tie_breaking() {
    DiffusionModel model = small_model(SequenceVariant::StateAction, 2);
    for (float& value : model.parameters()) {
        value = 0.0F;
    }
    const std::atomic<bool> never{false};
    const Position root = Position::startpos();
    const Position single[1] = {root};
    InferenceConfig config;
    config.passes = 1;
    const DenoiseOutcome outcome = run_denoise(model, root, single, SearchLimits{}, config, never);
    assert(outcome.stop == "completed" && outcome.root_probs.size() >= 2);
    std::size_t first_max = 0;
    for (std::size_t index = 1; index < outcome.root_probs.size(); ++index) {
        if (outcome.root_probs[index] > outcome.root_probs[first_max]) {
            first_max = index;
        }
    }
    std::size_t tied = 0;
    for (const double value : outcome.root_probs) {
        if (value == outcome.root_probs[first_max]) {
            ++tied;
        }
    }
    assert(tied >= 2);
    assert(outcome.best_index == first_max);
    assert(contains(generate_legal_moves(root), outcome.legal_moves[outcome.best_index]));

    InferenceConfig repeated = config;
    repeated.passes = 3;
    const DenoiseOutcome first = run_denoise(model, root, single, SearchLimits{}, repeated, never);
    const DenoiseOutcome second = run_denoise(model, root, single, SearchLimits{}, repeated, never);
    assert(first.stop == "completed" && first.best_index == second.best_index);
}

// {
//   責務: [test_side_reversal: 盤面が同じで手番だけ反転した局面でも、現在手は手番側の合法手から選ばれ、両者の合法手が混ざらないことを確かめる]
// }
void test_side_reversal() {
    const DiffusionModel model = small_model(SequenceVariant::StateAction, 2);
    const std::atomic<bool> never{false};
    InferenceConfig config;
    config.passes = 2;
    const Position black = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const Position white = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1");
    const std::vector<Move> black_moves = generate_legal_moves(black);
    const std::vector<Move> white_moves = generate_legal_moves(white);
    assert(!black_moves.empty() && !white_moves.empty());
    for (const Move& move : black_moves) {
        assert(!contains(white_moves, move));
    }
    const Position black_history[1] = {black};
    const Position white_history[1] = {white};
    const DenoiseOutcome for_black =
        run_denoise(model, black, black_history, SearchLimits{}, config, never);
    const DenoiseOutcome for_white =
        run_denoise(model, white, white_history, SearchLimits{}, config, never);
    assert(for_black.stop == "completed" && for_white.stop == "completed");
    assert(contains(black_moves, for_black.legal_moves[for_black.best_index]));
    assert(contains(white_moves, for_white.legal_moves[for_white.best_index]));
    assert(for_black.legal_moves.size() == black_moves.size() && for_white.legal_moves.size() == white_moves.size());
}

// {
//   責務: [test_evaluation_and_variants: 1 手方策・s-aaa・s-asa の学習後評価が動き、指標が妥当な範囲にあることを確かめる],
//   引数: [records: 教師系列]
// }
void test_evaluation_and_variants(const std::vector<SequenceRecord>& records) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < records.size() && indices.size() < 24; ++index) {
        indices.push_back(index);
    }
    DiffusionModel model = small_model(SequenceVariant::StateAction, 2);
    TrainConfig config;
    config.epochs = 4;
    config.workers = 2;
    (void)train_model(model, records, indices, config);
    InferenceConfig inference;
    inference.passes = 3;
    const EvalMetrics metrics = evaluate_records(model, records, indices, inference);
    assert(metrics.samples == indices.size() && metrics.legal_rate == 1.0);
    assert(metrics.root_top1 >= 0.0 && metrics.root_top1 <= 1.0 && metrics.p95_latency_us > 0.0);
    assert(metrics.mean_legal_prefix_ratio >= 0.0 && metrics.mean_legal_prefix_ratio <= 1.0);
    assert(metrics.state_mismatch_rate >= 0.0 && metrics.state_mismatch_rate <= 1.0);
    const EvalMetrics empty = evaluate_records(model, records, std::span<const std::size_t>(), inference);
    assert(empty.samples == 0);
    InferenceConfig one_step = inference;
    one_step.passes = 1;
    assert(evaluate_records(model, records, indices, one_step).samples == indices.size());
}

} // namespace

int main() {
    test_token_roundtrip();
    test_replay_diagnostics();
    test_absorbing_transition();
    const std::vector<SequenceRecord> records = test_dataset_and_split();
    test_device_selection();
    test_training(records);
    test_denoise_behaviour();
    test_tie_breaking();
    test_side_reversal();
    test_evaluation_and_variants(records);
    return 0;
}
