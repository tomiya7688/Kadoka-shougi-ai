#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/successor/sf_gpi_engine.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::successor {

// Registry 上の識別子（#552）。
inline constexpr std::string_view kSfGpiRegistryId = "pure_successor_features_gpi";

/*
{
  "責務": { "make_participant": "family と設定テキストから競技個体を作る" },
  "引数": { "family": "個体の family と model_id", "config_text": "設定 hash の元になるテキスト" },
  "戻り値": { "participant": "種別 classical・層 raw の個体。設定が変われば ID も変わる" }
}
*/
[[nodiscard]] best::Participant make_participant(std::string_view family, std::string_view config_text);

/*
{
  "責務": { "register_sf_gpi_participant": "成功特徴量 GPI の個体を共通 Registry へ登録する" },
  "引数": { "registry": "登録先", "config": "policy と重み" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み" }
}
*/
best::Participant register_sf_gpi_participant(best::ParticipantRegistry& registry,
                                              const SuccessorFeatureGpiConfig& config);

/*
{
  "責務": { "MeasuredEngine": "内側の Engine の思考時間・node 数・上限超過を記録する" },
  "フィールド": {
    "calls": "search の回数",
    "nodes": "node 数の合計",
    "total_us": "思考時間の合計（マイクロ秒）",
    "max_us": "思考時間の最大（マイクロ秒）",
    "node_violations": "node_limit を超えた回数",
    "time_violations": "time_limit を 50 ms を超えて過ぎた回数（猶予は暫定、#552）"
  },
  "補足": ["内側の Engine の寿命は呼び出し側が保証する"]
}
*/
class MeasuredEngine final : public Engine {
  public:
    /*
    {
      "責務": { "MeasuredEngine": "計測対象を受け取る" },
      "引数": { "inner": "計測対象" }
    }
    */
    explicit MeasuredEngine(Engine& inner) : inner_(inner) {}

    /*
    {
      "責務": { "name": "内側の名前を返す" },
      "戻り値": { "name": "内側の名前" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "内側の探索を計測して返す" },
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": { "result": "内側の結果" },
      "副作用": { "計測値": "更新される" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "内側の履歴対応をそのまま返す" },
      "戻り値": { "aware": "内側の値" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの要求を内側へ渡して計測する" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "内側の結果" },
      "副作用": { "計測値": "更新される" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    std::uint64_t calls{0};
    std::uint64_t nodes{0};
    std::uint64_t total_us{0};
    std::uint64_t max_us{0};
    std::uint64_t node_violations{0};
    std::uint64_t time_violations{0};

  private:
    Engine& inner_;
};

/*
{
  "責務": { "LeagueEntrant": "対局させる個体と Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "Wdl": "ある個体から見た勝ち・引き分け・負けと、勝敗未確定の局数" },
  "フィールド": {
    "win": "勝ち",
    "draw": "引き分け",
    "loss": "負け",
    "unresolved": "手数上限などで未確定",
    "unresolved_material": "未確定局の終局面の駒得の合計。勝敗ではない補助指標"
  }
}
*/
struct Wdl {
    std::uint32_t win{0};
    std::uint32_t draw{0};
    std::uint32_t loss{0};
    std::uint32_t unresolved{0};
    double unresolved_material{0.0};
};

/*
{
  "責務": { "LeagueSummary": "対局結果の集計" },
  "フィールド": {
    "pairs": "(個体 ID, 相手 ID) ごとの成績。両方向を持つ",
    "games": "対局数",
    "illegal_outputs": "不正出力の合計"
  }
}
*/
struct LeagueSummary {
    std::map<std::pair<std::string, std::string>, Wdl> pairs;
    std::uint32_t games{0};
    std::uint32_t illegal_outputs{0};
};

/*
{
  "責務": { "make_openings": "seed から再現できる開始局面を作る" },
  "引数": { "count": "局面数", "plies": "開始局面から指す合法手の数", "seed": "乱数の seed" },
  "戻り値": { "openings": "終端でない局面の列。同じ引数なら同じ列" }
}
*/
[[nodiscard]] std::vector<Position> make_openings(std::size_t count, std::uint32_t plies, std::uint64_t seed);

/*
{
  "責務": { "run_league": "開始局面ごとに先後を入れ替えた総当たりを行い、成績を集計する" },
  "処理": [
    "個体を ParticipantRegistry へ登録する",
    "create_schedule の先後バランス済みの対局を、開始局面ごとに実行する"
  ],
  "引数": { "entrants": "2 件以上の個体", "openings": "開始局面", "limits": "全員共通の予算" },
  "戻り値": { "summary": "集計" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・開始局面が空" }
}
*/
[[nodiscard]] LeagueSummary run_league(const std::vector<LeagueEntrant>& entrants,
                                       const std::vector<Position>& openings, const runtime::MatchLimits& limits);

} // namespace kadoka::shogi::successor
