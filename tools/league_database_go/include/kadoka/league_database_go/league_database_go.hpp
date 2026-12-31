#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::league_db_go {

// Registry 上の識別子。公式AI「リーグデータベースゴー」の固定 ID（Issue #345）。
inline constexpr std::string_view kLeagueDatabaseGoRegistryId = "league_database_go";

// 合法手・終局・千日手の判定に使う Core の版。DB の ruleset 欄へ入る（Issue #345）。
inline constexpr std::string_view kRulesetId = "kadoka_core_v1";

// 棋譜 DB のスキーマ版。snapshot の schema_version に入る（Issue #345）。
inline constexpr int kSchemaVersion = 1;

/*
{
  "責務": { "DataAccessPolicy": "AI ごとのデータ分割を通さず、全 eligible 棋譜を使う方針を表す" },
  "値": { "FullLeagueSnapshot": "source = ALL eligible league games。dataset split の対象外" },
  "補足": ["この例外は明示的な contract として扱い、分割処理へ個別の特例を散らさない（Issue #345）"]
}
*/
enum class DataAccessPolicy : std::uint8_t {
    FullLeagueSnapshot,
};

/*
{
  "責務": { "PinMode": "対局中に参照する snapshot の固定方法を表す" },
  "値": {
    "Frozen": "game 開始時に snapshot を pin し、対局中の DB 更新を参照しない（公式 League の既定）",
    "Live": "探索のたびに最新の snapshot を参照する（研究・観戦向け）"
  }
}
*/
enum class PinMode : std::uint8_t {
    Frozen,
    Live,
};

/*
{
  "責務": { "ComponentKind": "リーグデータベースゴーと Pure/Reference の構成要素を選ぶ" },
  "値": {
    "LeagueDatabaseGo": "完全一致の経験勝率を優先し、未知局面は全 DB の重み付き一般化で決める",
    "PureExactLeagueLookupV1": "完全一致のみを使う。一致が無ければ合法手の先頭を指す",
    "PureWeightedLeagueVoteV1": "全 DB の重み付き投票だけを使う",
    "PurePositionSimilarityDbV1": "最も類似した 1 件の記録の手を指す",
    "PureLeagueMemoryV1": "完全一致と重み付き投票を使い、reanalysis の寄与は使わない"
  }
}
*/
enum class ComponentKind : std::uint8_t {
    LeagueDatabaseGo,
    PureExactLeagueLookupV1,
    PureWeightedLeagueVoteV1,
    PurePositionSimilarityDbV1,
    PureLeagueMemoryV1,
};

/*
{
  "責務": { "component_name": "構成要素の名前（Registry の個体名と Engine の名前に使う）を返す" },
  "引数": { "kind": "構成要素の種類" },
  "戻り値": { "name": "固定名。未知の値は unknown" }
}
*/
[[nodiscard]] std::string_view component_name(ComponentKind kind) noexcept;

/*
{
  "責務": { "GameResult": "1 局の結果を先後の絶対値で表す" },
  "値": {
    "BlackWin": "先手勝ち",
    "WhiteWin": "後手勝ち",
    "Draw": "引分",
    "Unknown": "未確定・不明。件数に数えるが勝敗には数えない"
  }
}
*/
enum class GameResult : std::uint8_t {
    BlackWin,
    WhiteWin,
    Draw,
    Unknown,
};

/*
{
  "責務": { "PositionFeatures": "局面の完全一致キーと類似度の材料を保持する" },
  "フィールド": {
    "board_codes": "81 マスの駒コード。空は '.'",
    "hand_codes": "先手 7 種・後手 7 種の持ち駒数を 14 文字で表す",
    "key": "完全一致のキー。盤面・持ち駒・手番から作る。手数は含めない",
    "ply": "手数。類似度の戦略層で使う",
    "material": "先手から見た駒価値の差。簡易表（Issue #345）",
    "black_king": "先手玉の盤上インデックス。無ければ -1",
    "white_king": "後手玉の盤上インデックス。無ければ -1",
    "side": "手番"
  }
}
*/
struct PositionFeatures {
    std::string board_codes;
    std::string hand_codes;
    std::string key;
    std::uint32_t ply{0};
    int material{0};
    int black_king{-1};
    int white_king{-1};
    Color side{Color::Black};
};

