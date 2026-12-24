#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::garden {

/* Registry 上の識別子。Issue #349 の個体 ID として固定する（#349）。 */
inline constexpr std::string_view kGardenRegistryId = "garden_rolland";

/*
{
  "責務": { "TerritoryFeatures": "角換わり腰掛け銀の領域に入っているかを示す局面の特徴を保持する" },
  "フィールド": {
    "angle_exchanged": "両者が持ち駒に角を持つ（角交換直後）なら true（#349 既定の定義）",
    "formation_silvers": "自分の銀のうち腰掛け銀の枠（中央 4-6 筋・自陣側の 3 段）にある数。0 から 2 に丸める（#349 既定値）",
    "gold_placed": "▲4八金 / △6二金 に相当する位置に自分の金があれば true（#349 既定値）",
    "rook_placed": "▲2九飛 / △8一飛 に相当する位置に自分の飛車があれば true（#349 既定値）",
    "ply": "局面の手数（参照用。信頼度の計算には使わない）"
  }
}
*/
struct TerritoryFeatures {
    bool angle_exchanged{false};
    std::uint8_t formation_silvers{0};
    bool gold_placed{false};
    bool rook_placed{false};
    std::uint32_t ply{0};
};

/*
{
  "責務": { "TempoState": "手番の順番（手待ち・仕掛け権）を表す状態を保持する" },
  "フィールド": {
    "parity": "手数の偶奇。手番側から見た順番（0 か 1）",
    "useful_waits": "手待ちグラフで、コストが 1 以下の手待ちの数",
    "forced_commitment": "王手または取りがあり、手番を即決める必要がある局面なら true",
    "desired_attack_timing": "仕掛けの候補（仕掛けゲート、▲4五桂相当）が合法手にあれば true"
  }
}
*/
struct TempoState {
    std::uint32_t parity{0};
    std::uint32_t useful_waits{0};
    bool forced_commitment{false};
    bool desired_attack_timing{false};
};

/*
{
  "責務": { "WaitKind": "手待ちの種類を表す" },
  "値": {
    "None": "手待ちではない（取り・成り・打ち・中央の通常手）",
    "King": "玉の移動",
    "Rook": "飛車の移動",
    "SilverGold": "金銀の移動",
    "EdgePawn": "端歩の突き"
  }
}
*/
enum class WaitKind : std::uint8_t {
    None,
    King,
    Rook,
    SilverGold,
    EdgePawn,
};

/*
{
  "責務": { "WaitEdge": "手待ちグラフの 1 辺（合法手と種類とコスト）を保持する" },
  "フィールド": {
    "move": "合法手",
    "kind": "手待ちの種類",
    "cost": "構造コスト。小さいほど望ましい（#349 既定値）"
  }
}
*/
struct WaitEdge {
    Move move{};
    WaitKind kind{WaitKind::None};
    double cost{0.0};
};

/*
{
  "責務": { "BishopDropInputs": "角打ちを評価する入力を保持する" },
  "フィールド": {
    "gives_check": "打った後に相手の玉へ王手が掛かるなら true",
    "long_diagonal": "打つ升が盤の中央を通る斜め（|筋-5| == |段-5|）なら true",
    "central_file": "打つ升が 3 筋から 7 筋の間なら true"
  }
}
*/
struct BishopDropInputs {
    bool gives_check{false};
    bool long_diagonal{false};
    bool central_file{false};
};

/*
{
  "責務": { "KnightLaunchInputs": "▲4五桂 相当の桂馬の突撃を評価する入力を保持する（KnightLaunchValue の各項）" },
  "フィールド": {
    "attack_tempo": "仕掛けの手番を得ているなら 1、そうでなければ 0",
    "silver_pressure": "腰掛け銀の圧力。formation_silvers を 2 で割った値",
    "bishop_synergy": "持ち駒に角があれば 1",
    "rook_synergy": "▲2九飛 相当に飛車があれば 1",
    "forced_response": "王手または取りで相手の応手が強制されるなら 1",
    "knight_capture_risk": "桂が取られる危険（1 手先では未計算のため既定 0。#349）",
    "counterattack": "相手の反撃の強さ（1 手先では未計算のため既定 0。#349）",
    "premature": "腰掛け銀が未完成のまま突くなら 1（早すぎる仕掛け）"
  }
}
*/
struct KnightLaunchInputs {
    double attack_tempo{0.0};
    double silver_pressure{0.0};
    double bishop_synergy{0.0};
    double rook_synergy{0.0};
    double forced_response{0.0};
    double knight_capture_risk{0.0};
    double counterattack{0.0};
    double premature{0.0};
};

