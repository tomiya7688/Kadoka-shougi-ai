#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::league_index {

// Registry 上の識別子。Issue #346 の公式AI ID として固定する。
inline constexpr std::string_view kLeagueIndexRegistryId = "league_database_index";

// 集計形式の版。構造を変えたら上げる（#346 暫定の初版）。
inline constexpr std::uint32_t kLeagueIndexSchemaVersion = 1;

// データの読み方の名前。全 eligible 棋譜を分割せず使う（#346）。
inline constexpr std::string_view kDataAccessPolicy = "FULL_LEAGUE_SNAPSHOT";

// 強さによる絞り込みをしない eligible の条件名（#346）。
inline constexpr std::string_view kEligibleFilter = "all_eligible_no_strength_filter";

/*
{
  "責務": { "IndexPolicyMode": "公式の着手方針。既知局面と未知局面の参照の仕方を選ぶ" },
  "処理": [
    "ExactFrequency は既知局面の最頻手だけを使い、未知局面は大域の手型へ戻す",
    "HierarchicalBackoff は既知局面、細かい文脈から大域へ順に戻る（既定）",
    "GlobalPattern は文脈を使わず大域の手型だけで選ぶ"
  ],
  "補足": ["参照名は policy_reference_name で得る。既定は HierarchicalBackoff（#346）"]
}
*/
enum class IndexPolicyMode : std::uint8_t {
    ExactFrequency,
    HierarchicalBackoff,
    GlobalPattern,
};

/*
{
  "責務": { "IndexLevel": "着手を決めた集計の段階を表す" },
  "補足": ["Fallback は統計で選べず、合法手の USI 最小を返した場合"]
}
*/
enum class IndexLevel : std::uint8_t {
    Exact,
    Fine,
    Structural,
    PhaseMaterialKing,
    Coarse,
    Global,
    Fallback,
};

/*
{
  "責務": { "IndexConfig": "集計と着手選択の設定を保持する" },
  "フィールド": {
    "mode": "着手方針",
    "min_samples": "段階の標本数がこれ未満ならその段階を使わず、より粗い段階へ戻る（暫定値、#346）"
  },
  "補足": ["暫定値の意味は設計書 #346 節に書く"]
}
*/
struct IndexConfig {
    IndexPolicyMode mode{IndexPolicyMode::HierarchicalBackoff};
    std::uint64_t min_samples{1}; // #346 暫定: 1 標本あれば段階を使う
};

/*
{
  "責務": { "LeagueGameRecord": "リーグ内の1局の棋譜。開始局面、指し手列（USI）、結果、系統を持つ" },
  "フィールド": {
    "game_seq": "単調増加の棋譜番号。max_game_id の基準",
    "game_id": "棋譜 ID（記録用）",
    "timestamp": "対局の開始時刻（任意単位の整数）。凍結の基準",
    "family": "個体の系統名。人口の内訳の統計に使う",
    "result": "black_win・white_win・draw のいずれか。それ以外は不正（ineligible）",
    "start_sfen": "開始局面の SFEN",
    "moves_usi": "指し手の USI 列"
  }
}
*/
struct LeagueGameRecord {
    std::uint64_t game_seq{0};
    std::string game_id;
    std::int64_t timestamp{0};
    std::string family;
    std::string result;
    std::string start_sfen;
    std::vector<std::string> moves_usi;
};

/*
{
  "責務": { "LeagueDBSnapshot": "凍結した集計の識別情報と規模を保持する" },
  "フィールド": {
    "snapshot_id": "checksum から作る識別子",
    "max_game_id": "取り込んだ棋譜の最大 game_seq",
    "max_timestamp": "取り込んだ棋譜の最大 timestamp",
    "schema_version": "集計形式の版",
    "eligible_filter": "適用した eligible 条件の名前",
    "game_count": "取り込んだ eligible 棋譜の数",
    "position_count": "取り込んだ着手の数（局面と手の組の数）",
    "checksum": "取り込んだ棋譜列の FNV-1a 64 ビットの 16 進表記"
  }
}
*/
struct LeagueDBSnapshot {
    std::string snapshot_id;
    std::uint64_t max_game_id{0};
    std::int64_t max_timestamp{0};
    std::uint32_t schema_version{kLeagueIndexSchemaVersion};
    std::string eligible_filter{std::string(kEligibleFilter)};
    std::uint64_t game_count{0};
    std::uint64_t position_count{0};
    std::string checksum;
};