/*
{
  "責務": { "LeagueGameRecord": "リーグの 1 局の棋譜と付随情報を保持する（DB の入力）" },
  "フィールド": {
    "game_id": "対局 ID",
    "timestamp": "対局の時刻（UNIX 秒など単調増加の値）。時間カットオフに使う",
    "source_family": "参加 AI の系統名。系統ごとの逆頻度重みに使う",
    "start_sfen": "開始局面の SFEN。空なら平手",
    "moves_usi": "指された手の USI 列",
    "result": "対局結果",
    "reliability": "データの信頼度 [0,1]。削除せず重みで調整する",
    "self_generated": "リーグデータベースゴー自身の棋譜なら true",
    "anomaly": "生成側が異常を付けた棋譜なら true。削除せず重みを下げる",
    "reanalysis_cp_by_ply": "手数ごとの再解析評価値（cp）。無ければ空。観測と分けて使う（#36 連携）",
    "generation": "棋譜を生んだ世代のタグ。0 は世代不明。snapshot の件数と provenance の集計に使い、重みには使わない（#345）"
  },
  "補足": ["不正な手が含まれると、その手の直前までを残して anomaly を立てる"]
}
*/
struct LeagueGameRecord {
    std::uint64_t game_id{0};
    std::int64_t timestamp{0};
    std::string source_family;
    std::string start_sfen;
    std::vector<std::string> moves_usi;
    GameResult result{GameResult::Unknown};
    double reliability{1.0};
    bool self_generated{false};
    bool anomaly{false};
    std::vector<std::optional<std::int32_t>> reanalysis_cp_by_ply;
    std::uint32_t generation{0};
};

/*
{
  "責務": { "ReanalysisEntry": "後から行った再評価 1 件を snapshot へ取り込む入力（#36 の保存結果など）。実際に指された手とは分ける" },
  "フィールド": {
    "position_sfen": "再評価した局面の SFEN",
    "move_usi": "再評価で最善とされた手",
    "score_cp": "手番側から見た評価値（cp）",
    "depth": "探索の深さ",
    "nodes": "探索ノード数",
    "source": "評価した個体の識別子",
    "timestamp": "再評価した時刻。カットオフより後は含めない",
    "game_id": "局面の元の対局 ID。0 は不明。除外 ID と照合する"
  }
}
*/
struct ReanalysisEntry {
    std::string position_sfen;
    std::string move_usi;
    std::int32_t score_cp{0};
    std::uint32_t depth{0};
    std::uint64_t nodes{0};
    std::string source;
    std::int64_t timestamp{0};
    std::uint64_t game_id{0};
};

/*
{
  "責務": { "SnapshotBuildOptions": "snapshot の作り方（カットオフ・除外・重みの既定）を保持する" },
  "フィールド": {
    "cutoff_timestamp": "これより後の棋譜は含めない（時系列の公正性）",
    "excluded_game_ids": "評価用の除外棋譜 ID。snapshot へ混ぜない",
    "filters": "適用した条件の説明。snapshot の filters へ入る",
    "label": "snapshot_id の接頭辞",
    "self_family": "自分自身の系統名。自己影響の補正に使う",
    "self_weight_cap": "自己系統の重みに掛ける上限係数（暫定 #345）",
    "anomaly_factor": "異常棋譜の重みに掛ける係数（暫定 #345）",
    "outcome_floor": "負け手の結果信号の下限（暫定 #345）",
    "self_generation_decay": "自己棋譜の世代が 1 つ古いごとに重みへ掛ける係数（暫定 #345）",
    "reanalysis": "取り込む再評価の列。観測の集計には混ぜない"
  }
}
*/
struct SnapshotBuildOptions {
    std::int64_t cutoff_timestamp{std::numeric_limits<std::int64_t>::max()};
    std::vector<std::uint64_t> excluded_game_ids{};
    std::string filters{"all_eligible"};
    std::string label{"league_database_go"};
    std::string self_family{"league_database_go"};
    double self_weight_cap{0.5};       // 暫定 #345
    double anomaly_factor{0.5};        // 暫定 #345
    double outcome_floor{0.25};        // 暫定 #345
    double self_generation_decay{0.8}; // 暫定 #345
    std::vector<ReanalysisEntry> reanalysis{};
};

