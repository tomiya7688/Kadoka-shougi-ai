#pragma once

// {
//   "責務": "人間棋譜の形式、human-vs-human の抽出、Rating分布と境界案、Lv別データセットの生成を提供する（Issue #361）"
// }

#include "kadoka/human_policy/human_policy.hpp"

#include <array>
#include <map>
#include <set>

namespace kadoka::human_policy {

/* {
  "責務": { "HumanGame": "取得元アダプタが作る1局の中間形式（Issue #361 Dataset schema）" },
  "フィールド": {
    "source": "取得元の名前",
    "game_id_hash": "対局IDのハッシュ値",
    "strength_sente": "先手の対局時点の Rating（不明は NaN）",
    "strength_gote": "後手の対局時点の Rating（不明は NaN）",
    "strength_system": "Rating の尺度の名前",
    "moves": "平手初期局面からの USI の指し手",
    "result": "取得元の結果表記",
    "time_control": "持ち時間の表記",
    "date_bucket": "粗い時期の区分",
    "human_verified": "両対局者が人間だと取得元の情報で確認できた時だけ true（AI・bot は false）",
    "sente_player_hash": "先手のハッシュ値（分割にだけ使い、サンプルへ残さない）",
    "gote_player_hash": "後手のハッシュ値（分割にだけ使い、サンプルへ残さない）"
  }
} */
struct HumanGame {
    std::string source;
    std::string game_id_hash;
    double strength_sente = std::numeric_limits<double>::quiet_NaN();
    double strength_gote = std::numeric_limits<double>::quiet_NaN();
    std::string strength_system;
    std::vector<std::string> moves;
    std::string result;
    std::string time_control;
    std::string date_bucket;
    bool human_verified = false;
    std::string sente_player_hash;
    std::string gote_player_hash;
};

/* {
  "責務": { "RejectReason": "抽出で棋譜を除いた理由" },
  "フィールド": {
    "not_human": "人間同士と確認できない",
    "source_not_allowed": "許可していない取得元、またはAI・自己対局の取得元",
    "missing_identity": "対局IDか対局者ハッシュが無い",
    "duplicate": "同じ対局IDが既にある",
    "no_moves": "指し手が無い",
    "illegal_move": "平手初期局面から合法に再生できない（駒落ちも含む）"
  }
} */
enum class RejectReason { not_human, source_not_allowed, missing_identity, duplicate, no_moves, illegal_move };

/* {
  "責務": { "FilteredGames": "抽出を通った棋譜だけを持つ。filter_human_games 以外では作れない" },
  "補足": "データセット生成の入力をこの型に限り、自己対局などが検査を飛ばして教師に入る経路を作らない"
} */
class FilteredGames {
  public:
    /* {
      "責務": { "games": "抽出を通った棋譜を返す" },
      "戻り値": { "games": "棋譜の列" }
    } */
    [[nodiscard]] const std::vector<HumanGame>& games() const noexcept {
        return games_;
    }

    /* {
      "責務": { "rejected": "理由ごとの除外件数を返す" },
      "戻り値": { "counts": "理由から件数への対応" }
    } */
    [[nodiscard]] const std::map<RejectReason, std::size_t>& rejected() const noexcept {
        return rejected_;
    }

