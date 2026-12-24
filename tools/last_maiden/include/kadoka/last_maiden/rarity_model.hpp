#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::last_maiden {

/*
{
  "責務": { "RarityConfig": "希少性推定と状態分類の閾値を保持する。値はすべて既定値 preset（#350）" },
  "フィールド": {
    "prior_alpha": "Dirichlet 平滑化の疑似件数。0 より大きい（既定値 #350）",
    "epsilon": "-log の下限。確率 0 の時も有限の希少度にする（既定値 #350）",
    "min_samples": "局面の標本数がこの値未満なら未観測として扱う（既定値 #350）",
    "colonized_threshold": "自己発見後に割当棋譜での観測がこの数以上で COLONIZED とする（既定値 #350）",
    "discovery_credit_limit": "自己生成の回数がこの値以下の間だけ発見 credit を与える（既定値 #350）",
    "discovery_bonus": "発見 credit の加点。希少度と同じ単位（既定値 #350）",
    "common_probability": "確率がこの値以上なら COMMON（既定値 #350）",
    "rare_probability": "確率がこの値未満なら RARE（既定値 #350）",
    "unplayed_min_samples": "exact 文脈の観測件数がこの値以上の時だけ、件数 0 の合法手を UnplayedCandidate（VIRGIN・DEEP_VIRGIN）とする（仮の値 #350）"
  },
  "補足": ["リーグ全件の棋譜は参照しない。入力は割当済みの FrequencyTable だけ（#350 データ境界）"]
}
*/
struct RarityConfig {
    double prior_alpha{1.0};
    double epsilon{1e-6};
    std::uint64_t min_samples{3};
    std::uint64_t colonized_threshold{5};
    std::uint64_t discovery_credit_limit{3};
    double discovery_bonus{1.0};
    double common_probability{0.2};
    double rare_probability{0.02};
    std::uint64_t unplayed_min_samples{20}; // 仮の値 #350（exact 文脈の標本数の下限。UnplayedCandidate の判定に使う）
};

/*
{
  "責務": { "MoveCount": "1 手の観測件数を割当棋譜と自己生成に分けて保持する" },
  "フィールド": {
    "assigned": "割当棋譜での件数（リーグ全件ではない）",
    "self": "自分の対局・自己対局で生成された件数（頻度に含める）"
  }
}
*/
struct MoveCount {
    std::uint64_t assigned{0};
    std::uint64_t self{0};
};

/*
{
  "責務": { "FrequencyTable": "局面ごとの着手件数と、手の種類ごとの文脈件数を保持する割当データの頻度表" },
  "処理": [
    "observe_assigned は割当棋譜の件数を、observe_self は自己生成の件数を加える",
    "局面の合計は割当と自己生成の和で、自己生成も頻度に入る",
    "文脈件数は手の種類（駒種・打ち・成り）ごとの合計"
  ],
  "フィールド": { "positions_": "局面キーから着手キーごとの件数へ写す", "context_": "文脈キーごとの件数" },
  "補足": [
    "キーは呼び出し側が作る。局面キーは SFEN の手数以外の3欄、着手キーは USI 形式",
    "同じ入力の表は同じ fingerprint を返す（ID の再現に使う）"
  ]
}
*/
class FrequencyTable {
  public:
    /*
    {
      "責務": { "observe_assigned": "割当棋譜で観測された着手を件数に加える" },
      "引数": {
        "position_key": "局面キー",
        "move_key": "着手キー",
        "context_key": "手の種類の文脈キー",
        "count": "加える件数（1以上）"
      },
      "副作用": { "positions_": "件数が増える", "context_": "文脈件数が増える" },
      "エラー": { "std::invalid_argument": "局面キー・着手キーが空、または件数が0" }
    }
    */
    void observe_assigned(std::string_view position_key, std::string_view move_key, std::string_view context_key,
                          std::uint64_t count = 1);

    /*
    {
      "責務": { "observe_self": "自己生成の着手を1件、頻度に加える（自己発見の枝が希少性を失う根拠）" },
      "引数": {
        "position_key": "局面キー",
        "move_key": "着手キー",
        "context_key": "手の種類の文脈キー"
      },
      "副作用": { "positions_": "self 件数が1増える", "context_": "文脈件数が1増える" },
      "エラー": { "std::invalid_argument": "局面キー・着手キーが空" }
    }
    */
    void observe_self(std::string_view position_key, std::string_view move_key, std::string_view context_key);

