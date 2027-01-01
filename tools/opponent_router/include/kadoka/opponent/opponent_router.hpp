#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::opponent {

/*
{
  "責務": { "OpponentModel": "相手の観測された行動カテゴリの頻度から、搾取の根拠となる事後分布と信頼度を推定する。相手IDは使わない" },
  "フィールド": {
    "category_count": "行動カテゴリの数（2以上）",
    "prior_count": "各カテゴリへ与える事前の擬似観測数（0より大きい有限値）",
    "sample_scale": "観測数の信頼度を立ち上げる基準（観測数がこの値の時に信頼度の観測要因は0.5）",
    "counts": "カテゴリごとの観測回数",
    "total": "観測回数の合計"
  },
  "処理": [
    "観測されたカテゴリを数える",
    "事前分布を加えた事後平均を求める",
    "最大カテゴリの偏りを正規化する",
    "観測数の要因と偏りを掛けて信頼度を返す"
  ]
}
*/
class OpponentModel {
  public:
    /*
    {
      "責務": { "OpponentModel": "カテゴリ数と事前・基準値を受け取り、空の観測から始める" },
      "処理": [
        "カテゴリ数が2以上であることを検証する",
        "事前擬似観測数と基準観測数が有限で正であることを検証する",
        "全カテゴリの観測回数を0で初期化する"
      ],
      "引数": {
        "category_count": "行動カテゴリの数",
        "prior_count": "各カテゴリへ与える事前の擬似観測数",
        "sample_scale": "観測数の信頼度を立ち上げる基準"
      },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "カテゴリ数が2未満、または数値が有限で正でない" }
    }
    */
    explicit OpponentModel(std::size_t category_count, double prior_count = 1.0, double sample_scale = 20.0);

    /*
    {
      "責務": { "observe": "相手が行ったカテゴリの行動を1回分として記録する" },
      "処理": [
        "カテゴリ番号が範囲内であることを検証する",
        "そのカテゴリの観測回数と合計を1増やす"
      ],
      "引数": { "category": "観測された行動カテゴリ（0からcategory_count-1）" },
      "戻り値": {},
      "副作用": { "counts": "該当カテゴリの観測回数を増やす", "total": "合計を増やす" },
      "エラー": { "std::invalid_argument": "カテゴリ番号が範囲外" }
    }
    */
    void observe(std::size_t category);

    /*
    {
      "責務": { "reset": "観測を消し、新しい対局の相手として推定を始め直す" },
      "処理": ["全カテゴリの観測回数と合計を0に戻す"],
      "引数": {},
      "戻り値": {},
      "副作用": { "counts": "全て0にする", "total": "0にする" }
    }
    */
    void reset();

    /*
    {
      "責務": { "category_count": "行動カテゴリの数を返す" },
      "処理": ["保持しているカテゴリ数を返す"],
      "引数": {},
      "戻り値": { "category_count": "カテゴリ数" }
    }
    */
    [[nodiscard]] std::size_t category_count() const;

    /*
    {
      "責務": { "observation_count": "記録された観測の合計を返す" },
      "処理": ["合計観測回数を返す"],
      "引数": {},
      "戻り値": { "observation_count": "観測回数の合計" }
    }
    */
    [[nodiscard]] std::uint64_t observation_count() const;

    /*
    {
      "責務": { "posterior": "事前分布を加えた各カテゴリの推定確率を返す" },
      "処理": [
        "各カテゴリの観測回数に事前擬似観測数を加える",
        "全体の和で割って確率にする"
      ],
      "引数": {},
      "戻り値": { "posterior": "カテゴリごとの推定確率（合計1）" }
    }
    */
    [[nodiscard]] std::vector<double> posterior() const;

    /*
    {
      "責務": { "top_category": "推定確率が最大のカテゴリを返す" },
      "処理": [
        "事後分布を求める",
        "最大値を持つ最小の番号を返す（同値は先頭を採る）"
      ],
      "引数": {},
      "戻り値": { "top_category": "最も多く行う行動カテゴリ" }
    }
    */
    [[nodiscard]] std::size_t top_category() const;

