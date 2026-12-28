#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::human_policy {

/*
{
  "責務": {"Level": "棋力帯を表す。Lv1が最も低い帯、Lv4が最も高い帯"}
}
*/
enum class Level : std::uint8_t { Lv1 = 0, Lv2 = 1, Lv3 = 2, Lv4 = 3 };

inline constexpr std::size_t kLevelCount = 4;

/*
{
  "責務": {"Split": "学習・検証・テストの区分を表す"}
}
*/
enum class Split : std::uint8_t { Training = 0, Validation = 1, Test = 2 };

inline constexpr std::size_t kSplitCount = 3;

/*
{
  "責務": {"BandConfig": "1つの取得元の棋力尺度に対する4帯の区切りを保持する"},
  "フィールド": {
    "source": "棋譜の取得元名。この名前の棋譜だけを受け付ける",
    "strength_system": "棋力の尺度名。異なる尺度は混ぜない",
    "boundaries": "Lv2・Lv3・Lv4の下限。狭義単調増加。値は実データの分布を見て決めるため既定値は持たない"
  }
}
*/
struct BandConfig {
    std::string source{};
    std::string strength_system{};
    std::array<std::int32_t, kLevelCount - 1> boundaries{};
};

/*
{
  "責務": {"SplitConfig": "対局者単位の分割の割合と乱数初期値を保持する"},
  "フィールド": {
    "seed": "対局者を区分へ割り当てる初期値",
    "training_percent": "学習へ割り当てる対局者の百分率",
    "validation_percent": "検証へ割り当てる対局者の百分率。残りはテスト"
  }
}
*/
struct SplitConfig {
    std::uint64_t seed{0};
    std::uint32_t training_percent{0};
    std::uint32_t validation_percent{0};
};

/*
{
  "責務": {"HumanSide": "1局の片側の対局者の、帯分けと分割に必要な情報を保持する"},
  "フィールド": {
    "player_key": "取得器が作るハッシュ化した対局者キー。分割にだけ使い、集計結果へは残さない",
    "rating": "対局時点の棋力値。不明なら空"
  }
}
*/
struct HumanSide {
    std::string player_key{};
    std::optional<std::int32_t> rating{};
};

/*
{
  "責務": {"HumanGame": "取り込む人間棋譜1局を表す"},
  "フィールド": {
    "source": "取得元名",
    "game_id_hash": "対局IDのハッシュ。重複除去に使う",
    "strength_system": "棋力の尺度名",
    "sente": "先手の情報",
    "gote": "後手の情報",
    "moves": "平手初期局面からのUSI着手列",
    "result": "取得元の結果表記（集計には使わない）",
    "time_control": "持ち時間の表記（集計には使わない）",
    "date_bucket": "対局時期の区分（集計には使わない）",
    "human_verified": "両対局者が人間だと取得器が確認できた場合だけ真"
  }
}
*/
struct HumanGame {
    std::string source{};
    std::string game_id_hash{};
    std::string strength_system{};
    HumanSide sente{};
    HumanSide gote{};
    std::vector<std::string> moves{};
    std::string result{};
    std::string time_control{};
    std::string date_bucket{};
    bool human_verified{false};
};

/*
{
  "責務": {"AddStatus": "棋譜1局の取り込み結果（採用、または拒否理由）を表す"}
}
*/
enum class AddStatus : std::uint8_t {
    Added,
    NotHumanVerified,
    SourceMismatch,
    StrengthSystemMismatch,
    MissingIdentifier,
    DuplicateGame,
    NoMoves,
    NoStrength,
    IllegalMove,
};

// 局面キー -> USI着手 -> 人間が指した回数。
using MoveCounts = std::map<std::string, std::map<std::string, std::uint64_t>>;

/*
{
  "責務": {"MoveProbability": "1つの合法手と、その確率および人間が指した回数を保持する"},
  "フィールド": {"move_usi": "USI着手", "probability": "確率", "count": "学習区分で指された回数"}
}
*/
struct MoveProbability {
    std::string move_usi{};
    double probability{0.0};
    std::uint64_t count{0};
};

/*
{
  "責務": {"PolicyDistribution": "1局面の合法手上の確率分布を保持する"},
  "フィールド": {
    "observed": "学習区分にこの局面があれば真。偽なら分布は情報を持たない一様分布",
    "moves": "全合法手の分布（USI表記の昇順）。合法手が無ければ空"
  }
}
*/
struct PolicyDistribution {
    bool observed{false};
    std::vector<MoveProbability> moves{};
};

/*
{
  "責務": {"BandPolicy": "1つの棋力帯だけの人間の着手分布 P_LvN(move | position) を表す"},
  "フィールド": {
    "level_": "棋力帯",
    "bands_": "区切りと尺度（どの条件で作ったかの記録）",
    "alpha_": "合法手へ一様に足す平滑化の擬似回数",
    "counts_": "この帯の学習区分の着手回数"
  }
}
*/
class BandPolicy {
  public:
    /*
    {
      "責務": {"BandPolicy": "集計済みの回数から帯のPolicyを作る"},
      "引数": {"level": "棋力帯", "bands": "帯の設定", "counts": "着手回数", "alpha": "平滑化の擬似回数（0以上の有限値）"},
      "エラー": {"std::invalid_argument": "alphaが負または非有限の場合"}
    }
    */
    BandPolicy(Level level, BandConfig bands, MoveCounts counts, double alpha);

