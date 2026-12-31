#undef NDEBUG
#include "kadoka/attack.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/garden/garden_analysis.hpp"
#include "kadoka/garden/garden_arena.hpp"
#include "kadoka/garden/garden_engine.hpp"
#include "kadoka/garden/garden_features.hpp"
#include "kadoka/garden/garden_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::garden;

namespace {

/*
{
  "責務": { "is_legal": "指定の手が局面の合法手に含まれるかを判定する（Move に等値比較が無いため全フィールドを比べる）" },
  "引数": { "position": "局面", "move": "調べる手" },
  "戻り値": "合法手に含まれれば true"
}
*/
bool is_legal(const Position& position, const Move& move) {
    for (const Move& candidate : generate_legal_moves(position)) {
        if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
            candidate.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "legal_usi_min": "合法手の USI の最小を返す（fallback の期待値に使う）" },
  "引数": { "position": "局面" },
  "戻り値": "USI の最小。合法手が無ければ空"
}
*/
std::string legal_usi_min(const Position& position) {
    std::string best;
    bool first = true;
    for (const Move& move : generate_legal_moves(position)) {
        const std::string usi = move_to_usi(move);
        if (first || usi < best) {
            best = usi;
            first = false;
        }
    }
    return best;
}

/*
{
  "責務": { "book_entry": "テスト用の完全な由来を持つ定跡 1 件を作る" },
  "引数": { "sfen": "局面", "best_usi": "既知の最善手", "confidence": "枝の確からしさ" },
  "戻り値": "定跡 1 件"
}
*/
BookEntry book_entry(const std::string& sfen, const std::string& best_usi, double confidence) {
    BookEntry entry;
    entry.sfen = sfen;
    entry.best_usi = best_usi;
    entry.branch_confidence = confidence;
    entry.theory_depth = 12;
    entry.branch_saturation = 0.5;
    entry.engine_agreement = 0.5;
    entry.provenance.source_game = "test-game-001";
    entry.provenance.player = "test-player";
    entry.provenance.date_event = "2026-01-01 test";
    entry.provenance.source_kind = "professional";
    entry.provenance.exact_line = "7g7f 3c3d";
    entry.provenance.reanalysis_engine = "";
    entry.provenance.reanalysis_config = "";
    entry.provenance.novelty_status = "known";
    entry.provenance.bucket = DatasetBucket::ProfessionalKoshikakegin;
    return entry;
}

/* 玉だけの局面（先手番）。先手の玉は 5 九、後手の玉は 5 一 */
const char* kKingsOnly = "4k4/9/9/9/9/9/9/9/4K4 b - 1";

/* 先手の桂が 5 七にあるだけの局面（4 五・6 五への突撃の確認用） */
const char* kKnightOnly = "4k4/9/9/9/9/9/4N4/9/4K4 b - 1";

/* 先手の持ち駒に角があり、角は盤上に無い局面（角打ちの確認用） */
const char* kBishopInHand = "4k4/9/9/9/9/9/9/9/4K4 b B 1";

/* 両者の持ち駒に角がある局面（角交換直後の領域） */
const char* kAngleExchanged = "lnsgkgsnl/1r7/ppppppppp/9/9/9/PPPPPPPPP/7R1/LNSGKGSNL b Bb 1";

/* 平手の初期局面（領域の外） */
const char* kStartpos = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/* 先手が checkmate されている局面（先手の玉は 1 九、後手の飛車は 1 一） */
const char* kBlackMated = "4k3r/9/9/9/9/9/9/6g2/7gK b - 1";

/*
{
  "責務": { "test_mirror_and_features": "先後の写しと領域の特徴（金・飛車・角交換）を確かめる" },
  "処理": ["写しが対合であること・後手の金の位置・角交換の判定・信頼度の式を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_mirror_and_features() {
    assert(mirror_square(Color::Black, Square{4, 8}).file == 4);
    assert(mirror_square(Color::White, Square{4, 8}).file == 6);
    assert(mirror_square(Color::White, Square{4, 8}).rank == 2);
    const Square round_trip = mirror_square(Color::White, mirror_square(Color::White, Square{3, 7}));
    assert(round_trip.file == 3 && round_trip.rank == 7);

    /* 先後反転の確認。先手の金は 4 八、後手の金は 6 二（180 度回転） */
    const Position black_gold = Position::from_sfen("4k4/9/9/9/9/9/9/5G3/4K4 b - 1");
    const Position white_gold = Position::from_sfen("4k4/3g5/9/9/9/9/9/9/4K4 w - 1");
    assert(territory_features(black_gold, Color::Black).gold_placed);
    assert(territory_features(white_gold, Color::White).gold_placed);
    assert(!territory_features(black_gold, Color::White).gold_placed);

