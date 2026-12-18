#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "世代の状態（候補、昇格、却下、rollback 済み）を表す",
  "値": {
    "Candidate": "学習・評価の途中で、まだ昇格していない",
    "Promoted": "昇格済みで、公式の現行世代の候補",
    "Rejected": "昇格ゲートで却下された。研究用の成果物として残す",
    "RolledBack": "昇格後に回帰が見つかり、戻された"
  }
}
*/
enum class GenerationStatus { Candidate, Promoted, Rejected, RolledBack };

/*
{
  "責務": "1世代の記録（Student、教師、データ、学習設定、親、評価結果）を保持する",
  "フィールド": {
    "id": "世代番号（1から連番）",
    "parent_id": "親世代の番号。初代は空",
    "student_checkpoint_sha": "Student の指紋",
    "teacher_set_version": "教師の集合の版（世代内で固定）",
    "dataset_snapshot_id": "データの版",
    "training_config_hash": "学習設定の指紋",
    "search_nodes": "評価時の探索ノード数（同一計算量の比較に使う）",
    "target_source": "教師の出所の要約",
    "status": "状態",
    "decision_reason": "昇格または却下の理由（失敗したステップを列挙する）",
    "elo": "リーグの Elo（記録用。未計測は 0）"
  }
}
*/
struct GenerationRecord {
    std::uint32_t id = 0;
    std::optional<std::uint32_t> parent_id;
    std::string student_checkpoint_sha;
    std::string teacher_set_version;
    std::string dataset_snapshot_id;
    std::string training_config_hash;
    std::uint64_t search_nodes = 0;
    std::string target_source;
    GenerationStatus status = GenerationStatus::Candidate;
    std::string decision_reason;
    double elo = 0.0;
};

/*
{
  "責務": "昇格ゲートの評価指標を保持する。測定できなかった指標は空にし、通過扱いにしない",
  "フィールド": {
    "heldout_policy_kl": "held-out の方策 KL（小さいほど良い）",
    "tactical_score": "戦術ベンチマークの正答率（0から1）",
    "old_generation_win_rate": "旧世代との直接対局の勝率（0から1）",
    "league_rating_delta": "AI Pool リーグでの Rating の増分",
    "held_out_opponent_win_rate": "held-out の相手に対する勝率（0から1）",
    "time_control_min_win_rate": "複数の持ち時間のうち最も悪い勝率（0から1）"
  }
}
*/
struct PromotionMetrics {
    std::optional<double> heldout_policy_kl;
    std::optional<double> tactical_score;
    std::optional<double> old_generation_win_rate;
    std::optional<double> league_rating_delta;
    std::optional<double> held_out_opponent_win_rate;
    std::optional<double> time_control_min_win_rate;
};

/*
{
  "責務": "昇格ゲートの閾値を保持する。値はすべて仮の値（Issue #313）で、実測後に見直す",
  "フィールド": {
    "max_heldout_kl": "held-out KL の上限（仮の値 #313）",
    "min_tactical": "戦術ベンチマークの下限（仮の値 #313）",
    "min_old_win_rate": "旧世代に対する勝率の下限（仮の値 #313）",
    "min_rating_delta": "Rating 増分の下限（仮の値 #313。0 は退行を許さないことを意味する）",
    "min_held_out_opponent_win_rate": "held-out 相手への勝率の下限（仮の値 #313）",
    "min_time_control_win_rate": "持ち時間ごとの最悪勝率の下限（仮の値 #313）"
  }
}
*/
struct PromotionThresholds {
    double max_heldout_kl = 1.0;
    double min_tactical = 0.5;
    double min_old_win_rate = 0.55;
    double min_rating_delta = 0.0;
    double min_held_out_opponent_win_rate = 0.5;
    double min_time_control_win_rate = 0.5;
};

/*
{
  "責務": "昇格の判定結果（昇格可否と失敗したステップ）を保持する",
  "フィールド": {
    "promote": "全ステップを通過したら真",
    "failed_steps": "失敗または未測定のステップ名（例: old_generation・missing:tactical_score）"
  }
}
*/
struct PromotionDecision {
    bool promote = false;
    std::vector<std::string> failed_steps;
};