/*
{
  "責務": { "PlyObservation": "棋譜の 1 手を、局面の特徴と重み付きで保持する" },
  "フィールド": {
    "family": "由来する系統名",
    "mover": "指した側",
    "features": "指す前の局面の特徴",
    "move_usi": "指された手",
    "weight": "RecordWeight と OutcomeSignal を掛けた重み",
    "reanalysis_cp": "再解析評価値（cp）。無ければ空",
    "sfen": "指す前の局面の SFEN。explorer の表示に使う"
  }
}
*/
struct PlyObservation {
    std::string family;
    Color mover{Color::Black};
    PositionFeatures features;
    std::string move_usi;
    double weight{0.0};
    std::optional<std::int32_t> reanalysis_cp{};
    std::string sfen{};
};

/*
{
  "責務": { "ReanalysisObservation": "取り込んだ再評価 1 件を局面の特徴と重み付きで保持する" },
  "フィールド": {
    "features": "再評価した局面の特徴",
    "move_usi": "再評価で最善とされた手",
    "score_cp": "手番側から見た評価値（cp）",
    "depth": "探索の深さ",
    "nodes": "探索ノード数",
    "source": "評価した個体の識別子",
    "weight": "同じ局面の件数の逆数。再評価が多い局面への偏りを防ぐ"
  }
}
*/
struct ReanalysisObservation {
    PositionFeatures features;
    std::string move_usi;
    std::int32_t score_cp{0};
    std::uint32_t depth{0};
    std::uint64_t nodes{0};
    std::string source;
    double weight{0.0};
};

/*
{
  "責務": { "MoveStats": "同一局面・同一手について、経験した実戦結果を集計する" },
  "フィールド": {
    "games": "その手を指した件数（勝率の分母）",
    "wins": "指した側が勝った件数",
    "draws": "引分の件数",
    "losses": "指した側が負けた件数",
    "unresolved": "結果未確定の件数",
    "family_games": "系統ごとの件数（透明性の表示用）",
    "reanalysis_count": "再解析評価値が付いた件数",
    "reanalysis_sum_cp": "再解析評価値の合計（cp）"
  },
  "補足": ["勝率は wins / games。引分は分子に入れない（リーグ共通定義の確定まで）"]
}
*/
struct MoveStats {
    std::string move_usi;
    std::uint64_t games{0};
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
    std::uint64_t unresolved{0};
    std::map<std::string, std::uint64_t> family_games{};
    std::uint64_t reanalysis_count{0};
    double reanalysis_sum_cp{0.0};

    /*
    {
      "責務": { "win_rate": "経験勝率 wins / games を返す" },
      "戻り値": { "rate": "games が 0 なら 0" }
    }
    */
    [[nodiscard]] double win_rate() const noexcept;
};

