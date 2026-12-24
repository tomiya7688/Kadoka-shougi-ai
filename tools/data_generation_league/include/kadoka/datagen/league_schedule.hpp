#pragma once

#include "kadoka/datagen/league_config.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "kScheduleVersion: 生成ジョブの予定版を保持する。job key に入るため、版を上げると別ジョブになる",
  "補足": "対局条件や組合せ規則を変えたら版を上げる（#500）"
} */
inline constexpr std::string_view kScheduleVersion = "league-v1";

/* {
  "責務": "GameJob: 1局分の生成ジョブ（先手・後手の参加者、開始局面の識別子、派生seed）を保持する",
  "フィールド": {
    "key": "重複排除と再開に使う一意キー",
    "black_index": "先手の参加者の league_configs 上の添字",
    "white_index": "後手の参加者の league_configs 上の添字",
    "opening_id": "開始局面・履歴の識別子（初期局面は initial）",
    "seed": "root seed と key から派生した対局用seed"
  },
  "補足": "先後の入替は別ジョブとして表す。並列の実行順に依存しない"
} */
struct GameJob {
    std::string key;
    std::size_t black_index = 0;
    std::size_t white_index = 0;
    std::string opening_id;
    std::uint64_t seed = 0;
};

/* {
  "責務": "job_key: 予定版・先後の参加者名・開始局面・root seed から生成ジョブの一意キーを作る",
  "引数": "black: 先手の参加者名 / white: 後手の参加者名 / opening_id: 開始局面の識別子 / root_seed: 生成全体のseed",
  "戻り値": "'|' 区切りのキー（league-v1|黒|白|opening|seed）",
  "処理": "各要素を連結する。'|' を含む名前・空の名前・改行を含む値は拒否する",
  "補足": "先後を入れ替えたジョブは黒と白の順が変わるため別キーになる（#500）"
} */
[[nodiscard]] std::string job_key(std::string_view black, std::string_view white, std::string_view opening_id,
                                  std::uint64_t root_seed);

/* {
  "責務": "derive_job_seed: root seed と job key から対局用の64bit seedを派生する",
  "引数": "root_seed: 生成全体のseed / key: job_key の結果",
  "戻り値": "決定論的な64bit seed",
  "処理": "key を FNV-1a で64bitに畳み、root seed と混合して splitmix64 で仕上げる",
  "補足": "ジョブの列挙順や並列 worker の順序に依存しない（#500）"
} */
[[nodiscard]] std::uint64_t derive_job_seed(std::uint64_t root_seed, std::string_view key);

/* {
  "責務": "make_round_robin_jobs: 参加者全組合せの先後入替ジョブを固定順で作る",
  "引数": "configs: 参加者設定（league_configs の順） / opening_id: 開始局面の識別子 / root_seed: 生成全体のseed",
  "戻り値": "i<j の各組について (i先手,j先手) の順に並べたジョブ列。60体なら3540件",
  "処理": "組ごとに両方の先後を作り、キーと派生seedを付ける。参加者名が重複する設定は拒否する",
  "補足": "60体 × 先後入替 = 1770組 × 2 = 3540局/seed（#500 の対局配分）"
} */
[[nodiscard]] std::vector<GameJob> make_round_robin_jobs(const std::vector<LeagueParticipantConfig>& configs,
                                                         std::string_view opening_id, std::uint64_t root_seed);

/* {
  "責務": "pending_jobs: 完了済みのキーを除き、同じキーの重複を最初の1件だけ残す",
  "引数": "jobs: 候補ジョブ列 / completed: 完了済みのjob key集合",
  "戻り値": "未完了で重複のないジョブ列（入力の順を保つ）",
  "処理": "各ジョブのキーを完了集合と照合し、未登録なら残して集合へ加える",
  "補足": "中断後の再開で、完了棋譜を再生成しないために使う（#500）"
} */
[[nodiscard]] std::vector<GameJob> pending_jobs(const std::vector<GameJob>& jobs,
                                                const std::set<std::string>& completed);

/* {
  "責務": "JobLedger: 完了したジョブのキーを重複なく保持し、再開用に保存・復元する",
  "フィールド": {
    "keys_": "完了済みのjob keyの集合（辞書順で保存する）"
  },
  "補足": "ファイルへの原子的な書込みは保存先の仕様（Dataset Registry、#500）に依存するため、ここでは文字列との相互変換だけを行う"
} */
class JobLedger {
  public:
    /* {
      "責務": "contains: キーが完了済みかを返す",
      "引数": "key: job key",
      "戻り値": "完了済みなら true",
      "処理": "集合を検索する",
      "補足": "なし"
    } */
    [[nodiscard]] bool contains(std::string_view key) const;

    /* {
      "責務": "commit: 完了したジョブのキーを登録する",
      "引数": "key: job key（空・改行を含む値は拒否）",
      "戻り値": "新規登録なら true。既に登録済みなら false（重複は登録しない）",
      "処理": "キーを検査し、集合へ挿入する",
      "補足": "同じジョブを再実行しても棋譜を二重登録しないための判定に使う"
    } */
    bool commit(std::string_view key);

    /* {
      "責務": "size: 登録済みキーの件数を返す",
      "引数": "なし",
      "戻り値": "登録件数",
      "処理": "集合の大きさを返す",
      "補足": "なし"
    } */
    [[nodiscard]] std::size_t size() const noexcept;

    /* {
      "責務": "completed_keys: 完了済みキーの集合を返す",
      "引数": "なし",
      "戻り値": "完了済みキーの集合への参照（pending_jobs へ渡す）",
      "処理": "内部集合を参照として返す",
      "補足": "なし"
    } */
    [[nodiscard]] const std::set<std::string>& completed_keys() const noexcept;

    /* {
      "責務": "serialize: 完了キーを1行1件の文字列へ変換する",
      "引数": "なし",
      "戻り値": "辞書順で各キーを改行で終えた文字列",
      "処理": "集合を順に書き出す",
      "補足": "deserialize で同じ集合に戻る"
    } */
    [[nodiscard]] std::string serialize() const;

    /* {
      "責務": "deserialize: serialize の結果から完了キーの台帳を復元する",
      "引数": "text: serialize の出力",
      "戻り値": "復元した台帳",
      "処理": "空行を除いて1行を1キーとして登録する。同じキーが2回現れる、またはキーが空の台帳は破損として拒否する",
      "補足": "重複を黙って捨てると破損を隠すため、拒否する（#500）"
    } */
    [[nodiscard]] static JobLedger deserialize(std::string_view text);

  private:
    std::set<std::string> keys_;
};

} // namespace kadoka::datagen