/*
{
  "責務": { "GateInputs": "仕掛け候補の GateValue の各項を保持する" },
  "フィールド": {
    "pwin_after_defense": "最善の受けの後の勝率の近似 [0,1]",
    "initiative": "攻撃の主導権（王手なら 1）",
    "research_depth": "定跡の深さの寄与（既知の研究の深さ）",
    "tactical_forcingness": "戦術的な強制性（取りや王手なら 1）",
    "descendant_familiarity": "派生局面の慣れ（腰掛け銀の完成度）",
    "counterattack_risk": "反撃のリスク",
    "novelty_uncertainty": "新手の不確実性"
  }
}
*/
struct GateInputs {
    double pwin_after_defense{0.5};
    double initiative{0.0};
    double research_depth{0.0};
    double tactical_forcingness{0.0};
    double descendant_familiarity{0.0};
    double counterattack_risk{0.0};
    double novelty_uncertainty{0.0};
};

/*
{
  "責務": { "BranchPriorityInputs": "枝の優先度 BranchPriority の各項を保持する" },
  "フィールド": {
    "strategic_importance": "戦略上の重要度",
    "uncertainty": "不確実性",
    "opponent_plausibility": "相手が選びそうな度合い",
    "novelty": "新しさ",
    "exploiter_success": "少し外された時に強い度合い",
    "professional_frequency": "プロの指し手での出現頻度"
  }
}
*/
struct BranchPriorityInputs {
    double strategic_importance{0.0};
    double uncertainty{0.0};
    double opponent_plausibility{0.0};
    double novelty{0.0};
    double exploiter_success{0.0};
    double professional_frequency{0.0};
};

/*
{
  "責務": { "NoveltyInputs": "NoveltyValue の各項を保持する" },
  "フィールド": {
    "pwin_gain": "勝率の増分",
    "opponent_preparation_escape": "相手の準備から逃れられる度合い",
    "research_asymmetry": "研究の非対称性（PreparationAsymmetry）",
    "own_uncertainty": "自分側の不確実性（減点）"
  }
}
*/
struct NoveltyInputs {
    double pwin_gain{0.0};
    double opponent_preparation_escape{0.0};
    double research_asymmetry{0.0};
    double own_uncertainty{0.0};
};

/*
{
  "責務": { "DatasetBucket": "学習データを分けるための区分（Issue #349 の 19 節の bucket）を表す" },
  "値": {
    "ProfessionalKoshikakegin": "PROFESSIONAL_KOSHIKAKEGIN",
    "FujiiGames": "FUJII_GAMES",
    "OtherTopPlayerGames": "OTHER_TOP_PLAYER_GAMES",
    "Modern48g29r": "MODERN_48G_29R",
    "TempoWait": "TEMPO_WAIT",
    "Knight45": "45KNIGHT",
    "AttackGate": "ATTACK_GATE",
    "BishopDrop": "BISHOP_DROP",
    "KnownCounter": "KNOWN_COUNTER",
    "AntiBookDeviation": "ANTI_BOOK_DEVIATION",
    "StrongEngineReanalysis": "STRONG_ENGINE_REANALYSIS",
    "SelfPlay": "SELF_PLAY",
    "Frontier": "FRONTIER",
    "Novelty": "NOVELTY",
    "Descendant": "DESCENDANT"
  }
}
*/
enum class DatasetBucket : std::uint8_t {
    ProfessionalKoshikakegin,
    FujiiGames,
    OtherTopPlayerGames,
    Modern48g29r,
    TempoWait,
    Knight45,
    AttackGate,
    BishopDrop,
    KnownCounter,
    AntiBookDeviation,
    StrongEngineReanalysis,
    SelfPlay,
    Frontier,
    Novelty,
    Descendant,
};

/*
{
  "責務": { "dataset_bucket_name": "区分を保存用の名前（Issue #349 の表記）にする" },
  "引数": { "bucket": "区分" },
  "戻り値": { "name": "保存用の名前。未知の値は unknown" }
}
*/
[[nodiscard]] std::string_view dataset_bucket_name(DatasetBucket bucket);

