#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::league_database_minor {

/*
{
  "責務": { "MinorVariant": "公式 MINOR と研究用 SAFE_MINOR を分ける種別。participant identity を分けるために使う（Issue #351）" },
  "値": {
    "Official": "既定。合法手だけを対象にし、勝率や評価で補正しない（league_database_minor）",
    "Safe": "研究用。相手の1手で詰む手を候補から外す guard を入れる（league_database_minor_safe）"
  },
  "補足": ["SAFE の guard は1手先の判定だけを行い、深い forced loss の判定は含まない（#351）"]
}
*/
enum class MinorVariant : std::uint8_t {
    Official,
    Safe,
};

/*
{
  "責務": { "MinorBackoffLevel": "選択に使った階層（exact から global move-pattern へ backoff する）を表す" },
  "値": {
    "Exact": "局面そのものの合法手別の出現回数",
    "Fine": "手番と盤面（持ち駒を除く）の文脈での move-pattern 出現回数（#351）",
    "Mid": "手番と持ち駒の文脈での move-pattern 出現回数（#351）",
    "Coarse": "手番と手数の帯（ply / 32）の文脈での move-pattern 出現回数（#351）",
    "GlobalPattern": "リーグ全体の move-pattern 出現回数。最後の backoff 先"
  }
}
*/
enum class MinorBackoffLevel : std::uint8_t {
    Exact,
    Fine,
    Mid,
    Coarse,
    GlobalPattern,
};

/*
{
  "責務": { "DiscoveryTag": "選ばれた手が、リーグでの初出か未踏の edge かを記録する印" },
  "値": {
    "None": "リーグで既に十分に指された手",
    "FirstLeagueMove": "その手がリーグ全体で一度も指されていない（出現 0）",
    "FirstExactEdge": "この局面からの edge が未踏（局面は既知だが、この手の出現は 0）",
    "FirstContextPattern": "backoff した文脈で move-pattern が未出現"
  },
  "補足": ["優先順位は FirstLeagueMove、FirstExactEdge、FirstContextPattern の順（Issue #351 の discovery tag）"]
}
*/
enum class DiscoveryTag : std::uint8_t {
    None,
    FirstLeagueMove,
    FirstExactEdge,
    FirstContextPattern,
};

/*
{
  "責務": { "LeagueDatabaseMinorConfig": "MINOR 個体の種別を保持する" },
  "フィールド": { "variant": "公式（Official）か研究用（Safe）か" }
}
*/
struct LeagueDatabaseMinorConfig {
    MinorVariant variant{MinorVariant::Official};
};

/*
{
  "責務": { "LeagueDatabaseSnapshot": "凍結済みのリーグ棋譜の出現表。作成後は変更しない（Issue #351。schema は #346 INDEX と揃える対象だが、#346 が未実装のため本 Issue で定義する）" },
  "フィールド": {
    "snapshot_id": "game 数と checksum から作る識別子",
    "game_count": "取り込んだ棋譜の数",
    "checksum": "取り込んだ開始局面と指し手列の FNV-1a 64bit ハッシュ",
    "position_visits": "局面キーごとの到達回数（開始局面と各手後の局面。下流の希少性に使う）",
    "exact_moves": "局面キーごとの合法手（USI）別の出現回数",
    "global_moves": "リーグ全体での USI 別の出現回数",
    "global_patterns": "リーグ全体での move-pattern 別の出現回数",
    "contexts": "Fine・Mid・Coarse の文脈ごとの合計と move-pattern 出現回数"
  },
  "補足": [
    "作成は LeagueDatabaseSnapshotBuilder だけが行う。Engine は shared_ptr<const> で借り、対局開始時の表を使い続ける",
    "同じ棋譜列を同じ順で取り込めば、同じ snapshot_id と checksum になる"
  ]
}
*/
class LeagueDatabaseSnapshot {
  public:
    struct ContextTable {
        std::map<std::string, std::uint64_t> context_totals;
        std::map<std::string, std::map<std::string, std::uint64_t>> pattern_counts;
    };

    /*
    {
      "責務": { "exact_count": "局面キーと USI の組の出現回数を返す" },
      "引数": { "position_key": "局面キー", "usi": "指し手の USI 文字列" },
      "戻り値": { "count": "出現回数。未出現なら 0" }
    }
    */
    [[nodiscard]] std::uint64_t exact_count(const std::string& position_key, const std::string& usi) const;