/*
{
  "責務": { "LeagueDBSnapshot": "時点固定された全 eligible 棋譜の不変な索引を保持する" },
  "フィールド": {
    "snapshot_id": "snapshot の識別子。participant identity に含める",
    "max_game_id": "含めた棋譜の最大 ID",
    "max_timestamp": "含めた棋譜の最大時刻",
    "schema_version": "スキーマ版",
    "filters": "適用した条件",
    "ruleset": "判定に使った Core の版",
    "game_count": "含めた棋譜数",
    "position_count": "手の観測数",
    "checksum": "棋譜列の FNV-1a 64 bit。fnv1a64: の接頭辞付き",
    "deduplicated_games": "重複 trajectory として除いた件数",
    "excluded_future_games": "カットオフより後として除いた件数",
    "anomaly_games": "異常として重みを下げた件数（削除はしない）",
    "family_game_counts": "系統ごとの棋譜数",
    "generation_game_counts": "世代タグごとの棋譜数（0 は世代不明）。重みには使わない（#345）",
    "observations": "全手の観測。類似検索と一般化で全件を走査する",
    "exact_index": "局面キー → 手ごとの集計。完全一致の参照に使う",
    "reanalysis": "取り込んだ再評価。観測と分けて持つ",
    "rejected_reanalysis": "局面や手が不正で捨てた再評価の件数",
    "excluded_future_reanalysis": "カットオフより後として除いた再評価の件数",
    "self_game_count": "含めた棋譜のうち自己系統の数",
    "game_timestamps": "含めた棋譜の時刻（昇順）。DB の成長曲線に使う"
  },
  "補足": ["構築後は変更しない。DB の更新は新しい snapshot を作って差し替える"]
}
*/
struct LeagueDBSnapshot {
    std::string snapshot_id;
    std::uint64_t max_game_id{0};
    std::int64_t max_timestamp{0};
    int schema_version{kSchemaVersion};
    std::string filters;
    std::string ruleset{std::string(kRulesetId)};
    std::size_t game_count{0};
    std::size_t position_count{0};
    std::string checksum;
    std::uint64_t deduplicated_games{0};
    std::uint64_t excluded_future_games{0};
    std::uint64_t anomaly_games{0};
    std::map<std::string, std::uint64_t> family_game_counts{};
    std::map<std::uint32_t, std::uint64_t> generation_game_counts{};
    std::vector<PlyObservation> observations{};
    std::map<std::string, std::map<std::string, MoveStats>> exact_index{};
    std::vector<ReanalysisObservation> reanalysis{};
    std::uint64_t rejected_reanalysis{0};
    std::uint64_t excluded_future_reanalysis{0};
    std::uint64_t self_game_count{0};
    std::vector<std::int64_t> game_timestamps{};
};

/*
{
  "責務": { "PositionEmbedder": "学習した埋め込みの類似度を差し込む接続口（Learned 層）" },
  "補足": ["学習済みモデルは学習基盤が未整備のため接続していない（#345）。null なら埋め込み層を使わない"]
}
*/
class PositionEmbedder {
  public:
    /*
    {
      "責務": { "~PositionEmbedder": "派生クラスを安全に破棄する" }
    }
    */
    virtual ~PositionEmbedder() = default;

    /*
    {
      "責務": { "id": "モデルと版を一意に表す識別子を返す（設定 hash に入る）" },
      "戻り値": { "id": "識別子" }
    }
    */
    [[nodiscard]] virtual std::string id() const = 0;

    /*
    {
      "責務": { "similarity": "2 局面の埋め込みの類似度を返す。同じ入力には同じ値を返すこと" },
      "引数": { "lhs": "一方の局面", "rhs": "もう一方の局面" },
      "戻り値": { "similarity": "[0,1]。範囲外は呼び出し側が丸める" }
    }
    */
    [[nodiscard]] virtual double similarity(const PositionFeatures& lhs, const PositionFeatures& rhs) const = 0;
};

/*
{
  "責務": { "LeagueDatabaseGoConfig": "個体の構成要素・重み・固定方法を保持する" },
  "フィールド": {
    "component": "構成要素の種類",
    "pin_mode": "Frozen または Live",
    "w_structural": "類似度の構造層の重み（暫定 #345）",
    "w_local": "類似度の局所層の重み（暫定 #345）",
    "w_strategic": "類似度の戦略層の重み（暫定 #345）",
    "reanalysis_weight": "再解析の寄与の重み。観測の重みとは別に掛ける（暫定 #345）",
    "confidence_k": "信頼度 n/(n+k) の k（暫定 #345）",
    "score_scale_cp": "勝率から評価値 cp へ写す倍率（暫定 #345）",
    "top_alternatives": "provenance へ残す代替手の件数",
    "w_embedding": "類似度の埋め込み層の重み（暫定 #345）。embedder が null なら使わない",
    "embedder": "埋め込み層の実装。null なら使わない"
  }
}
*/
struct LeagueDatabaseGoConfig {
    ComponentKind component{ComponentKind::LeagueDatabaseGo};
    PinMode pin_mode{PinMode::Frozen};
    double w_structural{0.4};          // 暫定 #345
    double w_local{0.3};               // 暫定 #345
    double w_strategic{0.3};           // 暫定 #345
    double reanalysis_weight{0.25};    // 暫定 #345
    double confidence_k{5.0};          // 暫定 #345
    std::int32_t score_scale_cp{1000}; // 暫定 #345
    std::size_t top_alternatives{3};
    double w_embedding{0.25}; // 暫定 #345
    std::shared_ptr<const PositionEmbedder> embedder{};
};