/*
{
  "責務": { "MoveStats": "完全一致局面で1手の指された回数と、その手を指した側の成績を保持する" },
  "フィールド": {
    "count": "指された回数",
    "wins": "指した側が勝った回数",
    "draws": "引き分けた回数"
  }
}
*/
struct MoveStats {
    std::uint64_t count{0};
    std::uint64_t wins{0};
    std::uint64_t draws{0};
};

/*
{
  "責務": { "ExactStats": "完全一致局面ごとの手の頻度を保持する" },
  "フィールド": {
    "total": "この局面で指された手の総数",
    "moves": "USI の手ごとの MoveStats"
  }
}
*/
struct ExactStats {
    std::uint64_t total{0};
    std::map<std::string, MoveStats> moves;
};

/*
{
  "責務": { "ContextStats": "文脈キーごとの手型の頻度を保持する" },
  "フィールド": {
    "samples": "この文脈で数えた着手の数",
    "patterns": "手型ごとの回数"
  }
}
*/
struct ContextStats {
    std::uint64_t samples{0};
    std::map<std::string, std::uint64_t> patterns;
};

/*
{
  "責務": { "IndexSelection": "統計から選んだ手の位置と、使った段階を返す" },
  "フィールド": {
    "move_index": "合法手の列における位置",
    "level": "選ぶのに使った段階",
    "samples": "その段階の標本数"
  }
}
*/
struct IndexSelection {
    std::size_t move_index{0};
    IndexLevel level{IndexLevel::Fallback};
    std::uint64_t samples{0};
};

/*
{
  "責務": { "LeagueDatabaseIndex": "eligible なリーグ棋譜から集計した平均的な着手の索引を保持し、着手を選ぶ" },
  "処理": [
    "棋譜を Core で再生し、不正な棋譜は取り込まない",
    "完全一致局面の手の頻度、文脈ごとの手型の頻度、大域の手型の頻度を増分に更新する",
    "選択では合法手だけを候補にし、段階の順に最初に候補の統計がある段階を使う"
  ],
  "フィールド": {
    "config_": "集計と選択の設定",
    "exact_": "完全一致局面ごとの統計",
    "levels_": "細かい文脈・構造・局面素材・粗い文脈の統計（この順）",
    "global_": "大域の手型の統計",
    "families_": "系統ごとの棋譜数（人口の内訳）",
    "meta_": "取り込み範囲と規模の情報"
  },
  "補足": [
    "個別棋譜の近傍検索はしない。統計だけを参照する",
    "強さによる絞り込みをしない。全 eligible 棋譜が同じ重みで入る"
  ]
}
*/
class LeagueDatabaseIndex {
  public:
    /*
    {
      "責務": { "LeagueDatabaseIndex": "空の索引を設定付きで作る" },
      "引数": { "config": "集計と選択の設定" }
    }
    */
    explicit LeagueDatabaseIndex(IndexConfig config = {});

    /*
    {
      "責務": { "add_game": "1局を Core で再生し、eligible なら統計へ増分に取り込む" },
      "処理": [
        "結果名を確かめ、開始局面を読み、各手を Core の合法手で検証する",
        "途中で不正が見つかったら何も更新せず false を返す",
        "終局後の手が見つかったら不正として扱う",
        "全手が有効なら統計と checksum と規模を更新する"
      ],
      "引数": { "record": "取り込む棋譜" },
      "戻り値": { "accepted": "取り込めたら true、不正なら false" },
      "副作用": { "統計": "exact・文脈・大域・系統・checksum を増分に更新する" },
      "補足": ["増分更新は一括構築と同じ結果になる（同じ順序で入れた場合）"]
    }
    */
    bool add_game(const LeagueGameRecord& record);

    /*
    {
      "責務": { "snapshot": "現在の取り込み状態を LeagueDBSnapshot として返す" },
      "戻り値": { "snapshot": "識別情報と規模" }
    }
    */
    [[nodiscard]] LeagueDBSnapshot snapshot() const;

    /*
    {
      "責務": { "select": "合法手から統計に基づく 1 手を決める。同じ入力なら同じ結果になる" },
      "処理": [
        "exact の段階（方針が許す場合）で、候補の最頻手を選ぶ",
        "文脈の段階を細かい順に試し、標本数が min_samples 以上で候補の統計がある最初の段階を使う",
        "大域の手型の段階を試す",
        "同点は USI の辞書順で最小の手にする"
      ],
      "引数": {
        "position": "着手を決める局面",
        "legal": "Core が返した合法手の列（空なら何も返さない）"
      },
      "戻り値": { "selection": "選んだ手の位置と段階。どの段階も使えなければ空" },
      "補足": [
        "未観測の手は確率 0 として扱い、合法手の中で再正規化する（argmax は再正規化で変わらない）",
        "時間切れや中断の判定は呼び出し側（Engine）が行う"
      ]
    }
    */
    [[nodiscard]] std::optional<IndexSelection> select(const Position& position, const std::vector<Move>& legal) const;

