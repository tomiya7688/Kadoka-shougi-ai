#pragma once

/*
{
  "責務": {
    "expert_iteration": "だから僕は将棋をやめた（#313）の Expert Iteration を、標準ライブラリのみの純粋関数と小さな状態機械として提供する。Expert の改善分布から soft policy target を作り、Quality Gate・Teacher Router・Active サンプリングで教師を選別し、線形 Policy/Value Student を蒸留し、世代を昇格または rollback し、停滞を検出する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手の取得（Core adapter）と実対局の実行は含まない。呼び出し側が Position と評価関数を渡す",
    "学習するのは Student の重みだけである。閾値・重みの数値は自動では変えず、QualityThresholds を手動で書き換える入口（parse_thresholds）だけを持つ",
    "数値の既定値は仮であり、各定義に #313 を書く。実測後に exit_thresholds_v1.txt を手動で更新する"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": { "QualityThresholds": "Quality Gate・昇格判定・停滞検出の閾値を保持する。既定値は仮（#313）で、実測後に手動で書き換える" },
  "フィールド": {
    "shallow_nodes": "この節点数未満の教師結果を浅いとみなす（#313 仮）",
    "shallow_weight": "浅い教師結果に掛ける重み係数（#313 仮）",
    "min_weight": "この重み未満の target は採用しない（#313 仮）",
    "promote_win_rate": "旧世代に対する勝率がこの値以上で昇格候補になる（#313 仮）",
    "min_held_out_win_rate": "held-out 相手に対する勝率の下限（#313 仮）",
    "max_regression_rate": "既知の能力テストで後退した割合の上限（#313 仮）",
    "plateau_window": "停滞判定に使う直近世代数（#313 仮）",
    "plateau_elo_window": "直近 plateau_window 世代の Rating の幅がこの値未満なら停滞（#313 仮）",
    "plateau_kl_ratio": "KL が初期の何割以下に縮んだら模倣の縮小とみなすか（#313 仮）"
  }
}
*/
struct QualityThresholds {
    std::uint64_t shallow_nodes = 1000; // #313 仮
    double shallow_weight = 0.25;       // #313 仮
    double min_weight = 0.05;           // #313 仮
    double promote_win_rate = 0.55;     // #313 仮
    double min_held_out_win_rate = 0.5; // #313 仮
    double max_regression_rate = 0.05;  // #313 仮
    std::size_t plateau_window = 5;     // #313 仮
    double plateau_elo_window = 10.0;   // #313 仮
    double plateau_kl_ratio = 0.5;      // #313 仮
};

/*
{
  "責務": { "parse_thresholds": "key=value 形式の閾値テキストを読み、QualityThresholds を返す。手動更新の入口である" },
  "処理": [
    "1: 行ごとに ';' 以降を除き、前後の空白を削除する。'#' で始まる行と空行は読み飛ばす",
    "2: '=' が無い行、未知のキー、数値として読めない値はエラーにする",
    "3: 書かれていないキーは既定値のままにする"
  ],
  "引数": { "text": "閾値テキスト" },
  "戻り値": "読み込んだ QualityThresholds。形式が不正なら std::invalid_argument を投げる"
}
*/
QualityThresholds parse_thresholds(std::string_view text);

/*
{
  "責務": { "TeacherProvenance": "教師の出自（教師 id・設定・版・探索量・時間・費用）を保持する" }
}
*/
struct TeacherProvenance {
    std::string teacher_id;
    std::string config_id;
    std::uint64_t version = 0;
    std::uint64_t nodes = 0;
    double time_ms = 0.0;
    double cost = 1.0;
};

/*
{
  "責務": { "CandidateVisit": "Expert が探索した候補手1つ分の訪問数と価値を保持する" }
}
*/
struct CandidateVisit {
    std::string move;
    double visits = 0.0;
    double q = 0.0;
};