    /*
    {
      "責務": { "move_count": "割当棋譜での着手件数を返す" },
      "引数": { "position_key": "局面キー", "move_key": "着手キー" },
      "戻り値": { "count": "件数。未観測は 0" }
    }
    */
    [[nodiscard]] std::uint64_t move_count(std::string_view position_key, std::string_view move_key) const;

    /*
    {
      "責務": { "self_count": "自己生成の着手件数を返す" },
      "引数": { "position_key": "局面キー", "move_key": "着手キー" },
      "戻り値": { "count": "件数。未観測は 0" }
    }
    */
    [[nodiscard]] std::uint64_t self_count(std::string_view position_key, std::string_view move_key) const;

    /*
    {
      "責務": { "position_total": "局面の全着手件数（割当と自己生成の和）を返す" },
      "引数": { "position_key": "局面キー" },
      "戻り値": { "total": "件数。未観測は 0" }
    }
    */
    [[nodiscard]] std::uint64_t position_total(std::string_view position_key) const;

    /*
    {
      "責務": { "context_count": "文脈キーの件数を返す" },
      "引数": { "context_key": "手の種類の文脈キー" },
      "戻り値": { "count": "件数。未観測は 0" }
    }
    */
    [[nodiscard]] std::uint64_t context_count(std::string_view context_key) const;

    /*
    {
      "責務": { "context_total": "全文脈の件数の合計を返す" },
      "戻り値": { "total": "合計件数" }
    }
    */
    [[nodiscard]] std::uint64_t context_total() const;

    /*
    {
      "責務": { "grand_total": "表全体の着手件数（全局面の割当と自己生成の和）を返す" },
      "戻り値": { "total": "合計件数。空の表なら 0" }
    }
    */
    [[nodiscard]] std::uint64_t grand_total() const;

    /*
    {
      "責務": { "move_count_anywhere": "着手キーの件数を全局面で合計する（global 頻度の分子）" },
      "引数": { "move_key": "着手キー" },
      "戻り値": { "count": "全局面での件数の和（割当と自己生成）。未観測は 0" }
    }
    */
    [[nodiscard]] std::uint64_t move_count_anywhere(std::string_view move_key) const;

    /*
    {
      "責務": { "moves_at": "局面に観測された着手の件数表を返す" },
      "引数": { "position_key": "局面キー" },
      "戻り値": { "moves": "着手キーから件数への表。未観測なら nullptr" }
    }
    */
    [[nodiscard]] const std::map<std::string, MoveCount, std::less<>>* moves_at(std::string_view position_key) const;

    /*
    {
      "責務": { "most_common_move": "局面で最も多く観測された着手を返す（同数は着手キーの辞書順で先）" },
      "引数": { "position_key": "局面キー" },
      "戻り値": { "move": "着手キー。観測が無ければ空" }
    }
    */
    [[nodiscard]] std::optional<std::string> most_common_move(std::string_view position_key) const;

    /*
    {
      "責務": { "position_keys": "表に観測された局面キーを辞書順で返す（局面全体の被覆の走査に使う）" },
      "戻り値": { "keys": "局面キーの一覧。空の表なら空" }
    }
    */
    [[nodiscard]] std::vector<std::string> position_keys() const;

    /*
    {
      "責務": { "fingerprint": "表の内容から再現可能な16進の指紋を作る" },
      "処理": ["キー順に全件を直列化し、FNV-1a 64bit で畳み込む"],
      "戻り値": { "fingerprint": "16桁の16進文字列" }
    }
    */
    [[nodiscard]] std::string fingerprint() const;

  private:
    std::map<std::string, std::map<std::string, MoveCount, std::less<>>, std::less<>> positions_;
    std::map<std::string, std::uint64_t, std::less<>> context_;
};