    /*
    {
      "責務": { "skew": "最大カテゴリの偏りを0から1へ正規化して返す。一様分布なら0" },
      "処理": [
        "最大の事後確率から一様分布の1/Kを引く",
        "最大の偏り（1-1/K）で割って0から1へ正規化する"
      ],
      "引数": {},
      "戻り値": { "skew": "0から1の偏り" }
    }
    */
    [[nodiscard]] double skew() const;

    /*
    {
      "責務": { "confidence": "観測数と偏りから、搾取の根拠としての信頼度（0から1）を返す" },
      "処理": [
        "観測数の要因 n / (n + sample_scale) を求める",
        "偏りを掛ける",
        "0から1の値として返す"
      ],
      "引数": {},
      "戻り値": { "confidence": "0から1の信頼度。観測が無ければ0" },
      "補足": [
        "観測が無い相手は信頼度0になり、ルーターはrobust側へ戻す",
        "相手IDは使わず、観測された行動の頻度だけから計算する"
      ]
    }
    */
    [[nodiscard]] double confidence() const;

  private:
    std::size_t category_count_;
    double prior_count_;
    double sample_scale_;
    std::vector<std::uint64_t> counts_;
    std::uint64_t total_ = 0;
};

/*
{
  "責務": { "RouterConfig": "搾取へ切り替える信頼度の条件を保持する" },
  "フィールド": {
    "min_observations": "搾取を許す最低観測回数",
    "min_confidence": "搾取を許す最低信頼度（0から1）"
  },
  "補足": [
    "既定値は最低30回の観測と信頼度0.5を要求する",
    "信頼度は観測数の要因と偏りの積で、観測数の要因は sample_scale=20 のとき観測20回で0.5になる"
  ]
}
*/
struct RouterConfig {
    std::uint64_t min_observations = 30;
    double min_confidence = 0.5;
};

/*
{
  "責務": { "ExploitBudget": "搾取の使用回数と、搾取による損失の上限を保持する" },
  "フィールド": {
    "max_exploit_decisions": "1対局で搾取手を選べる回数の上限",
    "max_deficit": "搾取の結果が基準を下回った累積量の上限。超えるとrollbackする（0以上の有限値）"
  }
}
*/
struct ExploitBudget {
    std::uint32_t max_exploit_decisions = 100;
    double max_deficit = 1.0;
};

/*
{
  "責務": { "RouteReason": "ルーターが搾取・robustのどちらを選んだ理由を表す" },
  "フィールド": {
    "kNoExploitCandidate": "搾取手の候補が無い",
    "kRolledBack": "損失の累積が上限を超えたため、この対局では搾取を停止している",
    "kBudgetExhausted": "搾取の使用回数の上限に達した",
    "kUnknownOpponent": "相手の観測が1回も無い",
    "kInsufficientObservations": "観測回数が最低値に達していない",
    "kLowConfidence": "信頼度が最低値に達していない",
    "kConfidenceGatePassed": "信頼度の条件を満たし、搾取を選んだ"
  }
}
*/
enum class RouteReason {
    kNoExploitCandidate,
    kRolledBack,
    kBudgetExhausted,
    kUnknownOpponent,
    kInsufficientObservations,
    kLowConfidence,
    kConfidenceGatePassed,
};

/*
{
  "責務": { "RouteDecision": "1手の振り分け結果と、その根拠となる信頼度を保持する" },
  "フィールド": {
    "use_exploit": "trueなら搾取手、falseならrobust（基準）手を使う",
    "reason": "振り分けの理由",
    "confidence": "判定時点の相手モデルの信頼度（0から1）"
  }
}
*/
struct RouteDecision {
    bool use_exploit = false;
    RouteReason reason = RouteReason::kUnknownOpponent;
    double confidence = 0.0;
};