    const Position exchanged = Position::from_sfen(kAngleExchanged);
    assert(territory_features(exchanged, Color::Black).angle_exchanged);
    assert(!territory_features(Position::from_sfen(kStartpos), Color::Black).angle_exchanged);

    /* 信頼度の式（角交換 0.35、銀 0.25 を 2 で割った項、金 0.2、飛車 0.2） */
    TerritoryFeatures features;
    features.angle_exchanged = true;
    assert(territory_confidence(features) > 0.349 && territory_confidence(features) < 0.351);
    features.formation_silvers = 2;
    features.gold_placed = true;
    features.rook_placed = true;
    assert(territory_confidence(features) == 1.0);
    assert(territory_confidence(TerritoryFeatures{}) == 0.0);
}

/*
{
  "責務": { "test_waits_tempo_and_drops": "手待ちグラフ・手番状態・角打ちの値を確かめる" },
  "処理": ["玉だけの局面で手待ちが玉のみ・最小コストであること、手数の偶奇、角打ちの王手と斜めの値を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_waits_tempo_and_drops() {
    const Position kings = Position::from_sfen(kKingsOnly);
    const std::vector<Move> legal = generate_legal_moves(kings);
    const std::vector<WaitEdge> edges = waiting_move_graph(kings, legal, Color::Black);
    assert(!edges.empty());
    for (const WaitEdge& edge : edges) {
        assert(edge.kind == WaitKind::King);
        assert(edge.cost == 1.0);
    }
    const std::optional<WaitEdge> wait = best_wait(edges);
    assert(wait.has_value() && wait->cost == 1.0);

    const TempoState tempo = tempo_state(kings, legal, Color::Black);
    assert(tempo.parity == 1);
    assert(tempo.useful_waits == static_cast<std::uint32_t>(edges.size()));
    assert(!tempo.desired_attack_timing);

    /* 角打ち。4 二は後手玉に王手、1 九は王手にならない */
    const Position bishop = Position::from_sfen(kBishopInHand);
    const Move check_drop{std::nullopt, Square{4, 2}, PieceType::Bishop, false};
    const Move quiet_drop{std::nullopt, Square{1, 9}, PieceType::Bishop, false};
    assert(is_bishop_drop(check_drop));
    assert(bishop_drop_score(bishop, check_drop, Color::Black) == 0.75);
    assert(bishop_drop_score(bishop, quiet_drop, Color::Black) == 0.25);
    assert(bishop_drop_score(bishop, Move{Square{1, 1}, Square{1, 2}, PieceType::None, false}, Color::Black) == 0.0);
}

