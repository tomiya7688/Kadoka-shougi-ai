#pragma once

/* {"責務": {"formula_lab": "局面の分割、固定局面screening、paired league、holdout管理、Champion昇格とrollback、ablation、export"},
    "依存": {"champion_gate": "昇格の得点率・安全指標の判定", "manifest_permissions": "exportするAI Packageの権限宣言"},
    "補足": ["育成は実戦と別のプロセスと予算で行う"]} */

#include "kadoka/formula_search/formula_evolution.hpp"
#include "kadoka/formula_search/formula_mcts.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::formula_search {

/* {"責務": {"PositionSplit": "生成用・選抜用・最終holdoutに分けた局面"}, "フィールド": {"generation": "式の生成用", "selection": "選抜用", "holdout": "最終確認用"}} */
struct PositionSplit {
    std::vector<shogi::Position> generation;
    std::vector<shogi::Position> selection;
    std::vector<shogi::Position> holdout;
};

/* {"責務": {"position_key": "手数を除いた局面の識別文字列"}, "処理": ["SFENの先頭3欄を返す"],
    "引数": {"position": "局面"}, "戻り値": {"key": "識別文字列"}} */
[[nodiscard]] std::string position_key(const shogi::Position& position);

/* {"責務": {"split_positions": "重複を除き、局面のハッシュで3組に分ける"},
    "処理": ["手数だけ違う局面は1つにする", "分割先は局面だけで決まるので、追加しても既存の局面は移らない"],
    "引数": {"positions": "棋譜などから集めた局面"}, "戻り値": {"split": "3組"}} */
[[nodiscard]] PositionSplit split_positions(std::span<const shogi::Position> positions);

/* {"責務": {"sample_openings": "平手から乱数の合法手で開始局面を作る"}, "処理": ["終局した列は捨てる", "重複を除く"],
    "引数": {"count": "欲しい数", "plies": "手数", "seed": "seed"}, "戻り値": {"positions": "count以下の局面"}} */
[[nodiscard]] std::vector<shogi::Position> sample_openings(std::size_t count, unsigned plies, std::uint64_t seed);

/* {"責務": {"ScreeningScore": "固定局面の短予算評価"},
    "フィールド": {"agreement": "教師との最善手一致率（教師の限界がある）", "mate_positions": "1手詰めのある局面数",
      "mate_misses": "詰みの見逃し数", "fallback_rate": "基準式へ戻した割合", "mean_depth": "平均の最大深さ",
      "root_entropy": "平均の訪問エントロピー", "unvisited_rate": "平均の未訪問率", "prior_dependence": "事前確率最大手への訪問割合",
      "nodes": "評価局面数の合計", "elapsed_us": "経過時間の合計（診断用）"}} */
struct ScreeningScore {
    double agreement = 0.0;
    std::uint64_t mate_positions = 0;
    std::uint64_t mate_misses = 0;
    double fallback_rate = 0.0;
    double mean_depth = 0.0;
    double root_entropy = 0.0;
    double unvisited_rate = 0.0;
    double prior_dependence = 0.0;
    std::uint64_t nodes = 0;
    std::uint64_t elapsed_us = 0;
};

/* {"責務": {"screen": "固定局面を探索して診断値を集める"},
    "処理": ["教師は4倍のplayoutの基準PUCT", "局面ごとに探索して平均する"],
    "引数": {"strategy": "子選択", "positions": "局面（空不可）", "evaluator": "評価器", "budget": "予算"},
    "戻り値": {"score": "診断値"}, "エラー": {"std::invalid_argument": "局面が空"}} */
[[nodiscard]] ScreeningScore screen(const tree_strategy::TreeSearchStrategy& strategy,
                                    std::span<const shogi::Position> positions, const Evaluator& evaluator,
                                    const Budget& budget);

/* {"責務": {"niche_of": "探索傾向の区分名"}, "処理": ["未訪問率・エントロピー・深さ・prior依存を2段階にする"],
    "引数": {"score": "診断値"}, "戻り値": {"niche": "区分名"}} */
[[nodiscard]] std::string niche_of(const ScreeningScore& score);

/* {"責務": {"successive_halving": "予算を倍にしながら半分に絞る"},
    "処理": ["一致率から詰み見逃し率と戻り率を引いた値で並べる（同点はノード数の少ない式、次にハッシュ）",
      "archiveに区分とfitnessを記録し、戻り率が過半の式は失敗にする", "最終昇格はこの結果では決めない"],
    "引数": {"archive": "記録先", "hashes": "候補", "positions": "生成用の局面", "evaluator": "評価器",
      "budget": "最初の予算", "survivors": "残す数（1以上）"},
    "戻り値": {"hashes": "残った候補（良い順）"}, "副作用": {"archive": "状態・区分・fitnessを更新する"}} */
[[nodiscard]] std::vector<std::uint64_t> successive_halving(FormulaArchive& archive, std::vector<std::uint64_t> hashes,
                                                            std::span<const shogi::Position> positions,
                                                            const Evaluator& evaluator, Budget budget,
                                                            std::size_t survivors);