/*
{
  "責務": { "ImprovedTarget": "1局面分の改善 target（候補、soft policy、価値、確信度、不一致、forced 情報、教師の出自）を保持する。教師の結果は truth ではなく target として扱う" },
  "フィールド": {
    "soft_policy": "candidates と同じ順序の確率分布（合計1）。最終着手だけを教師にしない",
    "confidence": "教師自身の確信度（0 から 1）",
    "disagreement": "複数教師の不一致（0 から 1）",
    "forced_move": "強制結果（唯一の正解など）があれば、その手",
    "cluster": "既知の失敗クラスタの id（無ければ空）"
  }
}
*/
struct ImprovedTarget {
    std::vector<CandidateVisit> candidates;
    std::vector<double> soft_policy;
    double value = 0.0;
    double confidence = 0.0;
    double disagreement = 0.0;
    std::optional<std::string> forced_move;
    std::string cluster;
    TeacherProvenance provenance;
};

/*
{
  "責務": { "make_soft_policy": "候補の訪問数を温度付きで正規化し、soft policy target を作る" },
  "処理": [
    "1: 訪問数が負、または全候補の合計が0なら例外を投げる",
    "2: 各訪問数を temperature 乗し、合計で割る",
    "3: 候補の順序を保つ"
  ],
  "引数": {
    "visits": "候補ごとの訪問数",
    "temperature": "温度。1 で訪問数の比、小さいほど鋭い分布になる（既定 1.0、#313 仮）"
  },
  "戻り値": "合計1の分布。空の入力には空を返す"
}
*/
std::vector<double> make_soft_policy(const std::vector<double>& visits, double temperature = 1.0);

/*
{
  "責務": { "QualityGateResult": "Quality Gate の判定結果（採否、重み、再照会の要否、理由）を保持する" }
}
*/
struct QualityGateResult {
    bool accepted = false;
    double weight = 0.0;
    bool requery_other_teacher = false;
    double recorded_disagreement = 0.0;
    std::string reason;
};

/*
{
  "責務": { "evaluate_quality": "教師の target を採否と重みに分ける。教師は truth ではなく、浅い結果は低重み、forced 結果と矛盾する target は reject、既知の失敗クラスタは別教師へ再照会する" },
  "処理": [
    "1: 候補が空、または soft_policy の長さが候補数と違う、または合計が1から外れるなら reject する",
    "2: forced_move があり、最多訪問の候補がそれと違うなら、forced 結果との矛盾として reject する",
    "3: 重み = calibration（0 から 1 に丸める）× confidence、浅い探索（nodes < shallow_nodes）なら shallow_weight を掛ける",
    "4: 重みが min_weight 未満なら reject する",
    "5: cluster が known_failure_clusters にあれば requery_other_teacher を立てる",
    "6: disagreement をそのまま記録する"
  ],
  "引数": {
    "target": "判定する改善 target",
    "calibration": "この教師の過去の正答率（0 から 1）",
    "thresholds": "閾値",
    "known_failure_clusters": "既知の失敗クラスタの集合"
  },
  "戻り値": "QualityGateResult。reject でも理由と記録値を返す"
}
*/
QualityGateResult evaluate_quality(const ImprovedTarget& target, double calibration,
                                   const QualityThresholds& thresholds,
                                   const std::set<std::string>& known_failure_clusters);

/*
{
  "責務": { "TeacherProfile": "Teacher Router が選ぶ教師の特徴（過去の正答率、費用、遅延、適用可否）を保持する" }
}
*/
struct TeacherProfile {
    std::string teacher_id;
    double historical_accuracy = 0.5;
    double cost = 1.0;
    double latency_ms = 0.0;
    bool applicable = true;
};

/*
{
  "責務": { "RouteSignals": "1局面について Teacher Router が見る信号（Student の確信度、不一致、複雑さ、戦術性、期待情報量）を保持する" }
}
*/
struct RouteSignals {
    double student_confidence = 0.5;
    double disagreement = 0.0;
    double complexity = 0.0;
    bool tactical = false;
    double expected_info_gain = 1.0;
};

