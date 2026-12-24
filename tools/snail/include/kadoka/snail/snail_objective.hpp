#pragma once

/*
{
  "責務": "ゆっくりこっくりカタツムリ（Issue #344）の目的関数・報酬・遅延分類・進展制約・有利維持・知識消耗・反事実ラベルを純粋関数として提供する",
  "依存": ["kadoka_shogi_core（局面・合法手・千日手判定）", "標準ライブラリ"],
  "補足": ["数値の既定値は #344 で実測して決める。既存の類似実装の桁に合わせる"]
}
*/

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::snail {

/*
{
  "責務": "各手の遅延の種類（Strategic Delay・中立・Useless Delay）を表す",
  "値": {
    "Strategic": "相手の領域・定跡・知識から離脱する遅延（bonus を与える）",
    "Neutral": "どちらとも言えない手（bonus を半分にする）",
    "Useless": "手待ち・千日手・詰みの延期・進展なし（bonus を与えない）"
  }
}
*/
enum class DelayClass : std::uint8_t {
    Strategic,
    Neutral,
    Useless,
};

/*
{
  "責務": "対局の結果（勝ち・引き分け・負け）を表す。報酬計算の入力に使う",
  "値": { "Win": "勝ち", "Draw": "引き分け（千日手・持将棋を含む）", "Loss": "負け" }
}
*/
enum class Outcome : std::uint8_t {
    Win,
    Draw,
    Loss,
};

/*
{
  "責務": "公式AIの variant（全項の有効・無効の組）を表す。Pure/Reference の比較に使う",
  "値": {
    "Full": "全項を使うカタツムリ本体",
    "LongWinDistance": "pure_long_win_distance_v1。LongGameBonus のみ",
    "DomainEscape": "pure_domain_escape_v1。領域離脱のみ",
    "FamiliarityDecay": "pure_familiarity_decay_v1。知識の減衰のみ",
    "SafeDelay": "pure_safe_delay_v1。遅延分類のみ"
  }
}
*/
enum class SnailVariant : std::uint8_t {
    Full,
    LongWinDistance,
    DomainEscape,
    FamiliarityDecay,
    SafeDelay,
};

/*
{
  "責務": "LongGameValue に含める項の有効・無効を保持する",
  "フィールド": {
    "long_bonus": "LongGameBonus（飽和関数の長さ報酬）を使うか",
    "escape": "Domain Escape（相手の領域の親和性の低下）を使うか",
    "familiarity": "Familiarity Decay（相手の知識の減衰）を使うか",
    "safe_delay": "Safe Delay 分類で bonus の重みを変えるか",
    "progress": "Progress Constraint（進展がない手の bonus 減衰）を使うか"
  }
}
*/
struct TermMask {
    bool long_bonus = true;
    bool escape = true;
    bool familiarity = true;
    bool safe_delay = true;
    bool progress = true;
};

/*
{
  "責務": "variant から使う項の組を作る",
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "mask": "その variant で有効な項" },
  "処理": [
    "Full は全項を有効にする",
    "各 Pure 系は自分の項だけを有効にし、長さ bonus は残す"
  ]
}
*/
[[nodiscard]] TermMask terms_for(SnailVariant variant);

/*
{
  "責務": "Snail の調整値を保持する。すべて既定値（#344 で実測して決める）",
  "フィールド": {
    "epsilon_win_cp": "Pwin 代理（評価値 cp）で最大からこの幅までの手を候補にする。既定値（#344 で実測して決める）",
    "alpha": "LongGameBonus の上限（0以上1未満。1以上だと負けとの差を逆転し得るため不可）。既定値（#344 で実測して決める）",
    "tau_ply": "LongGameBonus の飽和の時定数（手数）。既定値（#344 で実測して決める）",
    "advantage_max_drop_cp": "有利な局面で評価をこれ以上落とす手は AdvantageFloor で除外する。既定値（#344 で実測して決める）",
    "king_safety_max_drop": "有利な局面で手番側の玉の安全度（KingSafetyTerm の点数）がこれ以上下がる手は除外する。既定値は味方1枚分の30点（#344 で実測して決める）",
    "draw_penalty": "引き分けの候補に与える長期化リスクの罰。既定値（#344 で実測して決める）",
    "escape_weight": "Domain Escape の重み。既定値（#344 で実測して決める）",
    "familiarity_weight": "Familiarity Decay の重み。既定値（#344 で実測して決める）",
    "progress_decay": "進展がない手の bonus に掛ける係数（0以上1以下）。既定値（#344 で実測して決める）",
    "progress_window": "進展を数える直近の手数。既定値（#344 で実測して決める）",
    "progress_min_ratio": "直近の window で進展のある手の割合の下限。下回ると減衰する。既定値（#344 で実測して決める）",
    "terms": "有効な項"
  }
}
*/
struct SnailOptions {
    double epsilon_win_cp = 50.0;
    double alpha = 0.5;
    double tau_ply = 60.0;
    double advantage_max_drop_cp = 300.0;
    int king_safety_max_drop = 30;
    double draw_penalty = 2.0;
    double escape_weight = 1.0;
    double familiarity_weight = 1.0;
    double progress_decay = 0.5;
    std::size_t progress_window = 8;
    double progress_min_ratio = 0.25;
    TermMask terms{};
};

/*
{
  "責務": "SnailOptions の値が仕様の範囲にあるかを確かめる",
  "引数": { "options": "確かめる設定" },
  "戻り値": { "なし": "範囲外なら例外" },
  "エラー": {
    "std::invalid_argument": "alpha が0未満か1以上、tau_ply が正でない、progress_decay が0から1の範囲外、progress_min_ratio が0から1の範囲外、epsilon_win_cp・advantage_max_drop_cp・draw_penalty・重み・king_safety_max_drop が負"
  }
}
*/
void validate_options(const SnailOptions& options);

/*
{
  "責務": "LongGameBonus（飽和関数）を求める。無限長化を防ぎ、上限は alpha で抑える",
  "処理": ["alpha * (1 - exp(-ply / tau_ply)) を返す"],
  "引数": { "ply": "対局の手数", "options": "調整値" },
  "戻り値": { "bonus": "0 以上 alpha 未満の値" },
  "副作用": "なし",
  "エラー": "なし（設定は validate_options で確かめる前提）"
}
*/
[[nodiscard]] double long_game_bonus(std::uint32_t ply, const SnailOptions& options);

/*
{
  "責務": "対局結果から報酬 R を求める（勝ち: 1 + bonus、引き分け: 0、負け: -1）",
  "処理": [
    "勝ちなら 1 + LongGameBonus(ply)（bonus は alpha 未満のため負けとの差は逆転しない）",
    "引き分けなら 0（draw_value）",
    "負けなら -1"
  ],
  "引数": { "outcome": "対局結果", "ply": "終局手数", "options": "調整値" },
  "戻り値": { "reward": "報酬" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] double reward(Outcome outcome, std::uint32_t ply, const SnailOptions& options);

/*
{
  "責務": "1つの合法手について Snail の判断材料をまとめる",
  "フィールド": {
    "index": "根の合法手の一覧での位置",
    "score_cp": "Pwin の代理。手番側の視点の評価値（cp）",
    "root_cp": "根局面の評価値（手番側の視点）。AdvantageFloor の基準",
    "draw": "千日手などで引き分けになる手か（Pdraw を別に扱う）",
    "perpetual_loss": "連続王手の千日手で手番側が負ける手か",
    "novel": "局面が履歴に無い（新規性がある）か",
    "structure_changed": "手番側と相手側の駒の種類ごとの枚数（盤上と持ち駒）が変わったか（Progress Constraint の材料差分。material_structure_changed で求める）",
    "escape": "相手の領域の親和性が下がった量（正なら離脱）",
    "familiarity_drop": "相手の知識の親和性が下がった量（正なら減衰）",
    "mate_postponed": "詰みが見つかっているのに、この手が詰みを延期する手か",
    "king_safety_drop": "手番側の玉の安全度の低下量（KingSafetyTerm の点数。正なら低下。king_safety_drop 関数で求める）"
  }
}
*/
struct CandidateFacts {
    std::size_t index = 0;
    int score_cp = 0;
    int root_cp = 0;
    bool draw = false;
    bool perpetual_loss = false;
    bool novel = false;
    bool structure_changed = false;
    double escape = 0.0;
    double familiarity_drop = 0.0;
    bool mate_postponed = false;
    int king_safety_drop = 0;
};

/*
{
  "責務": "選択時の文脈（手数と履歴の進展比）を保持する",
  "フィールド": {
    "ply": "bonus に使う現在の手数（根の手数 + 1 を近似に使う）",
    "window_progress_factor": "直近 window の進展比で決まる係数（進展が足りなければ progress_decay、十分なら 1）"
  }
}
*/
struct SelectionContext {
    std::uint32_t ply = 0;
    double window_progress_factor = 1.0;
};

/*
{
  "責務": "候補の進展の有無から遅延の種類を分類する（Safe Delay classifier）",
  "処理": [
    "draw・mate_postponed は Useless",
    "terms.progress が有効で進展（novel・structure_changed・escape・familiarity_drop のいずれか）が無い手は Useless",
    "escape > 0 または familiarity_drop > 0 は Strategic（terms.escape・terms.familiarity が無効なら値は 0 として扱う）",
    "それ以外は Neutral"
  ],
  "引数": { "facts": "候補の判断材料", "options": "調整値" },
  "戻り値": { "klass": "遅延の種類" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] DelayClass classify_delay(const CandidateFacts& facts, const SnailOptions& options);

/*
{
  "責務": "AdvantageFloor（有利の維持）を満たすかを確かめる。+1000 を +50 まで落とす手を失敗にする",
  "処理": [
    "root_cp が 0 以下なら有利ではないため満たす",
    "そうでなければ child_cp >= root_cp - max_drop_cp を満たすか返す"
  ],
  "引数": { "root_cp": "根局面の評価値", "child_cp": "候補の評価値", "max_drop_cp": "許す最大の評価低下" },
  "戻り値": { "passes": "満たせば true" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] bool passes_advantage_floor(int root_cp, int child_cp, double max_drop_cp);

/*
{
  "責務": "候補の手の前後で、手番側の玉の安全度がどれだけ下がったかを求める（Advantage Preservation の玉の監視）",
  "処理": [
    "KingSafetyTerm は手番側の視点の差（手番側の玉安全点 - 相手側の玉安全点）を返す",
    "根局面の KingSafetyTerm と、候補局面（相手番）の KingSafetyTerm を足す",
    "KingSafetyTerm は（手番側 - 相手側）の差なので、和が手番側の玉の安全度の低下量になる（相手側の変化は含む）"
  ],
  "引数": { "root": "根局面（手番側が指す前）", "child": "候補の手を指した後の局面" },
  "戻り値": { "drop": "正なら手番側の玉の安全度が下がった量（点数）" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["味方の駒が玉の隣接8マスから1枚離れると 30 点下がる（KingSafetyTerm の既定の点数）"]
}
*/
[[nodiscard]] int king_safety_drop(const shogi::Position& root, const shogi::Position& child);

/*
{
  "責務": "候補の手の前後で、駒の種類ごとの枚数（盤上と持ち駒の両方）が変わったかを求める（Progress Constraint の材料）",
  "処理": [
    "盤面の全マスを走査し、手番側・相手側ごとに駒の種類（成りは区別する）の枚数を数える",
    "両側の持ち駒（玉を除く基本の駒種）の枚数を数える",
    "根と候補の枚数の組が一つでも違えば true（手番だけの違いは含めない）"
  ],
  "引数": { "root": "根局面", "child": "候補の手を指した後の局面" },
  "戻り値": { "changed": "駒の構成が変わったら true" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["捕獲・成り・打ち駒で true になる。通常の駒の移動だけでは false になる"]
}
*/
[[nodiscard]] bool material_structure_changed(const shogi::Position& root, const shogi::Position& child);

/*
{
  "責務": "LongGameValue（長期戦の価値）を1手について求める",
  "処理": [
    "escape 項: terms.escape なら escape_weight * escape を加える",
    "familiarity 項: terms.familiarity なら familiarity_weight * familiarity_drop を加える",
    "long_bonus 項: terms.long_bonus なら LongGameBonus * 遅延重み（Strategic 1、Neutral 0.5、Useless 0。safe_delay 無効なら 1）* 進展係数（候補と window）を加える",
    "draw の候補は draw_penalty を引く"
  ],
  "引数": { "facts": "候補の判断材料", "options": "調整値", "context": "選択時の文脈" },
  "戻り値": { "value": "LongGameValue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] double long_game_value(const CandidateFacts& facts, const SnailOptions& options,
                                     const SelectionContext& context);

/*
{
  "責務": "辞書式の目的で根の合法手を1つ選ぶ（Lexicographic long-game objective）",
  "処理": [
    "連続王手で手番側が負ける手は除外する（全部がそうなら除外しない）",
    "引き分けの手は、引き分けでない手があれば除外する",
    "Pwin の最大 max から epsilon_win_cp 以内の手を候補 C とする（Primary）",
    "C から AdvantageFloor を満たす手を残す。残らなければ C のまま使う",
    "C の中で LongGameValue が最大の手を選ぶ（Secondary）。同点は score_cp が大きい方、次に index が小さい方",
    "候補が空なら nullopt を返す"
  ],
  "引数": { "candidates": "根の合法手ごとの判断材料", "options": "調整値", "context": "選択時の文脈" },
  "戻り値": { "position": "選んだ候補の candidates 内の位置。無ければ nullopt" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_snail_move(const std::vector<CandidateFacts>& candidates,
                                                           const SnailOptions& options,
                                                           const SelectionContext& context);

/*
{
  "責務": "同じ勝ち局面の変種から、勝率を保った有益な長期化の教師を選ぶ（Counterfactual Long-Game Relabel）",
  "フィールド": {
    "win": "勝ちか",
    "draw": "引き分けか",
    "plies": "終局手数",
    "advantage_kept": "有利を保ったか（AdvantageFloor を満たしたか）"
  }
}
*/
struct RelabelVariant {
    bool win = false;
    bool draw = false;
    std::uint32_t plies = 0;
    bool advantage_kept = false;
};

/*
{
  "責務": "変種の中から教師に使う1つを選ぶ。長いことではなく勝ちを保った長期化を選ぶ",
  "処理": [
    "勝ちで有利を保った変種だけを対象にする",
    "対象の中で手数が最大の変種を選ぶ。同手数は位置が小さい方",
    "対象が無ければ nullopt（速い勝ちや危険な長い勝ちを教師にしない）"
  ],
  "引数": { "variants": "同じ根局面からの変種" },
  "戻り値": { "position": "選んだ変種の位置。無ければ nullopt" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> relabel_counterfactual(const std::vector<RelabelVariant>& variants);

/*
{
  "責務": "相手の領域・知識の親和性を与える境界。相手のデータは #16 / #323 で接続する",
  "処理": ["affinity は相手の専門領域への親和性（0から1）を返す", "familiarity は相手の定跡・事前計算による既知度（0から1）を返す"],
  "補足": ["既定の実装 NeutralKnowledgeModel は 0 を返す（相手データ未接続。#344 #16 #323）"]
}
*/
class OpponentKnowledgeModel {
  public:
    virtual ~OpponentKnowledgeModel() = default;

    /*
    {
      "責務": "局面の領域親和性を返す",
      "引数": { "position": "局面" },
      "戻り値": { "affinity": "0以上1以下" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] virtual double affinity(const shogi::Position& position) const = 0;

    /*
    {
      "責務": "局面の既知度を返す",
      "引数": { "position": "局面" },
      "戻り値": { "familiarity": "0以上1以下" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] virtual double familiarity(const shogi::Position& position) const = 0;
};

/*
{
  "責務": "相手データが無い時に使う既定の知識モデル。すべて 0 を返す",
  "補足": ["相手の領域・定跡のデータが無いため Domain Escape と Familiarity Decay は働かない（#344 #16 #323 で接続する）"]
}
*/
class NeutralKnowledgeModel final : public OpponentKnowledgeModel {
  public:
    /*
    {
      "責務": "局面の領域親和性を0として返す",
      "引数": { "position": "局面（使わない）" },
      "戻り値": { "affinity": "0" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double affinity(const shogi::Position& position) const override;

    /*
    {
      "責務": "局面の既知度を0として返す",
      "引数": { "position": "局面（使わない）" },
      "戻り値": { "familiarity": "0" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double familiarity(const shogi::Position& position) const override;
};

/*
{
  "責務": "局面の盤面・持ち駒・手番ごとに値を与える表の知識モデル（テストと将来の接続用）",
  "フィールド": { "table_": "局面キー（sfen の先頭3項目）から（領域親和性, 既知度）" }
}
*/
class TableKnowledgeModel final : public OpponentKnowledgeModel {
  public:
    /*
    {
      "責務": "局面に値を登録する",
      "引数": { "position": "登録する局面", "affinity": "領域親和性（0から1）", "familiarity": "既知度（0から1）" },
      "戻り値": { "なし": "" },
      "副作用": { "table_": "1件追加または上書き" },
      "エラー": { "std::invalid_argument": "値が0から1の範囲外" }
    }
    */
    void set(const shogi::Position& position, double affinity, double familiarity);

    /*
    {
      "責務": "局面の領域親和性を返す（未登録は0）",
      "引数": { "position": "局面" },
      "戻り値": { "affinity": "0以上1以下" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double affinity(const shogi::Position& position) const override;

    /*
    {
      "責務": "局面の既知度を返す（未登録は0）",
      "引数": { "position": "局面" },
      "戻り値": { "familiarity": "0以上1以下" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double familiarity(const shogi::Position& position) const override;

  private:
    std::map<std::string, std::pair<double, double>> table_;
};

/*
{
  "責務": "Opponent Knowledge Exhaustion を求める（初期の既知度 - 現在の既知度）",
  "引数": { "initial_familiarity": "着手前の相手の既知度", "current_familiarity": "現在の相手の既知度" },
  "戻り値": { "exhaustion": "正なら相手の知識が減った量" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] double knowledge_exhaustion(double initial_familiarity, double current_familiarity);

/*
{
  "責務": "相手の系統ごとに、長い対局の報酬が短い対局より良いかを記録する（Opponent Adaptation Model）",
  "処理": [
    "record で系統・手数・結果の報酬を記録する",
    "weight は長い対局（long_threshold_ply 以上）の平均報酬が短い対局の平均以上なら 1、未満なら 0、データが片方でも無ければ 1 を返す"
  ],
  "フィールド": { "stats_": "系統ごとの（長い対局の報酬合計, 件数, 短い対局の報酬合計, 件数）", "long_threshold_ply": "長い対局とみなす手数（既定値。#344 で実測して決める）" },
  "補足": ["学習型への置き換えは #16 の League データで行う（未実装）"]
}
*/
class OpponentBenefitLedger {
  public:
    /*
    {
      "責務": "長期化の報酬を1件記録する",
      "引数": { "family": "相手の系統", "ply": "終局手数", "reward_value": "報酬" },
      "戻り値": { "なし": "" },
      "副作用": { "stats_": "1件加算" },
      "エラー": "なし"
    }
    */
    void record(const std::string& family, std::uint32_t ply, double reward_value);

    /*
    {
      "責務": "相手の系統に対する長期化 bonus の重み（0 か 1）を返す",
      "引数": { "family": "相手の系統" },
      "戻り値": { "weight": "0 または 1" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double weight(const std::string& family) const;

  private:
    struct Stats {
        double long_sum = 0.0;
        std::size_t long_count = 0;
        double short_sum = 0.0;
        std::size_t short_count = 0;
    };
    std::map<std::string, Stats> stats_;
    std::uint32_t long_threshold_ply_ = 80; /* 既定値（#344 で実測して決める） */
};

/*
{
  "責務": "同じ条件での Snail と基準の比較判定（matched WinRate の条件式）",
  "処理": ["WinRate(Snail) >= WinRate(Baseline) - tolerance かつ UsefulWinLength(Snail) > UsefulWinLength(Baseline) なら true"],
  "引数": {
    "snail_win_rate": "Snail の勝率",
    "baseline_win_rate": "基準の勝率",
    "tolerance": "勝率の許容差（既定値。#344 で実測して決める）",
    "snail_useful_win_length": "Snail の有益な勝ちの平均手数",
    "baseline_useful_win_length": "基準の有益な勝ちの平均手数"
  },
  "戻り値": { "passes": "両方の条件を満たせば true" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] bool passes_matched_win_gate(double snail_win_rate, double baseline_win_rate, double tolerance,
                                           double snail_useful_win_length, double baseline_useful_win_length);

/*
{
  "責務": "専門AI との1局から取った、領域離脱の記録（Specialist Escape Benchmark の入力）",
  "フィールド": {
    "exited": "領域を抜けたか",
    "distance": "領域からの距離（抜けた後の手数。0以上）",
    "advantage_before_cp": "抜ける前の相手の専門領域での有利（評価値, cp）",
    "advantage_after_cp": "抜けた後の有利（評価値, cp）"
  }
}
*/
struct SpecialistEscapeRecord {
    bool exited = false;
    double distance = 0.0;
    double advantage_before_cp = 0.0;
    double advantage_after_cp = 0.0;
};

/*
{
  "責務": "専門AI との局の記録から、離脱率・平均の有利の減少・距離との相関を求める（仮説「距離が増えるほど専門領域の有利が下がる」の判定。#344）",
  "処理": [
    "records が空なら例外",
    "escape_rate は抜けた局の割合",
    "mean_advantage_drop_cp は（抜ける前 - 抜けた後）の平均",
    "distance と advantage drop の Pearson 相関を求める。件数が2未満、または分散が0なら nullopt"
  ],
  "引数": { "records": "専門AI との局の記録。distance は0以上の有限値、評価値は有限値" },
  "戻り値": {
    "games": "局数",
    "escape_rate": "離脱率（0から1）",
    "mean_advantage_drop_cp": "平均の有利の減少（cp）",
    "distance_drop_correlation": "距離と有利の減少の相関（-1から1）。求まらなければ nullopt"
  },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "records が空、または値が範囲外・有限でない" }
}
*/
struct SpecialistEscapeSummary {
    std::size_t games = 0;
    double escape_rate = 0.0;
    double mean_advantage_drop_cp = 0.0;
    std::optional<double> distance_drop_correlation;
};

/*
{
  "責務": "専門AI との局の記録を集計する（Specialist Escape Benchmark の集計部分）",
  "処理": ["SpecialistEscapeRecord の検証", "離脱率・平均の有利の減少・Pearson 相関を求める"],
  "引数": { "records": "専門AI との局の記録" },
  "戻り値": { "summary": "集計結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "records が空、または値が範囲外・有限でない" }
}
*/
[[nodiscard]] SpecialistEscapeSummary summarize_specialist_escape(const std::vector<SpecialistEscapeRecord>& records);

} /* namespace kadoka::snail */
