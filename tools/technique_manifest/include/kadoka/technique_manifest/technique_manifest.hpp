#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::technique {

/*
{
  "責務": { "Game": "Manifest が対象とするゲームを識別する" },
  "補足": ["値の文字列は manifest の JSON と一致する（例: shogi）"]
}
*/
enum class Game { shogi, othello, mahjong, chess, tetris };

/*
{
  "責務": { "InformationType": "手法が扱う情報の種類を識別する（#209 仮の値）" },
  "補足": ["perfect は完全情報、imperfect は不完全情報を表す"]
}
*/
enum class InformationType { perfect, imperfect };

/*
{
  "責務": { "Role": "手法が担う役割を識別する（#205 2.3）" }
}
*/
enum class Role { policy, value, q, search, evaluator, trainer, router, orchestrator, data };

/*
{
  "責務": { "Layer": "手法の層を識別する（#205 2.3）" }
}
*/
enum class Layer { raw, integrated, full, any };

/*
{
  "責務": { "Classification": "手法の分類（Pure / Reference / Learning）を識別する（#205 2.1）" }
}
*/
enum class Classification { pure, reference, learning };

/*
{
  "責務": { "LearningMode": "対局をまたぐ状態の持ち越しの有無を識別する（#205 2.2）" }
}
*/
enum class LearningMode { none, carry_over };

/*
{
  "責務": { "Cost": "学習または推論のコストの段階を識別する（#209 仮の値）" }
}
*/
enum class Cost { none, low, medium, high };

/*
{
  "責務": { "Device": "実行に使う装置を識別する" }
}
*/
enum class Device { cpu, gpu };

/*
{
  "責務": { "Weight": "実行形態の重さ（light / heavy）を識別する" }
}
*/
enum class Weight { light, heavy };

/*
{
  "責務": { "Stochasticity": "同じ入力での結果が決まるかを識別する" }
}
*/
enum class Stochasticity { deterministic, stochastic };

/*
{
  "責務": { "ReviewStatus": "横展開 Review（#77）の審査状態を識別する（#209 仮の値）" }
}
*/
enum class ReviewStatus { unreviewed, adopted, rejected, on_hold };

/*
{
  "責務": { "Variant": "CPU / GPU と light / heavy の実行形態を1つ表す" },
  "フィールド": {
    "name": "形態の名前（manifest 内で重複しない）",
    "device": "実行に使う装置",
    "weight": "実行形態の重さ"
  }
}
*/
struct Variant {
    std::string name;
    Device device = Device::cpu;
    Weight weight = Weight::light;
};

/*
{
  "責務": { "CheckpointSupport": "手法が checkpoint を使えるか、必要かを表す。実体のファイルは含めない" },
  "フィールド": {
    "supported": "checkpoint を読み書きできるか",
    "required": "checkpoint が無いと動かないか"
  }
}
*/
struct CheckpointSupport {
    bool supported = false;
    bool required = false;
};

/*
{
  "責務": { "IoContract": "手法の入出力の項目名を保持する（#205 4.2）" },
  "フィールド": {
    "input": "入力の項目名（固定集合から選ぶ）",
    "output": "出力の項目名（固定集合から選ぶ）"
  }
}
*/
struct IoContract {
    std::vector<std::string> input;
    std::vector<std::string> output;
};

/*
{
  "責務": { "SourceInfo": "手法の出典とライセンス表記を保持する" },
  "フィールド": {
    "project": "出典の名前（空不可）",
    "license": "ライセンス表記（空不可）",
    "reference": "出典の場所。不明なら空文字（#209 仮の値）"
  }
}
*/
struct SourceInfo {
    std::string project;
    std::string license;
    std::string reference;
};

/*
{
  "責務": { "ExperimentEvidence": "手法の実験の証拠を1件表す（#214 の記録への参照）" },
  "フィールド": {
    "id": "実験の識別子（空不可、manifest 内で重複しない）",
    "summary": "実験の要約（空不可）"
  }
}
*/
struct ExperimentEvidence {
    std::string id;
    std::string summary;
};

