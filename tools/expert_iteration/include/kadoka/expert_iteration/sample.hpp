#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "教師（Expert/Search/メリースライム等）の出所・設定・信頼度を、教師の出力と一緒に保持する",
  "フィールド": {
    "teacher_id": "教師の識別子（例: alpha_beta_depth）",
    "teacher_version": "教師の版。世代ごとに固定する",
    "config_hash": "教師設定の指紋",
    "depth": "評価を得た探索深さ",
    "nodes": "評価に使ったノード数",
    "time_ms": "評価に使った時間（ミリ秒）",
    "confidence": "教師自身の確信度（0から1）",
    "disagreement": "他教師との不一致度（0から1）",
    "forced": "戦術的に強制された局面なら真"
  },
  "補足": "Issue #313 の Teacher output != truth に従い、出力を正解として扱わない"
}
*/
struct TeacherProvenance {
    std::string teacher_id;
    std::string teacher_version;
    std::string config_hash;
    std::uint32_t depth = 0;
    std::uint64_t nodes = 0;
    std::uint64_t time_ms = 0;
    double confidence = 0.0;
    double disagreement = 0.0;
    bool forced = false;
};

/*
{
  "責務": "教師が返した1つの候補着手と、その探索分布上の重みを表す",
  "フィールド": {
    "action_index": "方策空間内の着手番号",
    "action": "監査用の着手表記（USI など）",
    "visits": "探索の訪問数または割当重み（0以上）",
    "q": "候補の評価（-1から1）"
  }
}
*/
struct CandidateTarget {
    std::uint32_t action_index = 0;
    std::string action;
    double visits = 0.0;
    double q = 0.0;
};

/*
{
  "責務": "1局面分の Expert Iteration の学習サンプル（改善後の soft policy と value、教師の出所）を保持する",
  "フィールド": {
    "position_key": "局面の識別子",
    "league_id": "出所の自己リーグID。公式リーグ外の棋譜は受け付けない",
    "participant_id": "出所の個体ID",
    "features": "Student の入力特徴量",
    "candidates": "教師が返した候補着手の一覧",
    "value_target": "改善後の価値（-1から1）",
    "game_result": "最終結果（手番側視点、-1・0・1）。無い場合は空",
    "provenance": "教師の出所と信頼度"
  }
}
*/
struct ExItSample {
    std::string position_key;
    std::string league_id;
    std::string participant_id;
    std::vector<float> features;
    std::vector<CandidateTarget> candidates;
    double value_target = 0.0;
    std::optional<double> game_result;
    TeacherProvenance provenance;
};

/*
{
  "責務": "サンプル検証の結果（可否と理由）を保持する",
  "フィールド": {
    "ok": "検証を通過したら真",
    "reason": "失敗時の理由コード。成功時は空"
  }
}
*/
struct ValidationResult {
    bool ok = false;
    std::string reason;
};

/*
{
  "責務": "自己リーグの名簿を保持し、そのリーグ由来のサンプルだけを受理する方針を表す",
  "フィールド": {
    "league_id": "自己リーグの識別子",
    "participants": "リーグに属する個体ID の集合"
  },
  "補足": "Issue #313 の「全AIの棋譜を全AIに与えない」を満たすため、名簿外の個体の出所は拒否する"
}
*/
struct LeagueRoster {
    std::string league_id;
    std::unordered_set<std::string> participants;
};

/*
{
  "責務": "サンプルが学習に使える形か（有限値、範囲、方策空間内の番号、出所）を検証する",
  "処理": [
    "1: 局面・リーグ・個体の識別子が空でないか見る",
    "2: 特徴量の次元が feature_dim と一致するか見る",
    "3: 候補が空でなく、着手番号が方策空間内で重複しないか見る",
    "4: 訪問数の総和が正であり、各値が有限かつ非負か見る",
    "5: value・q・confidence・disagreement が有限で範囲内か見る"
  ],
  "引数": {
    "sample": "検証するサンプル",
    "policy_size": "方策空間の大きさ",
    "feature_dim": "特徴量の次元"
  },
  "戻り値": "検証結果（ok と reason）"
}
*/
ValidationResult validate_sample(const ExItSample& sample, std::size_t policy_size, std::size_t feature_dim);

/*
{
  "責務": "候補の訪問数から、方策空間上の正規化済み soft policy（総和1）を作る",
  "処理": [
    "1: 方策空間の大きさの 0 配列を作る",
    "2: 各候補の訪問数を総和で割って対応する番号へ入れる"
  ],
  "引数": {
    "sample": "検証済みのサンプル（訪問数の総和は正であること）",
    "policy_size": "方策空間の大きさ"
  },
  "戻り値": "方策空間の長さの soft policy（float）"
}
*/
std::vector<float> dense_soft_policy(const ExItSample& sample, std::size_t policy_size);

/*
{
  "責務": "名簿外の個体や別リーグ由来のサンプルを拒否し、自己リーグ由来だけを通す",
  "処理": [
    "1: サンプルの league_id が名簿の league_id と一致するか見る",
    "2: participant_id が名簿に含まれるか見る"
  ],
  "引数": {
    "sample": "判定するサンプル",
    "roster": "自己リーグの名簿"
  },
  "戻り値": "受理なら ok、拒否なら理由コード（foreign_league・foreign_participant）を持つ結果"
}
*/
ValidationResult accept_for_own_league(const ExItSample& sample, const LeagueRoster& roster);

} // namespace kadoka::expert_iteration