    /*
    {
      "責務": { "select_by_win_rate": "参照用。完全一致局面で勝率（引き分けは 0.5）最大の合法手を返す。公式選択には使わない" },
      "引数": {
        "position": "局面",
        "legal": "合法手の列"
      },
      "戻り値": { "index": "合法手の位置。統計が無ければ空" },
      "補足": ["GO 型の比較基準として使う（#346 の比較ベンチ用）"]
    }
    */
    [[nodiscard]] std::optional<std::size_t> select_by_win_rate(const Position& position,
                                                                const std::vector<Move>& legal) const;

    /*
    {
      "責務": { "global_pattern_distribution": "大域の手型の確率分布を返す（スタイル比較用）" },
      "戻り値": { "distribution": "手型ごとの確率。合計は 1（空なら空）" }
    }
    */
    [[nodiscard]] std::map<std::string, double> global_pattern_distribution() const;

    /*
    {
      "責務": { "config": "集計と選択の設定を返す" },
      "戻り値": { "config": "設定" }
    }
    */
    [[nodiscard]] const IndexConfig& config() const noexcept;

    /*
    {
      "責務": { "family_counts": "系統ごとに取り込んだ eligible 棋譜の数を返す（人口の重みの公開値）" },
      "戻り値": { "counts": "系統名から棋譜数へのマップ。取り込みが無ければ空" },
      "補足": ["強さで重みを変えない。人口比そのものが平均へ入る（#346 の population weighting default）"]
    }
    */
    [[nodiscard]] std::map<std::string, std::uint64_t> family_counts() const;

    /*
    {
      "責務": { "family_shares": "系統ごとの棋譜数の割合を返す（人口比の公開値）" },
      "処理": ["各系統の棋譜数を、取り込んだ棋譜の総数で割る"],
      "戻り値": { "shares": "系統名から割合へのマップ。合計は 1（空なら空）" }
    }
    */
    [[nodiscard]] std::map<std::string, double> family_shares() const;

  private:
    IndexConfig config_;
    std::map<std::string, ExactStats> exact_;
    std::array<std::map<std::string, ContextStats>, 4> levels_;
    ContextStats global_;
    std::map<std::string, std::uint64_t> families_;
    std::uint64_t checksum_state_{0};
    std::uint64_t max_game_id_{0};
    std::int64_t max_timestamp_{0};
    std::uint64_t game_count_{0};
    std::uint64_t position_count_{0};
};

/*
{
  "責務": { "freeze_league_snapshot": "開始時刻より前に確定した eligible 棋譜だけで索引を作り、以後の棋譜を参照しないようにする" },
  "処理": [
    "game_seq の昇順に並べる",
    "timestamp が game_start_timestamp 未満の棋譜だけを add_game へ渡す",
    "取り込めた棋譜で索引を作って返す"
  ],
  "引数": {
    "records": "全棋譜",
    "game_start_timestamp": "対局開始の時刻。これ以降の棋譜は参照しない",
    "config": "集計と選択の設定"
  },
  "戻り値": { "index": "凍結された索引" },
  "補足": ["未来の棋譜を含めない（#346 の temporal snapshot）"]
}
*/
[[nodiscard]] LeagueDatabaseIndex freeze_league_snapshot(const std::vector<LeagueGameRecord>& records,
                                                         std::int64_t game_start_timestamp, IndexConfig config = {});

/*
{
  "責務": { "index_level_name": "段階を保存・表示用の固定名へ変換する" },
  "引数": { "level": "段階" },
  "戻り値": { "name": "固定名（exact・fine・structural・phase_material_king・coarse・global・fallback）" }
}
*/
[[nodiscard]] std::string_view index_level_name(IndexLevel level) noexcept;

/*
{
  "責務": { "policy_reference_name": "方針を参照名（Pure/Reference の名前）へ変換する" },
  "引数": { "mode": "着手方針" },
  "戻り値": { "name": "参照名" }
}
*/
[[nodiscard]] std::string_view policy_reference_name(IndexPolicyMode mode) noexcept;

