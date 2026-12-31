#pragma once

#include "kadoka/garden/garden_features.hpp"

#include <span>

namespace kadoka::shogi::garden {

/* {"責務": {"GardenTerritory": "Issue #349 の 3 節の領域特徴を盤面からまとめて保持する"}, "フィールド": {"base": "信頼度の計算に使う特徴", "affinity": "G(position)。territory_confidence の値", "king": "自玉の升", "rook_depth": "自分の飛車の段（自分視点。盤上に無ければ 0）", "pawn_ranks": "4・5・6・7 筋の最も進んだ自分の歩の段（自分視点。無ければ 0）", "bishop_in_hand": "両者の角の持ち駒の有無（自分, 相手）", "knight_ready": "3 七か 7 七（自分視点）に桂がある", "launch_ready": "桂の突撃が合法手にある（手番側だけ）"}} */
struct GardenTerritory {
    TerritoryFeatures base{};
    double affinity{0.0};
    Square king{};
    std::uint8_t rook_depth{0};
    std::array<std::uint8_t, 4> pawn_ranks{};
    std::array<bool, 2> bishop_in_hand{};
    bool knight_ready{false};
    bool launch_ready{false};
};

/* {"責務": {"garden_territory": "局面から領域特徴を作る"}, "引数": {"position": "局面", "me": "特徴を数える側"}, "戻り値": "領域特徴"} */
[[nodiscard]] GardenTerritory garden_territory(const Position& position, Color me);

/* {"責務": {"with_side": "盤と持ち駒を保って手番だけを指定の側にした局面を作る（手待ちと相手の選択肢を数えるため）"}, "引数": {"position": "局面", "side": "手番にする側"}, "戻り値": "局面。反対側の玉に王手が掛かっていて作れない場合は空"} */
[[nodiscard]] std::optional<Position> with_side(const Position& position, Color side);

/* {"責務": {"WaitAssessment": "手待ち 1 件の構造コストの内訳（Issue #349 の 8 節）を保持する"}, "フィールド": {"edge": "手と種類。cost は内訳を足した合計", "king_safety": "自玉の周りで相手の利きが増えた升の数に応じた値", "rook_efficiency": "飛車の合法手が減った量に応じた値", "tactical_exposure": "動かした駒が取られ得るなら加える値", "option_loss": "合法手の総数が減った量に応じた値", "repetition_risk": "指した後の局面が履歴に現れた回数に応じた値", "reversible": "動かした駒を元の升へ戻せる"}} */
struct WaitAssessment {
    WaitEdge edge{};
    double king_safety{0.0};
    double rook_efficiency{0.0};
    double tactical_exposure{0.0};
    double option_loss{0.0};
    double repetition_risk{0.0};
    bool reversible{false};
};

/* {"責務": {"assess_waits": "手待ちの各辺に王の安全・飛車の働き・戦術上の露出・将来の選択肢・千日手の危険を加える"}, "処理": ["王手になる手は手待ちから除く", "cost は種類の基本コストと 5 項の和。重みは #349 の既定値"], "引数": {"position": "局面", "legal": "Core の合法手", "me": "指す側（手番）", "history": "局面履歴（空でよい）"}, "戻り値": "手待ちの内訳の列（合法手の順）"} */
[[nodiscard]] std::vector<WaitAssessment> assess_waits(const Position& position, const std::vector<Move>& legal,
                                                       Color me, std::span<const Position> history = {});

/* {"責務": {"assessed_edges": "手待ちの内訳から合計コストの辺を取り出し best_wait に渡せる形にする"}, "引数": {"waits": "内訳の列"}, "戻り値": "辺の列"} */
[[nodiscard]] std::vector<WaitEdge> assessed_edges(const std::vector<WaitAssessment>& waits);

/* {"責務": {"GateFamily": "仕掛け口の系統（Issue #349 の 9 節）"}, "値": {"Knight45": "4 五桂系", "Pawn35": "3 五歩系", "Pawn45": "4 五歩系", "Pawn24": "2 四歩の突き捨て", "Files67": "6・7 筋", "BishopDrop": "角打ちの準備・実行", "Sacrifice": "上記以外で取られる歩の突き・打ち", "Delayed": "仕掛けの延期（最善の手待ち）"}} */
enum class GateFamily : std::uint8_t { Knight45, Pawn35, Pawn45, Pawn24, Files67, BishopDrop, Sacrifice, Delayed };

/* {"責務": {"gate_family": "合法手が属する仕掛け口の系統を返す（Delayed は返さない）"}, "引数": {"position": "指す前の局面", "move": "合法手", "me": "指す側"}, "戻り値": "系統。仕掛けでなければ空"} */
[[nodiscard]] std::optional<GateFamily> gate_family(const Position& position, const Move& move, Color me);

/* {"責務": {"gate_inputs": "仕掛け 1 手の GateValue の各項を作る"}, "処理": ["取る駒から受けの後の勝率を近似する", "相手の合法手に移動先の取りと王手があれば反撃のリスクを加える", "定跡があるのに手が最善手と違えば新手の不確実性を加える"], "引数": {"position": "指す前の局面", "move": "合法手", "me": "指す側", "book": "現局面の定跡（無ければ nullptr）"}, "戻り値": "GateValue の入力"} */
[[nodiscard]] GateInputs gate_inputs(const Position& position, const Move& move, Color me, const BookEntry* book);

/* {"責務": {"GateCandidate": "比較する仕掛け候補 1 件"}, "フィールド": {"move": "合法手", "family": "系統", "value": "GateValue"}} */
struct GateCandidate {
    Move move{};
    GateFamily family{GateFamily::Delayed};
    double value{0.0};
};

/* {"責務": {"attack_gate_candidates": "仕掛け候補と延期の手を GateValue で比べる"}, "引数": {"position": "局面", "legal": "Core の合法手", "me": "指す側", "book": "現局面の定跡（無ければ nullptr）"}, "戻り値": "値の大きい順（同値は USI 順）の候補"} */
[[nodiscard]] std::vector<GateCandidate> attack_gate_candidates(const Position& position,
                                                                const std::vector<Move>& legal, Color me,
                                                                const BookEntry* book);

/* {"責務": {"BishopDropNode": "BishopDropGraph の 1 節点（持ち角を打てる升）の性質"}, "フィールド": {"move": "角打ちの合法手", "gives_check": "王手", "attacks_rook": "飛車・竜への当たり", "fork": "玉・飛車・金銀の 2 枚以上への当たり", "makes_horse": "次に成れる升（敵陣への利きまたは敵陣の升）", "defensive": "打った角が自玉の隣に利く", "denies_drop": "相手も角を持ち、この升が相手の打てる升である", "long_diagonal": "長い斜め", "safe": "相手がすぐに取れない", "value": "節点の値"}} */
struct BishopDropNode {
    Move move{};
    bool gives_check{false};
    bool attacks_rook{false};
    bool fork{false};
    bool makes_horse{false};
    bool defensive{false};
    bool denies_drop{false};
    bool long_diagonal{false};
    bool safe{false};
    double value{0.0};
};

/* {"責務": {"BishopDropGraph": "盤上に無い角の潜在配置の全体と、相手の角打ちの脅威を保持する"}, "フィールド": {"own": "自分の角打ちの節点", "opponent_threats": "相手の角打ちの節点のうち王手か両取りか飛車当たりのもの"}} */
struct BishopDropGraph {
    std::vector<BishopDropNode> own;
    std::vector<BishopDropNode> opponent_threats;
};

/* {"責務": {"bishop_drop_node": "角打ち 1 手の性質と値を作る"}, "引数": {"position": "指す前の局面（手番が me）", "move": "角打ちの合法手", "me": "打つ側"}, "戻り値": "節点。角打ちでなければ値 0"} */
[[nodiscard]] BishopDropNode bishop_drop_node(const Position& position, const Move& move, Color me);

/* {"責務": {"bishop_drop_graph": "自分と相手の角打ちの全節点を作る"}, "引数": {"position": "局面", "me": "自分"}, "戻り値": "グラフ。手番を移せない側の節点は空"} */
[[nodiscard]] BishopDropGraph bishop_drop_graph(const Position& position, Color me);

/* {"責務": {"classify_garden_state": "局面と履歴から Issue #349 の 4 節の段階を判定する"}, "処理": ["領域外（affinity が閾値未満）は Outside", "履歴に定跡があり現局面に無ければ DeepGarden", "王手は CollapseLine、盤上の馬や打った後の角交換戦は AirBattle、4 五・6 五の桂は Bloom", "直前まで完成形だった形が崩れたら Replant", "両者完成なら桂の突撃の有無で GateSelection か TempoDance、自分だけ完成は FloatingGarden", "銀が出ていれば Terrace、角交換済みは Foundation、他は Descendant"], "引数": {"position": "局面", "history": "過去の局面（末尾は現局面でも可）", "book": "定跡（nullptr 可）", "threshold": "領域の閾値"}, "戻り値": "段階"} */
[[nodiscard]] GardenState classify_garden_state(const Position& position, std::span<const Position> history,
                                                const TheoryBook* book, double threshold = 0.3);

/* {"責務": {"BranchStats": "定跡の子の集計（Branch Saturation）を保持する"}, "フィールド": {"legal": "合法手の数", "explored": "子局面が定跡にある手の数", "saturation": "explored / legal", "unresolved": "定跡にない手（USI 順）"}} */
struct BranchStats {
    std::size_t legal{0};
    std::size_t explored{0};
    double saturation{0.0};
    std::vector<std::string> unresolved;
};

/* {"責務": {"branch_stats": "合法な子のうち定跡にある子を数える。手数を無視して手順の転置を同じ局面とする"}, "引数": {"position": "局面", "book": "定跡"}, "戻り値": "集計"} */
[[nodiscard]] BranchStats branch_stats(const Position& position, const TheoryBook& book);

/* {"責務": {"PreparationObservation": "相手の研究の深さを推定する観測値（Issue #349 の 13 節）"}, "フィールド": {"familiar_plies": "定跡の手順どおりに進んだ手数", "fast_reply_ratio": "速く返した手の割合 [0,1]", "branch_usage": "相手がこの枝を過去に指した回数", "koshikakegin_specialist": "相手が同じ戦型の専門", "cached_probability": "事前計算した枝である確率 [0,1]"}} */
struct PreparationObservation {
    std::uint32_t familiar_plies{0};
    double fast_reply_ratio{0.0};
    std::uint32_t branch_usage{0};
    bool koshikakegin_specialist{false};
    double cached_probability{0.0};
};

/* {"責務": {"estimate_opponent_depth": "観測値から相手の研究の深さ（手数）を推定する"}, "処理": ["familiar_plies に速い応手・使用回数・専門・事前計算の上乗せを足す。重みは #349 の既定値"], "引数": {"observation": "観測値"}, "戻り値": "推定の深さ"} */
[[nodiscard]] std::uint32_t estimate_opponent_depth(const PreparationObservation& observation);

/* {"責務": {"FrontierComputeBank": "定跡で節約した時間を定跡の切れ目へ再配分する（SavedOpeningCompute -> FrontierComputeBank）"}, "補足": ["対局の時間管理への接続は未接続"]} */
class FrontierComputeBank {
  public:
    /* {"責務": {"deposit": "節約した時間を積む"}, "引数": {"milliseconds": "節約した時間"}} */
    void deposit(std::uint64_t milliseconds) noexcept;
    /* {"責務": {"withdraw": "定跡の外で残高の一部を引き出す"}, "引数": {"fraction": "引き出す割合 [0,1]"}, "戻り値": "引き出した時間"} */
    [[nodiscard]] std::uint64_t withdraw(double fraction) noexcept;
    /* {"責務": {"balance": "残高を返す"}, "戻り値": "ミリ秒"} */
    [[nodiscard]] std::uint64_t balance() const noexcept;