/*
{
  "責務": { "MoveVote": "代替手 1 件の集計値を保持する" },
  "フィールド": {
    "move_usi": "手",
    "score": "判定に使った値（完全一致なら勝率、一般化なら重み和）",
    "games": "完全一致の件数。一般化では 0"
  }
}
*/
struct MoveVote {
    std::string move_usi;
    double score{0.0};
    std::uint64_t games{0};
};

/*
{
  "責務": { "DecisionProvenance": "1 手の決定が何に基づくかを追跡できる形で保持する" },
  "フィールド": {
    "snapshot_id": "使った snapshot",
    "selection_source": "exact・unknown・similar_record・fallback のいずれか",
    "stop": "停止理由。terminal・no_legal_moves・cancel・time_limit など",
    "exact_match_count": "完全一致局面の件数",
    "neighbor_count": "側が一致し類似度が正の観測数",
    "effective_sample_size": "重みから作る実効標本数",
    "top_source_families": "系統ごとの実効比率の上位",
    "selected_move": "選んだ手（USI）",
    "move_weight": "選んだ手の判定値",
    "confidence": "信頼度 [0,1]",
    "top_alternatives": "代替手の上位",
    "weighting_config_hash": "重み設定と snapshot checksum の hash",
    "rejected_illegal_db_moves": "現局面の合法手に無く捨てた DB の手の数",
    "reanalysis_observations": "再解析の寄与に使った観測数",
    "reanalysis_weight": "再解析の寄与に掛けた重み",
    "observations_scanned": "走査した観測数"
  }
}
*/
struct DecisionProvenance {
    std::string snapshot_id;
    std::string selection_source;
    std::string stop;
    std::uint64_t exact_match_count{0};
    std::uint64_t neighbor_count{0};
    double effective_sample_size{0.0};
    std::vector<std::pair<std::string, double>> top_source_families{};
    std::string selected_move;
    double move_weight{0.0};
    double confidence{0.0};
    std::vector<MoveVote> top_alternatives{};
    std::string weighting_config_hash;
    std::uint64_t rejected_illegal_db_moves{0};
    std::uint64_t reanalysis_observations{0};
    double reanalysis_weight{0.0};
    std::uint64_t observations_scanned{0};
};

/*
{
  "責務": { "LeagueDecision": "1 手の決定と provenance を返す" },
  "フィールド": {
    "move": "選んだ合法手。終局や合法手なしでは空",
    "provenance": "決定の根拠"
  }
}
*/
struct LeagueDecision {
    std::optional<Move> move{};
    DecisionProvenance provenance{};
};

/*
{
  "責務": { "build_league_db_snapshot": "全 eligible 棋譜から時点固定の不変な snapshot を作る" },
  "引数": { "records": "全 eligible 棋譜", "options": "構築の条件（既定値あり）" },
  "戻り値": { "snapshot": "不変な snapshot" }
}
*/
[[nodiscard]] std::shared_ptr<const LeagueDBSnapshot>
build_league_db_snapshot(std::span<const LeagueGameRecord> records, const SnapshotBuildOptions& options = {});

/*
{
  "責務": { "position_features": "局面から完全一致キーと類似度の材料を作る" },
  "引数": { "position": "対象の局面" },
  "戻り値": { "features": "局面の特徴" }
}
*/
[[nodiscard]] PositionFeatures position_features(const Position& position);