    /*
    {
      "責務": { "exact_known": "局面キーがリーグで指し手の記録を持つかを返す" },
      "引数": { "position_key": "局面キー" },
      "戻り値": { "known": "1 手以上の記録があれば true" }
    }
    */
    [[nodiscard]] bool exact_known(const std::string& position_key) const;

    /*
    {
      "責務": { "position_visit_count": "局面キーがリーグの棋譜で到達された回数を返す" },
      "引数": { "position_key": "局面キー" },
      "戻り値": { "count": "到達回数。未到達なら 0" }
    }
    */
    [[nodiscard]] std::uint64_t position_visit_count(const std::string& position_key) const;

    /*
    {
      "責務": { "global_move_count": "USI 指し手がリーグ全体で指された回数を返す" },
      "引数": { "usi": "指し手の USI 文字列" },
      "戻り値": { "count": "出現回数。未出現なら 0" }
    }
    */
    [[nodiscard]] std::uint64_t global_move_count(const std::string& usi) const;

    /*
    {
      "責務": { "global_pattern_count": "move-pattern がリーグ全体で出た回数を返す" },
      "引数": { "pattern": "move-pattern の文字列" },
      "戻り値": { "count": "出現回数。未出現なら 0" }
    }
    */
    [[nodiscard]] std::uint64_t global_pattern_count(const std::string& pattern) const;

    /*
    {
      "責務": { "context_known": "backoff 階層の文脈がリーグで記録を持つかを返す" },
      "処理": ["Exact は exact_known、GlobalPattern は棋譜が 1 局以上あるかで判定する", "Fine・Mid・Coarse は文脈の合計が 1 以上かで判定する"],
      "引数": { "level": "階層", "context_key": "その階層の文脈キー" },
      "戻り値": { "known": "記録があれば true" }
    }
    */
    [[nodiscard]] bool context_known(MinorBackoffLevel level, const std::string& context_key) const;

    /*
    {
      "責務": { "context_pattern_count": "文脈内での move-pattern の出現回数を返す" },
      "引数": { "level": "階層（Fine・Mid・Coarse）", "context_key": "文脈キー", "pattern": "move-pattern" },
      "戻り値": { "count": "出現回数。未出現なら 0" },
      "処理": ["Exact と GlobalPattern は文脈を持たないため global_pattern_count と同じ値を返す"]
    }
    */
    [[nodiscard]] std::uint64_t context_pattern_count(MinorBackoffLevel level, const std::string& context_key,
                                                      const std::string& pattern) const;

    /*
    {
      "責務": { "snapshot_id": "凍結 snapshot の識別子を返す" },
      "戻り値": { "id": "game 数と checksum から作る文字列" }
    }
    */
    [[nodiscard]] const std::string& snapshot_id() const noexcept;

    /*
    {
      "責務": { "game_count": "取り込んだ棋譜数を返す" },
      "戻り値": { "count": "棋譜数" }
    }
    */
    [[nodiscard]] std::uint64_t game_count() const noexcept;

    /*
    {
      "責務": { "checksum": "取り込んだ棋譜列のハッシュを返す" },
      "戻り値": { "checksum": "FNV-1a 64bit の値" }
    }
    */
    [[nodiscard]] std::uint64_t checksum() const noexcept;

  private:
    friend class LeagueDatabaseSnapshotBuilder;

    std::string snapshot_id_;
    std::uint64_t game_count_{0};
    std::uint64_t checksum_{14695981039346656037ULL}; /* FNV-1a 64bit の初期値（#351） */
    std::map<std::string, std::uint64_t> position_visits_;
    std::map<std::string, std::map<std::string, std::uint64_t>> exact_moves_;
    std::map<std::string, std::uint64_t> global_moves_;
    std::map<std::string, std::uint64_t> global_patterns_;
    ContextTable fine_;
    ContextTable mid_;
    ContextTable coarse_;
};

