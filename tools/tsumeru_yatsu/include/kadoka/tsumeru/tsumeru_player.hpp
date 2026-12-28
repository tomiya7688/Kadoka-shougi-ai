#pragma once

/*
{
  "責務": "つめるやつ（Issue #196）の独立プレイヤー。観測から盤面を復元し、接続された攻撃部品と合法fallbackで1手を選ぶ",
  "依存": ["kadoka_shogi_core", "kadoka_shogi_runtime", "kadoka_shogi_ai_package", "kadoka_shogi_best_manifest", "tsumeru_policy"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/tsumeru/tsumeru_policy.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::tsumeru {

/* 残り持ち時間を割る手数。測定前の仮の値（#196、#195 の測定後に見直す） */
inline constexpr std::int64_t kProvisionalMainTimeDivisor = 40; /* 仮の値 #196 */

/*
{
  "責務": { "ProbeStatus": "攻撃側の証明探索の結論を表す" },
  "値": {
    "Proven": "攻撃の成立を証明した。返した手を採用できる",
    "Disproven": "成立しないことを確かめた",
    "Unknown": "打切りなどで未確定。勝ちとして扱わない"
  }
}
*/
enum class ProbeStatus : std::uint8_t { Proven, Disproven, Unknown };

/*
{
  "責務": { "ProbeBudget": "証明探索に渡す残りの予算と停止要求を保持する" },
  "フィールド": {
    "node_limit": "この呼び出しで使ってよいノード数（1以上）",
    "time_limit_ms": "残り時間（ミリ秒、1以上）。空なら時間制限なし",
    "stop_requested": "停止要求の有無を返す関数。空なら停止要求なし"
  }
}
*/
struct ProbeBudget {
    std::int64_t node_limit = 1;
    std::optional<std::int64_t> time_limit_ms{};
    std::function<bool()> stop_requested{};
};

/*
{
  "責務": { "ProbeResult": "証明探索の結果を保持する" },
  "フィールド": {
    "status": "証明の結論",
    "move": "Proven の時の攻撃手",
    "nodes": "使ったノード数"
  }
}
*/
struct ProbeResult {
    ProbeStatus status = ProbeStatus::Unknown;
    std::optional<shogi::Move> move{};
    std::int64_t nodes = 0;
};

/*
{
  "責務": { "AttackProbe": "詰み証明（#191）と必至・詰めろ探索（#192）の接続口" },
  "引数": { "position": "手番側が攻撃側の局面", "budget": "残りの予算" },
  "戻り値": { "result": "証明の結論・攻撃手・使ったノード数" },
  "補足": ["予算と停止要求は接続する側が守る"]
}
*/
using AttackProbe = std::function<ProbeResult(const shogi::Position& position, const ProbeBudget& budget)>;

/*
{
  "責務": { "AttackScorer": "寄せ専用評価器（#193）の接続口。合法手1つの攻撃評価を返す" },
  "引数": { "position": "着手前の局面", "move": "合法手" },
  "戻り値": { "score": "大きいほど良い評価値。評価できない手は空" }
}
*/
using AttackScorer =
    std::function<std::optional<std::int32_t>(const shogi::Position& position, const shogi::Move& move)>;

/*
{
  "責務": { "TsumeruPorts": "他 Issue の部品を繋ぐ口をまとめる。空の口は使わない" },
  "フィールド": {
    "mate": "詰み証明（未接続。依存: #191）",
    "brinkmate": "必至・詰めろ探索（未接続。依存: #192）",
    "scorer": "寄せ専用評価器（未接続。依存: #193）"
  }
}
*/
struct TsumeruPorts {
    AttackProbe mate{};
    AttackProbe brinkmate{};
    AttackScorer scorer{};
};

/*
{
  "責務": { "TsumeruPlayerOptions": "プレイヤーの打切り条件・seed・時計・停止要求を保持する" },
  "フィールド": {
    "limits": "1手の打切り条件の上限",
    "seed": "再現手順の記録用の固定seed。着手の選択は乱数を使わない",
    "now_ms": "単調増加の現在時刻（ミリ秒）。空なら steady_clock を使う",
    "stop_requested": "停止要求の有無を返す関数。空なら停止要求なし"
  }
}
*/
struct TsumeruPlayerOptions {
    TsumeruLimits limits{};
    std::uint64_t seed = 0;
    std::function<std::int64_t()> now_ms{};
    std::function<bool()> stop_requested{};
};

/*
{
  "責務": { "MoveSource": "着手をどこから選んだかを表す" },
  "値": {
    "MateProof": "詰み証明",
    "BrinkmateProof": "必至・詰めろの証明",
    "Scorer": "寄せ評価器の推定",
    "Fallback": "USI 文字列の辞書順で最初の合法手",
    "NoLegalMove": "合法手が無い"
  }
}
*/
enum class MoveSource : std::uint8_t { MateProof, BrinkmateProof, Scorer, Fallback, NoLegalMove };