/*
{
  "責務": { "ExploitRouter": "相手モデルの信頼度、搾取の使用回数、損失の累積から、搾取とrobustのどちらを使うかを決め、結果で予算と停止を管理する" },
  "フィールド": {
    "config_": "信頼度の条件",
    "budget_": "搾取の上限",
    "exploit_used_": "この対局で搾取手を選んだ回数",
    "deficit_": "搾取の結果が基準を下回った累積量",
    "rolled_back_": "損失の上限を超えて搾取を停止しているか"
  },
  "処理": [
    "搾取の候補の有無を確かめる",
    "rollback済みか、使用回数の上限に達したかを確かめる",
    "相手の観測数と信頼度の条件を確かめる",
    "条件を満たす時だけ搾取を選び、使用回数を増やす",
    "結果の損失を累積し、上限を超えたらrollbackする"
  ]
}
*/
class ExploitRouter {
  public:
    /*
    {
      "責務": { "ExploitRouter": "条件と上限を受け取り、対局の開始状態を作る" },
      "処理": [
        "信頼度の条件が0から1の有限値であることを検証する",
        "損失の上限が0以上の有限値であることを検証する",
        "使用回数と損失を0で初期化する"
      ],
      "引数": {
        "config": "信頼度の条件",
        "budget": "搾取の上限"
      },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "条件または上限が無効な値" }
    }
    */
    ExploitRouter(RouterConfig config, ExploitBudget budget);

    /*
    {
      "責務": { "route": "この手で搾取とrobustのどちらを使うかを決め、搾取を選んだ時は使用回数を増やす" },
      "処理": [
        "搾取の候補が無ければrobustを選ぶ",
        "rollback済みならrobustを選ぶ",
        "使用回数が上限に達していればrobustを選ぶ",
        "観測が無ければ未知相手としてrobustを選ぶ",
        "観測回数と信頼度が条件に届かなければrobustを選ぶ",
        "条件を満たせば搾取を選び、使用回数を増やす"
      ],
      "引数": {
        "model": "相手の行動から推定したモデル",
        "exploit_available": "搾取手の候補があるか"
      },
      "戻り値": { "decision": "搾取かrobustか、その理由、判定時の信頼度" },
      "副作用": { "exploit_used_": "搾取を選んだ時だけ1増やす" }
    }
    */
    [[nodiscard]] RouteDecision route(const OpponentModel& model, bool exploit_available);

    /*
    {
      "責務": { "record_outcome": "搾取手の結果を、robust手の期待値との差として受け取り、損失を累積する" },
      "処理": [
        "差が有限であることを検証する",
        "差が負の時だけ損失の累積へ加える",
        "累積が上限を超えたらrollbackする"
      ],
      "引数": { "exploit_minus_robust": "搾取手の結果から、robust手の期待値を引いた差（正なら搾取が有利）" },
      "戻り値": {},
      "副作用": { "deficit_": "負の差を加算する", "rolled_back_": "累積が上限を超えたらtrueにする" },
      "エラー": { "std::invalid_argument": "差が有限でない" }
    }
    */
    void record_outcome(double exploit_minus_robust);

    /*
    {
      "責務": { "reset": "新しい対局を始めるため、使用回数・損失・rollbackを初期化する" },
      "処理": ["使用回数と損失を0にし、rollbackを解除する"],
      "引数": {},
      "戻り値": {},
      "副作用": { "exploit_used_": "0にする", "deficit_": "0にする", "rolled_back_": "falseにする" }
    }
    */
    void reset();

    /*
    {
      "責務": { "exploit_used": "この対局で搾取手を選んだ回数を返す" },
      "処理": ["使用回数を返す"],
      "引数": {},
      "戻り値": { "exploit_used": "搾取手を選んだ回数" }
    }
    */
    [[nodiscard]] std::uint32_t exploit_used() const;

    /*
    {
      "責務": { "deficit": "搾取の結果が基準を下回った累積量を返す" },
      "処理": ["累積量を返す"],
      "引数": {},
      "戻り値": { "deficit": "0以上の累積量" }
    }
    */
    [[nodiscard]] double deficit() const;

    /*
    {
      "責務": { "rolled_back": "損失の上限を超えて搾取を停止しているかを返す" },
      "処理": ["rollback状態を返す"],
      "引数": {},
      "戻り値": { "rolled_back": "停止中ならtrue" }
    }
    */
    [[nodiscard]] bool rolled_back() const;

  private:
    RouterConfig config_;
    ExploitBudget budget_;
    std::uint32_t exploit_used_ = 0;
    double deficit_ = 0.0;
    bool rolled_back_ = false;
};

} /* namespace kadoka::opponent */