/*
{
  "責務": { "similarity": "2 局面の類似度を構造・局所・戦略と任意の埋め込み層の重み付き平均で返す" },
  "処理": [
    "構造層は 81 マスの一致率と持ち駒の一致を 8:2 で合わせる",
    "局所層は先手玉と後手玉の位置の一致を見る",
    "戦略層は手数差と駒価値差から作る",
    "embedder がある時は埋め込み層を足す",
    "重みの和で割り [0,1] に収める"
  ],
  "引数": {
    "lhs": "一方の局面",
    "rhs": "もう一方の局面",
    "config": "層の重み"
  },
  "戻り値": { "similarity": "[0,1] の類似度" }
}
*/
[[nodiscard]] double similarity(const PositionFeatures& lhs, const PositionFeatures& rhs,
                                const LeagueDatabaseGoConfig& config);

/*
{
  "責務": { "ExplorerRow": "DB explorer（#323）で 1 手の完全一致の集計を表示用に保持する" },
  "フィールド": {
    "move_usi": "手",
    "games": "件数",
    "wins": "指した側の勝ち数",
    "draws": "引分数",
    "losses": "指した側の負け数",
    "win_rate": "経験勝率",
    "family_games": "系統ごとの件数"
  }
}
*/
struct ExplorerRow {
    std::string move_usi;
    std::uint64_t games{0};
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
    double win_rate{0.0};
    std::map<std::string, std::uint64_t> family_games{};
};

/*
{
  "責務": { "ExplorerView": "局面 1 つの完全一致の履歴と類似件数を表示用に保持する" },
  "フィールド": {
    "snapshot_id": "参照した snapshot",
    "exact_games": "完全一致局面の件数",
    "rows": "手ごとの集計（経験勝率の高い順）",
    "neighbor_count": "側が一致し類似度が正の観測数",
    "family_distribution": "系統ごとの件数"
  }
}
*/
struct ExplorerView {
    std::string snapshot_id;
    std::uint64_t exact_games{0};
    std::vector<ExplorerRow> rows{};
    std::uint64_t neighbor_count{0};
    std::map<std::string, std::uint64_t> family_distribution{};
};

/*
{
  "責務": { "explore_position": "局面の完全一致の履歴を読み取り専用で返す（#323 DB explorer のデータ層）" },
  "引数": { "snapshot": "対象の snapshot", "position": "掘る局面" },
  "戻り値": { "view": "手ごとの集計、系統の内訳、類似の件数" }
}
*/
[[nodiscard]] ExplorerView explore_position(const LeagueDBSnapshot& snapshot, const Position& position);

/*
{
  "責務": { "SnapshotMetrics": "snapshot の標本量を telemetry として保持する。判定には使わない（#345）" },
  "フィールド": {
    "exact_position_count": "完全一致索引に入る局面の数",
    "exact_move_count": "局面と手の組の数",
    "max_games_per_move": "局面と手の組のうち最大の件数",
    "single_game_move_count": "件数が 1 の組の数（標本 1 件の手）",
    "single_win_move_count": "件数が 1 で勝ちも 1 の組の数（1/1 の 100% 問題の観測）",
    "family_count": "系統の数",
    "generation_count": "世代タグの種類の数",
    "self_game_ratio": "自己系統の棋譜の割合（self-influence）",
    "family_concentration": "系統ごとの棋譜割合の二乗和（1 に近いほど偏る）",
    "reanalysis_count": "取り込んだ再評価の件数"
  },
  "補足": ["補正をしない生の件数である。経験勝率を見直す材料として表示する（#345）"]
}
*/
struct SnapshotMetrics {
    std::size_t exact_position_count{0};
    std::size_t exact_move_count{0};
    std::uint64_t max_games_per_move{0};
    std::size_t single_game_move_count{0};
    std::size_t single_win_move_count{0};
    std::size_t family_count{0};
    std::size_t generation_count{0};
    double self_game_ratio{0.0};
    double family_concentration{0.0};
    std::size_t reanalysis_count{0};
};