/*
{
  "責務": { "Basis": "希少度の根拠を示す。Exact は局面の標本、Context は手の種類の頻度、Unobserved は一様の事前" },
  "補足": ["根拠が Unobserved の時は未観測と観測済みの差を記録に残すために使う"]
}
*/
enum class Basis : std::uint8_t {
    Exact,
    Context,
    Unobserved,
};

/*
{
  "責務": { "RarityEstimate": "1 手の希少度の推定結果を保持する" },
  "フィールド": {
    "basis": "確率の根拠",
    "probability": "推定確率。0 より大きい",
    "rarity": "-log(probability + epsilon)。大きいほど珍しい",
    "count": "根拠の件数（Exact なら局面の着手件数、Context なら文脈件数）",
    "total": "根拠の合計件数",
    "self_count": "この手の自己生成件数",
    "assigned_count": "この手の割当棋譜の件数"
  }
}
*/
struct RarityEstimate {
    Basis basis{Basis::Unobserved};
    double probability{0.0};
    double rarity{0.0};
    std::uint64_t count{0};
    std::uint64_t total{0};
    std::uint64_t self_count{0};
    std::uint64_t assigned_count{0};
};

/*
{
  "責務": { "estimate_rarity": "割当データだけから1手の希少度を推定する（リーグ全件は見ない）" },
  "処理": [
    "局面の合計が min_samples 以上なら Exact: (件数 + α) / (合計 + α·合法手数) を確率にする",
    "足りなければ文脈件数の比で Context の確率を作る（文脈が空なら対象外）",
    "どちらも無ければ Unobserved として一様 1/合法手数を確率にする",
    "rarity は -log(確率 + epsilon)"
  ],
  "引数": {
    "table": "割当データの頻度表",
    "config": "平滑化と閾値",
    "position_key": "局面キー",
    "move_key": "着手キー",
    "context_key": "手の種類の文脈キー",
    "legal_count": "局面の合法手数（1以上）"
  },
  "戻り値": { "estimate": "確率・希少度・根拠" },
  "エラー": { "std::invalid_argument": "合法手数が0" },
  "補足": ["自己生成の件数は合計に入るため、同じ手の連打で希少度は下がる（#350 self-generated handling）"]
}
*/
[[nodiscard]] RarityEstimate estimate_rarity(const FrequencyTable& table, const RarityConfig& config,
                                             std::string_view position_key, std::string_view move_key,
                                             std::string_view context_key, std::size_t legal_count);

/*
{
  "責務": { "discovery_eligible": "自己発見の初期数回に限り発見 credit を与えてよいかを返す" },
  "処理": ["自己生成件数が 1 以上 discovery_credit_limit 以下の時だけ true を返す"],
  "引数": { "self_count": "この手の自己生成件数", "config": "閾値" },
  "戻り値": { "eligible": "credit を与えてよいなら true" }
}
*/
[[nodiscard]] bool discovery_eligible(std::uint64_t self_count, const RarityConfig& config);

/*
{
  "責務": { "is_unplayed_candidate": "exact 文脈で件数 0 の合法手を UnplayedCandidate（完全な Virgin）と判定する（#350）" },
  "処理": [
    "局面の合計が 0 なら false（標本が無い局面は exact ではない）",
    "局面の合計が unplayed_min_samples 未満なら false（仮の値 #350）",
    "着手の割当件数と自己生成件数の和が 0 なら true、それ以外は false"
  ],
  "引数": {
    "table": "割当データの頻度表",
    "config": "閾値（unplayed_min_samples を使う）",
    "position_key": "局面キー",
    "move_key": "着手キー（呼び出し側が合法手だと保証する）"
  },
  "戻り値": { "unplayed": "UnplayedCandidate なら true" },
  "補足": [
    "件数 0 だけでは判定しない。標本が少ない局面の 0 は未観測と区別できないため（退けた案）",
    "リーグ全件の棋譜は参照しない（#350 データ境界）"
  ]
}
*/
[[nodiscard]] bool is_unplayed_candidate(const FrequencyTable& table, const RarityConfig& config,
                                         std::string_view position_key, std::string_view move_key);