/*
{
  "責務": { "GardenState": "空中庭園の局面の段階（Issue #349 の 4 節の状態）を表す。領域の特徴から判定できるのは FOUNDATION・TERRACE・FLOATING_GARDEN の 3 つだけ（static_garden_state）。他は手順の履歴が要るため未実装（依存: 手順の履歴と合法手の分類）" },
  "値": {
    "Foundation": "FOUNDATION（角交換直後）",
    "Terrace": "TERRACE（腰掛け銀の形成）",
    "FloatingGarden": "FLOATING_GARDEN（現代定跡形の完成）",
    "TempoDance": "TEMPO_DANCE（手待ち・一手ずらし）",
    "GateSelection": "GATE_SELECTION（仕掛け口の選択）",
    "Bloom": "BLOOM（▲4五桂等の戦端）",
    "AirBattle": "AIR_BATTLE（持ち駒を含む中盤戦）",
    "CollapseLine": "COLLAPSE_LINE（tactical branch）",
    "Replant": "REPLANT（仕掛けの延期・組み替え）",
    "DeepGarden": "DEEP_GARDEN（定跡の末端以降）",
    "Descendant": "DESCENDANT（派生の局面）",
    "Outside": "OUTSIDE（領域の外）"
  }
}
*/
enum class GardenState : std::uint8_t {
    Foundation,
    Terrace,
    FloatingGarden,
    TempoDance,
    GateSelection,
    Bloom,
    AirBattle,
    CollapseLine,
    Replant,
    DeepGarden,
    Descendant,
    Outside,
};

/*
{
  "責務": { "garden_state_name": "局面の段階を Issue #349 の表記（大文字の名前）にする" },
  "引数": { "state": "局面の段階" },
  "戻り値": { "name": "保存用の名前。未知の値は UNKNOWN" }
}
*/
[[nodiscard]] std::string_view garden_state_name(GardenState state);

/*
{
  "責務": { "static_garden_state": "領域の特徴だけから、静的な段階（FOUNDATION・TERRACE・FLOATING_GARDEN）を判定する。手順の履歴を要する段階は判定しない（依存: 手順の履歴と合法手の分類）" },
  "処理": [
    "角交換が無ければ判定しない（#349 に角交換前の段階の定義が無いため、仕様不足）",
    "腰掛け銀が 2 枚揃い、▲4八金と▲2九飛もあれば FLOATING_GARDEN",
    "腰掛け銀が 2 枚揃っていれば TERRACE",
    "それ以外の角交換後は FOUNDATION"
  ],
  "引数": { "features": "領域の特徴（角交換・腰掛け銀の枚数・金・飛車）" },
  "戻り値": { "state": "判定した段階。角交換が無い時は空（仕様不足）" }
}
*/
[[nodiscard]] std::optional<GardenState> static_garden_state(const TerritoryFeatures& features);

/*
{
  "責務": { "OpponentKind": "相手の集団（Issue #349 の 15 節 Anti-Specialist Population）の種類を表す。対局による比較は未実装（依存: 同 compute の対局）" },
  "値": {
    "SameSpecialist": "同じ腰掛け銀の専門 AI",
    "StrongGeneralEngine": "強い汎用 AI",
    "AntiBookDeviator": "定跡から外す指し手",
    "EarlyHayakuriGin": "早繰り銀",
    "BoginSwitch": "雁木への移行",
    "UnusualKing": "玉の異形な配置",
    "EarlyKnight": "早い 4 五桂",
    "DelayedAttack": "仕掛けの延期",
    "WaitingMoveSpecialist": "手待ちの専門",
    "NoveltyGenerator": "新手の生成",
    "ExternalStrongEngine": "許可された外部の強い Engine"
  }
}
*/
enum class OpponentKind : std::uint8_t {
    SameSpecialist,
    StrongGeneralEngine,
    AntiBookDeviator,
    EarlyHayakuriGin,
    BoginSwitch,
    UnusualKing,
    EarlyKnight,
    DelayedAttack,
    WaitingMoveSpecialist,
    NoveltyGenerator,
    ExternalStrongEngine,
};

/*
{
  "責務": { "opponent_kind_name": "相手の種類を保存用の名前（大文字の名前）にする" },
  "引数": { "kind": "相手の種類" },
  "戻り値": { "name": "保存用の名前。未知の値は UNKNOWN" }
}
*/
[[nodiscard]] std::string_view opponent_kind_name(OpponentKind kind);

