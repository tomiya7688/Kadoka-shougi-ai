#pragma once

#include "kadoka/diffusearch/tokenizer.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "ReplayFailure": "生成した未来を Core で再生したとき、最初に見つかった不整合の種類を表す" },
  "フィールド": {
    "None": "不整合なし", "Malformed": "着手トークンが復元できない（MASK・種類違い）", "Ended": "対局がすでに終了している局面から先の手がある",
    "NotPseudoLegal": "駒の動き・空き升・敵駒への打ちなど、下の個別区分に当たらない基本規則違反",
    "KingInCheck": "基本規則は満たすが、自玉を王手に晒したままの着手（王手放置）で不合法",
    "PawnDropMate": "基本規則は満たすが、王手による歩の打ち歩詰めで不合法",
    "RepetitionDecided": "千日手・連続王手の千日手で勝敗または引分が確定済み",
    "NifuPawnDrop": "同じ筋に自分の成っていない歩がある所へ歩を打つ（二歩）",
    "DropWithoutPiece": "持駒にない駒を打つ（持駒不足）",
    "DeadRankDrop": "歩・香は一段目、桂は一・二段目へ打つ（行き所のない駒）",
    "IllegalPromotion": "成れない駒を成る、または成らなければならない駒を成らずに動かす（成りの違反）"
  }
}
*/
enum class ReplayFailure : std::uint8_t {
    None,
    Malformed,
    Ended,
    NotPseudoLegal,
    KingInCheck,
    PawnDropMate,
    RepetitionDecided,
    NifuPawnDrop,
    DropWithoutPiece,
    DeadRankDrop,
    IllegalPromotion
};

/*
{
  "責務": { "FutureReplay": "生成した未来系列を Core で再生した結果（合法性と盤面一致）を保持する" },
  "フィールド": {
    "legal_prefix": "先頭から連続して合法だった着手の数", "failure": "最初の不整合の種類",
    "failure_ply": "不整合が起きた手数（None なら 0）", "terminated_by_token": "TERM トークンで正常に終局を表した（不整合ではない）",
    "state_compared": "生成盤面と再生盤面を比べたトークン数", "state_mismatch": "そのうち一致しなかった数",
    "moves": "合法だった接頭辞の着手"
  }
}
*/
struct FutureReplay {
    std::size_t legal_prefix{0};
    ReplayFailure failure{ReplayFailure::None};
    std::size_t failure_ply{0};
    bool terminated_by_token{false};
    std::size_t state_compared{0};
    std::size_t state_mismatch{0};
    std::vector<Move> moves;
};

/*
{
  "責務": { "replay_future": "生成した未来系列を根局面から Core で再生し、不整合を診断する" },
  "処理": [
    "着手ごとに Core の合法手列挙と照合する。不合法な手以降は棄却（診断のみ）する",
    "各手の後に Core の千日手判定と終局判定を行い、確定したらそれ以降の手を不整合として数える",
    "s-asa / s-asv なら、再生盤面と生成盤面のトークンを比べ、不一致数を数える",
    "TERM・PAD で始まる着手スロットは、生成側が終局を宣言したものとして扱う"
  ],
  "引数": { "root": "根局面", "history": "根までの局面履歴（末尾は root）。空なら root のみ", "future": "生成した未来系列", "layout": "未来系列の配置" },
  "戻り値": { "replay": "診断結果" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "future の長さが layout と一致しない" },
  "補足": ["生成された未来は予想であり証明ではない。この関数は現在手の選択には影響しない"]
}
*/
[[nodiscard]] FutureReplay replay_future(const Position& root, std::span<const Position> history,
                                         std::span<const Token> future, const FutureLayout& layout);

// {
//   "責務": { "kMaxHistoryMoves": "系列に残し、モデルが参照できる直前の手数の上限（暫定値、#444）" }
// }
inline constexpr std::size_t kMaxHistoryMoves = 8;
// {
//   "責務": { "kHistoryTokens": "履歴のトークン数（新しい順の着手 3 トークン × 上限手数と、同一局面の出現回数 1 個）" }
// }
inline constexpr std::size_t kHistoryTokens = kMaxHistoryMoves * kMoveTokens + 1;
// {
//   "責務": { "HistoryTokens": "履歴のトークン列。値初期化は全て PAD（履歴不明）を表す" }
// }
using HistoryTokens = std::array<Token, kHistoryTokens>;

/*
{
  "責務": { "encode_history": "局面の履歴を、直前の着手（新しい順）と現在局面の出現回数のトークン列へ符号化する" },
  "処理": ["現在局面と一致する局面を数える（18 で打ち切る）", "隣り合う局面を結ぶ合法手を新しい順に復元する。結べなければ以降は PAD"],
  "引数": { "history": "古い順の局面。末尾が現在局面" },
  "戻り値": { "tokens": "履歴トークン。history が空なら全て PAD" }
}
*/
[[nodiscard]] HistoryTokens encode_history(std::span<const Position> history);