/*
{
  "責務": { "route_teacher": "局面の信号と教師の特徴から、費用あたりの期待教師利得が最大の教師を選ぶ（固定式。学習するルーターは後続）" },
  "処理": [
    "1: need = 0.5×(1−確信度) + 0.5×不一致、戦術的なら 0.25 を足し、0 から 1 に丸める",
    "2: 適用可能で cost が budget 以下の教師について、score = need × 正答率 × 期待情報量 ÷ max(cost, 1e-9) を計算する",
    "3: score が最大の教師を選ぶ。同点なら先に並んだ教師を選ぶ"
  ],
  "引数": {
    "teachers": "候補の教師",
    "signals": "局面の信号",
    "budget": "この局面で使える費用の上限"
  },
  "戻り値": "選んだ教師の添字。該当が無ければ std::nullopt"
}
*/
std::optional<std::size_t> route_teacher(const std::vector<TeacherProfile>& teachers, const RouteSignals& signals,
                                         double budget);

/*
{
  "責務": { "SampleSignals": "Active Expert Iteration で局面の優先度を決める信号を保持する" }
}
*/
struct SampleSignals {
    std::string position_id;
    double student_confidence = 0.5;
    double disagreement = 0.0;
    double regret = 0.0;
    bool unseen = false;
    bool league_repeated_loss = false;
};

/*
{
  "責務": { "select_active_positions": "学習の効果が大きそうな局面を優先度の高い順に budget 件選ぶ（再解析の計算を集中させる）" },
  "処理": [
    "1: 優先度 = (1−確信度) + 不一致 + 後悔 + 未見なら 0.5 + リーグで繰り返す敗因なら 0.5",
    "2: 優先度の降順に並べる。同点は入力順を保つ（安定ソート）",
    "3: 先頭 budget 件の添字を返す"
  ],
  "引数": {
    "signals": "局面ごとの信号",
    "budget": "選ぶ件数"
  },
  "戻り値": "選んだ局面の添字（優先度の高い順）"
}
*/
std::vector<std::size_t> select_active_positions(const std::vector<SampleSignals>& signals, std::size_t budget);

/*
{
  "責務": { "StudentExample": "Student 1局面分の学習例（候補ごとの特徴、soft target、価値の目標、重み）を保持する" }
}
*/
struct StudentExample {
    std::vector<std::vector<double>> candidate_features;
    std::vector<double> state_features;
    std::vector<double> soft_policy;
    double value_target = 0.0;
    double weight = 1.0;
};

/*
{
  "責務": { "LinearPolicyValueStudent": "候補ごとの線形スコアから方策を、局面の線形関数から価値を出す高速 Student。soft target への交差エントロピーと価値の二乗誤差で学習する" },
  "フィールド": {
    "policy_weights": "候補特徴量の重み",
    "value_weights": "局面特徴量の重み"
  },
  "補足": ["学習前後で同じ探索時間の勝率を比べるのは、呼び出し側の same-compute benchmark の役目である"]
}
*/
class LinearPolicyValueStudent {
  public:
    LinearPolicyValueStudent(std::size_t candidate_dim, std::size_t state_dim);

    /*
    {
      "責務": { "policy": "候補ごとの特徴量から soft-max の方策を返す" },
      "引数": { "candidate_features": "候補ごとの特徴量。各行の長さは candidate_dim と同じ" },
      "戻り値": "候補の順序と同じ確率分布"
    }
    */
    std::vector<double> policy(const std::vector<std::vector<double>>& candidate_features) const;

    /*
    {
      "責務": { "value": "局面特徴量から価値（tanh で -1 から 1 に丸める）を返す" },
      "引数": { "state_features": "局面特徴量。長さは state_dim と同じ" },
      "戻り値": "価値"
    }
    */
    double value(const std::vector<double>& state_features) const;