/*
{
  "責務": { "Provenance": "局面 1 件の由来（出典・解析・研究の深さ）を保持する" },
  "フィールド": {
    "source_game": "出典の棋譜 ID。必須",
    "player": "指し手の主体（棋士名または AI 名）。必須",
    "date_event": "日付と対局名。必須",
    "source_kind": "professional・historical・engine・self_play のいずれか。必須",
    "exact_line": "その局面に至る正確な手順（USI）。必須",
    "reanalysis_engine": "再解析に使った Engine の名前。空なら未解析",
    "reanalysis_config": "再解析の設定（時間・ノード）",
    "theory_depth": "定跡の深さ（手数）",
    "branch_confidence": "枝の確からしさ [0,1]",
    "novelty_status": "known・frontier・novelty のいずれか",
    "bucket": "学習データの区分"
  }
}
*/
struct Provenance {
    std::string source_game;
    std::string player;
    std::string date_event;
    std::string source_kind;
    std::string exact_line;
    std::string reanalysis_engine;
    std::string reanalysis_config;
    std::uint32_t theory_depth{0};
    double branch_confidence{0.0};
    std::string novelty_status;
    DatasetBucket bucket{DatasetBucket::ProfessionalKoshikakegin};
};

/*
{
  "責務": { "BookEntry": "定跡の 1 局面（既知の最善手と研究の指標と由来）を保持する" },
  "フィールド": {
    "sfen": "局面の SFEN（キー）",
    "best_usi": "既知の最善手（USI）",
    "branch_confidence": "枝の確からしさ [0,1]。book_min_confidence 以上なら既知の最善手を指す",
    "theory_depth": "定跡の深さ（手数）",
    "branch_saturation": "枝の飽和度 [0,1]",
    "engine_agreement": "強い Engine の一致度 [0,1]",
    "provenance": "由来"
  }
}
*/
struct BookEntry {
    std::string sfen;
    std::string best_usi;
    double branch_confidence{0.0};
    std::uint32_t theory_depth{0};
    double branch_saturation{0.0};
    double engine_agreement{0.0};
    Provenance provenance{};
};

/*
{
  "責務": { "TheoryBook": "局面 SFEN から既知の定跡 1 件を引けるように保持する（空の定跡は、定跡なしの局面を表す）" },
  "処理": [
    "add で由来と最善手を検査してから SFEN のキーで保存する",
    "find で SFEN に一致する定跡を返す。無ければ空を返す"
  ],
  "補足": ["定跡の本体（プロ棋譜・再解析の取り込み）は #349 の未達項目。ここには外部から入れた値だけを置く"]
}
*/
class TheoryBook {
  public:
    /*
    {
      "責務": { "add": "定跡 1 件を検査して保存する" },
      "処理": [
        "sfen と best_usi が空でなければ通す。空なら invalid_argument",
        "由来の必須項目（出典・主体・日付・出典種別・正確な手順）が空なら invalid_argument",
        "同じ sfen が既にあれば invalid_argument",
        "branch_confidence と各比率が [0,1] の外なら invalid_argument"
      ],
      "引数": { "entry": "保存する定跡" },
      "副作用": { "entries_": "1 件増える" },
      "エラー": { "std::invalid_argument": "検査に失敗した場合" }
    }
    */
    void add(BookEntry entry);

    /*
    {
      "責務": { "find": "SFEN に一致する定跡を返す" },
      "引数": { "sfen": "局面の SFEN" },
      "戻り値": { "entry": "一致した定跡。無ければ nullptr" }
    }
    */
    [[nodiscard]] const BookEntry* find(const std::string& sfen) const;

    /*
    {
      "責務": { "size": "保存している定跡の数を返す" },
      "戻り値": { "count": "件数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "bucket_counts": "区分ごとの件数を返し、区分の偏りを確かめられるようにする" },
      "戻り値": { "counts": "区分名 → 件数（件数 0 の区分は含めない）" }
    }
    */
    [[nodiscard]] std::map<DatasetBucket, std::size_t> bucket_counts() const;

  private:
    std::map<std::string, BookEntry> entries_;
};