/* {"責務": {"PairedResult": "先後交換の対局結果"},
    "フィールド": {"wins": "候補の勝ち", "draws": "引き分け（手数上限を含む）", "losses": "負け", "pair_diffs": "開始局面ごとの得点率-0.5",
      "mean_diff": "平均", "ci_low": "95%信頼区間の下限", "ci_high": "上限", "fallback_rate": "候補の戻り率",
      "candidate_nps": "候補の秒間局面数", "baseline_nps": "基準の秒間局面数"}} */
struct PairedResult {
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t losses = 0;
    std::vector<double> pair_diffs;
    double mean_diff = 0.0;
    double ci_low = 0.0;
    double ci_high = 0.0;
    double fallback_rate = 0.0;
    double candidate_nps = 0.0;
    double baseline_nps = 0.0;
};

/* {"責務": {"normal_quantile": "両側確率alphaの正規分布の臨界値"}, "処理": ["erfcを二分探索する"],
    "引数": {"alpha": "0より大きく1未満"}, "戻り値": {"z": "臨界値"}} */
[[nodiscard]] double normal_quantile(double alpha);

/* {"責務": {"summarize_pairs": "平均と信頼区間を計算する"}, "処理": ["標本標準偏差と正規近似。2組未満は区間を[-0.5,0.5]にする"],
    "引数": {"result": "pair_diffsを持つ結果", "z": "臨界値"}, "戻り値": [], "副作用": {"result": "平均と区間を設定する"}} */
void summarize_pairs(PairedResult& result, double z);

/* {"責務": {"paired_match": "各開始局面を先後を替えて2局指す"},
    "処理": ["同じ予算・評価器で指す", "詰み・合法手なし・千日手で終局し、手数上限は引き分け", "平均と区間を計算する"],
    "引数": {"candidate": "候補", "baseline": "基準", "openings": "開始局面", "evaluator": "評価器", "budget": "両者の予算",
      "max_plies": "手数上限", "z": "臨界値"},
    "戻り値": {"result": "集計"}} */
[[nodiscard]] PairedResult paired_match(const tree_strategy::TreeSearchStrategy& candidate,
                                        const tree_strategy::TreeSearchStrategy& baseline,
                                        std::span<const shogi::Position> openings, const Evaluator& evaluator,
                                        const Budget& budget, unsigned max_plies, double z = 1.96);

/* {"責務": {"HoldoutLedger": "最終holdoutの反復利用を防ぐ"}, "フィールド": {"used_": "使った(holdout識別, 式ハッシュ)", "max_uses_": "1組のholdoutを使える式の数"}} */
class HoldoutLedger {
  public:
    /* {"責務": {"HoldoutLedger": "使用上限を指定する"}, "処理": [], "引数": {"max_uses": "1以上"}, "戻り値": []} */
    explicit HoldoutLedger(std::size_t max_uses);
    /* {"責務": {"claim": "holdoutの利用を1回登録する"}, "処理": ["同じ式の再利用と上限超過を拒否する"],
        "引数": {"holdout_id": "holdoutの識別", "hash": "式"}, "戻り値": {"z": "比較回数を上限で補正した臨界値（Bonferroni）"},
        "エラー": {"std::logic_error": "利用済みまたは上限超過"}} */
    double claim(const std::string& holdout_id, std::uint64_t hash);
    /* {"責務": {"serialize": "保存する"}, "処理": [], "引数": {}, "戻り値": {"text": "文書"}} */
    [[nodiscard]] std::string serialize() const;
    /* {"責務": {"deserialize": "読み込む"}, "処理": [], "引数": {"text": "文書"}, "戻り値": {"ledger": "台帳"},
        "エラー": {"std::invalid_argument": "形式不一致"}} */
    [[nodiscard]] static HoldoutLedger deserialize(std::string_view text);

  private:
    std::size_t max_uses_;
    std::set<std::pair<std::string, std::uint64_t>> used_;
};

/* {"責務": {"holdout_id": "局面の集合の識別"}, "処理": ["局面の識別を整列してFNV-1aにする"],
    "引数": {"positions": "局面"}, "戻り値": {"id": "識別"}} */
[[nodiscard]] std::string holdout_id(std::span<const shogi::Position> positions);

/* {"責務": {"PromotionThresholds": "評価前に固定する昇格条件"},
    "フィールド": {"min_games": "最少対局数（仮の値 #433）", "min_improvement": "信頼区間の下限が超えるべき得点率の改善幅（仮の値 #433）",
      "max_fallback_rate": "戻り率の上限（仮の値 #433）", "min_speed_ratio": "基準に対する秒間局面数の下限（仮の値 #433）"}} */
struct PromotionThresholds {
    std::uint64_t min_games = 40;    // 仮の値 #433
    double min_improvement = 0.0;    // 仮の値 #433
    double max_fallback_rate = 0.01; // 仮の値 #433
    double min_speed_ratio = 0.5;    // 仮の値 #433
};