/*
{
  "責務": { "TechniqueManifest": "AI手法1件の Manifest v1 の値を保持する。checkpoint の実体は含めない（#209）" },
  "フィールド": {
    "format": "形式の識別子（kadoka.technique_manifest.v1 固定）",
    "technique_id": "手法の識別子（family.technique）",
    "version": "手法の版（major.minor.patch）",
    "applicable_games": "適用できるゲーム",
    "information_type": "情報の種類",
    "roles": "役割",
    "layer": "層",
    "classification": "分類（Pure / Reference / Learning）",
    "learning": "対局をまたぐ状態の持ち越し",
    "trainer_ref": "使う Trainer の technique_id。無ければ empty",
    "training_required": "学習が必要か",
    "training_cost": "学習のコスト",
    "inference_cost": "推論のコスト",
    "variants": "実行形態の一覧",
    "stochasticity": "乱数性",
    "confidence_support": "確信度を返すか",
    "checkpoint_support": "checkpoint の対応",
    "io_contract": "入出力の契約",
    "strengths": "強み",
    "failure_modes": "弱点",
    "adapter_capabilities": "対応する Game Adapter の機能",
    "source": "出典とライセンス",
    "experiment_evidence": "実験の証拠",
    "cross_game_review_status": "横展開 Review の審査状態"
  },
  "補足": ["検査規則は設計書 doc/ai/TECHNIQUE_MANIFEST_V1.md の5節を正本とする"]
}
*/
struct TechniqueManifest {
    std::string format = "kadoka.technique_manifest.v1";
    std::string technique_id;
    std::string version;
    std::vector<Game> applicable_games;
    InformationType information_type = InformationType::perfect;
    std::vector<Role> roles;
    Layer layer = Layer::full;
    Classification classification = Classification::pure;
    LearningMode learning = LearningMode::none;
    std::optional<std::string> trainer_ref;
    bool training_required = false;
    Cost training_cost = Cost::none;
    Cost inference_cost = Cost::none;
    std::vector<Variant> variants;
    Stochasticity stochasticity = Stochasticity::deterministic;
    bool confidence_support = false;
    CheckpointSupport checkpoint_support;
    IoContract io_contract;
    std::vector<std::string> strengths;
    std::vector<std::string> failure_modes;
    std::vector<std::string> adapter_capabilities;
    SourceInfo source;
    std::vector<ExperimentEvidence> experiment_evidence;
    ReviewStatus cross_game_review_status = ReviewStatus::unreviewed;
};

/*
{
  "責務": { "validate_manifest": "Manifest の制約（検査規則 V1〜V13）を検査し、違反の一覧を返す" },
  "処理": [
    "形式・識別子・版の形式を検査する",
    "一覧の空・重複と固定集合への所属を検査する",
    "分類・学習・checkpoint・コストの組み合わせを検査する",
    "出典・実験の証拠・審査状態を検査する",
    "文字列の UTF-8 を検査する"
  ],
  "引数": { "manifest": "検査する Manifest" },
  "戻り値": { "errors": "違反の説明（フィールド名つき）。空なら問題なし" }
}
*/
[[nodiscard]] std::vector<std::string> validate_manifest(const TechniqueManifest& manifest);

/*
{
  "責務": { "serialize_manifest": "検査済みの Manifest を固定順序の JSON 文字列へ変換する" },
  "処理": ["validate_manifest で検査する", "固定の項目順で JSON を組み立てる", "文字列を JSON の規則で escape する"],
  "引数": { "manifest": "JSON にする Manifest" },
  "戻り値": { "json": "Manifest の JSON 文字列" },
  "エラー": { "std::invalid_argument": "検査に違反する Manifest" }
}
*/
[[nodiscard]] std::string serialize_manifest(const TechniqueManifest& manifest);

/*
{
  "責務": { "deserialize_manifest": "JSON 文字列から Manifest を読み込み、検査する" },
  "処理": [
    "JSON 構文と入力サイズを検査する（上限は 1 MiB。#209 仮の値）",
    "未知のキーと型の違いを拒否しながら項目を読む",
    "列挙値を名前から変換する",
    "validate_manifest で検査する"
  ],
  "引数": { "json": "読み込む JSON 文字列" },
  "戻り値": { "manifest": "読み込んで検査済みの Manifest" },
  "エラー": { "std::runtime_error": "構文・上限・未知のキー・型の違い・未知の列挙値・検査違反のいずれか" }
}
*/
[[nodiscard]] TechniqueManifest deserialize_manifest(std::string_view json);

} // namespace kadoka::technique