/*
{
  "責務": { "snapshot_metrics": "snapshot の標本量を数える純粋関数（telemetry 用）" },
  "引数": { "snapshot": "対象の snapshot" },
  "戻り値": { "metrics": "標本量の集計。空の snapshot では 0 を返す" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] SnapshotMetrics snapshot_metrics(const LeagueDBSnapshot& snapshot);

/*
{
  "責務": { "league_memory_prior": "完全一致の手を経験勝率に比例した事前分布として返す（#16 League Memory Expert 向け）" },
  "引数": { "snapshot": "対象の snapshot", "position": "局面" },
  "戻り値": { "prior": "手と確率の組。完全一致が無ければ空。合計は 1" }
}
*/
[[nodiscard]] std::vector<std::pair<std::string, double>> league_memory_prior(const LeagueDBSnapshot& snapshot,
                                                                              const Position& position);

/*
{
  "責務": { "LeagueMemoryExpertReport": "#16 の League Memory Expert へ渡す、局面の集合記憶の要約" },
  "フィールド": {
    "snapshot_id": "参照した snapshot",
    "prior": "完全一致の手の事前分布（league_memory_prior と同じ）",
    "exact_games": "完全一致局面の件数",
    "confidence": "件数 n/(n+k)",
    "disagreement": "手の件数分布の正規化エントロピー [0,1]（0 は全員が同じ手）",
    "rare": "完全一致が 1 件以上で rare_threshold 未満なら true"
  },
  "補足": ["Merry Slime 側の Expert 境界への接続は未実装（依存: #16）"]
}
*/
struct LeagueMemoryExpertReport {
    std::string snapshot_id;
    std::vector<std::pair<std::string, double>> prior{};
    std::uint64_t exact_games{0};
    double confidence{0.0};
    double disagreement{0.0};
    bool rare{false};
};

/*
{
  "責務": { "league_memory_expert": "局面の事前分布・件数・信頼度・意見の割れ・稀少さをまとめて返す（#16 向け）" },
  "引数": {
    "snapshot": "対象の snapshot",
    "position": "局面",
    "config": "信頼度の k を使う",
    "rare_threshold": "稀少とみなす件数の上限（未満）。暫定 #345"
  },
  "戻り値": { "report": "要約。完全一致が無ければ全て 0 と空" }
}
*/
[[nodiscard]] LeagueMemoryExpertReport league_memory_expert(const LeagueDBSnapshot& snapshot, const Position& position,
                                                            const LeagueDatabaseGoConfig& config = {},
                                                            std::uint64_t rare_threshold = 3); // 暫定 #345

/*
{
  "責務": { "explorer_json": "DB explorer（#323）の画面に必要な局面の詳細を JSON にする" },
  "処理": [
    "snapshot の規模と成長曲線と指標、完全一致の手ごとの集計と再評価を書く",
    "類似局面の上位と類似度の分布を書く",
    "decide_move の選択と provenance を書く"
  ],
  "引数": {
    "snapshot": "対象の snapshot",
    "position": "掘る局面",
    "config": "決定と類似度の設定",
    "neighbor_limit": "類似局面を書く上限"
  },
  "戻り値": { "json": "1 つの JSON オブジェクト" },
  "補足": ["Rating と snapshot 規模の関係は Rating を持たないため含めない（依存: #323）"]
}
*/
[[nodiscard]] std::string explorer_json(const LeagueDBSnapshot& snapshot, const Position& position,
                                        const LeagueDatabaseGoConfig& config = {}, std::size_t neighbor_limit = 10);