    /*
    {
      "責務": { "train_epoch": "例を順に1回ずつ確率的勾配降下で学習し、重み付き平均損失を返す" },
      "処理": [
        "1: 各例について方策と価値を計算する",
        "2: 方策の勾配は (p − soft target) × 重み、価値の勾配は (v − 目標) × 重み で重みを更新する",
        "3: 例の損失（交差エントロピー + 価値の二乗誤差）の重み付き平均を返す"
      ],
      "引数": {
        "examples": "学習例。soft_policy の長さは候補数と同じでなければならない",
        "learning_rate": "学習率（既定 0.05、#313 仮）"
      },
      "戻り値": "平均損失。例が空なら 0"
    }
    */
    double train_epoch(const std::vector<StudentExample>& examples, double learning_rate = 0.05);

    /*
    {
      "責務": { "weights": "重みを ' ' 区切りの文字列にして返す（checkpoint 用）" },
      "戻り値": "policy の重みと value の重み。区切りは '|'"
    }
    */
    std::string weights_text() const;

    /*
    {
      "責務": { "load_weights": "weights_text の形式から重みを復元する" },
      "引数": { "text": "weights_text が返した文字列" },
      "戻り値": "なし。次元が違う、または数値として読めない場合は std::invalid_argument を投げる"
    }
    */
    void load_weights(std::string_view text);

    std::size_t candidate_dim() const {
        return candidate_dim_;
    }
    std::size_t state_dim() const {
        return state_dim_;
    }

  private:
    std::size_t candidate_dim_;
    std::size_t state_dim_;
    std::vector<double> policy_weights_;
    std::vector<double> value_weights_;
};

/*
{
  "責務": { "EvaluationSummary": "1世代を評価した結果（旧世代との勝率、held-out 勝率、後退率、League Rating）を保持する" },
  "補足": ["勝率は same-compute benchmark（同じ探索量の対局）で求めた値を入れる"]
}
*/
struct EvaluationSummary {
    double win_rate_vs_parent = 0.0;
    double held_out_win_rate = 0.0;
    double regression_rate = 0.0;
    double league_rating = 0.0;
};

/*
{
  "責務": { "same_compute_win_rate": "同じ探索量の対局の成績から勝率を求める（引き分けは0.5勝として数える）" },
  "処理": [
    "1: 合計が0なら例外を投げる",
    "2: (勝ち + 0.5 × 引き分け) ÷ 合計 を返す"
  ],
  "引数": { "wins": "勝ち数", "draws": "引き分け数", "losses": "負け数" },
  "戻り値": "0 から 1 の勝率"
}
*/
double same_compute_win_rate(std::size_t wins, std::size_t draws, std::size_t losses);

/*
{
  "責務": { "compute_per_elo": "教師の探索時間を、Rating の上がり幅で割った重要指標を返す" },
  "引数": { "teacher_compute_ms": "教師の総計算時間", "elo_gain": "Rating の上がり幅" },
  "戻り値": "1 Elo あたりの計算時間。上がり幅が0以下なら std::nullopt"
}
*/
std::optional<double> compute_per_elo(double teacher_compute_ms, double elo_gain);

/*
{
  "責務": { "PromotionDecision": "昇格判定の結果（昇格か rollback か、理由）を保持する" }
}
*/
struct PromotionDecision {
    bool promoted = false;
    std::string reason;
};

/*
{
  "責務": { "decide_promotion": "新世代を昇格させるかを、評価結果と閾値から決める。弱ければ rollback する" },
  "処理": [
    "1: 旧世代に対する勝率が promote_win_rate 未満なら rollback する",
    "2: held-out 勝率が min_held_out_win_rate 未満なら rollback する",
    "3: 後退率が max_regression_rate を超えたら rollback する",
    "4: 全て満たせば昇格する。新世代が旧世代より強いとは想定しない"
  ],
  "引数": { "summary": "評価結果", "thresholds": "閾値" },
  "戻り値": "昇格の可否と理由"
}
*/
PromotionDecision decide_promotion(const EvaluationSummary& summary, const QualityThresholds& thresholds);

/*
{
  "責務": { "GenerationStatus": "世代の状態（候補、昇格、棄却、rollback 済み）を表す" }
}
*/
enum class GenerationStatus {
    Candidate,
    Promoted,
    RolledBack,
};