/*
{
  "責務": { "mirror_square": "先後の手番を、盤面の 180 度回転（後手視点）へ写す" },
  "引数": { "side": "手番", "square": "先手視点の升" },
  "戻り値": { "mirrored": "side 視点の升。先手は同じ、後手は 180 度回転（筋と段を 10 から引く）" }
}
*/
[[nodiscard]] Square mirror_square(Color side, Square square);

/*
{
  "責務": { "territory_features": "局面から角換わり腰掛け銀の領域の特徴を数える" },
  "処理": [
    "両者の持ち駒に角があれば angle_exchanged を true にする",
    "自分の銀のうち、腰掛け銀の枠（中央 4-6 筋・自陣側の 3 段）にある数を数える（上限 2）",
    "▲4八金・▲2九飛 に相当する升の駒を調べる（後手は 180 度回転して調べる）"
  ],
  "引数": { "position": "局面", "me": "特徴を数える側" },
  "戻り値": { "features": "数えた特徴" },
  "補足": ["枠と升の座標は #349 の既定の定義。実棋譜での検証は未達項目"]
}
*/
[[nodiscard]] TerritoryFeatures territory_features(const Position& position, Color me);

/*
{
  "責務": { "territory_confidence": "特徴から角換わり腰掛け銀の領域に入っている信頼度を [0,1] で返す" },
  "処理": [
    "角交換済みは 0.35、銀の数は 0.25 を 2 で割って比例配分、金と飛車は各 0.2 を加える",
    "合計を [0,1] に丸める"
  ],
  "引数": { "features": "領域の特徴" },
  "戻り値": { "confidence": "信頼度 [0,1]。重みは #349 の既定値" }
}
*/
[[nodiscard]] double territory_confidence(const TerritoryFeatures& features);

/*
{
  "責務": { "wait_kind": "合法手が手待ちとしてどの種類か判定する" },
  "処理": [
    "打ち・取り・成りは手待ちではない",
    "玉・飛車・金銀の非取りの移動、端筋（1 筋と 9 筋）の歩の突きを、それぞれの種類にする"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "kind": "手待ちの種類" }
}
*/
[[nodiscard]] WaitKind wait_kind(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "wait_cost": "手待ちの種類ごとの構造コストを返す（#349 の既定値）" },
  "引数": { "kind": "手待ちの種類" },
  "戻り値": { "cost": "玉・端歩は 1、金銀は 2、飛車は 2.5。手待ちでなければ 0" }
}
*/
[[nodiscard]] double wait_cost(WaitKind kind);

/*
{
  "責務": { "waiting_move_graph": "合法手のうち手待ちを辺として集める" },
  "処理": ["各合法手の手待ちの種類を調べ、手待ちなら辺にする", "辺の順序は合法手の順序を保つ"],
  "引数": { "position": "局面", "legal": "合法手（Core が生成したもの）", "me": "指す側" },
  "戻り値": { "edges": "手待ちの辺の列" }
}
*/
[[nodiscard]] std::vector<WaitEdge> waiting_move_graph(const Position& position, const std::vector<Move>& legal,
                                                       Color me);

/*
{
  "責務": { "best_wait": "手待ちグラフで最もコストの小さい手待ちを返す" },
  "処理": ["コストが最小の辺を選ぶ", "同じコストなら USI の文字列の小さい方を選ぶ（決定的にする）"],
  "引数": { "edges": "手待ちグラフの辺" },
  "戻り値": { "edge": "選んだ辺。辺が無ければ空" }
}
*/
[[nodiscard]] std::optional<WaitEdge> best_wait(const std::vector<WaitEdge>& edges);

/*
{
  "責務": { "tempo_state": "手番の順番（手待ち・仕掛け権）の状態を作る" },
  "処理": [
    "手数の偶奇を parity にする",
    "手待ちグラフのうちコスト 1 以下の数を useful_waits にする",
    "王手または取りがあれば forced_commitment を true にする",
    "仕掛け候補（▲4五桂相当の桂馬の移動）があれば desired_attack_timing を true にする"
  ],
  "引数": { "position": "局面", "legal": "合法手", "me": "指す側" },
  "戻り値": { "state": "手番の状態" }
}
*/
[[nodiscard]] TempoState tempo_state(const Position& position, const std::vector<Move>& legal, Color me);