/*
{
  "責務": { "DataSource": "学習系列の出典を表す。観測棋譜と教師 PV は区別する" },
  "フィールド": {
    "ObservedGame": "実際に指された棋譜の続き", "TeacherPv": "教師探索の読み筋", "SelfPlay": "自己対局の棋譜",
    "OtherAiGame": "他 AI との対局棋譜", "RareMemo": "誰かのメモ帳（#441）の希少局面", "CounterFailure": "反撃・失敗系列"
  }
}
*/
enum class DataSource : std::uint8_t { ObservedGame, TeacherPv, SelfPlay, OtherAiGame, RareMemo, CounterFailure };

/*
{
  "責務": { "data_source_name": "出典を保存用の固定名にする" },
  "引数": { "source": "出典" },
  "戻り値": { "name": "固定名" }
}
*/
[[nodiscard]] const char* data_source_name(DataSource source);

/*
{
  "責務": { "SequenceRecord": "1 局面ぶんの学習系列（現在局面 s0 のトークンと未来系列）と出典情報を保持する" },
  "フィールド": {
    "game_id": "対局（局面系列）の識別子。分割の単位", "ply": "対局内の手数", "source": "出典",
    "variant_label": "同じ根からの別系列を区別する名前（alt_reply など）",
    "teacher_id": "教師の識別子（観測棋譜では空）", "teacher_budget": "教師の探索予算（観測棋譜では空）",
    "synthetic": "生成した架空棋譜か。実対局と混同しないための印",
    "root": "現在局面 s0 の 96 トークン", "future": "未来系列のトークン", "root_move": "系列の最初の着手（正解）",
    "history": "root に至る履歴トークン", "teacher_score_cp": "教師の評価値（s-asv の価値に使う）"
  }
}
*/
struct SequenceRecord {
    std::string game_id;
    std::uint32_t ply{0};
    DataSource source{DataSource::TeacherPv};
    std::string variant_label;
    std::string teacher_id;
    std::string teacher_budget;
    bool synthetic{false};
    std::array<Token, kStateTokens> root{};
    std::vector<Token> future;
    Move root_move{};
    std::int32_t teacher_score_cp{0};
    HistoryTokens history{};
};

/*
{
  "責務": { "build_record_from_moves": "根局面と着手列から、正解の未来系列を持つ学習系列を作る" },
  "処理": [
    "各着手を Core の合法手と照合し、不合法なら例外にする",
    "H 手より短い場合、または途中で終局した場合は、最初の空き着手・盤面スロットを TERM、以降を PAD にする",
    "s-asv なら末尾に teacher_score_cp の価値トークンを置く"
  ],
  "引数": { "root": "現在局面 s0", "moves": "根から先の着手列", "layout": "未来系列の配置", "meta": "出典・対局 ID など（root・future・root_move 以外を使う）" },
  "戻り値": { "record": "学習系列" },
  "エラー": { "std::invalid_argument": "着手列が空、または不合法な着手を含む" },
  "補足": ["未来の正解情報は学習の教師にだけ使い、推論入力へは渡さない"]
}
*/
[[nodiscard]] SequenceRecord build_record_from_moves(const Position& root, std::span<const Move> moves,
                                                     const FutureLayout& layout, const SequenceRecord& meta);

/*
{
  "責務": { "ScoredMove": "教師が付けた根の候補手とその評価値を保持する" },
  "フィールド": { "move": "合法手", "score_cp": "手番側から見た評価値" }
}
*/
struct ScoredMove {
    Move move{};
    std::int32_t score_cp{0};
};

/*
{
  "責務": { "MoveTeacher": "局面の合法手を評価値順に並べる教師の境界" }
}
*/
class MoveTeacher {
  public:
    virtual ~MoveTeacher() = default;

    /*
    {
      "責務": { "rank_moves": "合法手を評価値の高い順に並べて上位を返す" },
      "引数": { "position": "局面", "max_count": "返す最大数" },
      "戻り値": { "ranked": "降順の候補。合法手が無ければ空。同点は Core の列挙順" }
    }
    */
    [[nodiscard]] virtual std::vector<ScoredMove> rank_moves(const Position& position, std::size_t max_count) const = 0;

    /*
    {
      "責務": { "id": "教師の識別子を返す" },
      "戻り値": { "id": "識別子" }
    }
    */
    [[nodiscard]] virtual std::string id() const = 0;