/*
{
  "責務": { "GenerationRecord": "世代の記録（世代 id、親、checkpoint、教師の版、データの版、設定、評価、状態、理由）を保持する。失敗世代も研究 artifact として残す" }
}
*/
struct GenerationRecord {
    std::uint64_t id = 0;
    std::optional<std::uint64_t> parent;
    std::string student_checkpoint;
    std::string teacher_set_version;
    std::string dataset_snapshot;
    std::string training_config;
    EvaluationSummary evaluation;
    GenerationStatus status = GenerationStatus::Candidate;
    std::string reason;
};

/*
{
  "責務": { "GenerationStore": "世代の一覧と現行の公式世代を管理する。昇格・rollback・保存・復元を行う" }
}
*/
class GenerationStore {
  public:
    /*
    {
      "責務": { "add_candidate": "親世代を指定して候補世代を追加し、新しい id を返す" },
      "引数": { "record": "id 以外の記録。parent は現行の公式世代（無ければ先頭）を使う" },
      "戻り値": "割り当てた世代 id"
    }
    */
    std::uint64_t add_candidate(GenerationRecord record);

    /*
    {
      "責務": { "apply_decision": "候補世代の評価を記録し、閾値で昇格または rollback を決める" },
      "処理": [
        "1: id が無い、または候補でなければ例外を投げる",
        "2: decide_promotion で判定し、昇格なら現行を差し替える。rollback なら現行は変えず、状態と理由を残す"
      ],
      "引数": {
        "id": "候補世代の id",
        "evaluation": "評価結果",
        "thresholds": "閾値"
      },
      "戻り値": "判定結果"
    }
    */
    PromotionDecision apply_decision(std::uint64_t id, const EvaluationSummary& evaluation,
                                     const QualityThresholds& thresholds);

    /*
    {
      "責務": { "current": "現行の公式世代 id を返す" },
      "戻り値": "現行の id。昇格が無ければ std::nullopt"
    }
    */
    std::optional<std::uint64_t> current() const {
        return current_;
    }

    /*
    {
      "責務": { "records": "全世代の記録を返す" },
      "戻り値": "id 順の記録"
    }
    */
    const std::vector<GenerationRecord>& records() const {
        return records_;
    }

    /*
    {
      "責務": { "serialize": "世代一覧と現行 id をタブ区切りのテキストにする（checkpoint 用）" },
      "補足": ["文字列フィールドにタブと改行を含めてはならない。含む場合は例外を投げる"],
      "戻り値": "テキスト"
    }
    */
    std::string serialize() const;

    /*
    {
      "責務": { "parse": "serialize が出したテキストから世代一覧を復元する（resume 用）" },
      "引数": { "text": "serialize の出力" },
      "戻り値": "復元した store。形式が不正なら std::invalid_argument を投げる"
    }
    */
    static GenerationStore parse(std::string_view text);

  private:
    std::vector<GenerationRecord> records_;
    std::optional<std::uint64_t> current_;
};

/*
{
  "責務": { "PlateauSignal": "停滞の判定結果（Rating の停滞、不一致の減少、KL の縮小）と、試す対策を保持する" }
}
*/
struct PlateauSignal {
    bool rating_plateau = false;
    bool disagreement_drop = false;
    bool kl_shrink = false;
    bool plateau = false;
    std::vector<std::string> suggested_actions;
};

/*
{
  "責務": { "detect_plateau": "直近の世代の Rating、不一致、KL から自己模倣による停滞を検出する" },
  "処理": [
    "1: 直近 plateau_window 件が揃わないなら、停滞は無いとして返す",
    "2: Rating の最大と最小の差が plateau_elo_window 未満なら rating_plateau",
    "3: 不一致の最後の値が最初の値より小さければ disagreement_drop",
    "4: KL の最後の値が最初の値の plateau_kl_ratio 倍以下なら kl_shrink",
    "5: rating_plateau かつ（disagreement_drop または kl_shrink）なら plateau とし、対策を一覧にする"
  ],
  "引数": {
    "ratings": "世代ごとの Rating（古い順）",
    "disagreements": "世代ごとの教師の不一致（古い順）",
    "kl_values": "世代ごとの模倣の KL（古い順）",
    "thresholds": "閾値"
  },
  "戻り値": "停滞の判定結果"
}
*/
PlateauSignal detect_plateau(const std::vector<double>& ratings, const std::vector<double>& disagreements,
                             const std::vector<double>& kl_values, const QualityThresholds& thresholds);