/*
{
  "責務": "Issue #313 の6段階（held-out、戦術、旧世代直接対局、リーグ、held-out相手、持ち時間）をすべて通ったときだけ昇格させる",
  "処理": [
    "1: 6つの指標を順に見る。未測定の指標は失敗として記録する",
    "2: 閾値を満たさない指標を失敗として記録する",
    "3: 失敗が1つも無ければ昇格とする"
  ],
  "引数": {"metrics": "評価指標", "thresholds": "閾値"},
  "戻り値": "昇格の判定"
}
*/
PromotionDecision decide_promotion(const PromotionMetrics& metrics, const PromotionThresholds& thresholds);

/*
{
  "責務": "世代を順に記録し、昇格・却下・rollback と、現行世代の指定を管理する。失敗した世代も残す",
  "処理": [
    "1: 候補は親を指定して追加し、番号を連番で振る",
    "2: 昇格判定の結果で状態を更新し、昇格なら現行に指定する",
    "3: rollback は現行を戻し、昇格済みの祖先を現行にする",
    "4: テキストへ保存・復元し、再開できるようにする"
  ],
  "フィールド": {
    "records_": "世代の記録（番号順）",
    "active_": "現行の世代番号（無ければ空）"
  }
}
*/
class GenerationStore {
  public:
    // {
    //   "責務": "候補世代を追加し、番号を振って返す",
    //   "処理": ["1: 親が無いか既存か確認する", "2: 次の番号を振って追加する"],
    //   "引数": {"draft": "記録の下書き（id は無視される）"},
    //   "戻り値": "振られた番号。親が存在しない場合は 0"
    // }
    std::uint32_t add_candidate(GenerationRecord draft);

    // {
    //   "責務": "判定結果を世代へ反映し、昇格なら現行に指定する",
    //   "処理": ["1: 世代が存在するか見る", "2: 昇格なら Promoted にして現行に指定する", "3: 不合格なら Rejected にし理由を残す"],
    //   "引数": {"id": "世代番号", "decision": "昇格判定"},
    //   "戻り値": "反映できたら真"
    // }
    bool apply_decision(std::uint32_t id, const PromotionDecision& decision);

    // {
    //   "責務": "現行世代を rollback し、昇格済みの祖先を現行にする",
    //   "処理": ["1: 現行を RolledBack にして理由を残す", "2: 親をたどり、最初の Promoted を現行にする", "3: 無ければ現行を空にする"],
    //   "引数": {"reason": "rollback の理由"},
    //   "戻り値": "rollback できたら真"
    // }
    bool rollback(const std::string& reason);

    // {
    //   "責務": "現行世代の番号を返す",
    //   "戻り値": "現行の番号。無ければ空"
    // }
    std::optional<std::uint32_t> active() const {
        return active_;
    }

    // {
    //   "責務": "全世代の記録を返す（番号順）",
    //   "戻り値": "記録の列"
    // }
    const std::vector<GenerationRecord>& records() const {
        return records_;
    }

    // {
    //   "責務": "公式 AI の世代 manifest を JSON 風テキストで返す",
    //   "処理": ["1: 種別と現行番号を書く", "2: 各世代の記録を書く"],
    //   "戻り値": "JSON 文字列"
    // }
    std::string manifest_json() const;

    // {
    //   "責務": "全世代と現行番号をタブ区切りテキストへ保存する（再開用）",
    //   "処理": ["1: 現行番号の行を書く", "2: 各世代を1行ずつ、フィールドを escape して書く"],
    //   "引数": {"path": "保存先", "error": "失敗理由の出力先"},
    //   "戻り値": "成功なら真"
    // }
    bool save(const std::string& path, std::string* error) const;

    // {
    //   "責務": "save で書いた内容を読み込んで復元する",
    //   "処理": ["1: 現行番号を読む", "2: 世代の行を読み、フィールドを unescape する"],
    //   "引数": {"path": "読み込むパス", "out": "復元先", "error": "失敗理由の出力先"},
    //   "戻り値": "成功なら真"
    // }
    static bool load(const std::string& path, GenerationStore& out, std::string* error);

  private:
    std::vector<GenerationRecord> records_;
    std::optional<std::uint32_t> active_;
};