/*
{
  "責務": { "Decision": "1手の決定と思考の記録を保持する" },
  "フィールド": {
    "move": "選んだ合法手。合法手が無ければ空",
    "source": "着手の出どころ",
    "stop": "打切りの理由。打ち切っていなければ Running",
    "stopped_by_request": "停止要求で打ち切ったか",
    "nodes": "使ったノード数（証明探索の報告と評価した手の数の合計）",
    "score": "評価器の値。評価器を使わなければ0",
    "mate_status": "詰み証明の結論。呼ばなければ Unknown"
  }
}
*/
struct Decision {
    std::optional<shogi::Move> move{};
    MoveSource source = MoveSource::NoLegalMove;
    StopReason stop = StopReason::Running;
    bool stopped_by_request = false;
    std::int64_t nodes = 0;
    std::int32_t score = 0;
    ProbeStatus mate_status = ProbeStatus::Unknown;
};

/*
{
  "責務": { "TsumeruEngine": "つめるやつを Core の Engine として動かす。防御評価は持たない" },
  "処理": ["詰み証明、必至・詰めろ、寄せ評価器、合法fallbackの順に手を選ぶ"],
  "フィールド": { "options_": "打切り条件などの設定", "ports_": "他 Issue の部品の接続口" }
}
*/
class TsumeruEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {
      "責務": { "TsumeruEngine": "設定と接続口を保持してプレイヤーを作る" },
      "引数": { "options": "設定", "ports": "接続口（空でもよい）" },
      "エラー": { "std::invalid_argument": "打切り条件の上限が1未満の時" }
    }
    */
    explicit TsumeruEngine(TsumeruPlayerOptions options = {}, TsumeruPorts ports = {});

    /*
    {
      "責務": { "name": "登録IDを返す" },
      "戻り値": { "name": "tsumeru_yatsu" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "decide": "局面の合法手から1手を決める" },
      "処理": [
        "Core の合法手を USI 文字列の辞書順に並べる",
        "詰み、必至・詰めろの順に、予算がある間だけ証明探索を呼び、合法な証明手があれば返す",
        "評価器があれば予算の範囲で合法手を評価し、評価済みの最良手を返す",
        "どれも無ければ辞書順の最初の合法手を返す"
      ],
      "引数": { "position": "局面（変更しない）", "limits": "打切り条件" },
      "戻り値": { "decision": "着手と思考の記録" },
      "エラー": { "std::invalid_argument": "limits の上限が1未満の時" }
    }
    */
    [[nodiscard]] Decision decide(const shogi::Position& position, const TsumeruLimits& limits) const;

    /*
    {
      "責務": { "search": "Engine の境界。呼び出し側の制限と自分の上限の小さい方で decide を呼ぶ" },
      "引数": { "position": "局面", "limits": "呼び出し側の制限。0以下の値は1に切り上げる" },
      "戻り値": { "result": "着手と記録。合法手が無ければ投了の行動" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    TsumeruPlayerOptions options_;
    TsumeruPorts ports_;
};

/*
{
  "責務": { "limits_from_clock": "観測の時計から1手の打切り条件を決める" },
  "処理": [
    "per_move_limit_ms があれば base の時間上限との小さい方にする",
    "無ければ手番側の秒読みと、持ち時間を仮の手数で割った値の和を使う（仮の値 #196）",
    "時計の指定が無ければ base をそのまま返す"
  ],
  "引数": { "clock": "観測の時計", "side": "手番", "base": "上限となる打切り条件" },
  "戻り値": { "limits": "時間上限を1ミリ秒以上にした打切り条件" }
}
*/
[[nodiscard]] TsumeruLimits limits_from_clock(const shogi::runtime::PlayerClock& clock, shogi::Color side,
                                              const TsumeruLimits& base);

/*
{
  "責務": { "respond_to_observation": "PlayerObservation の JSON を受け取り、PlayerAction の JSON を返す" },
  "処理": [
    "AI package の parser で観測から盤面を復元する",
    "観測の時計から打切り条件を決めて decide を呼ぶ",
    "合法手があれば move、無ければ resign を直列化する"
  ],
  "引数": { "engine": "プレイヤー", "observation_json": "kadoka.player_observation の JSON", "base": "上限となる打切り条件" },
  "戻り値": { "action_json": "PlayerAction の JSON" },
  "エラー": {
    "PlayerObservationParseError": "観測を解析できない時。手も投了も返さず、transport 側に扱いを任せる"
  }
}
*/
[[nodiscard]] std::string respond_to_observation(const TsumeruEngine& engine, std::string_view observation_json,
                                                 const TsumeruLimits& base);

/*
{
  "責務": { "make_tsumeru_participant": "共通 Registry に登録するつめるやつの競技個体を作る" },
  "引数": { "options": "設定 hash に含める打切り条件と seed" },
  "戻り値": { "participant": "ID と設定 hash を設定した個体" }
}
*/
[[nodiscard]] kadoka::best::Participant make_tsumeru_participant(const TsumeruPlayerOptions& options = {});

/*
{
  "責務": { "make_tsumeru_metadata_json": "kadoka.ai_metadata.v1 のモデルメタデータを作る" },
  "引数": { "options": "search_config に記録する打切り条件と seed" },
  "戻り値": { "json": "メタデータの JSON。学習モデルは使わないと記録する" }
}
*/
[[nodiscard]] std::string make_tsumeru_metadata_json(const TsumeruPlayerOptions& options = {});

} /* namespace kadoka::tsumeru */