/*
{
  "責務": { "LeagueIndexEngine": "索引から着手を決める Core 向けの Engine（公式AIの本体）" },
  "処理": [
    "根が終端なら指さずに理由を info へ書く",
    "合法手を Core で列挙する",
    "中断旗が立っていれば統計を使わず合法手の先頭を返す",
    "索引で選び、選べなければ合法手の USI 最小を返す"
  ],
  "フィールド": {
    "index_": "凍結済みの索引（複数の Engine で共有する）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": ["探索はしないため nodes は 0。score_cp は 0 とする"]
}
*/
class LeagueIndexEngine final : public Engine {
  public:
    /*
    {
      "責務": { "LeagueIndexEngine": "凍結済みの索引を受けて Engine を作る" },
      "引数": { "index": "凍結済みの索引。寿命は共有ポインタで保つ" },
      "エラー": { "std::invalid_argument": "索引が空の指定（nullptr）" }
    }
    */
    explicit LeagueIndexEngine(std::shared_ptr<const LeagueDatabaseIndex> index);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "league_database_index" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "索引で着手を選び、合法手を必ず返す" },
      "処理": [
        "根が終端なら best_move を既定値のままにし、理由を info へ書く",
        "合法手を列挙し、無ければ理由を info へ書く",
        "中断旗が立っていれば合法手の先頭を返す",
        "索引で選び、選べなければ合法手の USI 最小を返す"
      ],
      "引数": {
        "position": "着手を決める局面",
        "limits": "時間・ノードの上限。本 Engine は即時に決めるため使わない"
      },
      "戻り値": { "result": "best_move は合法手。info は段階と停止理由" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "request_cancel": "中断を要求する。次の着手から統計を使わない" },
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

  private:
    std::shared_ptr<const LeagueDatabaseIndex> index_;
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "make_league_index_participant": "凍結した索引と設定から Registry の競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "snapshot_id・checksum・方針・min_samples・データ方針を config hash に入れる",
    "個体 ID を生成する"
  ],
  "引数": {
    "snapshot": "凍結した索引の識別情報",
    "config": "集計と選択の設定"
  },
  "戻り値": { "participant": "設定を含む個体" }
}
*/
[[nodiscard]] best::Participant make_league_index_participant(const LeagueDBSnapshot& snapshot,
                                                              const IndexConfig& config = {});

/*
{
  "責務": { "register_league_index_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "snapshot": "凍結した索引の識別情報",
    "config": "集計と選択の設定"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_league_index_participant(best::ParticipantRegistry& registry,
                                                    const LeagueDBSnapshot& snapshot, const IndexConfig& config = {});

/*
{
  "責務": { "league_percentile": "個体の評価値が、リーグ全体の評価値の中で占める位置を 0 から 1 で返す（中位収束の計測用）" },
  "処理": ["自分より低い評価の割合に、同点の半分を足す"],
  "引数": {
    "rating": "対象個体の評価値",
    "ratings": "リーグ全体の評価値（空なら 0.5）"
  },
  "戻り値": { "percentile": "[0,1] の位置" }
}
*/
[[nodiscard]] double league_percentile(double rating, const std::vector<double>& ratings);

/*
{
  "責務": { "style_drift": "2 つの凍結索引の大域の手型分布の総変動距離を返す（Zeitgeist の比較用）" },
  "処理": ["両分布の差の絶対値の和の半分を求める"],
  "引数": {
    "lhs": "比較する一方の索引",
    "rhs": "比較するもう一方の索引"
  },
  "戻り値": { "distance": "[0,1]。同じ分布なら 0" }
}
*/
[[nodiscard]] double style_drift(const LeagueDatabaseIndex& lhs, const LeagueDatabaseIndex& rhs);

/*
{
  "責務": { "zeitgeist_record_row": "2 つの索引 snapshot の棋風の差を、設計書へ貼る Markdown の表の 1 行にする（League Zeitgeist の記録用）" },
  "処理": ["両 snapshot_id と総変動距離を固定の書式で並べる"],
  "引数": {
    "lhs": "比較する一方の索引の識別情報",
    "rhs": "比較するもう一方の索引の識別情報",
    "distance": "style_drift の戻り値"
  },
  "戻り値": { "row": "先頭と末尾に | を付けた 1 行の文字列（改行なし）" }
}
*/
[[nodiscard]] std::string zeitgeist_record_row(const LeagueDBSnapshot& lhs, const LeagueDBSnapshot& rhs,
                                               double distance);