/*
{
  "責務": { "GlobalFrequency": "表全体での着手の出現割合を保持する（global 頻度。割当データの中だけで数える）" },
  "フィールド": {
    "count": "全局面での着手件数（割当と自己生成の和）",
    "total": "表全体の着手件数",
    "share": "count を total で割った値。total が 0 なら 0"
  },
  "補足": ["希少度の選択には使わない。割当外の棋譜源は使わない（#350 データ境界）"]
}
*/
struct GlobalFrequency {
    std::uint64_t count{0};
    std::uint64_t total{0};
    double share{0.0};
};

/*
{
  "責務": { "global_move_frequency": "着手キーの表全体での出現割合を返す（局面を問わない global 頻度）" },
  "処理": ["move_count_anywhere と grand_total から割合を作る", "total が 0 なら share は 0"],
  "引数": { "table": "割当データの頻度表", "move_key": "着手キー" },
  "戻り値": { "frequency": "件数・合計・割合" },
  "補足": ["リーグ全件の棋譜は参照しない（#350 データ境界）"]
}
*/
[[nodiscard]] GlobalFrequency global_move_frequency(const FrequencyTable& table, std::string_view move_key);

/*
{
  "責務": { "CoverageState": "局面の着手の被覆状態を表す（#350 Coverage State）" },
  "補足": [
    "DEAD_END と GOLDEN_NOVELTY は品質判定を要するため Classification 側で扱う",
    "値の順序に意味は無い"
  ]
}
*/
enum class CoverageState : std::uint8_t {
    Common,
    Uncommon,
    Rare,
    Virgin,
    DeepVirgin,
    Discovered,
    Colonized,
};

/*
{
  "責務": { "classify_coverage": "希少度の推定と子局面の標本から被覆状態を決める" },
  "処理": [
    "自己生成があり割当の件数が colonized_threshold 以上なら COLONIZED",
    "自己生成だけがあれば DISCOVERED",
    "exact 根拠で件数が 0 かつ局面の合計が unplayed_min_samples 以上（UnplayedCandidate。#350）なら、子局面が未観測なら DEEP_VIRGIN、それ以外は VIRGIN",
    "根拠が未観測なら VIRGIN",
    "確率が common_probability 以上なら COMMON、rare_probability 以上なら UNCOMMON、未満なら RARE"
  ],
  "引数": {
    "estimate": "1 手の希少度の推定",
    "child_unobserved": "着手後の局面に標本が足りないか",
    "config": "閾値"
  },
  "戻り値": { "state": "被覆状態" }
}
*/
[[nodiscard]] CoverageState classify_coverage(const RarityEstimate& estimate, bool child_unobserved,
                                              const RarityConfig& config);

/*
{
  "責務": { "coverage_state_name": "被覆状態を保存用の固定名にする" },
  "引数": { "state": "被覆状態" },
  "戻り値": { "name": "common・uncommon・rare・virgin・deep_virgin・discovered・colonized のいずれか" }
}
*/
[[nodiscard]] const char* coverage_state_name(CoverageState state);

/*
{
  "責務": { "TableCoverage": "頻度表全体の被覆の地図。局面・辺の密度を数えたもの（#350 Coverage Map の局面全体）" },
  "フィールド": {
    "positions": "表に観測された局面の数",
    "sparse_positions": "局面の合計が min_samples 未満の局面の数（Exact の根拠が無い）",
    "edges": "観測された着手の辺（局面と着手の組）の数",
    "singleton_edges": "件数（割当と自己生成の和）が 1 の辺の数",
    "self_only_edges": "自己生成だけで観測された辺の数（発見の枝）"
  },
  "補足": [
    "合法手の列挙は含まない。未観測の合法手は Core を使う呼び出し側が数える（依存: 合法手付きの全局面走査）",
    "リーグ全件の棋譜は参照しない（#350 データ境界）"
  ]
}
*/
struct TableCoverage {
    std::size_t positions{0};
    std::size_t sparse_positions{0};
    std::size_t edges{0};
    std::size_t singleton_edges{0};
    std::size_t self_only_edges{0};
};