/*
{
  "責務": { "test_knight_and_gate": "桂馬の突撃と仕掛けの式を確かめる" },
  "処理": ["5 七の桂が 4 五へ動く手が突撃になること、式の値と仕掛けの判定を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_knight_and_gate() {
    const Position knight = Position::from_sfen(kKnightOnly);
    const Move launch{Square{5, 7}, Square{4, 5}, PieceType::None, false};
    const Move quiet{Square{5, 7}, Square{5, 5}, PieceType::None, false};
    assert(is_knight_launch(knight, launch, Color::Black));
    assert(!is_knight_launch(knight, quiet, Color::Black));
    assert(is_attack_gate(knight, launch, Color::Black));

    KnightLaunchInputs inputs;
    inputs.attack_tempo = 1.0;
    inputs.silver_pressure = 0.5;
    inputs.bishop_synergy = 1.0;
    assert(knight_launch_value(inputs) == 2.5);
    inputs.premature = 1.0;
    assert(knight_launch_value(inputs) == 1.5);

    GateInputs gate;
    gate.pwin_after_defense = 0.6;
    gate.initiative = 1.0;
    gate.counterattack_risk = 0.2;
    assert(gate_value(gate) > 1.39 && gate_value(gate) < 1.41);
}

/*
{
  "責務": { "test_theory_book": "定跡の検査と既知の最善手の優先（新手に変えない）を確かめる" },
  "処理": ["由来の欠けを拒否し、確からしい定跡は既知の最善手を返し、低い確からしさでは返さないことを検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_theory_book() {
    TheoryBook book;
    BookEntry incomplete = book_entry(kKingsOnly, "5i4h", 0.9);
    incomplete.provenance.source_game.clear();
    bool rejected = false;
    try {
        book.add(incomplete);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    book.add(book_entry(kKingsOnly, "5i4h", 0.9));
    assert(book.size() == 1);
    assert(book.find(kKingsOnly) != nullptr);

    /* 既知の最善手 5 九→4 八（5i4h）を指す。領域の評価は使わない */
    auto shared = std::make_shared<TheoryBook>(book);
    GardenRollandEngine engine(GardenEngineConfig{}, shared);
    const Position kings = Position::from_sfen(kKingsOnly);
    const SearchResult known = engine.search(kings, SearchLimits{});
    assert(move_to_usi(known.best_move) == "5i4h");
    assert(known.info.find("book=hit") != std::string::npos);

    /* 確からしさが閾値未満なら定跡を使わない */
    TheoryBook weak;
    weak.add(book_entry(kKingsOnly, "5i4h", 0.1));
    GardenRollandEngine weak_engine(GardenEngineConfig{}, std::make_shared<TheoryBook>(weak));
    const SearchResult fallback = weak_engine.search(kings, SearchLimits{});
    assert(fallback.info.find("book=miss") != std::string::npos);
    assert(is_legal(kings, fallback.best_move));

    const std::map<DatasetBucket, std::size_t> counts = book.bucket_counts();
    assert(counts.size() == 1 && counts.at(DatasetBucket::ProfessionalKoshikakegin) == 1);
    assert(dataset_bucket_name(DatasetBucket::FujiiGames) == "FUJII_GAMES");
    assert(dataset_bucket_name(DatasetBucket::Descendant) == "DESCENDANT");
}