    /*
    {
      "責務": {"level": "棋力帯を返す"},
      "戻り値": {"level": "棋力帯"}
    }
    */
    [[nodiscard]] Level level() const noexcept {
        return level_;
    }

    /*
    {
      "責務": {"bands": "作成条件の帯設定を返す"},
      "戻り値": {"bands": "帯の設定"}
    }
    */
    [[nodiscard]] const BandConfig& bands() const noexcept {
        return bands_;
    }

    /*
    {
      "責務": {"distribution": "局面の全合法手に確率を割り当てる"},
      "処理": [
        "合法手を生成する",
        "学習区分で観測した局面は (回数 + alpha) / (総数 + alpha * 合法手数) とする",
        "未観測の局面は一様分布とし observed を偽にする"
      ],
      "引数": {"position": "局面"},
      "戻り値": {"distribution": "合法手上の分布"}
    }
    */
    [[nodiscard]] PolicyDistribution distribution(const kadoka::shogi::Position& position) const;

  private:
    Level level_;
    BandConfig bands_;
    MoveCounts counts_;
    double alpha_;
};

/*
{
  "責務": {"HumanPolicyBuilder": "人間棋譜を着手者の棋力帯と区分に分けて、手の回数を数える"},
  "フィールド": {
    "bands_": "帯の設定",
    "split_": "分割の設定",
    "seen_games_": "採用済みの対局IDハッシュ",
    "counts_": "帯と区分ごとの着手回数",
    "samples_": "帯と区分ごとの着手数"
  }
}
*/
class HumanPolicyBuilder {
  public:
    /*
    {
      "責務": {"HumanPolicyBuilder": "設定を検査して空の集計器を作る"},
      "引数": {"bands": "帯の設定", "split": "分割の設定"},
      "エラー": {"std::invalid_argument": "取得元・尺度が空、AI棋譜の取得元、区切りが非単調、割合の和が100超の場合"}
    }
    */
    HumanPolicyBuilder(BandConfig bands, SplitConfig split);

    /*
    {
      "責務": {"add_game": "人間棋譜1局を検査し、採用する手を帯と区分へ数える"},
      "処理": [
        "取得元・尺度・人間確認・識別子・重複を検査する",
        "平手初期局面から全手を合法手として再生する。1手でも違反すれば局全体を捨てる",
        "着手者本人の棋力で帯を決める",
        "局の区分は両対局者の区分のうち大きい方とし、着手者の区分が一致する手だけを数える"
      ],
      "引数": {"game": "人間棋譜"},
      "戻り値": {"status": "採用または拒否理由。拒否時は集計を変えない"}
    }
    */
    AddStatus add_game(const HumanGame& game);

    /*
    {
      "責務": {"counts": "帯と区分の着手回数を返す"},
      "引数": {"level": "棋力帯", "split": "区分"},
      "戻り値": {"counts": "局面ごとの着手回数"}
    }
    */
    [[nodiscard]] const MoveCounts& counts(Level level, Split split) const;

    /*
    {
      "責務": {"sample_count": "帯と区分の着手数を返す"},
      "引数": {"level": "棋力帯", "split": "区分"},
      "戻り値": {"count": "着手数"}
    }
    */
    [[nodiscard]] std::uint64_t sample_count(Level level, Split split) const;

    /*
    {
      "責務": {"make_policy": "指定した帯の学習区分だけからPolicyを作る"},
      "引数": {"level": "棋力帯", "alpha": "平滑化の擬似回数"},
      "戻り値": {"policy": "帯のPolicy"},
      "エラー": {"std::invalid_argument": "alphaが不正な場合"}
    }
    */
    [[nodiscard]] BandPolicy make_policy(Level level, double alpha) const;

  private:
    BandConfig bands_;
    SplitConfig split_;
    std::set<std::string> seen_games_{};
    std::array<std::array<MoveCounts, kSplitCount>, kLevelCount> counts_{};
    std::array<std::array<std::uint64_t, kSplitCount>, kLevelCount> samples_{};
};

/*
{
  "責務": {"level_of": "棋力値を帯へ割り当てる"},
  "処理": ["区切りの値以上なら上の帯とする"],
  "引数": {"rating": "棋力値", "bands": "帯の設定"},
  "戻り値": {"level": "棋力帯"}
}
*/
[[nodiscard]] Level level_of(std::int32_t rating, const BandConfig& bands);

/*
{
  "責務": {"split_of_player": "対局者を区分へ再現可能に割り当てる"},
  "処理": ["seedと対局者キーのFNV-1aハッシュを100で割った余りを割合で区切る"],
  "引数": {"player_key": "ハッシュ化した対局者キー", "split": "分割の設定"},
  "戻り値": {"split": "区分"}
}
*/
[[nodiscard]] Split split_of_player(std::string_view player_key, const SplitConfig& split);

/*
{
  "責務": {"position_key": "局面の同一性を表すキーを作る"},
  "処理": ["SFENから手数を除き、盤面・手番・持ち駒の3欄を残す"],
  "引数": {"position": "局面"},
  "戻り値": {"key": "局面キー"}
}
*/
[[nodiscard]] std::string position_key(const kadoka::shogi::Position& position);

} // namespace kadoka::human_policy