/*
{
  "責務": { "summarize_table_coverage": "頻度表の全局面を走査し、局面と辺の密度の件数を返す（#350 Coverage Map の局面全体）" },
  "処理": [
    "position_keys の各局面について、合計が min_samples 未満なら sparse_positions を増やす",
    "moves_at の各辺について、件数の和が 1 なら singleton_edges を、assigned が 0 なら self_only_edges を増やす",
    "局面数と辺数を数える"
  ],
  "引数": { "table": "割当データの頻度表", "config": "閾値（min_samples を使う）" },
  "戻り値": { "coverage": "局面と辺の件数。空の表なら全て 0" },
  "補足": ["局面全体の地図の観測部分。未観測の合法手の件数は含まない"]
}
*/
[[nodiscard]] TableCoverage summarize_table_coverage(const FrequencyTable& table, const RarityConfig& config);

/*
{
  "責務": { "LegalMoveLister": "局面キーから合法手の USI 一覧を返す関数の型。Core に依らない集計のために差し替えられる（#350）" },
  "引数": { "position_key": "局面キー（SFEN の先頭3欄）" },
  "戻り値": { "moves": "合法手の着手キー（USI）の一覧。重複しない" }
}
*/
using LegalMoveLister = std::function<std::vector<std::string>(std::string_view position_key)>;

/*
{
  "責務": { "legal_move_keys": "局面キーから合法手を Core で列挙し、USI の一覧を返す（#350 Coverage Map の合法手）" },
  "処理": [
    "局面キーに手数 1 を足して SFEN を作り Position を復元する",
    "generate_legal_moves で合法手を列挙し、move_to_usi で文字列にする"
  ],
  "引数": { "position_key": "局面キー（SFEN の先頭3欄）" },
  "戻り値": { "moves": "合法手の USI 一覧" },
  "エラー": { "std::invalid_argument": "局面キーの SFEN が不正な時（Position::from_sfen の例外をそのまま送る）" },
  "補足": ["終局の局面でも合法手を返す（終局判定は行わない）"]
}
*/
[[nodiscard]] std::vector<std::string> legal_move_keys(std::string_view position_key);

/*
{
  "責務": { "FullCoverage": "頻度表の全局面について、観測と未観測の合法手を数えた地図（#350 Coverage Map の全局面）" },
  "フィールド": {
    "observed": "観測部分（summarize_table_coverage の結果）",
    "legal_moves": "表の局面の合法手の総数",
    "unobserved_legal_moves": "表の局面で、表に無い合法手の総数（未観測の合法手）",
    "unplayed_candidates": "UnplayedCandidate の総数（exact 文脈の標本が足り、件数 0 の合法手）",
    "mismatched_moves": "表に観測されたが合法手に無い着手の数。0 が正常（表と Core の食い違いの検出）"
  },
  "補足": ["表に現れない局面の合法手は数えない（局面の列挙は表の局面だけ）", "リーグ全件の棋譜は参照しない（#350 データ境界）"]
}
*/
struct FullCoverage {
    TableCoverage observed;
    std::size_t legal_moves{0};
    std::size_t unobserved_legal_moves{0};
    std::size_t unplayed_candidates{0};
    std::size_t mismatched_moves{0};
};

/*
{
  "責務": { "summarize_full_coverage": "頻度表の全局面を走査し、合法手と未観測の合法手を数える（#350 Coverage Map の全局面）" },
  "処理": [
    "summarize_table_coverage で観測部分を求める",
    "表の各局面について list_legal で合法手を得る",
    "観測された着手のうち合法手に無いものを mismatched_moves に数える",
    "合法手のうち表に無いものを unobserved_legal_moves に数え、is_unplayed_candidate なら unplayed_candidates にも数える"
  ],
  "引数": {
    "table": "割当データの頻度表",
    "config": "閾値",
    "list_legal": "局面キーから合法手の USI 一覧を得る関数（既定は legal_move_keys）"
  },
  "戻り値": { "coverage": "全局面の集計。空の表なら全て 0" },
  "補足": ["計算量は表の局面数と合法手数に比例する。Core の合法手列挙を使うため大きな表では時間がかかる"]
}
*/
[[nodiscard]] FullCoverage summarize_full_coverage(const FrequencyTable& table, const RarityConfig& config,
                                                   const LegalMoveLister& list_legal = legal_move_keys);

} // namespace kadoka::shogi::last_maiden
