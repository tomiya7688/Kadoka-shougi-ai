#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "StartKind: 生成局の開始局面の由来（初期局面・合法prefix・archive分岐）を識別する",
  "補足": "初期配分は通常70%・序盤prefix20%・archive分岐10%の案（#500）。比率は pilot で承認する。分岐系は親棋譜IDを必須にする"
} */
enum class StartKind : std::uint8_t { initial_position, opening_prefix, archive_branch };

/* {
  "責務": "SourceKind: 棋譜の出所（生成リーグ・公式リーグ・自己対局・外部棋譜）を識別する",
  "補足": "source別に管理し、混合比を出所の量で決めないための識別子（#500）。外部棋譜は usage_scope が必須"
} */
enum class SourceKind : std::uint8_t { generation_league, official_league, self_play, external_kifu };

/* {
  "責務": "Termination: 生成側の停止理由（正常終局・予算打切り・異常）を識別する",
  "補足": "予算打切りと異常は結果を引分にせず unobserved として保存する（#500）"
} */
enum class Termination : std::uint8_t { normal_end, budget_cutoff, abnormal };

/* {
  "責務": "GameResult: 対局結果（先手勝ち・後手勝ち・引分・未観測）を識別する",
  "補足": "未観測は途中打切りや異常停止の結果であり、敗北・引分とは区別する（#500）"
} */
enum class GameResult : std::uint8_t { black_win, white_win, draw, unobserved };

/* {
  "責務": "RiskStatus: 候補手の安全状態を識別する。未検査は安全とみなさない区分として持つ",
  "補足": "優先順は proven_win > safe_checked > unchecked > dangerous > proven_loss（#500）。unchecked は安全の証明ではない"
} */
enum class RiskStatus : std::uint8_t { proven_win, safe_checked, unchecked, dangerous, proven_loss };

/* {
  "責務": "CandidateRecord: 1局面の1候補手について、選択に使った値と安全検査の結果を保持する",
  "フィールド": {
    "move": "合法手の表記（検証は呼び出し側の合法手列挙で行う）",
    "static_score": "静的評価による正規化score",
    "checked_reply_count": "浅い応手検査で確認できた相手応手の数（未検査は0）",
    "worst_observed_reply": "検査した応手の中で最も悪い結果のscore。未検査や未確認は std::nullopt",
    "risk": "安全状態（RiskStatus）",
    "selector_score": "selector に渡した最終score",
    "selection_probability": "最終候補集合の上での選択確率（0〜1）"
  },
  "補足": "未検査候補を安全と書き換えない。予算切れの候補は unchecked として残す（#500）"
} */
struct CandidateRecord {
    std::string move;
    double static_score = 0.0;
    std::size_t checked_reply_count = 0;
    std::optional<double> worst_observed_reply;
    RiskStatus risk = RiskStatus::unchecked;
    double selector_score = 0.0;
    double selection_probability = 0.0;
};

/* {
  "責務": "MoveRecord: 1手分の選択記録（候補数・検査数・採用手の安全状態・品質判定）を保持する",
  "フィールド": {
    "chosen_move": "採用した手（合法確定後の手）",
    "candidate_count": "合法候補の総数",
    "checked_candidate_count": "安全検査を実施した候補の数",
    "chosen_risk": "採用手の安全状態",
    "selection_probability": "採用時の選択確率",
    "quality_judge": "品質判定の元（空は未判定）",
    "quality_confidence": "判定の信頼度（0〜1）。未判定なら std::nullopt"
  },
  "補足": "生成者の着手は正解ラベルではない。判定元を伴わない信頼度は保存しない（#500）"
} */
struct MoveRecord {
    std::string chosen_move;
    std::size_t candidate_count = 0;
    std::size_t checked_candidate_count = 0;
    RiskStatus chosen_risk = RiskStatus::unchecked;
    double selection_probability = 0.0;
    std::string quality_judge;
    std::optional<double> quality_confidence;
};

/* {
  "責務": "GameRecord: 生成局1局の出自・再現情報・結果・手ごとの記録を保持する",
  "フィールド": {
    "game_id": "棋譜の一意ID",
    "job_key": "生成ジョブのキー（重複排除と再開に使う）",
    "root_seed": "局の再現用seed（計画の root seed から派生）",
    "black_id": "先手の参加者ID",
    "white_id": "後手の参加者ID",
    "participant_config_hash": "参加者設定のhash（両者の設定を区切り文字で連結）",
    "start_kind": "開始局面の由来",
    "parent_game_id": "分岐元の棋譜ID。初期局面では空",
    "source": "棋譜の出所",
    "usage_scope": "外部棋譜の利用範囲（外部棋譜では必須、それ以外は空）",
    "termination": "停止理由",
    "result": "対局結果",
    "moves": "手ごとの記録",
    "cpu_seconds": "局の CPU 時間（秒）。未計測は std::nullopt（仮の値を入れない、#500）"
  },
  "補足": "親単位の分割（train/validation/test）は parent_game_id をもとに行う（#500）。CPU 時間の計測は対局 runner の責務で未実装（#500）"
} */
struct GameRecord {
    std::string game_id;
    std::string job_key;
    std::uint64_t root_seed = 0;
    std::string black_id;
    std::string white_id;
    std::string participant_config_hash;
    StartKind start_kind = StartKind::initial_position;
    std::string parent_game_id;
    SourceKind source = SourceKind::generation_league;
    std::string usage_scope;
    Termination termination = Termination::normal_end;
    GameResult result = GameResult::unobserved;
    std::vector<MoveRecord> moves;
    std::optional<double> cpu_seconds;
};

/* {
  "責務": "validate_game_record: 生成局の記録が保存の規則を満たすかを検査する",
  "引数": "record: 検査する生成局の記録",
  "戻り値": "なし。違反があれば理由を含む std::invalid_argument を送出する",
  "処理": "ID・job_key・参加者の空欄、開始由来と親IDの対応、外部棋譜の利用範囲、停止理由と結果の整合（打切りは引分にしない）、手ごとの件数・確率・信頼度の範囲を順に確かめる",
  "補足": "初期局面で親IDがある、または分岐で親IDが無い場合は拒否する（#500）。合法性・終局の再生は別の試験で行う"
} */
void validate_game_record(const GameRecord& record);

/* {
  "責務": "eligible_candidate_indices: 候補手のうち選択に使ってよい集合を、安全状態の優先順で返す",
  "引数": "candidates: 1局面の合法候補（空でないこと）",
  "戻り値": "添字の列（昇順）。最優先の状態に属する候補だけを含む",
  "処理": "proven_win があればそれだけ、無ければ safe_checked、無ければ unchecked、無ければ dangerous、全て proven_loss ならそれ。dangerous の中では worst_observed_reply が最大（未確認は最小扱い）のものだけを残す（least-bad）",
  "補足": "証明済み敗北は他に候補があれば除外する。全候補が危険な場合も合法手を1つ以上返す（#500）。空の候補は std::invalid_argument"
} */
[[nodiscard]] std::vector<std::size_t> eligible_candidate_indices(const std::vector<CandidateRecord>& candidates);

} // namespace kadoka::datagen