/*
{
  "責務": { "decide_move": "完全一致・一般化・Pure 構成要素の規則で 1 手を決める純粋関数" },
  "処理": [
    "終局・合法手なしなら指さずに理由を返す",
    "Core の千日手判定で反則側になる手は、他に手があれば候補から外す",
    "構成要素に応じて完全一致、重み付き投票、類似 1 件のいずれかを使う",
    "中断・時間切れの時は合法手の先頭を返す",
    "DB の手は現局面の合法手に無ければ捨てる"
  ],
  "引数": {
    "snapshot": "判定に使う固定済みの snapshot",
    "config": "構成要素と重み",
    "position": "現局面",
    "history": "実対局の局面履歴。末尾は position",
    "limits": "時間上限",
    "cancel": "中断旗"
  },
  "戻り値": { "decision": "選んだ手と provenance" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] LeagueDecision decide_move(const LeagueDBSnapshot& snapshot, const LeagueDatabaseGoConfig& config,
                                         const Position& position, std::span<const Position> history,
                                         const SearchLimits& limits, const std::atomic<bool>& cancel);

/*
{
  "責務": { "LeagueDatabaseGoEngine": "リーグ全棋譜の集合記憶を直接参照する公式 AI の Engine" },
  "処理": [
    "探索のたびに pin 済みまたは最新の snapshot を使い decide_move を呼ぶ",
    "Frozen では begin_game で最新を pin し、以後の update_snapshot を参照しない",
    "Live では探索のたびに最新の snapshot を参照する"
  ],
  "フィールド": {
    "config_": "構成要素と重み",
    "latest_": "最新の snapshot",
    "pinned_": "Frozen で対局中に使う snapshot",
    "cancel_": "中断要求の旗"
  },
  "補足": [
    "node_limit と depth_limit は使わない。判定は 1 回の走査で終わる",
    "合法手と終局と千日手は Core の判定だけを使う（#345）"
  ]
}
*/
class LeagueDatabaseGoEngine final : public Engine {
  public:
    /*
    {
      "責務": { "LeagueDatabaseGoEngine": "設定と初期 snapshot を受けて Engine を作る" },
      "引数": {
        "config": "構成要素と重み",
        "snapshot": "初期の snapshot。空は許さない"
      },
      "エラー": { "std::invalid_argument": "snapshot が空" }
    }
    */
    explicit LeagueDatabaseGoEngine(LeagueDatabaseGoConfig config, std::shared_ptr<const LeagueDBSnapshot> snapshot);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "league_database_go" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして決定する" },
      "引数": { "position": "探索対象の局面", "limits": "時間上限" },
      "戻り値": { "result": "best_move は合法手。info に出所と停止理由" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴を千日手判定に使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "begin_game": "対局開始時に最新の snapshot を pin する（Frozen で有効）" },
      "副作用": { "pinned_": "最新の snapshot へ差し替える" }
    }
    */
    void begin_game();

    /*
    {
      "責務": { "update_snapshot": "DB の新しい snapshot を登録する（Frozen の対局中は pin を変えない）" },
      "引数": { "snapshot": "新しい snapshot。空は許さない" },
      "副作用": { "latest_": "差し替える" },
      "エラー": { "std::invalid_argument": "snapshot が空" }
    }
    */
    void update_snapshot(std::shared_ptr<const LeagueDBSnapshot> snapshot);

    /*
    {
      "責務": { "decide": "現在使う snapshot で provenance 付きの決定を返す" },
      "引数": { "position": "現局面", "history": "局面履歴。末尾は position", "limits": "時間上限" },
      "戻り値": { "decision": "選んだ手と provenance" }
    }
    */
    [[nodiscard]] LeagueDecision decide(const Position& position, std::span<const Position> history,
                                        const SearchLimits& limits) const;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    /*
    {
      "責務": { "active_snapshot": "現在の pin 方式で使う snapshot を返す" },
      "戻り値": { "snapshot": "Frozen は pin、Live は最新" }
    }
    */
    [[nodiscard]] std::shared_ptr<const LeagueDBSnapshot> active_snapshot() const;

    /*
    {
      "責務": { "search_with_history_result": "決定を探索結果へ変換する内部の共通処理" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "時間上限",
        "history": "局面履歴。末尾は position"
      },
      "戻り値": { "result": "探索結果。info に出所と停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search_with_history_result(const Position& position, const SearchLimits& limits,
                                                          std::span<const Position> history);

    LeagueDatabaseGoConfig config_;
    std::shared_ptr<const LeagueDBSnapshot> latest_;
    std::shared_ptr<const LeagueDBSnapshot> pinned_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::league_db_go