    /*
    {
      "責務": { "budget": "教師の探索予算を文字列で返す" },
      "戻り値": { "budget": "予算の記録" }
    }
    */
    [[nodiscard]] virtual std::string budget() const = 0;
};

/*
{
  "責務": { "MaterialTeacher": "固定の駒価値評価の αβ 探索で候補手を評価する教師（試験・小規模学習用）" },
  "フィールド": { "child_depth_": "各候補手の後の局面を探索する深さ", "node_limit_": "1 候補あたりのノード上限" }
}
*/
class MaterialTeacher final : public MoveTeacher {
  public:
    /*
    {
      "責務": { "MaterialTeacher": "探索深さとノード上限を受けて教師を作る" },
      "引数": { "child_depth": "候補手の後の探索深さ（1 以上）", "node_limit": "1 候補あたりのノード上限（1 以上）" },
      "エラー": { "std::invalid_argument": "引数が 1 未満" }
    }
    */
    explicit MaterialTeacher(int child_depth = 1, std::int64_t node_limit = 2000);

    [[nodiscard]] std::vector<ScoredMove> rank_moves(const Position& position, std::size_t max_count) const override;
    [[nodiscard]] std::string id() const override;
    [[nodiscard]] std::string budget() const override;

  private:
    int child_depth_;
    std::int64_t node_limit_;
};

/*
{
  "責務": { "TeacherDatasetOptions": "教師による系列データ生成の設定を保持する" },
  "フィールド": {
    "games": "生成する対局数", "plies_per_game": "1 局で記録する最大手数", "seed": "対局の揺らぎの seed",
    "pick_top": "対局を進める手を上位何手から選ぶか（多様性。1 なら常に最善）",
    "diversify_reply": "各根について、相手の応答を 2 位の手に差し替えた別系列も作る（反撃・応答多様性）",
    "layout": "未来系列の配置", "game_prefix": "対局 ID の接頭辞"
  }
}
*/
struct TeacherDatasetOptions {
    std::uint32_t games{4};
    std::uint32_t plies_per_game{16};
    std::uint64_t seed{1};
    std::size_t pick_top{3};
    bool diversify_reply{true};
    FutureLayout layout{};
    std::string game_prefix{"teacher"};
};

/*
{
  "責務": { "generate_teacher_dataset": "教師同士の対局から、局面ごとの教師 PV 系列を作る" },
  "処理": [
    "開始局面から、教師の上位 pick_top 手を seed 付き乱数で選んで対局を進める",
    "各局面で、教師の最善手から始まる PV（各手は教師の最善手）を未来系列にする",
    "diversify_reply なら、相手の最初の応答だけを 2 位にした別系列も作る"
  ],
  "引数": { "teacher": "教師", "options": "生成の設定" },
  "戻り値": { "records": "出典が TeacherPv、synthetic が true の系列。同じ入力なら同じ結果" },
  "エラー": { "std::invalid_argument": "pick_top が 0" },
  "補足": ["自己対局や他 AI 対局の出典は、棋譜を build_record_from_moves に渡して作る（本関数は教師 PV のみ）"]
}
*/
[[nodiscard]] std::vector<SequenceRecord> generate_teacher_dataset(const MoveTeacher& teacher,
                                                                   const TeacherDatasetOptions& options);

/*
{
  "責務": { "DatasetSplit": "対局単位で分けた学習・検証・保留（holdout）の系列の添字を保持する" },
  "フィールド": { "train": "学習用", "validation": "検証用", "holdout": "保留（最終評価用）" }
}
*/
struct DatasetSplit {
    std::vector<std::size_t> train;
    std::vector<std::size_t> validation;
    std::vector<std::size_t> holdout;
};

/*
{
  "責務": { "split_by_game": "対局 ID の hash で系列を学習・検証・保留へ分ける（同じ対局は同じ側に入る）" },
  "引数": { "records": "系列", "validation_percent": "検証の割合（0..100）", "holdout_percent": "保留の割合（0..100）", "seed": "分割の seed" },
  "戻り値": { "split": "添字の分割。同じ入力なら同じ結果" },
  "エラー": { "std::invalid_argument": "割合の合計が 100 を超える" }
}
*/
[[nodiscard]] DatasetSplit split_by_game(std::span<const SequenceRecord> records, unsigned validation_percent,
                                         unsigned holdout_percent, std::uint64_t seed);

/*
{
  "責務": { "splits_share_game": "分割のうち異なる側に同じ対局 ID が現れるかを返す（漏洩検査）" },
  "引数": { "records": "系列", "split": "分割" },
  "戻り値": { "shared": "漏洩があれば true" }
}
*/
[[nodiscard]] bool splits_share_game(std::span<const SequenceRecord> records, const DatasetSplit& split);

} // namespace kadoka::shogi::diffusearch