/*
{
  "責務": { "test_engine_territory_and_fallback": "領域の外では汎用 fallback に移り、中断・終局・千日手を確かめる" },
  "処理": ["平手で領域外の表示と fallback の手、中断でも合法手、終局で指さないこと、履歴の不一致の拒否を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_engine_territory_and_fallback() {
    GardenRollandEngine engine;
    const Position startpos = Position::from_sfen(kStartpos);
    const SearchResult exited = engine.search(startpos, SearchLimits{});
    assert(exited.info.find("territory_exit") != std::string::npos);
    /* 駒得が無いので、fallback は合法手の USI の最小を選ぶ */
    assert(move_to_usi(exited.best_move) == legal_usi_min(startpos));
    assert(is_legal(startpos, exited.best_move));

    /* 中断されても合法手を返す */
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(startpos, SearchLimits{});
    assert(cancelled.info.find("cancelled") != std::string::npos);
    assert(is_legal(startpos, cancelled.best_move));
    engine.clear_cancel();
    assert(!engine.cancel_requested());

    /* 終局（先手が詰まされている）では指さない */
    const Position mated = Position::from_sfen(kBlackMated);
    assert(adjudicate_terminal_position(mated).status != TerminalPositionStatus::Ongoing);
    const SearchResult terminal = engine.search(mated, SearchLimits{});
    assert(terminal.info.find("terminal") != std::string::npos);

    /* 履歴の末尾が局面と一致しなければ拒否する */
    const std::vector<Position> history{Position::from_sfen(kKingsOnly)};
    bool rejected = false;
    try {
        static_cast<void>(engine.search(SearchRequest{startpos, SearchLimits{}, SearchHistoryView{history}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    assert(engine.history_aware());
    assert(engine.name() == "garden_rolland");
}

/*
{
  "責務": { "test_pure_and_registry": "Pure/Reference と Registry 登録の ID の一意性を確かめる" },
  "処理": ["6 種の Pure の ID が一意で 1 機能だけを持つこと、Registry へ 7 件登録できることを検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_pure_and_registry() {
    const std::vector<PureVariant> variants{
        PureVariant::KakugawariKoshikakeginBookV1, PureVariant::TempoGeometryV1,
        PureVariant::WaitingMoveGraphV1,           PureVariant::BishopDropGeometryV1,
        PureVariant::KoshikakeginAttackGateV1,     PureVariant::ResearchFrontierV1};
    std::set<std::string> ids;
    for (const PureVariant variant : variants) {
        ids.insert(std::string(pure_variant_id(variant)));
        assert(pure_variant_config(variant).features != kAllGardenFeatures);
    }
    assert(ids.size() == 6);
    assert(pure_variant_config(PureVariant::TempoGeometryV1).features == kFeatureTempo);

    kadoka::best::ParticipantRegistry registry;
    const std::vector<kadoka::best::Participant> participants = register_garden_participants(registry);
    assert(participants.size() == 7);
    assert(participants.front().family == std::string(kGardenRegistryId));
    std::set<std::string> registered;
    for (const kadoka::best::Participant& participant : participants) {
        registered.insert(participant.id.value);
    }
    assert(registered.size() == 7);
    /* 同じ ID の二重登録は拒否される */
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participants.front());
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    assert(duplicate_rejected);
}

/*
{
  "責務": { "test_formulas_and_promotion": "研究・準備・枝・新手・昇格の式を確かめる" },
  "処理": ["定跡が無ければ frontier は 0、差・優先度・新手の和、Elo 差と昇格条件を検査する"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_formulas_and_promotion() {
    assert(research_frontier(nullptr) == 0.0);
    BookEntry entry = book_entry(kKingsOnly, "5i4h", 0.9);
    entry.theory_depth = 40;
    entry.branch_saturation = 0.2;
    entry.engine_agreement = 0.3;
    /* 40/40 + 0.2 + 0.3 - (1 - 0.9) */
    assert(research_frontier(&entry) > 1.39 && research_frontier(&entry) < 1.41);
    assert(preparation_asymmetry(30, 20) == 10.0);

    BranchPriorityInputs branch;
    branch.strategic_importance = 1.0;
    branch.professional_frequency = 2.0;
    assert(branch_priority(branch) == 3.0);

    NoveltyInputs novelty;
    novelty.pwin_gain = 0.5;
    novelty.own_uncertainty = 0.2;
    assert(novelty_value(novelty) > 0.29 && novelty_value(novelty) < 0.31);

    assert(specialist_elo_delta(1500.0, 1450.0) == 50.0);
    assert(promotion_gate_passes(50.0, 400, 200));
    assert(!promotion_gate_passes(50.0, 100, 200));
    assert(!promotion_gate_passes(-1.0, 400, 200));
}

/*
{
  "責務": { "test_states_opponents_saturation": "局面の段階・相手の種類の名前と枝の飽和度の比を確かめる" },
  "処理": ["名前が一意で大文字であること、飽和度が合法な子の数で割った比で [0,1] に丸まることを検査する"],
  "引数": { },
  "戻り値": "なし"
}
*/
void test_states_opponents_saturation() {
    const std::vector<GardenState> states{
        GardenState::Foundation,    GardenState::Terrace,    GardenState::FloatingGarden, GardenState::TempoDance,
        GardenState::GateSelection, GardenState::Bloom,      GardenState::AirBattle,      GardenState::CollapseLine,
        GardenState::Replant,       GardenState::DeepGarden, GardenState::Descendant,     GardenState::Outside};
    std::set<std::string> state_names;
    for (const GardenState state : states) {
        state_names.insert(std::string(garden_state_name(state)));
    }
    assert(state_names.size() == 12);
    assert(garden_state_name(GardenState::FloatingGarden) == "FLOATING_GARDEN");
    assert(garden_state_name(GardenState::Outside) == "OUTSIDE");

    const std::vector<OpponentKind> kinds{
        OpponentKind::SameSpecialist,   OpponentKind::StrongGeneralEngine, OpponentKind::AntiBookDeviator,
        OpponentKind::EarlyHayakuriGin, OpponentKind::BoginSwitch,         OpponentKind::UnusualKing,
        OpponentKind::EarlyKnight,      OpponentKind::DelayedAttack,       OpponentKind::WaitingMoveSpecialist,
        OpponentKind::NoveltyGenerator, OpponentKind::ExternalStrongEngine};
    std::set<std::string> kind_names;
    for (const OpponentKind kind : kinds) {
        kind_names.insert(std::string(opponent_kind_name(kind)));
    }
    assert(kind_names.size() == 11);
    assert(opponent_kind_name(OpponentKind::EarlyKnight) == "EARLY_KNIGHT");

    /* 合法な子が 0 なら 0。研究済みが合法より多くても 1 に丸める */
    assert(branch_saturation_ratio(3, 0) == 0.0);
    assert(branch_saturation_ratio(2, 8) == 0.25);
    assert(branch_saturation_ratio(9, 8) == 1.0);
}

