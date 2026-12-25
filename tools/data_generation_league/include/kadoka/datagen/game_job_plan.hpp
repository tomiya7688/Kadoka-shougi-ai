#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "GameJob: データ生成リーグの1局（先後・開始局面・seed を含む生成単位）を保持する",
  "フィールド": {
    "job_key": "重複排除と再開に使う一意キー（schedule_version|先手ID|後手ID|opening|seed）",
    "match_id": "計画内の連番ID（match-00000001 形式）",
    "black_id": "先手の参加者ID",
    "white_id": "後手の参加者ID",
    "seed": "この局の再現用seed（root seed から派生）"
  },
  "補足": "開始局面は初期局面だけを扱う（合法prefix・archive分岐は未実装、#500）。先後は計画の中で入替済み"
} */
struct GameJob {
    std::string job_key;
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed = 0;
};

/* {
  "責務": "plan_game_jobs: 登録済みの参加者から先後入替込みの生成ジョブ計画を作る",
  "引数": "registry: 60参加者を含む Registry / root_seed: 計画全体の再現用seed / schedule_version: 計画版の文字列（job key に入る）",
  "戻り値": "各無順序ペアを先後入替えで含む GameJob の列（決定論的な順序）",
  "処理": "league の総当たりカード生成（create_schedule、round_robin 順）を再利用し、job key を付けて重複がないことを確かめる",
  "補足": "参加者数 n のとき 2×n×(n-1)/2 件になる。60体では3540件（#500）。自己対局は含まない（#500の3600件案は未実装）"
} */
[[nodiscard]] std::vector<GameJob> plan_game_jobs(const kadoka::best::ParticipantRegistry& registry,
                                                  std::uint64_t root_seed, const std::string& schedule_version);

/* {
  "責務": "CompletedJobLedger: 完了した生成ジョブの job key 集合を保持し、重複登録を拒否する",
  "処理": "mark_completed で一意に追加し、serialize/parse で中断前の状態へ戻せる",
  "補足": "ファイルへの atomic commit は保存層の責務で、この台帳は文字列表現だけを扱う（#500）"
} */
class CompletedJobLedger {
  public:
    /* {
      "責務": "mark_completed: 完了したジョブの job key を台帳へ追加する",
      "引数": "job_key: 完了した局の job key",
      "戻り値": "新規に追加できたら true。既に完了済みなら false（台帳は変えない）",
      "処理": "集合へ挿入し、既存と重なるかを返す",
      "エラー": "空文字や改行を含むキーは std::invalid_argument"
    } */
    bool mark_completed(const std::string& job_key);

    /* {
      "責務": "contains: job key が完了済みか確かめる",
      "引数": "job_key: 確かめる job key",
      "戻り値": "完了済みなら true",
      "処理": "集合を検索する"
    } */
    [[nodiscard]] bool contains(const std::string& job_key) const;

    /* {
      "責務": "size: 完了済みジョブの件数を返す",
      "引数": "なし",
      "戻り値": "件数"
    } */
    [[nodiscard]] std::size_t size() const noexcept;

    /* {
      "責務": "serialize: 台帳を1行1キーの文字列へ変換する",
      "引数": "なし",
      "戻り値": "キーを昇順に並べ、各行を改行で終えた文字列",
      "処理": "集合を走査して出力する"
    } */
    [[nodiscard]] std::string serialize() const;

    /* {
      "責務": "parse: serialize の出力から台帳を復元する",
      "引数": "text: serialize の出力",
      "戻り値": "復元した台帳",
      "処理": "各行を読み、空行を除いて mark_completed で登録する",
      "エラー": "同じキーが2回現れる、または不正なキーは std::invalid_argument（破損とみなす）"
    } */
    [[nodiscard]] static CompletedJobLedger parse(const std::string& text);

  private:
    std::set<std::string> completed_;
};

/* {
  "責務": "pending_jobs: 計画のうち台帳で未完了のジョブだけを計画順に返す",
  "引数": "jobs: plan_game_jobs の結果 / ledger: 完了済みの台帳",
  "戻り値": "未完了の GameJob の列（計画順を保つ）",
  "処理": "各 job_key を台帳へ問い合わせて残りを集める。中断後の再開に使う"
} */
[[nodiscard]] std::vector<GameJob> pending_jobs(const std::vector<GameJob>& jobs, const CompletedJobLedger& ledger);

} // namespace kadoka::datagen
