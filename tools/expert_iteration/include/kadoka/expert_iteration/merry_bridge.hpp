#pragma once

#include "kadoka/expert_iteration/gate.hpp"
#include "kadoka/expert_iteration/sample.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::expert_iteration {

/*
{
  "責務": "賢者メリースライム（教師）へ、局面の再解析を依頼する内容を保持する",
  "フィールド": {
    "position_key": "依頼する局面の識別子",
    "nodes": "探索ノード予算",
    "generation_id": "依頼元の世代番号（教師版の固定に使う）"
  }
}
*/
struct TeacherRequest {
    std::string position_key;
    std::uint64_t nodes = 0;
    std::uint32_t generation_id = 0;
};

/*
{
  "責務": "Student を、メリースライムの cheap Expert（prior）として登録するための記述を保持する",
  "フィールド": {
    "expert_id": "Expert の識別子",
    "generation_id": "Student の世代番号",
    "checkpoint_sha": "Student の指紋",
    "cost_ms": "1局面あたりの費用（ミリ秒）",
    "accuracy": "過去精度（0から1）。校正前は呼び出し側が与えない"
  }
}
*/
struct CheapExpertDescriptor {
    std::string expert_id;
    std::uint32_t generation_id = 0;
    std::string checkpoint_sha;
    double cost_ms = 0.0;
    double accuracy = 0.0;
};

/*
{
  "責務": "メリースライムの応答の復号結果（サンプルまたは失敗理由）を保持する",
  "フィールド": {
    "ok": "復号と検証が通れば真",
    "sample": "復号したサンプル",
    "error": "失敗理由"
  }
}
*/
struct DecodeResult {
    bool ok = false;
    ExItSample sample;
    std::string error;
};

/*
{
  "責務": "依頼を、タブ区切りの行の形式へ符号化する",
  "処理": ["1: 見出し行を書く", "2: 局面・ノード・世代を1行ずつ書く"],
  "引数": {"request": "依頼"},
  "戻り値": "符号化した文字列"
}
*/
std::string encode_teacher_request(const TeacherRequest& request);

/*
{
  "責務": "サンプルを、メリースライムの応答の行形式へ符号化する（往復検証と記録に使う）",
  "処理": ["1: 局面・リーグ・個体を書く", "2: 特徴量をビット列で書く", "3: 教師情報と候補を書く"],
  "引数": {"sample": "符号化するサンプル"},
  "戻り値": "符号化した文字列"
}
*/
std::string encode_teacher_response(const ExItSample& sample);

/*
{
  "責務": "メリースライムの応答を復号し、Expert Iteration の検証（形式・範囲・方策空間）を通す",
  "処理": ["1: 行を読み、未知の行や欠けた行を失敗にする", "2: 数値とビット列を復元する", "3: validate_sample で検証する"],
  "引数": {"text": "応答の文字列", "policy_size": "方策空間の大きさ", "feature_dim": "特徴量の次元"},
  "戻り値": "復号結果"
}
*/
DecodeResult decode_teacher_response(const std::string& text, std::size_t policy_size, std::size_t feature_dim);

/*
{
  "責務": "Student の記述を、教師ルーターが選べる教師の候補へ変換する",
  "処理": ["1: expert_id を teacher_id にする", "2: 費用と精度を写す"],
  "引数": {"expert": "Student の記述"},
  "戻り値": "教師の候補"
}
*/
TeacherOption to_teacher_option(const CheapExpertDescriptor& expert);

} // namespace kadoka::expert_iteration