/*
{
  "責務": { "is_bishop_drop": "合法手が角打ちかを判定する" },
  "引数": { "move": "合法手" },
  "戻り値": { "drop": "打ちで駒種が角なら true" }
}
*/
[[nodiscard]] bool is_bishop_drop(const Move& move);

/*
{
  "責務": { "bishop_drop_score": "角打ちの BishopDropGraph の値を 1 手先で評価する" },
  "処理": [
    "角打ちでなければ 0 を返す",
    "打った後の局面で相手に王手が掛かるかを Core の is_in_check で調べる",
    "打つ升が長い斜めか中央の筋かを数える",
    "王手 0.5、長い斜め 0.25、中央の筋 0.25 を合計する"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "score": "角打ちの値 [0,1]。角打ちでなければ 0" }
}
*/
[[nodiscard]] double bishop_drop_score(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "knight_value": "KnightLaunchValue を計算する（Issue #349 の 11 節の式）" },
  "処理": [
    "KnightLaunchValue = attack_tempo + silver_pressure + bishop_synergy + rook_synergy + forced_response",
    "  - knight_capture_risk - counterattack - premature を引く",
    "ただし各項の重みは 1（式どおり）。#349 の既定値"
  ],
  "引数": { "inputs": "入力" },
  "戻り値": { "value": "桂馬の突撃の値" }
}
*/
[[nodiscard]] double knight_launch_value(const KnightLaunchInputs& inputs);

/*
{
  "責務": { "is_knight_launch": "合法手が▲4五桂相当（桂馬を 4 五・6 五へ動かす手）かを判定する" },
  "処理": ["盤上の桂の移動で、移動先を me 視点に写した升が 4 五か 6 五なら true"],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "launch": "桂馬の突撃なら true" }
}
*/
[[nodiscard]] bool is_knight_launch(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "knight_launch_score": "桂馬の突撃を 1 手先の入力で評価する" },
  "処理": [
    "突撃でなければ 0 を返す",
    "腰掛け銀・角・飛車の有無から入力を作り、knight_launch_value に渡す",
    "premature は腰掛け銀が無い（formation_silvers が 0）時に 1"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "score": "突撃の値" }
}
*/
[[nodiscard]] double knight_launch_score(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "knight_capture_risk_1ply": "桂馬の突撃で、移動先の桂が取られる危険を 1 手先の利きで数える（Core の is_square_attacked を使う）" },
  "処理": [
    "突撃でなければ 0 を返す",
    "指した後の局面で、移動先に相手の利きが無ければ 0",
    "相手の利きがあり、味方の利きも無ければ 1（取られて損をする）",
    "相手の利きがあり、味方の利きで守られていれば 0.5（交換になる。#349 の既定値）",
    "合法性や pin は見ない（1 手先の近似。#349）"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "risk": "取られる危険（0・0.5・1）" }
}
*/
[[nodiscard]] double knight_capture_risk_1ply(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "gate_value": "GateValue（Issue #349 の 9 節の式）を計算する" },
  "処理": ["GateValue = pwin + initiative + research_depth + tactical_forcingness + descendant_familiarity - counterattack_risk - novelty_uncertainty"],
  "引数": { "inputs": "仕掛けの入力" },
  "戻り値": { "value": "仕掛けの値" }
}
*/
[[nodiscard]] double gate_value(const GateInputs& inputs);

/*
{
  "責務": { "is_attack_gate": "合法手が仕掛け候補（5 段目への歩の突きか、桂馬の突撃）かを判定する" },
  "処理": [
    "歩の移動で、移動先を me 視点に写した段が 5 段目なら true",
    "桂馬の突撃なら true"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "gate": "仕掛け候補なら true" }
}
*/
[[nodiscard]] bool is_attack_gate(const Position& position, const Move& move, Color me);

/*
{
  "責務": { "material_gain": "合法手で取る駒の価値を返す（終局の判定には使わない）" },
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": { "gain": "取る駒の価値。取りでなければ 0" }
}
*/
[[nodiscard]] std::int32_t material_gain(const Position& position, const Move& move);

/*
{
  "責務": { "research_frontier": "定跡の深さと研究の指標から ResearchFrontier を計算する" },
  "処理": [
    "定跡が無ければ 0（frontier より先。計算を集中させる）",
    "定跡があれば theory_depth を 40 で割った値（上限 1）と、branch_saturation と engine_agreement を足し、1 - branch_confidence を引く"
  ],
  "引数": { "entry": "定跡。無ければ nullptr" },
  "戻り値": { "frontier": "研究の深さの値" },
  "補足": ["40 手は定跡の深さの正規化の既定値（#349）"]
}
*/
[[nodiscard]] double research_frontier(const BookEntry* entry);