  private:
    /* {
      "責務": { "FilteredGames": "抽出関数だけが空の結果を作れるようにする" }
    } */
    FilteredGames() = default;
    friend FilteredGames filter_human_games(std::span<const HumanGame>, const std::set<std::string>&);
    std::vector<HumanGame> games_;
    std::map<RejectReason, std::size_t> rejected_;
};

/* {
  "責務": { "filter_human_games": "human-vs-human の合法な棋譜だけを抽出する" },
  "処理": [
    "許可した取得元だけを通す（selfplay・self_play・engine・floodgate は許可指定があっても拒否する）",
    "human_verified、識別子、対局IDの重複、指し手の合法性を検査する"
  ],
  "引数": { "games": "取得した棋譜", "allowed_sources": "利用条件を確認した取得元。空なら全て除外" },
  "戻り値": { "filtered": "通った棋譜と除外件数" }
} */
FilteredGames filter_human_games(std::span<const HumanGame> games, const std::set<std::string>& allowed_sources);

/* {
  "責務": { "RatingDistribution": "1つの尺度の Rating の分布（対局者ごとの観測）" },
  "フィールド": { "count": "観測数", "min": "最小", "q1": "第1四分位", "median": "中央値", "q3": "第3四分位", "max": "最大" }
} */
struct RatingDistribution {
    std::size_t count = 0;
    double min = 0.0;
    double q1 = 0.0;
    double median = 0.0;
    double q3 = 0.0;
    double max = 0.0;
};

/* {
  "責務": { "summarize_ratings": "尺度ごとに Rating の分布を集計する" },
  "処理": "尺度名と有限の Rating がある対局者を1観測とし、尺度を混ぜずに集計する",
  "引数": { "games": "抽出済みの棋譜" },
  "戻り値": { "distributions": "尺度名から分布への対応" }
} */
std::map<std::string, RatingDistribution> summarize_ratings(const FilteredGames& games);

/* {
  "責務": { "BoundaryProposal": "4分割の境界の案と帯ごとの観測数" },
  "フィールド": { "boundaries": "境界3個", "counts": "帯ごとの観測数" }
} */
struct BoundaryProposal {
    std::vector<double> boundaries;
    std::array<std::size_t, kLevelCount> counts{};
};

/* {
  "責務": { "propose_boundaries": "分布の四分位から Lv1〜Lv4 の境界の案を作る" },
  "処理": [ "指定尺度の観測の四分位を境界にする", "境界が狭義の昇順で、各帯が最小観測数以上の時だけ案を返す" ],
  "引数": { "games": "抽出済みの棋譜", "strength_system": "尺度名", "min_per_level": "帯ごとに必要な観測数（1以上）" },
  "戻り値": { "proposal": "条件を満たせない場合は nullopt" },
  "エラー": { "std::invalid_argument": "min_per_level が0の場合" },
  "補足": "案であり確定ではない。確定は実データの分布を見て行う（Issue #361）"
} */
std::optional<BoundaryProposal> propose_boundaries(const FilteredGames& games, const std::string& strength_system,
                                                   std::size_t min_per_level);

/* {
  "責務": { "HumanSample": "人間が1手指した局面の教師サンプル（対局者の識別子は持たない）" },
  "フィールド": {
    "game_id_hash": "対局IDのハッシュ値", "ply": "0始まりの手数", "position_sfen": "着手前の局面",
    "move_usi": "人間の指し手", "split": "学習・検証・テストの分割"
  }
} */
struct HumanSample {
    std::string game_id_hash;
    std::size_t ply = 0;
    std::string position_sfen;
    std::string move_usi;
    dataset::SplitName split = dataset::SplitName::training;
};

/* {
  "責務": { "DatasetSpec": "Lv別データセットの生成条件" },
  "フィールド": {
    "strength_system": "使う尺度（1つだけ）", "boundaries": "境界3個", "seed": "分割の seed", "ratios": "分割の比率"
  }
} */
struct DatasetSpec {
    std::string strength_system;
    std::vector<double> boundaries;
    std::uint64_t seed = 0;
    dataset::SplitRatios ratios{};
};

struct DatasetBuild;

/* {
  "責務": { "HumanDataset": "1つの棋力帯の人間サンプル。build_level_datasets 以外では中身を作れない" },
  "補足": "学習の入力をこの型に限り、人間以外の教師を混ぜる経路を作らない"
} */
class HumanDataset {
  public:
    /* {
      "責務": { "level": "棋力帯の添字を返す" },
      "戻り値": { "level": "0始まり" }
    } */
    [[nodiscard]] std::size_t level() const noexcept {
        return level_;
    }

    /* {
      "責務": { "version": "内容と生成条件から決まる版を返す" },
      "戻り値": { "version": "16進文字列" }
    } */
    [[nodiscard]] const std::string& version() const noexcept {
        return version_;
    }

    /* {
      "責務": { "strength_system": "尺度名を返す" },
      "戻り値": { "name": "尺度名" }
    } */
    [[nodiscard]] const std::string& strength_system() const noexcept {
        return strength_system_;
    }

    /* {
      "責務": { "samples": "サンプルを返す" },
      "戻り値": { "samples": "サンプルの列" }
    } */
    [[nodiscard]] const std::vector<HumanSample>& samples() const noexcept {
        return samples_;
    }

  private:
    friend DatasetBuild build_level_datasets(const FilteredGames&, const DatasetSpec&);
    std::size_t level_ = 0;
    std::string version_;
    std::string strength_system_;
    std::vector<HumanSample> samples_;
};

/* {
  "責務": { "DatasetBuild": "Lv別データセットと除外の件数" },
  "フィールド": {
    "levels": "Lv1〜Lv4", "other_system_games": "尺度が違う対局数",
    "cross_split_games": "両対局者の分割が違うため除いた対局数", "unrated_moves": "着手者の Rating が無く除いた手数"
  }
} */
struct DatasetBuild {
    std::array<HumanDataset, kLevelCount> levels;
    std::size_t other_system_games = 0;
    std::size_t cross_split_games = 0;
    std::size_t unrated_moves = 0;
};

/* {
  "責務": { "build_level_datasets": "着手者の棋力帯ごとに、プレイヤー単位で分割したデータセットを作る" },
  "処理": [
    "プレイヤーの分割を seed とハッシュ値だけで決める（追加取得しても既存の割り当てが変わらない）",
    "両対局者の分割が同じ対局だけを使う",
    "各手を着手者の棋力帯へ入れる"
  ],
  "引数": { "games": "抽出済みの棋譜", "spec": "生成条件" },
  "戻り値": { "build": "Lv別データセットと除外件数" },
  "エラー": { "std::invalid_argument": "尺度名が空、境界か比率が不正な場合" }
} */
DatasetBuild build_level_datasets(const FilteredGames& games, const DatasetSpec& spec);

} // namespace kadoka::human_policy
