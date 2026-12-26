#pragma once

// 責務: おばけのヒイラギ（誤った移動規則を信じる公式AI）を、Core の Engine として動かす
// 依存: kadoka_shogi_core（局面・合法手・Engine 境界）、kadoka_shogi_best_manifest（Registry の個体情報）、
//       kadoka_shogi_obake_hiiragi（本人の規則による候補生成と同じライブラリ内の belief_rules）

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/obake_hiiragi/belief_rules.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::obake_hiiragi {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kObakeHiiragiId = "obake_hiiragi";

// 実装の版。設定や処理を変えたら上げ、個体の hash も変える
inline constexpr const char* kObakeHiiragiVersion = "v1";

/*
{
  "責務": { "ImpressionWeights": "盤面の素朴な印象（味方の囲み・見かけの駒取り・前進）の重みを保持する" },
  "フィールド": {
    "occupancy": "着手先の周囲にある味方の駒1つあたりの加点",
    "capture": "見かけの駒取り（着手先の敵の駒の簡易価値）への重み",
    "advance": "前進した段数1つあたりの加点"
  },
  "補足": ["重みの値は未確定（#470）。暫定の初期値であり、変えた時は設定の hash も変える"]
}
*/
struct ImpressionWeights {
    std::int64_t occupancy = 1; // 仮の値（#470）
    std::int64_t capture = 2; // 仮の値（#470）
    std::int64_t advance = 1; // 仮の値（#470）
};

/*
{
  "責務": { "HiiragiOptions": "ヒイラギの探索設定（seed・提出予算・印象の重み）を保持する" },
  "フィールド": {
    "seed": "同点の候補の順を決める乱数seed（同じseedなら同じ手を返す）",
    "max_submissions": "search の node_limit が無い時の Core への提出回数の上限（1以上。暫定値 #470）",
    "weights": "盤面の素朴な印象の重み"
  },
  "補足": ["既定値は暫定（#470）。時間制限・深さ制限は使わない（提出は高速な判定だけ）"]
}
*/
struct HiiragiOptions {
    std::uint64_t seed = 0;
    std::uint64_t max_submissions = 64; // 暫定値 #470
    ImpressionWeights weights{};
};

/*
{
  "責務": { "HiiraginStopReason": "ヒイラギが着手を決めた、または止まった理由を表す" },
  "値": {
    "Accepted": "Core が受理した手を選んだ",
    "CandidatesExhausted": "全候補を Core に提出し、すべて拒否された（投了相当。#470 で規約を承認待ち）",
    "NoCandidates": "本人の規則で作れる候補が無い（投了相当。#470 で規約を承認待ち）",
    "BudgetExhausted": "提出の予算を使い切り、候補が残っている",
    "Cancelled": "予算が0（node_limit または time_limit が0）のため提出していない"
  }
}
*/
enum class HiiraginStopReason : std::uint8_t {
    Accepted,
    CandidatesExhausted,
    NoCandidates,
    BudgetExhausted,
    Cancelled,
};

/*
{
  "責務": { "HiiragiAttempt": "Core に提出した1候補の記録（trace）を保持する" },
  "フィールド": {
    "move": "提出した候補手",
    "score": "盤面の印象による候補の評価値",
    "accepted": "Core が受理したなら true"
  }
}
*/
struct HiiragiAttempt {
    shogi::Move move{};
    std::int64_t score = 0;
    bool accepted = false;
};

/*
{
  "責務": { "HiiragiResult": "1回の着手決定の結果と、再現・検証に使う記録（trace）を保持する" },
  "フィールド": {
    "move": "受理された手（無ければ空）",
    "reason": "停止理由",
    "trace": "提出した候補の順（Core の判定を含む）",
    "submissions": "Core への提出回数",
    "score": "受理された手の印象の評価値（無ければ0）"
  }
}
*/
struct HiiragiResult {
    std::optional<shogi::Move> move{};
    HiiraginStopReason reason = HiiraginStopReason::NoCandidates;
    std::vector<HiiragiAttempt> trace{};
    std::uint64_t submissions = 0;
    std::int64_t score = 0;
};

// Core への提出の境界。true なら Core が受理した（合法）、false なら拒否
using CoreSubmitFn = std::function<bool(const shogi::Position&, const shogi::Move&)>;

/*
{
  "責務": { "ObakeHiiragiEngine": "本人の誤った規則で候補を作り、Core に提出して受理された手を指す Engine" },
  "処理": [
    "本人の規則で候補を作る（桂馬は含まない）",
    "盤面の素朴な印象で候補を順位付けする（同点は seed で決める）",
    "順に Core へ提出し、拒否されたら次の候補へ進む（有限回で止まる）",
    "受理された手を返す。候補が尽きた・予算が尽きた場合は投了相当の結果を返す"
  ],
  "フィールド": { "options_": "探索設定（構築時に固定）" },
  "補足": [
    "Core の合法手の一覧で候補を補正しない。合法手は提出の受理・拒否の判定にだけ使う",
    "違法な手は実行しない。正しいルールを候補生成へ逆入力しない"
  ]
}
*/
class ObakeHiiragiEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {
      "責務": { "ObakeHiiragiEngine": "探索設定を保持して Engine を作る" },
      "引数": { "options": "探索設定" },
      "戻り値": { "engine": "作った Engine" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "max_submissions が0の時" }
    }
    */
    explicit ObakeHiiragiEngine(HiiragiOptions options = {});

    /*
    {
      "責務": { "name": "Engine の表示名（Registry ID）を返す" },
      "戻り値": { "name": "obake_hiiragi" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面に対する着手を決め、Engine の結果に変換する" },
      "処理": ["choose を既定の Core（合法手の一覧）で呼ぶ", "受理された手は Move として返す", "受理されなければ Resign を返す"],
      "引数": { "position": "探索する局面（変更しない）", "limits": "制限（node_limit が提出の予算。0なら取消）" },
      "戻り値": { "result": "着手（投了相当なら Resign）、評価値、提出回数、停止理由の説明" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索 search(const SearchRequest&) を実装しているため true を返す" },
      "処理": ["常に true を返す"],
      "戻り値": { "aware": "履歴を読む実装なので true" },
      "副作用": {},
      "エラー": {},
      "補足": ["履歴による千日手・入玉の判定は #470 で未確定。現在は履歴の検証と trace への件数の記録のみ"]
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を受け、履歴を検証してから局面の探索を行う" },
      "処理": [
        "基底の互換アダプタで履歴の空と末尾の一致を検証する",
        "検証が通れば局面の探索（search(position, limits)）へ委譲する",
        "info に履歴の件数を追記する"
      ],
      "引数": { "request": "局面・制限・履歴をまとめた探索要求（変更しない）" },
      "戻り値": { "result": "局面の探索の結果。info に history 件数を含む" },
      "副作用": {},
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が request.position と一致しない" },
      "補足": ["履歴による千日手・入玉の判定は #470 で承認待ち（仕様不足）"]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": { "choose": "候補の順位付けと Core への提出を行い、受理された手と trace を返す" },
      "処理": [
        "取消（node_limit または time_limit が0）なら提出せず Cancelled を返す",
        "本人の規則で候補を作り、印象で順位付けする",
        "予算の範囲で候補を順に提出し、最初に受理された手を選ぶ"
      ],
      "引数": {
        "position": "局面（変更しない）",
        "limits": "制限",
        "core": "提出の判定。空なら Core の合法手の一覧で判定する"
      },
      "戻り値": { "result": "HiiragiResult（着手・停止理由・trace・提出回数）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] HiiragiResult choose(const shogi::Position& position, const shogi::SearchLimits& limits,
                                       const CoreSubmitFn& core = {}) const;

  private:
    HiiragiOptions options_;
};

/*
{
  "責務": { "make_obake_hiiragi_participant": "Registry に登録するおばけのヒイラギの競技個体を作る" },
  "処理": ["既定の設定から各 hash を作る", "個体のIDを計算する"],
  "引数": {},
  "戻り値": { "participant": "family・model・設定 hash と ID を設定した個体" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] kadoka::best::Participant make_obake_hiiragi_participant();

} // namespace kadoka::obake_hiiragi