/*
{
  "責務": { "branch_saturation_ratio": "枝の飽和度（Branch Saturation）を、研究済みの子の数と合法な子の数の比で返す（本 v1 の定義）" },
  "処理": [
    "合法な子が 0 なら 0 を返す",
    "研究済みの子の数を合法な子の数で割り、[0,1] に丸める"
  ],
  "引数": { "explored": "定跡に登録された子の数", "legal": "局面の合法手の数（Core が生成したもの）" },
  "戻り値": { "saturation": "飽和度 [0,1]" },
  "補足": ["子の集計（定跡の木の走査）は未実装（依存: 定跡の取り込み）。定義は Issue #349 に無いため本 v1 の定義とする"]
}
*/
[[nodiscard]] double branch_saturation_ratio(std::size_t explored, std::size_t legal);

/*
{
  "責務": { "branch_saturation_from_book": "合法な子のうち定跡に登録されている数を数え、枝の飽和度（Branch Saturation）を返す" },
  "処理": [
    "legal_child_sfens の各局面について book.find が非 nullptr なら explored を 1 増やす",
    "explored と legal_child_sfens.size() を branch_saturation_ratio へ渡す"
  ],
  "引数": {
    "book": "定跡。空なら explored は 0 になる",
    "legal_child_sfens": "現局面の各合法手を適用した後の局面の SFEN（Core が生成した合法手から呼び出し側が作る。重複は含めない）"
  },
  "戻り値": { "saturation": "飽和度 [0,1]。合法な子が 0 なら 0" },
  "補足": ["子の SFEN の作成（合法手の適用）は呼び出し側の責務。定跡木を深く辿らず、直下の子だけを数える（本 v1 の定義）"]
}
*/
[[nodiscard]] double branch_saturation_from_book(const TheoryBook& book,
                                                 const std::vector<std::string>& legal_child_sfens);

/*
{
  "責務": { "preparation_asymmetry": "自分と相手の研究の深さの差（PreparationAsymmetry）を返す" },
  "引数": { "own_depth": "自分の研究の深さ", "opponent_depth": "相手の推定の研究の深さ" },
  "戻り値": { "asymmetry": "own_depth - opponent_depth" }
}
*/
[[nodiscard]] double preparation_asymmetry(std::uint32_t own_depth, std::uint32_t opponent_depth);

/*
{
  "責務": { "branch_priority": "枝の優先度（BranchPriority）を 6 項の和で返す" },
  "引数": { "inputs": "枝の入力" },
  "戻り値": { "priority": "優先度" }
}
*/
[[nodiscard]] double branch_priority(const BranchPriorityInputs& inputs);

/*
{
  "責務": { "novelty_value": "新手の値（NoveltyValue）を計算する" },
  "処理": ["NoveltyValue = pwin_gain + opponent_preparation_escape + research_asymmetry - own_uncertainty"],
  "引数": { "inputs": "新手の入力" },
  "戻り値": { "value": "新手の値" }
}
*/
[[nodiscard]] double novelty_value(const NoveltyInputs& inputs);

/*
{
  "責務": { "specialist_elo_delta": "専門 AI と同条件の汎用 AI のレートの差（Specialist Elo Delta）を返す" },
  "引数": { "specialist": "専門 AI のレート", "general": "同 base の汎用 AI のレート" },
  "戻り値": { "delta": "specialist - general" }
}
*/
[[nodiscard]] double specialist_elo_delta(double specialist, double general);

/*
{
  "責務": { "promotion_gate_passes": "Specialist Elo Delta の昇格条件を満たすかを判定する" },
  "処理": ["差が正で、対局数が min_games 以上なら満たす"],
  "引数": { "delta": "Specialist Elo Delta", "games": "対局数", "min_games": "必要な対局数（#349 の既定値）" },
  "戻り値": { "passes": "満たせば true" }
}
*/
[[nodiscard]] bool promotion_gate_passes(double delta, std::uint64_t games, std::uint64_t min_games);

} /* namespace kadoka::shogi::garden */