/*
{
  "責務": { "ReplayEntry": "リプレイバッファに保存する1件（出所、局面 id、作った世代 id、学習の重み）を保持する" },
  "フィールド": {
    "source": "出所（自己対局、旧世代との対局、AI Pool、失敗局面など）",
    "position_id": "局面 id",
    "generation_id": "その target を作った世代 id",
    "weight": "学習での重み（Quality Gate の重み）"
  }
}
*/
struct ReplayEntry {
    std::string source;
    std::string position_id;
    std::uint64_t generation_id = 0;
    double weight = 1.0;
};

/*
{
  "責務": { "ReplayBuffer": "古い世代の能力を忘れないよう、出所ごとに上限を持つ先入れ先出しのリプレイバッファ" },
  "処理": [
    "1: 追加時に同じ出所の件数が上限に達していれば、その出所で最も古い件を捨てる",
    "2: 件数が上限未満なら末尾に追加する"
  ],
  "引数": { "capacity_per_source": "出所ごとの上限件数（1 以上）。値は呼び出し側が決める（#313 の実測で定める）" },
  "補足": ["上限 0 は std::invalid_argument で拒否する", "出所の間で上限を共有しない。特定の出所だけで全体が埋まることを防ぐ"]
}
*/
class ReplayBuffer {
  public:
    /*
    {
      "責務": { "ReplayBuffer": "出所ごとの上限を設定して空のバッファを作る" },
      "引数": { "capacity_per_source": "出所ごとの上限件数（1 以上）" },
      "エラー": "上限が 0 なら std::invalid_argument"
    }
    */
    explicit ReplayBuffer(std::size_t capacity_per_source);

    /*
    {
      "責務": { "add": "1件を追加し、同じ出所が上限に達していれば最も古い件を捨てる" },
      "引数": { "entry": "追加する件" },
      "副作用": "内部の件の並びを変える"
    }
    */
    void add(ReplayEntry entry);

    /*
    {
      "責務": { "entries": "保存中の件を古い順に返す" },
      "戻り値": "保存中の件（追加の古い順）"
    }
    */
    const std::vector<ReplayEntry>& entries() const;

    /*
    {
      "責務": { "size": "保存中の件数を返す" },
      "戻り値": "件数"
    }
    */
    std::size_t size() const;

  private:
    std::size_t capacity_per_source_;
    std::vector<ReplayEntry> entries_;
};

/*
{
  "責務": { "balanced_source_sample": "出所ごとに均等に件を選ぶ（忘却対策の出所間の均等サンプリング）" },
  "処理": [
    "1: 出所を最初に現れた順に並べ、各出所の件を新しい順に並べる",
    "2: 出所を順番に1件ずつ取り出す（ラウンドロビン）",
    "3: count 件に達するか、全ての出所が尽きるまで繰り返す"
  ],
  "引数": {
    "entries": "リプレイバッファの件（古い順）",
    "count": "選ぶ件数"
  },
  "戻り値": "選んだ件の添字（取り出した順）。件数が足りなければ全件を返す",
  "補足": ["乱数を使わないため、同じ入力には同じ結果を返す"]
}
*/
std::vector<std::size_t> balanced_source_sample(const std::vector<ReplayEntry>& entries, std::size_t count);

