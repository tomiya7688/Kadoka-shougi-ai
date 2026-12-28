#pragma once

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/best/participant_registry.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::preset_catalog {

/*
{
  "責務": {
    "PresetEntry": "Technique Presetの manifest と、任意の重い追加 config を保持する"
  },
  "フィールド": {
    "manifest": "検証済みの Preset manifest（config が軽量の既定値）",
    "heavy_config": "重い設定のJSONオブジェクト文字列。空なら重い設定は無い"
  }
}
*/
struct PresetEntry {
    kadoka::shogi::ai_package::PresetManifest manifest{};
    std::string heavy_config{};
};

/*
{
  "責務": {
    "OfficialAiEntry": "名前付き公式AIを、Technique ID とは別の ID と部品 Preset の組として保持する"
  },
  "フィールド": {
    "official_id": "公式AI ID（Technique ID と同じ名前空間に置かない。'official-' で始める）",
    "display_name": "表示名",
    "version": "公式AIの版（参考 Preset の版とは別）",
    "component_ids": "部品として使う Technique ID の一覧",
    "component_configs": "部品ごとの config 上書き（JSONオブジェクト文字列）。空なら既定値"
  }
}
*/
struct OfficialAiEntry {
    std::string official_id{};
    std::string display_name{};
    std::string version{};
    std::vector<std::string> component_ids{};
    std::vector<std::string> component_configs{};
};

/*
{
  "責務": {
    "PresetCatalog": "Technique Preset を Technique ID で登録・検索・絞り込みする。公式AIの情報を一切参照しない"
  },
  "補足": [
    "kind が technique の manifest だけを登録できる",
    "同じ ID の二重登録は拒否する"
  ]
}
*/
class PresetCatalog {
  public:
    /*
    {
      "責務": {
        "register_preset": "Technique Preset を検証して登録する"
      },
      "引数": {
        "entry": "登録する Preset（manifest 検証済みであること）"
      },
      "処理": [
        "manifest を validate_preset_manifest で検査する",
        "kind が technique であることを確認する",
        "heavy_config が空でなければJSONオブジェクト形式（先頭 { と末尾 }）であることを確認する",
        "ID が重複していないことを確認して登録する"
      ],
      "エラー": {
        "std::invalid_argument": "検証失敗、technique 以外、heavy_config 不正、ID 重複"
      }
    }
    */
    void register_preset(PresetEntry entry);

    /*
    {
      "責務": {
        "find": "Technique ID から Preset を検索する"
      },
      "引数": {
        "id": "Technique ID"
      },
      "戻り値": {
        "entry": "見つかった Preset へのポインタ。無ければ nullptr"
      }
    }
    */
    [[nodiscard]] const PresetEntry* find(const std::string& id) const noexcept;

    /*
    {
      "責務": {
        "list": "登録済みの Technique ID を ID 順に返す"
      },
      "戻り値": {
        "ids": "ID 一覧"
      }
    }
    */
    [[nodiscard]] std::vector<std::string> list() const;

    /*
    {
      "責務": {
        "find_compatible": "指定したゲームと、アダプタが持つ機能に対応できる Preset の ID を返す"
      },
      "引数": {
        "game": "ゲーム名",
        "adapter_capabilities": "アダプタが提供できる機能の一覧"
      },
      "戻り値": {
        "ids": "compatible_games に game を含み、required_capabilities が全て満たされる Preset の ID（ID 順）"
      }
    }
    */
    [[nodiscard]] std::vector<std::string> find_compatible(const std::string& game,
                                                           const std::vector<std::string>& adapter_capabilities) const;

  private:
    std::map<std::string, PresetEntry> entries_;
};

/*
{
  "責務": {
    "OfficialAiCatalog": "公式AIを公式AI IDで登録する。部品は PresetCatalog に存在する Technique ID だけを参照できる"
  }
}
*/
class OfficialAiCatalog {
  public:
    /*
    {
      "責務": {
        "register_official": "公式AIを検証して登録する"
      },
      "引数": {
        "entry": "登録する公式AI",
        "presets": "部品の存在確認に使う Preset カタログ"
      },
      "処理": [
        "official_id が 'official-' で始まり、英小文字・数字・ハイフン・アンダースコアだけであることを確認する",
        "official_id が Technique ID と衝突しないことを確認する",
        "version が空でなく、部品が1件以上あり、component_configs の数が component_ids と同じか空であることを確認する",
        "全部品が presets に存在することを確認する"
      ],
      "エラー": {
        "std::invalid_argument": "上記のいずれかに違反、または official_id の重複"
      }
    }
    */
    void register_official(OfficialAiEntry entry, const PresetCatalog& presets);

    /*
    {
      "責務": {
        "find": "公式AI ID から公式AIを検索する"
      },
      "引数": {
        "official_id": "公式AI ID"
      },
      "戻り値": {
        "entry": "見つかった公式AIへのポインタ。無ければ nullptr"
      }
    }
    */
    [[nodiscard]] const OfficialAiEntry* find(const std::string& official_id) const noexcept;

  private:
    std::map<std::string, OfficialAiEntry> entries_;
};

/*
{
  "責務": {
    "ConfigChoice": "Preset の config として軽量の既定値と重い追加 config のどちらを使うかを表す"
  }
}
*/
enum class ConfigChoice {
    lightweight,
    heavy,
};

/*
{
  "責務": {
    "resolve_config": "Preset の config を選択に従って返す"
  },
  "引数": {
    "entry": "対象の Preset",
    "choice": "軽量の既定値か、重い追加 config か"
  },
  "戻り値": {
    "config": "JSONオブジェクト文字列。heavy は heavy_config を使い、無ければ例外"
  },
  "エラー": {
    "std::invalid_argument": "heavy を選んだが heavy_config が無い"
  }
}
*/
[[nodiscard]] std::string resolve_config(const PresetEntry& entry, ConfigChoice choice);

/*
{
  "責務": {
    "can_start_training": "Preset が未学習の状態から学習を始められるかを返す"
  },
  "引数": {
    "manifest": "対象の manifest"
  },
  "戻り値": {
    "ok": "learning が trainable なら true（none と fixed は false）"
  }
}
*/
[[nodiscard]] bool can_start_training(const kadoka::shogi::ai_package::PresetManifest& manifest) noexcept;

/*
{
  "責務": {
    "export_official_reference": "公式AIの設定を、公式 checkpoint・version と区別した参考 Preset として書き出す"
  },
  "引数": {
    "official": "書き出す公式AI",
    "presets": "部品の manifest を引く Preset カタログ",
    "game": "参考 Preset が対応するゲーム"
  },
  "戻り値": {
    "entry": "kind が official_reference の Preset。id は 'ref_' + official_id（ハイフンはアンダースコアへ）、version は 'ref-1'。config は部品 ID と上書き config の一覧"
  },
  "処理": [
    "全部品が game に対応することを確認する",
    "required_capabilities は部品の和集合、learning は部品に trainable があれば trainable、全て fixed なら fixed、それ以外は none とする",
    "公式AIの version は config の source_version に記録するだけで、参考 Preset の version には使わない"
  ],
  "エラー": {
    "std::invalid_argument": "部品が見つからない、または game に対応しない"
  }
}
*/
[[nodiscard]] PresetEntry export_official_reference(const OfficialAiEntry& official, const PresetCatalog& presets,
                                                    const std::string& game);

/*
{
  "責務": {
    "CustomAiPart": "custom AI の部品1件（Technique ID と config の選択）"
  }
}
*/
struct CustomAiPart {
    std::string preset_id{};
    ConfigChoice choice{ConfigChoice::lightweight};
};

/*
{
  "責務": {
    "make_custom_participant": "Preset を組み合わせた custom AI を、AI Pool（ParticipantRegistry）へ登録できる個体として作る"
  },
  "引数": {
    "name": "custom AI の名前（英小文字・数字・ハイフン・アンダースコア）",
    "parts": "部品の一覧（1件以上）",
    "presets": "Preset カタログ",
    "game": "対象のゲーム"
  },
  "戻り値": {
    "participant": "kind が experimental、family が 'custom' の個体。ID は設定から再現可能に生成済み"
  },
  "処理": [
    "全部品が存在し game に対応することを確認する",
    "部品の Technique ID と選択した config から search / orchestrator の設定 hash を作る",
    "名前（model_id）に公式AIの ID は使えない（'official-' で始まる名前は拒否）"
  ],
  "エラー": {
    "std::invalid_argument": "名前不正、部品なし、部品が不明または非対応、config 不正"
  }
}
*/
[[nodiscard]] kadoka::best::Participant make_custom_participant(const std::string& name,
                                                                const std::vector<CustomAiPart>& parts,
                                                                const PresetCatalog& presets, const std::string& game);

/*
{
  "責務": {
    "load_preset_config": "config ファイル（JSON）の内容から Technique Preset を読み込み、カタログへ登録する"
  },
  "引数": {
    "json": "config の JSON 文字列。{\"schema\":\"kadoka.preset_config\",\"schema_version\":1,\"presets\":[{\"manifest\":{...},\"heavy_config\":{...}}]} の形（heavy_config は任意）",
    "catalog": "登録先のカタログ"
  },
  "処理": [
    "schema 名と schema_version（1のみ）を確認し、未知の項目を拒否する",
    "各 manifest を deserialize_preset_manifest で検証し、register_preset の契約（technique のみ、ID 重複拒否）で登録する",
    "全件が通った時だけカタログへ反映する（途中で失敗したら catalog は変わらない）"
  ],
  "副作用": { "catalog": "成功時だけ Preset が追加される" },
  "エラー": {
    "std::invalid_argument": "構文、schema、版、型、未知の項目、manifest 不正、重複、非 technique、heavy_config 不正のいずれか"
  }
}
*/
void load_preset_config(const std::string& json, PresetCatalog& catalog);

/*
{
  "責務": {
    "load_preset_config_file": "config ファイルを読み、load_preset_config で登録する"
  },
  "引数": { "path": "config ファイルのパス", "catalog": "登録先のカタログ" },
  "副作用": { "ファイル": "読み取りのみ" },
  "エラー": { "std::invalid_argument": "ファイルを開けない、または内容が不正" }
}
*/
void load_preset_config_file(const std::string& path, PresetCatalog& catalog);

/*
{
  "責務": {
    "make_selection_participant": "GUI が出力した kadoka.preset_selection の JSON から、custom AI の個体を作る（AI Pool へ登録できる形）"
  },
  "引数": {
    "json": "{\"schema\":\"kadoka.preset_selection\",\"schema_version\":1,\"name\":...,\"parts\":[{\"preset_id\":...,\"config\":\"lightweight\"|\"heavy\"}]} の文字列",
    "presets": "Preset カタログ",
    "game": "対象のゲーム"
  },
  "戻り値": {
    "participant": "make_custom_participant と同じ規則で作った個体"
  },
  "処理": [
    "schema 名と schema_version（1のみ）を確認し、未知の項目を拒否する",
    "parts の各要素の preset_id と config（lightweight か heavy のみ）を検査してから make_custom_participant へ渡す"
  ],
  "エラー": {
    "std::invalid_argument": "JSON構文・schema・版・未知の項目・name・parts・config の不正、または make_custom_participant の拒否事由"
  }
}
*/
[[nodiscard]] kadoka::best::Participant
make_selection_participant(const std::string& json, const PresetCatalog& presets, const std::string& game);

/*
{
  "責務": {
    "builtin_catalog": "同梱の Preset カタログ（軽量の既定値と重い config つき）を作る。CLI の既定カタログ"
  },
  "戻り値": {
    "catalog": "alpha-beta と mcts-puct を登録したカタログ（全手法の登録は各手法の Issue で追加する）"
  }
}
*/
[[nodiscard]] PresetCatalog builtin_catalog();

/*
{
  "責務": {
    "TechniqueListing": "既存手法の公開状況を1件表す（登録済みか、未登録なら対応する Issue 番号）"
  },
  "フィールド": {
    "technique_id": "Technique ID（登録済みなら PresetCatalog の ID と一致する）",
    "title": "手法の表示名",
    "registered": "対象のカタログに登録済みなら true",
    "issue": "未登録の時に登録を追加する Issue 番号。登録済みの時は 0"
  }
}
*/
struct TechniqueListing {
    std::string technique_id{};
    std::string title{};
    bool registered{false};
    int issue{0};
};

/*
{
  "責務": {
    "technique_listing": "Issue #302 の公開対象の手法を、指定カタログでの登録状況つきで返す"
  },
  "引数": {
    "catalog": "登録状況を調べるカタログ"
  },
  "戻り値": {
    "listing": "手法の一覧（表の順）。registered と issue は互いに排他（登録済みは issue 0、未登録は issue 1 以上）"
  },
  "補足": [
    "一覧に無い Preset を登録しても一覧は変わらない。テストで builtin_catalog の全 ID が一覧に含まれることを確認する"
  ]
}
*/
[[nodiscard]] std::vector<TechniqueListing> technique_listing(const PresetCatalog& catalog);

} // namespace kadoka::shogi::preset_catalog