/*
{
  "責務": { "LeagueDatabaseSnapshotBuilder": "棋譜を1局ずつ Core で再生して出現表を作り、凍結する" },
  "処理": [
    "add_game で開始局面から指し手を Core の合法手で検査しながら再生する",
    "各局面の到達・合法手の出現・move-pattern を集計する",
    "freeze で不変の LeagueDatabaseSnapshot を作る"
  ],
  "フィールド": { "snapshot_": "集計中の表" },
  "補足": ["自分の棋譜も add_game で取り込めば、次の snapshot で未踏 edge が消費される（Issue #351 の coverage consumption）"]
}
*/
class LeagueDatabaseSnapshotBuilder {
  public:
    /*
    {
      "責務": { "add_game": "1 局の開始局面と指し手列を取り込む" },
      "処理": [
        "各手を Core の合法手と照合し、合法なら局面を進める",
        "到達した局面、手の出現、move-pattern、文脈を集計する",
        "開始局面と指し手で checksum を更新する"
      ],
      "引数": { "start": "開始局面", "moves": "指し手列（USI と同じ合法手の順）" },
      "副作用": { "snapshot_": "集計表が更新される" },
      "エラー": { "std::invalid_argument": "途中の手が合法手でない場合（その局は取り込まない）" }
    }
    */
    void add_game(const Position& start, std::span<const Move> moves);

    /*
    {
      "責務": { "freeze": "集計済みの表から不変の snapshot を作る" },
      "処理": ["snapshot_id を game 数と checksum から作る", "表を複製して shared_ptr<const> で返す"],
      "戻り値": { "snapshot": "凍結された snapshot" }
    }
    */
    [[nodiscard]] std::shared_ptr<const LeagueDatabaseSnapshot> freeze() const;

  private:
    LeagueDatabaseSnapshot snapshot_;
};

/*
{
  "責務": { "position_key": "局面の同一性を表すキーを作る。手数は含めない" },
  "処理": ["SFEN から手数（最後のトークン）を除いた文字列を返す"],
  "引数": { "position": "キーを作る局面" },
  "戻り値": { "key": "盤面・持ち駒・手番を表す文字列" }
}
*/
[[nodiscard]] std::string position_key(const Position& position);

/*
{
  "責務": { "context_key": "階層の文脈キーを作る" },
  "処理": [
    "Exact は position_key を使う",
    "Fine は手番と盤面（持ち駒を除く）",
    "Mid は手番と持ち駒",
    "Coarse は手番と手数の帯（ply / 32）",
    "GlobalPattern は空文字列"
  ],
  "引数": { "level": "階層", "position": "対象の局面" },
  "戻り値": { "key": "文脈キー" },
  "補足": ["Fine・Mid・Coarse の区切りは #351 の既定値。帯幅 32 手は、一般的な対局の手数（100 手前後）を 3〜4 区間に分ける幅として定めた。INDEX #346 の backoff と同じ schema は #346 の実装後に共有する"]
}
*/
[[nodiscard]] std::string context_key(MinorBackoffLevel level, const Position& position);

/*
{
  "責務": { "move_pattern": "指し手を局面に依らない形（駒種・相対位置・成り・打ち）で表す" },
  "処理": [
    "打つ手は D:駒種:打つ先の段",
    "動かす手は M:駒種:相対筋:相対段:成り の形で、相対筋と相対段は to - from"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": { "pattern": "move-pattern の文字列" }
}
*/
[[nodiscard]] std::string move_pattern(const Position& position, const Move& move);

/*
{
  "責務": { "canonical_legal_moves": "合法手を Core から得て、USI 文字列の昇順に並べる（決定的な順序）" },
  "処理": ["generate_legal_moves で合法手を得る", "move_to_usi の文字列で昇順に並べる"],
  "引数": { "position": "対象の局面" },
  "戻り値": { "moves": "合法手の列（昇順）" }
}
*/
[[nodiscard]] std::vector<Move> canonical_legal_moves(const Position& position);

/*
{
  "責務": { "MinorDecision": "候補から選んだ手と、その根拠の統計を保持する" },
  "フィールド": {
    "move": "選ばれた手（候補の一つ）",
    "level": "使った backoff 階層",
    "selected_count": "選ばれた手の、その階層での出現回数",
    "zero_count_moves": "候補のうち、その階層での出現が 0 の手の数",
    "tag": "discovery tag"
  }
}
*/
struct MinorDecision {
    Move move{};
    MinorBackoffLevel level{MinorBackoffLevel::GlobalPattern};
    std::uint64_t selected_count{0};
    std::uint64_t zero_count_moves{0};
    DiscoveryTag tag{DiscoveryTag::None};
};