/*
{
  "責務": { "GoComparison": "同じ索引で既知局面について INDEX と GO 型の選択を比べた結果を保持する" },
  "フィールド": {
    "positions": "比べた局面の数",
    "known": "GO 型（勝率最大）が選べた局面の数",
    "agreed": "INDEX が完全一致段階で、GO 型と同じ手を選んだ局面の数",
    "agreement_rate": "agreed を known で割った値。known が 0 なら 0"
  },
  "補足": ["局面は SFEN で渡す。合法手が無い局面は known に数えない"]
}
*/
struct GoComparison {
    std::uint64_t positions{0};
    std::uint64_t known{0};
    std::uint64_t agreed{0};
    double agreement_rate{0.0};
};

/*
{
  "責務": { "compare_with_go": "同一索引で既知局面の INDEX（最頻手）と GO 型（勝率最大手）の一致を数える（#346 の GO 比較ベンチ用）" },
  "処理": [
    "各 SFEN を局面にし、Core の合法手を列挙する。合法手が無い局面は飛ばす",
    "GO 型の選択が無い局面は known に数えない",
    "INDEX の選択が完全一致段階で GO 型と同じ位置なら agreed に数える",
    "agreed を known で割って一致率にする"
  ],
  "引数": {
    "index": "比べる凍結済みの索引",
    "sfens": "比べる局面の SFEN 列"
  },
  "戻り値": { "comparison": "局面数・既知局面数・一致数・一致率" },
  "エラー": { "std::invalid_argument": "SFEN が読めない場合（Position::from_sfen の例外をそのまま返す）" },
  "補足": ["公式の選択は変えない。比較の参照だけを行う"]
}
*/
[[nodiscard]] GoComparison compare_with_go(const LeagueDatabaseIndex& index, const std::vector<std::string>& sfens);

// 中位の帯の半幅（パーセンタイルの差）。0.25 なら 25〜75 パーセンタイルが中位（#346 暫定。実測後に見直す）
inline constexpr double kMiddleBandHalfWidth = 0.25; // #346 暫定: 25〜75 パーセンタイルを中位とする

/*
{
  "責務": { "MiddleRankEvaluation": "中位収束の 1 回の実測結果を保持する" },
  "フィールド": {
    "rating": "対象個体の評価値",
    "median": "リーグ全体の評価値の中央値（偶数個なら中の 2 つの平均）",
    "distance_from_median": "評価値と中央値の差の絶対値",
    "percentile": "リーグ内の位置（0 から 1）",
    "in_middle_band": "位置が中位の帯に入るか"
  },
  "補足": ["検証項目 H1（Rank ≈ 中位）の検証に使う。帯の幅は #346 暫定値"]
}
*/
struct MiddleRankEvaluation {
    double rating{0.0};
    double median{0.0};
    double distance_from_median{0.0};
    double percentile{0.0};
    bool in_middle_band{false};
};

/*
{
  "責務": { "evaluate_middle_rank": "索引個体の評価値がリーグの中位に入るかを、リーグ全体の評価値から判定する（中位収束の実測用）" },
  "処理": [
    "リーグ評価が空、または評価値・帯の幅が不正なら例外を投げる",
    "リーグ評価の中央値を求める",
    "league_percentile で位置を求める",
    "位置と 0.5 の差が帯の半幅以下なら中位とする"
  ],
  "引数": {
    "index_rating": "索引個体の評価値（リーグ対局などで実測した値）",
    "league_ratings": "リーグ全体の評価値",
    "band_half_width": "中位の帯の半幅。0 以上 0.5 以下"
  },
  "戻り値": { "evaluation": "実測結果" },
  "エラー": { "std::invalid_argument": "リーグ評価が空、有限でない値がある、または帯の幅が範囲外" }
}
*/
[[nodiscard]] MiddleRankEvaluation evaluate_middle_rank(double index_rating, const std::vector<double>& league_ratings,
                                                        double band_half_width = kMiddleBandHalfWidth);

/*
{
  "責務": { "middle_rank_record_row": "中位収束の実測結果を、設計書へ貼る Markdown の表の 1 行にする" },
  "処理": ["索引の snapshot_id・評価値・中央値・距離・位置・中位の可否を固定の書式で並べる"],
  "引数": {
    "snapshot": "評価した索引の識別情報",
    "evaluation": "実測結果"
  },
  "戻り値": { "row": "先頭と末尾に | を付けた 1 行の文字列（改行なし）" }
}
*/
[[nodiscard]] std::string middle_rank_record_row(const LeagueDBSnapshot& snapshot,
                                                 const MiddleRankEvaluation& evaluation);

} // namespace kadoka::shogi::league_index