/* 両者が完成形（角は持ち駒）の局面と、先手だけ銀が出た局面、桂の突撃が出来る局面 */
const char* kBothComplete = "lr5nl/3g2k2/2n1psgp1/p1pps1p1p/1p5P1/P1P1SPP1P/1PSPPGN2/2K2G3/LN5RL b Bb 1";

/*
{
  "責務": { "test_territory_waits_gates": "領域特徴・手待ちの内訳・仕掛け口・段階を確かめる" },
  "処理": ["完成形の特徴、手待ちのコストが基本以上で取られる手が高いこと、系統の分類と順序、段階と相手の手待ちを検査する"],
  "引数": {},
  "戻り値": "なし"
}
*/
void test_territory_waits_gates() {
    const Position position = Position::from_sfen(kBothComplete);
    const std::vector<Move> legal = generate_legal_moves(position);
    const GardenTerritory territory = garden_territory(position, Color::Black);
    assert(territory.base.angle_exchanged && territory.base.gold_placed && territory.base.rook_placed);
    assert(territory.affinity > 0.8 && territory.knight_ready && territory.launch_ready);
    assert(territory.bishop_in_hand[0] && territory.bishop_in_hand[1]);

    const std::vector<WaitAssessment> waits = assess_waits(position, legal, Color::Black);
    assert(!waits.empty());
    for (const WaitAssessment& wait : waits) {
        assert(wait.edge.cost >= wait_cost(wait.edge.kind));
    }
    /* 同じ後の局面が履歴にあれば千日手の危険が加わる */
    const std::vector<Position> history{position.after_move(waits.front().edge.move)};
    assert(assess_waits(position, legal, Color::Black, history).front().repetition_risk > 0.0);

    const TempoState tempo = tempo_state(position, legal, Color::Black);
    assert(tempo.king_waits > 0 && tempo.rook_waits > 0 && tempo.opponent_waits > 0);

    const std::vector<GateCandidate> gates = attack_gate_candidates(position, legal, Color::Black, nullptr);
    std::set<GateFamily> families;
    for (std::size_t i = 0; i < gates.size(); ++i) {
        families.insert(gates[i].family);
        assert(i == 0 || gates[i - 1].value >= gates[i].value);
    }
    assert(families.count(GateFamily::Knight45) != 0 && families.count(GateFamily::Delayed) != 0);
    assert(families.count(GateFamily::BishopDrop) != 0);

    assert(classify_garden_state(position, {}, nullptr) == GardenState::GateSelection);
    assert(classify_garden_state(Position::from_sfen(kStartpos), {}, nullptr) == GardenState::Outside);
    assert(classify_garden_state(Position::from_sfen(kAngleExchanged), {}, nullptr) == GardenState::Foundation);
}

/*
{
  "責務": { "test_bishop_graph": "角打ちのグラフと相手の脅威を確かめる" },
  "処理": ["王手と飛車当たりの節点があること、相手の脅威が後手の角打ちから作られること、角が無ければ空を検査する"],
  "引数": {},
  "戻り値": "なし"
}
*/
void test_bishop_graph() {
    const Position position = Position::from_sfen("4k4/9/9/9/6r2/9/9/9/4K4 b Bb 1");
    const BishopDropGraph graph = bishop_drop_graph(position, Color::Black);
    bool check = false;
    bool rook = false;
    bool fork = false;
    for (const BishopDropNode& node : graph.own) {
        check = check || node.gives_check;
        rook = rook || node.attacks_rook;
        fork = fork || node.fork;
        assert(node.denies_drop);
    }
    assert(check && rook && fork && !graph.opponent_threats.empty());
    assert(bishop_drop_graph(Position::from_sfen(kKingsOnly), Color::Black).own.empty());
}