/*
{
  "責務": { "StudentExpertPort": "Student を賢者メリースライムの cheap Expert / prior として渡す記述子と、メリースライムを Teacher として受ける記述子を保持する双方向 I/F" },
  "補足": ["実際の呼び出しは含まない。記述子の形式だけを決める"]
}
*/
struct StudentExpertPort {
    std::string direction; // "merlin_to_student"（教師として受ける）または "student_to_merlin"（prior として渡す）
    std::string peer_id; // 相手の id（賢者メリースライムは "賢者メリースライム"）
    std::uint64_t generation_id = 0;
};

/*
{
  "責務": { "merlin_bidirectional_ports": "賢者メリースライムとの双方向接続の記述子を、世代 id を指定して作る" },
  "戻り値": "教師として受ける記述子と、prior として渡す記述子の2件"
}
*/
std::vector<StudentExpertPort> merlin_bidirectional_ports(std::uint64_t generation_id);

/*
{
  "責務": { "OfficialAiIdentity": "公式AI『だから僕は将棋をやめた』の識別情報を保持する。汎用 Expert Iteration Preset（#302）とは分けて扱う" }
}
*/
struct OfficialAiIdentity {
    std::string name;
    std::string issue;
    std::string preset_separation;
};

/*
{
  "責務": { "official_identity": "公式AIの識別情報を返す" },
  "戻り値": "名前、Issue 番号、汎用 Preset との分離の説明"
}
*/
OfficialAiIdentity official_identity();

/*
{
  "責務": { "ExpertIterationPosition": "1局面分の入力（局面 id、既知の失敗クラスタ、Student の特徴量、教師の改善 target 生成関数の入力）を保持する" }
}
*/
struct ExpertIterationPosition {
    std::string position_id;
    std::string cluster;
    std::vector<std::vector<double>> candidate_features;
    std::vector<double> state_features;
    SampleSignals sample_signals;
};

/*
{
  "責務": { "ExpertIterationInput": "1世代の反復に必要な入力（親 Student、教師、局面、評価関数、閾値、予算）を保持する" },
  "フィールド": {
    "teach": "教師を1局面に当てて改善 target を返す関数（教師 id を渡す）",
    "evaluate": "学習後の Student を評価して EvaluationSummary を返す関数",
    "failure_clusters": "既知の失敗クラスタ",
    "position_budget": "Active 選択で再解析する局面数。0 なら全局面（#313 仮）",
    "route_budget": "Teacher Router が1局面に使える費用"
  }
}
*/
struct ExpertIterationInput {
    std::vector<ExpertIterationPosition> positions;
    std::vector<TeacherProfile> teachers;
    std::function<ImprovedTarget(const ExpertIterationPosition&, const TeacherProfile&)> teach;
    std::function<EvaluationSummary(const LinearPolicyValueStudent&)> evaluate;
    std::set<std::string> failure_clusters;
    std::size_t position_budget = 0;
    double route_budget = 1.0;
    std::string training_config;
    std::string dataset_snapshot;
    std::string teacher_set_version;
    double learning_rate = 0.05; // #313 仮
    int epochs = 1;              // #313 仮
};

/*
{
  "責務": { "run_generation": "1世代の Expert Iteration を実行する。Active 選択、Teacher Router、Quality Gate、蒸留、評価、昇格判定、記録までを行う" },
  "処理": [
    "1: select_active_positions で再解析する局面を選ぶ",
    "2: 各局面に route_teacher で教師を選び、teach で改善 target を作る。浅い結果や矛盾は evaluate_quality で棄却する。再照会が必要なら次に適用可能な教師で再度 teach する",
    "3: 採用された target から StudentExample を作り、student を epochs 回学習する",
    "4: evaluate で評価し、decide_promotion で判定して store に記録する"
  ],
  "引数": {
    "input": "1世代の入力",
    "student": "学習する Student（親世代の重みで初期化されたもの）",
    "store": "世代の記録",
    "thresholds": "閾値"
  },
  "戻り値": "記録された世代 id"
}
*/
std::uint64_t run_generation(const ExpertIterationInput& input, LinearPolicyValueStudent& student,
                             GenerationStore& store, const QualityThresholds& thresholds);

} // namespace kadoka::expert_iteration