/*
{
  "責務": "リーグの停滞（Elo の伸び悩み、教師との KL の縮小停止、不一致と多様性の低下）を検出し、対策を提案する",
  "フィールド": {
    "window": "比較する世代数（仮の値 #313）",
    "min_elo_gain": "window 内の Elo の最低増分（仮の値 #313）",
    "min_kl_drop": "window 内の KL の最低減少量（仮の値 #313）",
    "min_disagreement": "教師の不一致の最低値（仮の値 #313）",
    "min_diversity": "多様性の最低値（仮の値 #313）"
  }
}
*/
struct PlateauConfig {
    std::size_t window = 3;
    double min_elo_gain = 10.0;
    double min_kl_drop = 0.01;
    double min_disagreement = 0.05;
    double min_diversity = 0.2;
};

/*
{
  "責務": "世代ごとの観測値（Elo、教師との KL、不一致、多様性）を保持する",
  "フィールド": {
    "elo": "Elo",
    "kl_to_teacher": "Student と改善後 target の KL",
    "teacher_disagreement": "教師の不一致度",
    "diversity": "多様性（0から1）"
  }
}
*/
struct GenerationSignals {
    double elo = 0.0;
    double kl_to_teacher = 0.0;
    double teacher_disagreement = 0.0;
    double diversity = 0.0;
};

/*
{
  "責務": "停滞の判定結果（停滞、自己模倣ループ、理由、推奨対策）を保持する",
  "フィールド": {
    "plateau": "Elo が伸び悩んでいれば真",
    "self_imitation_loop": "KL は縮まらないのに不一致か多様性が落ちていれば真",
    "triggered": "発動した判定の名前",
    "actions": "推奨する対策（Issue #313 の一覧）"
  }
}
*/
struct PlateauReport {
    bool plateau = false;
    bool self_imitation_loop = false;
    std::vector<std::string> triggered;
    std::vector<std::string> actions;
};

/*
{
  "責務": "直近 window 世代の推移から、停滞と自己模倣ループを判定する",
  "処理": [
    "1: 履歴が window+1 件に満たなければ判定しない",
    "2: Elo の増分が閾値未満なら停滞とする",
    "3: KL の減少が閾値未満で、不一致か多様性が閾値を割れば自己模倣ループとする",
    "4: 発動した判定に応じて対策を推奨する"
  ],
  "引数": {"history": "世代ごとの観測（古い順）", "config": "閾値"},
  "戻り値": "停滞の判定"
}
*/
PlateauReport detect_plateau(const std::vector<GenerationSignals>& history, const PlateauConfig& config);

/*
{
  "責務": "同一計算量の対局結果から、Student 探索が基準を超えたかを判定する設定を保持する",
  "フィールド": {
    "student_nodes": "Student 探索のノード予算",
    "baseline_nodes": "比較相手（基準探索）のノード予算。student_nodes と一致が必須",
    "min_games": "必要な対局数（仮の値 #313）",
    "min_win_rate": "必要な勝率（仮の値 #313）"
  }
}
*/
struct SameComputeConfig {
    std::uint64_t student_nodes = 0;
    std::uint64_t baseline_nodes = 0;
    std::size_t min_games = 100;
    double min_win_rate = 0.55;
};

/*
{
  "責務": "同一計算量の対局結果の判定（有効か、勝率、合否）を保持する",
  "フィールド": {
    "valid": "計算量が一致し、対局数が足りていれば真",
    "passes": "勝率が閾値以上なら真（valid が偽なら偽）",
    "win_rate": "勝率（勝ち1、分け0.5、負け0）",
    "games": "対局数",
    "reason": "無効・不合格の理由"
  }
}
*/
struct SameComputeResult {
    bool valid = false;
    bool passes = false;
    double win_rate = 0.0;
    std::size_t games = 0;
    std::string reason;
};

/*
{
  "責務": "Student 探索と基準探索の同一計算量の対局結果を集計し、合否を返す。計算量が違えば無効にする",
  "処理": ["1: ノード予算が一致するか見る", "2: 対局数が足りるか見る", "3: 勝率を求め閾値と比べる"],
  "引数": {"config": "計算量と閾値", "outcomes": "各対局の結果（勝ち1、分け0.5、負け0）"},
  "戻り値": "判定結果"
}
*/
SameComputeResult evaluate_same_compute(const SameComputeConfig& config, const std::vector<double>& outcomes);

} // namespace kadoka::expert_iteration