/*
{
  "責務": { "select_least_played_move": "候補の中から出現回数が最少の手を決定的に選ぶ（既定の MINOR の主選択）" },
  "処理": [
    "局面が exact で既知なら exact の出現回数、未知なら Fine・Mid・Coarse・GlobalPattern の順に、最初に既知の文脈を使う",
    "その階層での出現回数（move-pattern は文脈内の回数）が最少の候補を残す",
    "同点は、遷移先の局面の到達回数が少ない手、move-pattern のリーグ全体回数が少ない手、USI の昇順の順で決める",
    "Pwin や評価値は使わない"
  ],
  "引数": {
    "snapshot": "凍結された棋譜表",
    "position": "現在の局面",
    "candidates": "候補手。Core の合法手であること（run_league_database_minor が保証する）"
  },
  "戻り値": { "decision": "選んだ手と統計" },
  "副作用": { "なし": "表と局面は変更しない" },
  "エラー": { "std::invalid_argument": "候補が空の場合" },
  "補足": ["出現 0 の合法手は、出現回数の argmin として候補に残る（#351）"]
}
*/
[[nodiscard]] MinorDecision select_least_played_move(const LeagueDatabaseSnapshot& snapshot, const Position& position,
                                                     std::span<const Move> candidates);

/*
{
  "責務": { "MinorSearchOutcome": "1 回の選択の結果と停止理由を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果。info に階層・出現回数・tag を書く",
    "stop": "停止理由（terminal・no_legal_moves・cancel・time_limit・decided のいずれか）",
    "decision": "選択の統計（停止時は既定値）",
    "safe_fallback": "SAFE で guard 後の候補が空になり、全合法手から選んだ場合 true"
  }
}
*/
struct MinorSearchOutcome {
    SearchResult result{};
    std::string stop;
    MinorDecision decision{};
    bool safe_fallback{false};
};

/*
{
  "責務": { "run_league_database_minor": "局面と履歴から合法手を得て、MINOR の選択を行う探索本体" },
  "処理": [
    "根が終端なら指さずに terminal で終える。合法手が無ければ no_legal_moves で終える",
    "合法手を canonical 順で得て、中断旗と時間上限を確かめる。超えていれば先頭の合法手を返す",
    "千日手で自分が負ける手（Core の判定）を候補から外す。全て外れる場合は外さない",
    "SAFE の場合は相手の1手詰みの手を候補から外す。全て外れる場合は全合法手から選び safe_fallback を立てる",
    "select_least_played_move で選び、統計と tag を info に書く"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit のみ使う。node_limit と depth_limit は使わない",
    "snapshot": "凍結された棋譜表",
    "config": "種別の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と停止理由" },
  "副作用": { "なし": "局面・履歴・表は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致" }
}
*/
[[nodiscard]] MinorSearchOutcome run_league_database_minor(const Position& position, std::span<const Position> history,
                                                           const SearchLimits& limits,
                                                           const LeagueDatabaseSnapshot& snapshot,
                                                           const LeagueDatabaseMinorConfig& config,
                                                           const std::atomic<bool>& cancel);

/*
{
  "責務": { "LeagueDatabaseMinorEngine": "凍結された棋譜表から最少出現の合法手を指す Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "木を作らず、同じ snapshot・局面・設定なら同じ手を返す",
    "中断や時間切れでも合法手を返す"
  ],
  "フィールド": {
    "snapshot_": "対局開始時に凍結された棋譜表（共有して読むだけ）",
    "config_": "種別の設定",
    "cancel_": "中断要求の旗"
  },
  "補足": ["name は種別で league_database_minor と league_database_minor_safe に分かれる（participant identity の分離）"]
}
*/
class LeagueDatabaseMinorEngine final : public Engine {
  public:
    /*
    {
      "責務": { "LeagueDatabaseMinorEngine": "snapshot と設定を受けて Engine を作る" },
      "引数": {
        "snapshot": "凍結された棋譜表。null は不可",
        "config": "種別の設定"
      },
      "エラー": { "std::invalid_argument": "snapshot が null" }
    }
    */
    LeagueDatabaseMinorEngine(std::shared_ptr<const LeagueDatabaseSnapshot> snapshot,
                              LeagueDatabaseMinorConfig config = {});

    /*
    {
      "責務": { "name": "種別に応じた個体名を返す" },
      "戻り値": { "name": "Official は league_database_minor、Safe は league_database_minor_safe" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel まで中断が続く" }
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
    std::shared_ptr<const LeagueDatabaseSnapshot> snapshot_;
    LeagueDatabaseMinorConfig config_;
    std::atomic<bool> cancel_{false};
};

} /* namespace kadoka::shogi::league_database_minor */