  private:
    std::uint64_t balance_{0};
};

/* {"責務": {"TheoryRecord": "取り込む 1 本の手順（棋譜・解析・自己対局）"}, "フィールド": {"start_sfen": "開始局面", "moves": "USI の手順", "source": "由来の雛形。source_game・player・date_event・source_kind を使う", "engine_agrees": "再解析の Engine の最善手と一致した手の番号（0 始まり）"}} */
struct TheoryRecord {
    std::string start_sfen;
    std::vector<std::string> moves;
    Provenance source{};
    std::vector<std::size_t> engine_agrees;
};

/* {"責務": {"TheoryDensity": "局面の研究密度（Issue #349 の 5 節）"}, "フィールド": {"professional": "プロ・歴史の棋譜の数", "engine": "Engine 解析の数", "self_play": "自己対局の訪問数", "depth": "この局面から先に記録された最大の手数", "agreement": "最頻の手が占める割合", "alternatives": "最頻でない候補手の数", "novelty_frontier": "訪問が 1 回だけの末端"}} */
struct TheoryDensity {
    std::uint32_t professional{0};
    std::uint32_t engine{0};
    std::uint32_t self_play{0};
    std::uint32_t depth{0};
    double agreement{0.0};
    std::uint32_t alternatives{0};
    bool novelty_frontier{false};
};

/* {"責務": {"TheoryCorpus": "手順を合法性を確かめながら集計し、研究密度と定跡を作る"}, "補足": ["外部棋譜の手は固定の正解にしない。再解析の一致が無い手の確からしさは 0 とする", "取り込み元の棋譜データは同梱しない（未接続）"]} */
class TheoryCorpus {
  public:
    /* {"責務": {"ingest": "手順 1 本を領域内の局面だけ集計する"}, "処理": ["全手を Core の合法手で再生してから反映する（途中で失敗すれば何も加えない）", "同じ source_game は 2 回数えない"], "引数": {"record": "手順", "threshold": "領域の閾値"}, "戻り値": "集計した局面の数", "エラー": {"std::invalid_argument": "非合法手、または由来の欠け"}} */
    std::size_t ingest(const TheoryRecord& record, double threshold = 0.3);
    /* {"責務": {"density": "局面の研究密度を返す"}, "引数": {"position": "局面"}, "戻り値": "密度。未登録なら全て 0"} */
    [[nodiscard]] TheoryDensity density(const Position& position) const;
    /* {"責務": {"build_book": "最頻の手を持つ定跡を作る"}, "戻り値": "定跡。確からしさは最頻の手の再解析の一致率"} */
    [[nodiscard]] TheoryBook build_book() const;

  private:
    /* {"責務": {"MoveStats": "1 手の集計"}} */
    struct MoveStats {
        std::uint32_t count{0};
        std::uint32_t agreed{0};
    };
    /* {"責務": {"Node": "1 局面の集計"}} */
    struct Node {
        std::string sfen;
        TheoryDensity density{};
        std::map<std::string, MoveStats> moves;
        Provenance source{};
    };
    std::map<std::string, Node> nodes_;
    std::map<std::string, bool> games_;
};

} /* namespace kadoka::shogi::garden */