/* {"責務": {"ChampionStore": "固定するChampionと昇格履歴。先頭は基準PUCT"},
    "フィールド": {"history_": "昇格順の(式, 根拠参照)。末尾が現Champion"}} */
class ChampionStore {
  public:
    /* {"責務": {"ChampionStore": "基準PUCTを初代にする"}, "処理": [], "引数": {}, "戻り値": []} */
    ChampionStore();
    /* {"責務": {"current": "現Champion"}, "処理": [], "引数": {}, "戻り値": {"spec": "探索式"}} */
    [[nodiscard]] FormulaSpec current() const;
    /* {"責務": {"size": "履歴の数"}, "処理": [], "引数": {}, "戻り値": {"size": "1以上"}} */
    [[nodiscard]] std::size_t size() const noexcept;
    /* {"責務": {"promote": "独立対局が条件を満たす時だけ昇格する"},
        "処理": ["対局数・信頼区間・速度を確かめる", "champion_gateで得点率と戻り率を判定する", "未達なら現Championを保つ"],
        "引数": {"candidate": "候補", "result": "holdoutでの現Champion相手の結果", "thresholds": "条件", "evidence": "根拠の参照"},
        "戻り値": {"promoted": "昇格したらtrue"}, "エラー": {"std::invalid_argument": "根拠が空または区切り文字を含む"}} */
    bool promote(const FormulaSpec& candidate, const PairedResult& result, const PromotionThresholds& thresholds,
                 const std::string& evidence);
    /* {"責務": {"rollback": "1つ前のChampionに戻す"}, "処理": [], "引数": {}, "戻り値": {"rolled_back": "初代ならfalse"}} */
    bool rollback();
    /* {"責務": {"serialize": "保存する"}, "処理": [], "引数": {}, "戻り値": {"text": "文書"}} */
    [[nodiscard]] std::string serialize() const;
    /* {"責務": {"deserialize": "読み込んで式を再検証する"}, "処理": [], "引数": {"text": "文書"}, "戻り値": {"store": "履歴"},
        "エラー": {"std::invalid_argument": "形式不一致や不正な式"}} */
    [[nodiscard]] static ChampionStore deserialize(std::string_view text);

  private:
    std::vector<std::pair<std::string, std::string>> history_;
};

/* {"責務": {"AblationConfig": "比較の固定条件"},
    "フィールド": {"budgets": "予算（同一playout数や同一実時間）", "capture_weights": "評価器のprior重み",
      "openings": "開始局面", "positions": "診断局面", "max_plies": "手数上限", "seed": "ランダム構造の式のseed"}} */
struct AblationConfig {
    std::vector<Budget> budgets;
    std::vector<double> capture_weights;
    std::vector<shogi::Position> openings;
    std::vector<shogi::Position> positions;
    unsigned max_plies = 128;
    std::uint64_t seed = 1;
};

/* {"責務": {"run_ablation": "UCT・PUCT・定数だけ調整したPUCT・ランダム構造・候補を基準PUCTと比べる報告を作る"},
    "処理": ["予算×評価器×方式で診断と先後交換対局を行う", "条件と結果をJSONにする。時間に依存する値はtimingに分ける"],
    "引数": {"candidate": "候補", "config": "固定条件"}, "戻り値": {"json": "報告"},
    "エラー": {"std::invalid_argument": "条件が空"}} */
[[nodiscard]] std::string run_ablation(const FormulaSpec& candidate, const AblationConfig& config);

/* {"責務": {"ExportBundle": "他AIへ渡す独立Technique。強制採用はしない"},
    "フィールド": {"files": "ファイル名と内容の組"}} */
struct ExportBundle {
    std::vector<std::pair<std::string, std::string>> files;
};

/* {"責務": {"export_formula": "式・出典・ライセンス・権限宣言をまとめる"},
    "処理": ["formula.txtに正規形を書く", "provenance.tsvにライセンス・出典・系譜・版を書く", "manifest_permissions.jsonは権限なしで作る"],
    "引数": {"record": "式の記録", "license": "ライセンス", "source": "出典"}, "戻り値": {"bundle": "ファイル群"},
    "エラー": {"std::invalid_argument": "ライセンスや出典が空、または区切り文字を含む"}} */
[[nodiscard]] ExportBundle export_formula(const FormulaRecord& record, const std::string& license,
                                          const std::string& source);

/* {"責務": {"import_formula": "exportした式を未検証として読む"}, "処理": ["式の再検証とハッシュ照合を行う"],
    "引数": {"bundle": "ファイル群"}, "戻り値": {"candidate": "受入側で独立ablationが必要な候補"},
    "エラー": {"std::invalid_argument": "欠落・改変"}} */
[[nodiscard]] Candidate import_formula(const ExportBundle& bundle);

} // namespace kadoka::formula_search