/*
{
  "責務": { "test_research": "取り込み・研究密度・飽和度・準備の推定・時間の再配分を確かめる" },
  "処理": ["非合法手の拒否、再解析の一致が無い手を固定の正解にしないこと、子の集計、推定と残高を検査する"],
  "引数": {},
  "戻り値": "なし"
}
*/
void test_research() {
    TheoryCorpus corpus;
    TheoryRecord record;
    record.start_sfen = kAngleExchanged;
    record.moves = {"3i4h", "7a6b"};
    record.source = book_entry(kKingsOnly, "5i4h", 0.9).provenance;
    assert(corpus.ingest(record) == 2);
    assert(corpus.ingest(record) == 0);
    record.source.source_game = "test-game-002";
    record.moves = {"3i4h", "1a1i"};
    bool rejected = false;
    try {
        static_cast<void>(corpus.ingest(record));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    const Position root = Position::from_sfen(kAngleExchanged);
    const TheoryDensity density = corpus.density(root);
    assert(density.professional == 1 && density.depth == 2 && density.novelty_frontier);
    const TheoryBook book = corpus.build_book();
    assert(book.size() == 2);
    assert(book.find(root.to_sfen())->branch_confidence == 0.0);
    const BranchStats stats = branch_stats(root, book);
    assert(stats.explored == 1 && stats.unresolved.size() == stats.legal - 1);

    record.moves = {"3i4h"};
    record.engine_agrees = {0};
    assert(corpus.ingest(record) == 1);
    assert(corpus.build_book().find(root.to_sfen())->branch_confidence == 0.5);

    PreparationObservation observation;
    observation.familiar_plies = 20;
    observation.koshikakegin_specialist = true;
    assert(estimate_opponent_depth(observation) == 30);

    FrontierComputeBank bank;
    bank.deposit(1000);
    assert(bank.withdraw(0.25) == 250 && bank.balance() == 750);
}

/*
{
  "責務": { "test_arena_view_expert": "相手の集団・対局・Elo・昇格・表示・専門家の意見を確かめる" },
  "処理": ["各相手が合法手を返すこと、領域外の開始の除外、先後 2 局、対局数不足で昇格しないこと、JSON の項目を検査する"],
  "引数": {},
  "戻り値": "なし"
}
*/
void test_arena_view_expert() {
    const Position position = Position::from_sfen(kBothComplete);
    int built = 0;
    for (int value = 0; value <= static_cast<int>(OpponentKind::ExternalStrongEngine); ++value) {
        const std::unique_ptr<Engine> opponent = make_opponent(static_cast<OpponentKind>(value));
        if (opponent) {
            ++built;
            assert(is_legal(position, opponent->search(position, SearchLimits{}).best_move));
        }
    }
    assert(built == 9);

    assert(elo_from_tally(Tally{}) == 0.0);
    assert(elo_from_tally(Tally{3, 1, 0, 0}) > 190.0 && elo_from_tally(Tally{3, 1, 0, 0}) < 192.0);

    const BenchmarkReport report =
        run_same_base_benchmark(GardenEngineConfig{}, nullptr, {position, position, Position::from_sfen(kStartpos)},
                                {OpponentKind::EarlyKnight}, 6, 200);
    assert(report.starts_used == 1 && report.starts_rejected == 1);
    const Tally& h = report.head_to_head;
    assert(h.wins + h.losses + h.draws == 2 && h.tactical_failures == 0);
    assert(report.population.size() == 1 && !report.promoted);

    const std::string json = garden_detail_json(position, {}, nullptr, {}, &report);
    for (const char* key : {"\"territory\"", "\"state\"", "\"tempo\"", "\"waits\"", "\"gates\"", "\"bishop_drops\"",
                            "\"knight_launch\"", "\"preparation_asymmetry\"", "\"specialist_elo_delta\""}) {
        assert(json.find(key) != std::string::npos);
    }

    GardenRollandEngine engine;
    const ExpertOpinion opinion = expert_opinion(engine, position);
    assert(opinion.prefer_over_general && !opinion.move_usi.empty());
    assert(!expert_opinion(engine, Position::from_sfen(kStartpos)).prefer_over_general);
}

} /* namespace */

int main() {
    test_territory_waits_gates();
    test_bishop_graph();
    test_research();
    test_arena_view_expert();
    test_mirror_and_features();
    test_waits_tempo_and_drops();
    test_knight_and_gate();
    test_theory_book();
    test_engine_territory_and_fallback();
    test_pure_and_registry();
    test_formulas_and_promotion();
    test_states_opponents_saturation();
    return 0;
}
