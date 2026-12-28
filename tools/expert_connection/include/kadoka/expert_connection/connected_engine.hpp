#pragma once

/* {
  "責務": "賢者メリースライム側の Expert 接続: 局面と残り時間から expert を選び、予算内で呼び、根の証拠を記録して着手を返す Engine を提供する（#518）",
  "依存": ["expert_connection.hpp", "kadoka_shogi_core（合法手・王手判定・USI）"],
  "補足": ["ユキムラの実体（YukiExpert、#305）は登録しない。register_expert が登録の口"]
} */

#include "kadoka/expert_connection/expert_connection.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::expert_connection {

/* {
  "責務": "高速 Alpha-Beta Expert（ユキムラ）の登録に使う識別子",
  "値": "yukimura",
  "根拠": "#305 の公式 manifest の id"
} */
inline constexpr std::string_view kYukimuraExpertId = "yukimura"; // #305

/* {
  "責務": "1手の時間がこれ以下なら「時間が少ない」とする境界（ミリ秒）",
  "値": 1000,
  "根拠": "#305 の超短時間の帯の境界と同じ仮値（#518）"
} */
inline constexpr std::int64_t kShortTimeMs = 1000; // 仮値 #518

/* {
  "責務": "時間制限の無い探索要求で使う1手の残量（ミリ秒）",
  "値": 5000,
  "根拠": "通常の帯に入る仮値（#518）"
} */
inline constexpr std::int64_t kDefaultRemainingMs = 5000; // 仮値 #518

/* {
  "責務": "RouteKind: 予算を割り当てる経路を表す",
  "値": {
    "ShortTime": "時間が少ないので高速 Alpha-Beta Expert だけに割り当てる",
    "Tactical": "戦術局面なので高速 Alpha-Beta Expert だけに割り当てる",
    "All": "登録した全 expert に均等に割り当てる（高速 expert が未登録の時も含む）"
  }
} */
enum class RouteKind : std::uint8_t {
    ShortTime,
    Tactical,
    All,
};

/* {
  "責務": "is_tactical_position: 戦術局面（手番が王手されている、または王手をかける合法手がある）かを判定する",
  "処理": ["1: 手番が王手されていれば true", "2: 合法手の後で相手が王手になる手があれば true"],
  "引数": { "position": "判定する局面" },
  "戻り値": "戦術局面なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_tactical_position(const kadoka::shogi::Position& position);

/* {
  "責務": "choose_route: 1手の残量と戦術局面かどうかと高速 expert の登録有無から経路を決める",
  "処理": [
    "1: 高速 expert が未登録なら All",
    "2: 残量が kShortTimeMs 以下なら ShortTime",
    "3: 戦術局面なら Tactical",
    "4: それ以外は All"
  ],
  "引数": { "remaining": "1手の残量", "tactical": "戦術局面か", "has_fast_expert": "高速 expert が登録済みか" },
  "戻り値": "経路",
  "副作用": "なし",
  "エラー": "なし"
} */
RouteKind choose_route(std::chrono::milliseconds remaining, bool tactical, bool has_fast_expert);

/* {
  "責務": "ExpertSearch: 局面と予算と取消しを受け取り、根の証拠を返す expert の探索",
  "補足": ["根手は USI 形式。合法手でない根手は失敗として扱う"]
} */
using ExpertSearch =
    std::function<RootEvidence(const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&, std::stop_token)>;

/* {
  "責務": "DecisionRecord: 1手の判断の記録（root evidence の記録）を保持する",
  "フィールド": {
    "sfen": "局面",
    "route": "選んだ経路",
    "run": "予算の割当、呼んだ expert の根の証拠、実行時間、統合結果",
    "chosen_expert": "着手に使った expert の識別子（fallback の時は空）",
    "move": "着手（USI）",
    "used_fallback": "どの証拠も使えず最初の合法手を返したか"
  }
} */
struct DecisionRecord {
    std::string sfen;
    RouteKind route = RouteKind::All;
    ExpertRunResult run;
    std::string chosen_expert;
    std::string move;
    bool used_fallback = false;
};

/* {
  "責務": "ConnectedExpertEngine: 登録した expert を予算内で呼んで着手を決める Engine（メリースライムの接続点）",
  "フィールド": {
    "experts_": "登録した expert（登録順。先頭が主 expert）",
    "decisions_": "手ごとの判断の記録",
    "stop_": "取消しの通知"
  },
  "補足": ["取消し後も合法手（fallback）を返す"]
} */
class ConnectedExpertEngine final : public kadoka::shogi::Engine {
  public:
    /* {
      "責務": "register_expert: expert を識別子と探索で登録する",
      "引数": { "expert_id": "識別子（空・重複は不可）", "search": "探索（空は不可）" },
      "戻り値": "なし",
      "副作用": "登録を1件追加する",
      "エラー": "不正な登録は std::invalid_argument"
    } */
    void register_expert(std::string expert_id, ExpertSearch search);

    /* {
      "責務": "set_stop_token: 以降の探索で使う取消しの通知を設定する",
      "引数": { "stop": "取消しの通知" },
      "戻り値": "なし",
      "副作用": "通知を保持する",
      "エラー": "なし"
    } */
    void set_stop_token(std::stop_token stop);

    /* {
      "責務": "decisions: 手ごとの判断の記録を返す",
      "引数": {},
      "戻り値": "記録（探索の順）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const std::vector<DecisionRecord>& decisions() const;

    /* {
      "責務": "name: Engine の名前を返す",
      "引数": {},
      "戻り値": "名前",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string name() const override;

    using kadoka::shogi::Engine::search;

    /* {
      "責務": "search: 経路を決めて expert を呼び、根の証拠を記録して着手を返す",
      "処理": [
        "1: 合法手が無ければ投了を返す",
        "2: 時間制限（無ければ kDefaultRemainingMs）と戦術局面かで経路を決める",
        "3: run_experts で呼び、select_root_evidence で選ぶ。選べなければ最初の合法手を使う",
        "4: 判断を記録する"
      ],
      "引数": { "position": "局面", "limits": "1手の時間・ノード・深さの制限（深さは各 expert へそのまま渡す）" },
      "戻り値": "着手。score_cp は採用した証拠がセンチポーンの時だけ設定する",
      "副作用": "expert を呼び、記録を追加する",
      "エラー": "時間制限が負なら std::invalid_argument"
    } */
    [[nodiscard]] kadoka::shogi::SearchResult search(const kadoka::shogi::Position& position,
                                                     const kadoka::shogi::SearchLimits& limits) override;

  private:
    /* {
      "責務": "Registered: 登録した expert の識別子と探索を保持する",
      "フィールド": { "id": "識別子", "search": "探索" }
    } */
    struct Registered {
        std::string id;
        ExpertSearch search;
    };

    std::vector<Registered> experts_;
    std::vector<DecisionRecord> decisions_;
    std::stop_token stop_;
};

} /* namespace kadoka::expert_connection */
