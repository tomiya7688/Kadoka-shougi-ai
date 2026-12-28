cmake_minimum_required(VERSION 3.20)
project(kadoka_shougi_ai LANGUAGES CXX)

# { 責務: [BUILD_TESTING: テスト専用の実行ファイルを作るか選ぶ。既定はON。OFFでもリリース検査用の実行ファイルは作る], 補足: [include(CTest)を使わないため、標準のoptionをここで宣言する] }
option(BUILD_TESTING "テスト専用の実行ファイルを作る" ON)

# すべての解析器が共有するJSON字句解析の核（ヘッダーのみ）
add_library(kadoka_shogi_json INTERFACE)
target_include_directories(kadoka_shogi_json INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/common/json/include)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(
  Python3
  COMPONENTS Interpreter
  REQUIRED)

# { 責務: [KADOKA_ENABLE_SANITIZERS: Linux上のGCCまたはClangで安全性検査を有効にする] 処理: [ 1: ASanとUBSanをコンパイル・リンクへ設定する 2:
# libstdc++のassertionとchecked iteratorを有効にする 3: 対応しない環境で有効化された場合は構成を失敗させる ] 引数: [KADOKA_ENABLE_SANITIZERS: 検査を有効にするかどうか]
# 戻り値: [なし: CMakeのコンパイル設定とリンク設定を変更する] }
option(KADOKA_ENABLE_SANITIZERS "Linux上のGCCまたはClangでsanitizer検査を有効にする" OFF)

if(KADOKA_ENABLE_SANITIZERS)
  # 未定義動作とメモリ破壊を検出できるLinux環境に限定する。
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
                        -D_GLIBCXX_ASSERTIONS -D_GLIBCXX_DEBUG)
    add_link_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  else()
    # 対応環境を誤認したまま検査なしで続行しない。
    message(FATAL_ERROR "KADOKA_ENABLE_SANITIZERS はLinux上のGCCまたはClangが必要です")
  endif()
endif()

add_custom_target(
  kadoka_rule_check
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/kadoka_rule_checker/script/kadoka_rule_checker.py
          ${CMAKE_CURRENT_SOURCE_DIR}
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  COMMENT "Checking Kadoka Shougi dependency rules"
  VERBATIM)

add_library(
  kadoka_shogi_core
  engine/src/attack.cpp
  engine/src/impasse.cpp
  engine/src/legal.cpp
  engine/src/movegen.cpp
  engine/src/position.cpp
  engine/src/repetition.cpp
  engine/src/terminal.cpp
  engine/src/usi.cpp)

add_dependencies(kadoka_shogi_core kadoka_rule_check)

target_include_directories(kadoka_shogi_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine/include)

add_library(
  kadoka_shogi_runtime
  runtime/src/ai_backend.cpp
  runtime/src/game_history.cpp
  runtime/src/headless_match.cpp
  runtime/src/match_clock.cpp
  runtime/src/time_control_mode.cpp
  runtime/src/player_api.cpp
  runtime/src/process_ai_backend.cpp
  runtime/src/training_record.cpp
  runtime/src/turn_runner.cpp)

add_dependencies(kadoka_shogi_runtime kadoka_rule_check)

target_include_directories(kadoka_shogi_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include)

target_link_libraries(kadoka_shogi_runtime PUBLIC kadoka_shogi_core kadoka_shogi_json)

# { 責務: [kadoka_shogi_ai_package: AI向け局面観測と経路履歴をライブラリにまとめる], 追加: [path_history.cpp: 現在局面と着手経路の保存形式を提供する] }
add_library(
  kadoka_shogi_ai_package
  ai_package/src/board_recognition.cpp
  ai_package/src/json_player_observation_parser.cpp
  ai_package/src/observation.cpp
  ai_package/src/path_history.cpp
  ai_package/src/integrity_checker.cpp
  ai_package/src/manifest_permissions.cpp
  ai_package/src/preset_manifest.cpp
  ai_package/src/sandbox_policy.cpp
  ai_package/src/sandbox_backend.cpp
  ai_package/src/sandboxed_runner.cpp
  ai_package/src/posix_process_launcher.cpp
  ai_package/src/inference_stop_policy.cpp)

add_dependencies(kadoka_shogi_ai_package kadoka_rule_check)

target_include_directories(kadoka_shogi_ai_package PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ai_package/include)

target_link_libraries(kadoka_shogi_ai_package PUBLIC kadoka_shogi_runtime kadoka_shogi_json)

add_library(
  kadoka_shogi_training_parser
  tools/training_parser/src/core_history_parser.cpp tools/training_parser/src/parser.cpp
  tools/training_parser/src/recursive_importer.cpp tools/training_parser/src/sfen_lines_parser.cpp)

add_dependencies(kadoka_shogi_training_parser kadoka_rule_check)

target_include_directories(kadoka_shogi_training_parser
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/training_parser/include)

target_link_libraries(kadoka_shogi_training_parser PUBLIC kadoka_shogi_runtime)

add_library(kadoka_shogi_pure_tree tools/pure_tree/src/pure_tree.cpp)
set_target_properties(kadoka_shogi_pure_tree PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_dependencies(kadoka_shogi_pure_tree kadoka_rule_check)

target_include_directories(kadoka_shogi_pure_tree PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_tree/include)

# { 責務: [kadoka_shogi_pure_best_first: Core局面に載せた名前なしBest-First探索のEngine派生と参加者情報を提供する], 依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta] [kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_pure_best_first tools/pure_best_first_search/src/core_engine.cpp)

target_include_directories(kadoka_shogi_pure_best_first
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_best_first_search/include)

target_link_libraries(kadoka_shogi_pure_best_first PUBLIC kadoka_shogi_core kadoka_shogi_alpha_beta
                                                          kadoka_shogi_best_manifest)
add_library(kadoka_shogi_pure_thompson tools/pure_thompson/src/thompson_sampling.cpp
                                       tools/pure_thompson/src/thompson_engine.cpp)
set_target_properties(kadoka_shogi_pure_thompson PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_dependencies(kadoka_shogi_pure_thompson kadoka_rule_check)

target_include_directories(kadoka_shogi_pure_thompson PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_thompson/include)

target_link_libraries(kadoka_shogi_pure_thompson PUBLIC kadoka_shogi_core)

# { 責務: [kadoka_shogi_pure_thompson_league: Thompson Sampling 個体の Registry 登録と ai_league 対局ハーネスを提供する（Issue #488）], 依存: [kadoka_shogi_pure_thompson] [kadoka_shogi_runtime] [kadoka_shogi_best_manifest] [kadoka_shogi_league_scheduler] }
add_library(kadoka_shogi_pure_thompson_league tools/pure_thompson/src/thompson_league.cpp)
set_target_properties(kadoka_shogi_pure_thompson_league PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_link_libraries(kadoka_shogi_pure_thompson_league PUBLIC kadoka_shogi_pure_thompson kadoka_shogi_runtime
                                                               kadoka_shogi_best_manifest kadoka_shogi_league_scheduler)

# { 責務: [kadoka_shogi_pure_flat_monte_carlo: 合法手に rollout を均等配分し平均最大の手を選ぶ名前なしAIの Engine を提供する（Issue #475）], 依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta] }
add_library(kadoka_shogi_pure_flat_monte_carlo tools/pure_flat_monte_carlo/src/flat_monte_carlo.cpp)
set_target_properties(kadoka_shogi_pure_flat_monte_carlo PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_dependencies(kadoka_shogi_pure_flat_monte_carlo kadoka_rule_check)

target_include_directories(kadoka_shogi_pure_flat_monte_carlo
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_flat_monte_carlo/include)

target_link_libraries(kadoka_shogi_pure_flat_monte_carlo PUBLIC kadoka_shogi_core kadoka_shogi_alpha_beta)

# { 責務: [kadoka_shogi_pure_flat_monte_carlo_league: Flat Monte Carlo 個体の Registry 登録と ai_league 対局ハーネスを提供する（Issue #475）], 依存: [kadoka_shogi_pure_flat_monte_carlo] [kadoka_shogi_runtime] [kadoka_shogi_best_manifest] [kadoka_shogi_league_scheduler] }
add_library(kadoka_shogi_pure_flat_monte_carlo_league tools/pure_flat_monte_carlo/src/flat_monte_carlo_league.cpp)
set_target_properties(kadoka_shogi_pure_flat_monte_carlo_league PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_link_libraries(
  kadoka_shogi_pure_flat_monte_carlo_league PUBLIC kadoka_shogi_pure_flat_monte_carlo kadoka_shogi_runtime
                                                   kadoka_shogi_best_manifest kadoka_shogi_league_scheduler)

add_library(
  kadoka_shogi_training_recipe
  tools/training_recipe/src/training_recipe.cpp tools/training_recipe/src/training_template_registry.cpp
  tools/training_recipe/src/training_template_validation.cpp tools/training_recipe/src/training_template_json.cpp
  tools/training_recipe/src/katai_recipe.cpp)

add_dependencies(kadoka_shogi_training_recipe kadoka_rule_check)
target_link_libraries(kadoka_shogi_training_recipe PUBLIC kadoka_shogi_json)

target_include_directories(kadoka_shogi_training_recipe
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/training_recipe/include)
# 必須の役割をDatasetRoleの名前で検査するため、dataset_registryの解析関数へリンクする
target_link_libraries(kadoka_shogi_training_recipe PUBLIC kadoka_shogi_dataset_recipe_resolver)

if(BUILD_TESTING)
  add_executable(training_recipe_test tests/training_recipe_test.cpp)
  target_link_libraries(training_recipe_test PRIVATE kadoka_shogi_training_recipe)
  add_test(NAME training_recipe_test COMMAND training_recipe_test)
  add_executable(katai_recipe_test tests/katai_recipe_test.cpp)
  target_link_libraries(katai_recipe_test PRIVATE kadoka_shogi_training_recipe)
  add_test(NAME katai_recipe_test COMMAND katai_recipe_test)
endif()

# { 責務: [kadoka_shogi_best_manifest: 3層構成manifestと競技個体Registryを提供する], 依存: [kadoka_rule_check] }
add_library(kadoka_shogi_best_manifest tools/kadoka_best/src/manifest.cpp
                                       tools/kadoka_best/src/participant_registry.cpp)
add_dependencies(kadoka_shogi_best_manifest kadoka_rule_check)
target_link_libraries(kadoka_shogi_best_manifest PUBLIC kadoka_shogi_json)
target_include_directories(kadoka_shogi_best_manifest PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/kadoka_best/include)

# { 責務: [kadoka_shogi_dataset_registry: 出自と用途を検証してDataset recordを保存する], 依存: [kadoka_rule_check] }
add_library(kadoka_shogi_dataset_registry tools/dataset_registry/src/dataset_registry.cpp)
add_dependencies(kadoka_shogi_dataset_registry kadoka_rule_check)
target_include_directories(kadoka_shogi_dataset_registry
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dataset_registry/include)

# { 責務: [kadoka_shogi_checkpoint_store: 学習checkpointの保存と復元を提供する] 引数: [checkpoint_store.cpp: 保存形式と公開処理の実装] 戻り値:
# [kadoka_shogi_checkpoint_store: C++20ライブラリtarget] }
add_library(kadoka_shogi_checkpoint_store tools/checkpoint_store/src/checkpoint_store.cpp)

add_dependencies(kadoka_shogi_checkpoint_store kadoka_rule_check)

target_include_directories(kadoka_shogi_checkpoint_store
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/checkpoint_store/include)

# { 責務: [kadoka_shogi_checkpoint_manager: checkpoint store上のlatest・periodic・best管理をビルドする], 依存: [kadoka_rule_check]
# [kadoka_shogi_checkpoint_store] }
add_library(kadoka_shogi_checkpoint_manager tools/checkpoint_manager/src/checkpoint_manager.cpp)

add_dependencies(kadoka_shogi_checkpoint_manager kadoka_rule_check)

target_include_directories(kadoka_shogi_checkpoint_manager
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/checkpoint_manager/include)

target_link_libraries(kadoka_shogi_checkpoint_manager PUBLIC kadoka_shogi_checkpoint_store)

# { 責務: [kadoka_shogi_preset_checkpoint: Preset checkpointの名前空間・系統・learning規則つき保存と読込を提供する], 依存: [kadoka_rule_check]
# [kadoka_shogi_checkpoint_manager kadoka_shogi_ai_package kadoka_shogi_json] }
add_library(kadoka_shogi_preset_checkpoint tools/preset_checkpoint/src/preset_checkpoint_store.cpp)

add_dependencies(kadoka_shogi_preset_checkpoint kadoka_rule_check)

target_include_directories(kadoka_shogi_preset_checkpoint
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/preset_checkpoint/include)

target_link_libraries(kadoka_shogi_preset_checkpoint PUBLIC kadoka_shogi_checkpoint_manager kadoka_shogi_ai_package
                                                            kadoka_shogi_json)

# { 責務: [kadoka_shogi_preset_catalog: Technique Presetと公式AIをID分離で登録し、参考Preset書き出しとcustom AIのAI Pool登録を提供する], 依存: [kadoka_rule_check]
# [kadoka_shogi_ai_package kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_preset_catalog tools/preset_catalog/src/preset_catalog.cpp)

add_dependencies(kadoka_shogi_preset_catalog kadoka_rule_check)

target_include_directories(kadoka_shogi_preset_catalog PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/preset_catalog/include)

target_link_libraries(kadoka_shogi_preset_catalog PUBLIC kadoka_shogi_ai_package kadoka_shogi_best_manifest)

# { 責務: [kadoka_shogi_preset_training: Presetの学習テンプレートをTrainer v1の入口で実行し、Preset checkpointとして保存する], 依存: [kadoka_rule_check]
# [kadoka_shogi_preset_checkpoint kadoka_shogi_trainer_v1 kadoka_shogi_ai_package kadoka_shogi_preset_catalog] }
add_library(kadoka_shogi_preset_training tools/preset_training/src/preset_training.cpp)

add_dependencies(kadoka_shogi_preset_training kadoka_rule_check)

target_include_directories(kadoka_shogi_preset_training
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/preset_training/include)

target_link_libraries(kadoka_shogi_preset_training PUBLIC kadoka_shogi_preset_checkpoint kadoka_shogi_trainer_v1
                                                          kadoka_shogi_ai_package kadoka_shogi_preset_catalog)

# { 責務: [preset_cli: PresetをCLIから一覧・表示・組合せ・学習するコマンド], 依存: [kadoka_shogi_preset_catalog kadoka_shogi_preset_training] }
add_executable(preset_cli tools/preset_catalog/cli/preset_cli.cpp)
target_link_libraries(preset_cli PRIVATE kadoka_shogi_preset_catalog kadoka_shogi_preset_training)

# { 責務: [kadoka_shogi_training_sample: 経路履歴つき学習sampleの形式・検証・JSON Lines書き出しを提供する], 依存: [kadoka_rule_check]
# [kadoka_shogi_ai_package kadoka_shogi_json] }
add_library(kadoka_shogi_training_sample tools/training_sample/src/training_sample.cpp)

add_dependencies(kadoka_shogi_training_sample kadoka_rule_check)

target_include_directories(kadoka_shogi_training_sample
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/training_sample/include)

target_link_libraries(kadoka_shogi_training_sample PUBLIC kadoka_shogi_ai_package kadoka_shogi_json)

# { 責務: [kadoka_shogi_trainer_v1: path-aware sampleを読み、history-aware・position-only のkeyごとの統計へ集計し checkpoint へ保存する], 依存: [kadoka_rule_check]
# [kadoka_shogi_training_sample kadoka_shogi_checkpoint_manager] }
add_library(kadoka_shogi_trainer_v1 tools/trainer_v1/src/trainer_v1.cpp)

add_dependencies(kadoka_shogi_trainer_v1 kadoka_rule_check)

target_include_directories(kadoka_shogi_trainer_v1 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/trainer_v1/include)

target_link_libraries(kadoka_shogi_trainer_v1 PUBLIC kadoka_shogi_training_sample kadoka_shogi_checkpoint_manager)

# { 責務: [kadoka_shogi_model_registry: model manifest の保存と実行互換判定を提供する], 依存: [kadoka_rule_check] }
add_library(
  kadoka_shogi_model_registry
  tools/model_registry/src/model_registry.cpp tools/model_registry/src/security_view.cpp
  tools/model_registry/src/model_hub_trust_store.cpp tools/model_registry/src/model_hub_security_profile.cpp
  tools/model_registry/src/model_hub_package_detail.cpp)

add_dependencies(kadoka_shogi_model_registry kadoka_rule_check)

target_include_directories(kadoka_shogi_model_registry PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/model_registry/include)
target_link_libraries(kadoka_shogi_model_registry PUBLIC kadoka_shogi_ai_package)

# { 責務: [kadoka_shogi_league_scheduler: 競技個体を組み合わせて再現可能な対局計画を作成する], 依存: [kadoka_rule_check] }
add_library(kadoka_shogi_league_scheduler tools/ai_league/src/match_scheduler.cpp)

add_dependencies(kadoka_shogi_league_scheduler kadoka_rule_check)

target_include_directories(kadoka_shogi_league_scheduler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_league/include)

target_link_libraries(kadoka_shogi_league_scheduler PUBLIC kadoka_shogi_best_manifest)

# { 責務: [kadoka_shogi_rating_store: 対局結果からratingを更新し履歴を保存する], 依存: [kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_rating_store tools/ai_league/src/rating_store.cpp)

add_dependencies(kadoka_shogi_rating_store kadoka_rule_check)

target_include_directories(kadoka_shogi_rating_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_league/include)

target_link_libraries(kadoka_shogi_rating_store PUBLIC kadoka_shogi_best_manifest)

# { 責務: [kadoka_shogi_confidence_scorer: 探索根拠から信頼度を計算する], 依存: [kadoka_rule_check] }
add_library(kadoka_shogi_confidence_scorer tools/confidence_scorer/src/confidence_scorer.cpp)

add_dependencies(kadoka_shogi_confidence_scorer kadoka_rule_check)

target_include_directories(kadoka_shogi_confidence_scorer
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/confidence_scorer/include)

# { 責務: [kadoka_shogi_relabeler: 同一局面の複数AI評価を記録する], 依存: [kadoka_shogi_runtime] [kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_relabeler tools/relabeler/src/batch.cpp tools/relabeler/src/batch_file_store.cpp
                                   tools/relabeler/src/relabeler.cpp)

add_dependencies(kadoka_shogi_relabeler kadoka_rule_check)

target_include_directories(kadoka_shogi_relabeler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/relabeler/include)

target_link_libraries(kadoka_shogi_relabeler PUBLIC kadoka_shogi_runtime kadoka_shogi_best_manifest
                                                    kadoka_shogi_rating_store)

# { 責務: [kadoka_shogi_priority_sampler: 再評価候補を重み付きで選ぶ], 依存: [kadoka_shogi_confidence_scorer] [kadoka_shogi_relabeler] }
add_library(kadoka_shogi_priority_sampler tools/priority_sampler/src/priority_sampler.cpp)

add_dependencies(kadoka_shogi_priority_sampler kadoka_rule_check)

target_include_directories(kadoka_shogi_priority_sampler
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/priority_sampler/include)

target_link_libraries(kadoka_shogi_priority_sampler PUBLIC kadoka_shogi_confidence_scorer kadoka_shogi_relabeler)

# { 責務: [kadoka_shogi_move_selector: 学習出力のスコアから着手を選ぶ差し替え可能なSelectorを提供する], 依存: [kadoka_shogi_core] }
add_library(kadoka_shogi_move_selector tools/move_selector/src/move_selector.cpp)

add_dependencies(kadoka_shogi_move_selector kadoka_rule_check)

target_include_directories(kadoka_shogi_move_selector PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/move_selector/include)

target_link_libraries(kadoka_shogi_move_selector PUBLIC kadoka_shogi_core)

# { 責務: [kadoka_shogi_bad_move_evaluator: 合法手ごとの badness / risk / collapse を返す交換可能な悪手評価I/Fと安全手選択helperを提供する], 依存: [kadoka_shogi_core] }
add_library(kadoka_shogi_bad_move_evaluator tools/bad_move_evaluator/src/bad_move_evaluator.cpp)

add_dependencies(kadoka_shogi_bad_move_evaluator kadoka_rule_check)

target_include_directories(kadoka_shogi_bad_move_evaluator
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/bad_move_evaluator/include)

target_link_libraries(kadoka_shogi_bad_move_evaluator PUBLIC kadoka_shogi_core)

add_executable(kadoka_shogi protocol/cli/main.cpp)

target_link_libraries(kadoka_shogi PRIVATE kadoka_shogi_core)

# { 責務: [kadoka_usi_engine: αβ探索で手を選ぶ USI エンジンの実行ファイルを作る], 依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta] }
add_executable(kadoka_usi_engine tools/usi_engine/main.cpp)
target_include_directories(kadoka_usi_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tools/usi_engine)

target_link_libraries(kadoka_usi_engine PRIVATE kadoka_shogi_core kadoka_shogi_alpha_beta)

add_executable(kadoka_wire_compat tools/wire_compat/main.cpp)

target_link_libraries(kadoka_wire_compat PRIVATE kadoka_shogi_ai_package)

# { 責務: [kadoka_training_smoke: 小さな固定データで学習・checkpoint再読込・推論を完走させる煙試験を作る], 依存: [kadoka_rule_check]
# [kadoka_shogi_reference_trainer] }
add_executable(kadoka_training_smoke tools/reference_trainer/smoke/main.cpp)
add_dependencies(kadoka_training_smoke kadoka_rule_check)
target_link_libraries(kadoka_training_smoke PRIVATE kadoka_shogi_reference_trainer)

install(TARGETS kadoka_shogi kadoka_wire_compat kadoka_training_smoke RUNTIME DESTINATION bin)
install(DIRECTORY tests/fixtures/training_smoke/ DESTINATION share/kadoka/training_smoke)
install(DIRECTORY tests/fixtures/user_model_e2e/ DESTINATION share/kadoka/user_model_e2e)

install(DIRECTORY tests/fixtures/wire_v1/ DESTINATION share/kadoka/wire_v1)

enable_testing()

if(BUILD_TESTING)
  # { 責務: [training_smoke_test: 学習煙試験を通常CTestで完走させ、終了コード・完了表示・checkpoint出力を検査する（Issue #100）], 依存: [kadoka_training_smoke] [tests/training_smoke_test.cmake] }
  add_test(
    NAME training_smoke_test
    COMMAND
      ${CMAKE_COMMAND} -DSMOKE_EXE=$<TARGET_FILE:kadoka_training_smoke>
      -DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/training_smoke
      -DWORK_DIR=${CMAKE_BINARY_DIR}/training-smoke-ctest -P
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/training_smoke_test.cmake)
  set_tests_properties(training_smoke_test PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING)
  add_executable(kadoka_relabel_batch_test tests/kadoka_relabel_batch_test.cpp)
  target_link_libraries(kadoka_relabel_batch_test PRIVATE kadoka_shogi_relabeler)
  add_test(NAME kadoka_relabel_batch_test COMMAND kadoka_relabel_batch_test)

  # { 責務: [kadoka_priority_sampler_test: 抽選の再現性と境界を検証する], 依存: [kadoka_shogi_priority_sampler] }
  add_executable(kadoka_priority_sampler_test tests/kadoka_priority_sampler_test.cpp)
  target_link_libraries(kadoka_priority_sampler_test PRIVATE kadoka_shogi_priority_sampler)
  add_test(NAME kadoka_priority_sampler_test COMMAND kadoka_priority_sampler_test)
endif()

# { 責務: [kadoka_dataset_splitter: ゲーム単位で学習・検証・テストへ再現可能に分割する], 依存: [] }
add_library(kadoka_dataset_splitter tools/dataset_split/src/dataset_splitter.cpp)

target_include_directories(kadoka_dataset_splitter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dataset_split/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_dataset_splitter_test: ゲーム単位のリーク防止・比率・再現性・不正入力・マニフェストを検証する], 依存: [kadoka_dataset_splitter] }
  add_executable(kadoka_dataset_splitter_test tests/kadoka_dataset_splitter_test.cpp)
  target_link_libraries(kadoka_dataset_splitter_test PRIVATE kadoka_dataset_splitter)
  add_test(NAME kadoka_dataset_splitter_test COMMAND kadoka_dataset_splitter_test)
endif()

# { 責務: [kadoka_blame: 崩壊の直前の手へ、n手先までの範囲で責任を配る（重みは遡るごとに減衰）。悪手ラベルから崩壊イベントへの変換を含む], 依存: [kadoka_shogi_bad_move_label] }
add_library(kadoka_blame tools/blame/src/blame_assignment.cpp tools/blame/src/collapse_from_bad_move.cpp)

target_include_directories(kadoka_blame PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/blame/include)
target_link_libraries(kadoka_blame PUBLIC kadoka_shogi_bad_move_label)

# { 責務: [kadoka_auto_tuning: ハイパーパラメータ候補の生成と最良候補の選択を、交換可能な戦略として提供する], 依存: [] }
add_library(kadoka_auto_tuning tools/auto_tuning/src/auto_tuning.cpp)

if(BUILD_TESTING)
  # { 責務: [kadoka_blame_test: 責任の合計・範囲・未配分・合算・不正入力の拒否に加え、悪手ラベルから崩壊イベントへの変換（手数と深刻度の写し、変換後の範囲外深刻度の拒否）を検証する], 依存: [kadoka_blame] }
  add_executable(kadoka_blame_test tests/kadoka_blame_test.cpp)
  target_link_libraries(kadoka_blame_test PRIVATE kadoka_blame)
  add_test(NAME kadoka_blame_test COMMAND kadoka_blame_test)
endif()

target_include_directories(kadoka_auto_tuning PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/auto_tuning/include)

# { 責務: [kadoka_mistake_collector: 安全判定と後続評価の不一致を再学習候補として収集し優先度を付ける], 依存: [] }
add_library(kadoka_mistake_collector tools/mistake_collector/src/mistake_collector.cpp)

if(BUILD_TESTING)
  # { 責務: [kadoka_auto_tuning_test: 格子・乱数の再現性と範囲、不正な空間、最良候補の選択を検証する], 依存: [kadoka_auto_tuning] }
  add_executable(kadoka_auto_tuning_test tests/kadoka_auto_tuning_test.cpp)
  target_link_libraries(kadoka_auto_tuning_test PRIVATE kadoka_auto_tuning)
  add_test(NAME kadoka_auto_tuning_test COMMAND kadoka_auto_tuning_test)
endif()

target_include_directories(kadoka_mistake_collector PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/mistake_collector/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_mistake_collector_test: 分類・信頼度閾値・優先度・整列・不正入力を検証する], 依存: [kadoka_mistake_collector] }
  add_executable(kadoka_mistake_collector_test tests/kadoka_mistake_collector_test.cpp)
  target_link_libraries(kadoka_mistake_collector_test PRIVATE kadoka_mistake_collector)
  add_test(NAME kadoka_mistake_collector_test COMMAND kadoka_mistake_collector_test)

  # { 責務: [kadoka_move_selector_test: Selectorの選択・同点・非有限値・seed再現性・fallbackを検証する], 依存: [kadoka_shogi_move_selector] }
  add_executable(kadoka_move_selector_test tests/move_selector_test.cpp)
  target_link_libraries(kadoka_move_selector_test PRIVATE kadoka_shogi_move_selector)
  add_test(NAME kadoka_move_selector_test COMMAND kadoka_move_selector_test)

  # { 責務: [bad_move_evaluator_test: 悪手評価の検証・安全手選択・least-bad fallback・参照評価器の決定性を検証する], 依存: [kadoka_shogi_bad_move_evaluator] }
  add_executable(bad_move_evaluator_test tests/bad_move_evaluator_test.cpp)
  target_link_libraries(bad_move_evaluator_test PRIVATE kadoka_shogi_bad_move_evaluator)
  add_test(NAME bad_move_evaluator_test COMMAND bad_move_evaluator_test)
endif()

# { 責務: [kadoka_shogi_tree_strategy: 探索木の子統計から子を選ぶ交換可能な探索戦略（UCT・PUCT）を提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_tree_strategy tools/tree_strategy/src/tree_search_strategy.cpp)

target_include_directories(kadoka_shogi_tree_strategy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/tree_strategy/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_tree_search_strategy_test: backup・UCT・PUCT・不正入力を検証する], 依存: [kadoka_shogi_tree_strategy] }
  add_executable(kadoka_tree_search_strategy_test tests/tree_search_strategy_test.cpp)
  target_link_libraries(kadoka_tree_search_strategy_test PRIVATE kadoka_shogi_tree_strategy)
  add_test(NAME kadoka_tree_search_strategy_test COMMAND kadoka_tree_search_strategy_test)
endif()

# { 責務: [kadoka_shogi_search_family: 探索ファミリ（αβ・MCTS・Expectimax・Beam）の共通設定と停止条件を提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_search_family tools/search_family/src/search_family.cpp)

target_include_directories(kadoka_shogi_search_family PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/search_family/include ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_technique/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_search_family_test: 共通設定・停止条件・反復実行・不正入力を検証する], 依存: [kadoka_shogi_search_family] }
  add_executable(kadoka_search_family_test tests/search_family_test.cpp)
  target_link_libraries(kadoka_search_family_test PRIVATE kadoka_shogi_search_family)
  add_test(NAME kadoka_search_family_test COMMAND kadoka_search_family_test)

  # { 責務: [kadoka_search_family_strategy_test: 探索ファミリの Strategy 包み・既定値・停止条件・契約違反を検証する], 依存: [kadoka_shogi_search_family] }
  add_executable(kadoka_search_family_strategy_test tests/search_family_strategy_test.cpp)
  target_link_libraries(kadoka_search_family_strategy_test PRIVATE kadoka_shogi_search_family)
  add_test(NAME kadoka_search_family_strategy_test COMMAND kadoka_search_family_strategy_test)

  # { 責務: [kadoka_search_family_algorithms_test: 4ファミリの反復関数・偶然の分岐・予算と時間の打ち切りを検証する], 依存: [kadoka_shogi_search_family] }
  add_executable(kadoka_search_family_algorithms_test tests/search_family_algorithms_test.cpp)
  target_link_libraries(kadoka_search_family_algorithms_test PRIVATE kadoka_shogi_search_family)
  add_test(NAME kadoka_search_family_algorithms_test COMMAND kadoka_search_family_algorithms_test)
endif()

# { 責務: [kadoka_shogi_alpha_beta: 合法手の生成を使う反復深化のαβ探索と差し替え可能な評価関数の境界を提供する], 依存: [kadoka_shogi_core] }
add_library(kadoka_shogi_alpha_beta tools/alpha_beta/src/alpha_beta_search.cpp
                                    tools/alpha_beta/src/evaluation_terms.cpp)

target_include_directories(kadoka_shogi_alpha_beta PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/alpha_beta/include)

target_link_libraries(kadoka_shogi_alpha_beta PUBLIC kadoka_shogi_core)

# { 責務: [kadoka_shogi_yukimura: 雪の村の死神ユキムラ（Issue #305）の疎特徴NNUE（差分更新・整数推論）、時間帯別αβ選択、第0世代の学習、公式 manifest を提供する], 依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta] }
add_library(kadoka_shogi_yukimura tools/yukimura/src/yukimura.cpp tools/yukimura/src/expert.cpp)

target_include_directories(kadoka_shogi_yukimura PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/yukimura/include)

target_link_libraries(kadoka_shogi_yukimura PUBLIC kadoka_shogi_core kadoka_shogi_alpha_beta)

# { 責務: [kadoka_shogi_pure_cma_es: 標準CMA-ES（共分散適応進化戦略）の最適化器を提供する（Issue #486）], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_pure_cma_es tools/pure_cma_es/src/cma_es.cpp)

set_target_properties(kadoka_shogi_pure_cma_es PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_include_directories(kadoka_shogi_pure_cma_es PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_cma_es/include)

# { 責務: [kadoka_shogi_pure_cma_es_engine: CMA-ESの特徴重みで評価し αβ 探索で指す Engine を提供する（Issue #486）], 依存: [kadoka_shogi_alpha_beta] }
add_library(kadoka_shogi_pure_cma_es_engine tools/pure_cma_es/src/cma_engine.cpp)

set_target_properties(kadoka_shogi_pure_cma_es_engine PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_include_directories(kadoka_shogi_pure_cma_es_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_cma_es/include)

target_link_libraries(kadoka_shogi_pure_cma_es_engine PUBLIC kadoka_shogi_alpha_beta)

# { 責務: [kadoka_shogi_pure_cma_es_training: 対局スコアの学習・heldout昇格・baseline比較・リーグ登録と対局ログを提供する（Issue #486）], 依存: [kadoka_shogi_pure_cma_es] [kadoka_shogi_pure_cma_es_engine] [kadoka_shogi_runtime] [kadoka_shogi_best_manifest] [kadoka_shogi_league_scheduler] }
add_library(kadoka_shogi_pure_cma_es_training tools/pure_cma_es/src/cma_training.cpp)

set_target_properties(kadoka_shogi_pure_cma_es_training PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_include_directories(kadoka_shogi_pure_cma_es_training
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_cma_es/include)

target_link_libraries(
  kadoka_shogi_pure_cma_es_training
  PUBLIC kadoka_shogi_pure_cma_es kadoka_shogi_pure_cma_es_engine kadoka_shogi_runtime kadoka_shogi_best_manifest
         kadoka_shogi_league_scheduler)

# { 責務: [kadoka_shogi_not_minus: seed付きランダム順に候補を評価し、評価値0以上の最初の手を即採用するノットマイナスAIを提供する], 依存: [kadoka_shogi_alpha_beta] }
add_library(kadoka_shogi_not_minus tools/not_minus/src/not_minus_selector.cpp)

target_include_directories(kadoka_shogi_not_minus PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/not_minus/include)

target_link_libraries(kadoka_shogi_not_minus PUBLIC kadoka_shogi_alpha_beta kadoka_shogi_core)

if(BUILD_TESTING)
  # { 責務: [kadoka_pure_tabu_search_test: Tabu Searchの停止・決定性・循環回避・tenure/aspiration・合法fallback・登録を検証する], 依存: [kadoka_shogi_pure_tabu_search] }
  add_executable(kadoka_pure_tabu_search_test tests/pure_tabu_search_test.cpp)
  target_link_libraries(kadoka_pure_tabu_search_test PRIVATE kadoka_shogi_pure_tabu_search)
  add_test(NAME kadoka_pure_tabu_search_test COMMAND kadoka_pure_tabu_search_test)

  # { 責務: [kadoka_pure_simulated_annealing_test: Simulated Annealingの停止・近傍・温度0・冷却・校正・予算・最良の独立性・合法fallback・登録を検証する], 依存: [kadoka_shogi_pure_simulated_annealing] }
  add_executable(kadoka_pure_simulated_annealing_test tests/pure_simulated_annealing_test.cpp)
  target_link_libraries(kadoka_pure_simulated_annealing_test PRIVATE kadoka_shogi_pure_simulated_annealing)
  add_test(NAME kadoka_pure_simulated_annealing_test COMMAND kadoka_pure_simulated_annealing_test)

  # { 責務: [kadoka_alpha_beta_search_test: 最善手・詰み・取る手・決定性・ノード上限・不正入力を検証する], 依存: [kadoka_shogi_alpha_beta] }
  add_executable(kadoka_alpha_beta_search_test tests/alpha_beta_search_test.cpp)
  target_link_libraries(kadoka_alpha_beta_search_test PRIVATE kadoka_shogi_alpha_beta)
  add_test(NAME kadoka_alpha_beta_search_test COMMAND kadoka_alpha_beta_search_test)

  # { 責務: [kadoka_yukimura_test: ユキムラの差分更新と全再計算の一致、保存形式、応答時間の帯、合法手、学習の損失低下、manifest を検証する], 依存: [kadoka_shogi_yukimura] }
  add_executable(kadoka_yukimura_test tests/yukimura_test.cpp)
  target_link_libraries(kadoka_yukimura_test PRIVATE kadoka_shogi_yukimura)
  add_test(NAME kadoka_yukimura_test COMMAND kadoka_yukimura_test)

  # { 責務: [kadoka_yukimura_expert_test: YukiExpert が choose_move を包むこと、予算と帯の不一致の拒否、ExpertManifest の複写を検証する], 依存: [kadoka_shogi_yukimura] }
  add_executable(kadoka_yukimura_expert_test tests/yukimura_expert_test.cpp)
  target_link_libraries(kadoka_yukimura_expert_test PRIVATE kadoka_shogi_yukimura)
  add_test(NAME kadoka_yukimura_expert_test COMMAND kadoka_yukimura_expert_test)

  # { 責務: [kadoka_not_minus_selector_test: ランダム順・0境界の即時採用・全負時の fallback・再現性・不正入力を検証する], 依存: [kadoka_shogi_not_minus] }
  add_executable(kadoka_not_minus_selector_test tests/not_minus_selector_test.cpp)
  target_link_libraries(kadoka_not_minus_selector_test PRIVATE kadoka_shogi_not_minus)
  add_test(NAME kadoka_not_minus_selector_test COMMAND kadoka_not_minus_selector_test)

  # { 責務: [kadoka_evaluation_terms_test: 評価項目・重み付き和・specの解析を検証する], 依存: [kadoka_shogi_alpha_beta] }
  add_executable(kadoka_evaluation_terms_test tests/evaluation_terms_test.cpp)
  target_link_libraries(kadoka_evaluation_terms_test PRIVATE kadoka_shogi_alpha_beta)
  add_test(NAME kadoka_evaluation_terms_test COMMAND kadoka_evaluation_terms_test)

  # { 責務: [kadoka_usi_go_time_test: go の時間指定（movetime・wtime/btime・byoyomi）の解析を検証する], 依存: [kadoka_shogi_core] }
  add_executable(kadoka_usi_go_time_test tests/usi_go_time_test.cpp)
  target_include_directories(kadoka_usi_go_time_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tools/usi_engine)
  target_link_libraries(kadoka_usi_go_time_test PRIVATE kadoka_shogi_core)
  add_test(NAME kadoka_usi_go_time_test COMMAND kadoka_usi_go_time_test)
endif()

# { 責務: [kadoka_shogi_population: 酒酔いアメーバ（#325）の個体数評価・捕獲分析・Population探索・telemetry・失敗分類を提供する], 依存: [kadoka_shogi_alpha_beta] }
add_library(
  kadoka_shogi_population
  tools/population/src/population.cpp
  tools/population/src/capture_analysis.cpp
  tools/population/src/population_search.cpp
  tools/population/src/telemetry.cpp
  tools/population/src/pvs_search.cpp
  tools/population/src/capture_chain.cpp
  tools/population/src/learned_evaluator.cpp
  tools/population/src/engine.cpp
  tools/population/src/analysis_records.cpp
  tools/population/src/registration.cpp)

target_include_directories(kadoka_shogi_population PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/population/include)

target_link_libraries(kadoka_shogi_population PUBLIC kadoka_shogi_alpha_beta kadoka_shogi_best_manifest)

if(BUILD_TESTING)
  # { 責務: [kadoka_sakeyoi_ameba_test: 個体数の二重計上なし・捕獲分析・Population探索の詰み優先・telemetry・失敗分類・設定identityを検証する], 依存: [kadoka_shogi_population] }
  add_executable(kadoka_sakeyoi_ameba_test tests/sakeyoi_ameba_test.cpp)
  target_link_libraries(kadoka_sakeyoi_ameba_test PRIVATE kadoka_shogi_population)
  add_test(NAME kadoka_sakeyoi_ameba_test COMMAND kadoka_sakeyoi_ameba_test)
endif()

# { 責務: [kadoka_population_dataset: 酒酔いアメーバの個体数予測の学習データ（JSON Lines）を局単位の乱数で作る外部コマンド], 依存: [kadoka_shogi_population] }
add_executable(kadoka_population_dataset tools/population/app/dataset_main.cpp)
target_link_libraries(kadoka_population_dataset PRIVATE kadoka_shogi_population)

# { 責務: [kadoka_population_match: 酒酔いアメーバの変種を駒価値の基準と対局させ、League 指標を出す外部コマンド], 依存: [kadoka_shogi_population] }
add_executable(kadoka_population_match tools/population/app/match_main.cpp)
target_link_libraries(kadoka_population_match PRIVATE kadoka_shogi_population)

# { 責務: [kadoka_shogi_pure_tabu_search: 根手を状態とするTabu Searchの純粋アルゴリズムとCore adapterを提供する], 依存: [kadoka_shogi_alpha_beta] [kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_pure_tabu_search tools/pure_tabu_search/src/tabu_search.cpp
                                          tools/pure_tabu_search/src/pure_tabu_engine.cpp)
target_include_directories(kadoka_shogi_pure_tabu_search
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_tabu_search/include)
target_link_libraries(kadoka_shogi_pure_tabu_search PUBLIC kadoka_shogi_alpha_beta kadoka_shogi_best_manifest)

# { 責務: [kadoka_pure_tabu_match: 固定seedの対局でTabu SearchとαβのReferenceを同予算で比べる], 依存: [kadoka_shogi_pure_tabu_search] [kadoka_shogi_runtime] }
add_executable(kadoka_pure_tabu_match tools/pure_tabu_search/match/main.cpp)
target_link_libraries(kadoka_pure_tabu_match PRIVATE kadoka_shogi_pure_tabu_search kadoka_shogi_runtime)

# { 責務: [kadoka_shogi_pure_simulated_annealing: 根手を状態とするSimulated Annealingの純粋アルゴリズムとCore adapterを提供する], 依存: [kadoka_shogi_alpha_beta] [kadoka_shogi_best_manifest] }
add_library(kadoka_shogi_pure_simulated_annealing tools/pure_simulated_annealing/src/simulated_annealing.cpp
                                                  tools/pure_simulated_annealing/src/pure_annealing_engine.cpp)
target_include_directories(kadoka_shogi_pure_simulated_annealing
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/pure_simulated_annealing/include)
target_link_libraries(kadoka_shogi_pure_simulated_annealing PUBLIC kadoka_shogi_alpha_beta kadoka_shogi_best_manifest)

# { 責務: [kadoka_pure_simulated_annealing_match: 固定seedの対局でSimulated Annealingとαβの対照を同予算で比べる], 依存: [kadoka_shogi_pure_simulated_annealing] [kadoka_shogi_runtime] }
add_executable(kadoka_pure_simulated_annealing_match tools/pure_simulated_annealing/match/main.cpp)
target_link_libraries(kadoka_pure_simulated_annealing_match PRIVATE kadoka_shogi_pure_simulated_annealing
                                                                    kadoka_shogi_runtime)

# { 責務: [kadoka_position_metrics: 局面1つの駒損・玉の安全度を整数で出す外部コマンド], 依存: [kadoka_shogi_alpha_beta] }
add_executable(kadoka_position_metrics tools/position_metrics/position_metrics.cpp)
target_link_libraries(kadoka_position_metrics PRIVATE kadoka_shogi_alpha_beta)

# { 責務: [kadoka_shogi_opening_provider: 定跡を候補手の供給源とし、無い局面は探索候補へ戻す接続を提供する], 依存: [kadoka_shogi_move_selector] }
add_library(kadoka_shogi_opening_provider tools/opening_provider/src/opening_provider.cpp)

target_include_directories(kadoka_shogi_opening_provider
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/opening_provider/include)

target_link_libraries(kadoka_shogi_opening_provider PUBLIC kadoka_shogi_move_selector)

if(BUILD_TESTING)
  # { 責務: [kadoka_opening_provider_test: 定跡の登録・優先・fallbackを検証する], 依存: [kadoka_shogi_opening_provider] }
  add_executable(kadoka_opening_provider_test tests/opening_provider_test.cpp)
  target_link_libraries(kadoka_opening_provider_test PRIVATE kadoka_shogi_opening_provider)
  add_test(NAME kadoka_opening_provider_test COMMAND kadoka_opening_provider_test)
endif()

# { 責務: [kadoka_shogi_score_fusion: ML評価と手書き評価を候補手スコアへ統合する交換可能なFusionを提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_score_fusion tools/score_fusion/src/score_fusion.cpp)

target_include_directories(kadoka_shogi_score_fusion PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/score_fusion/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_score_fusion_test: 正規化・信頼度・欠損の扱い・不正入力を検証する], 依存: [kadoka_shogi_score_fusion] }
  add_executable(kadoka_score_fusion_test tests/score_fusion_test.cpp)
  target_link_libraries(kadoka_score_fusion_test PRIVATE kadoka_shogi_score_fusion)
  add_test(NAME kadoka_score_fusion_test COMMAND kadoka_score_fusion_test)
endif()

# { 責務: [kadoka_shogi_merry_slime: 賢者メリースライムの専門AI根評価（RootEvidence/ExpertSpec）と、候補手ごとの証拠を選択・統合する純粋関数、探索予算の専門AIへの配分関数、局面診断（PositionDiagnosis）、専門AIの実行器（ExpertRunner）、着手確定（MoveSelector）を提供する（Issue #443）], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_merry_slime
  tools/merry_slime/src/evidence_fusion.cpp
  tools/merry_slime/src/budget_plan.cpp
  tools/merry_slime/src/position_diagnosis.cpp
  tools/merry_slime/src/expert_runner.cpp
  tools/merry_slime/src/move_selector.cpp
)

target_include_directories(kadoka_shogi_merry_slime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/merry_slime/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_merry_slime_fusion_test: 検証済み証明の優先・矛盾証明・境界の非点推定・視点の反転・タイムアウトと異尺度の除外・全失敗のfallback・決定性・不正入力を検証する], 依存: [kadoka_shogi_merry_slime] }
  add_executable(kadoka_merry_slime_fusion_test tests/merry_slime_fusion_test.cpp)
  target_link_libraries(kadoka_merry_slime_fusion_test PRIVATE kadoka_shogi_merry_slime)
  add_test(NAME kadoka_merry_slime_fusion_test COMMAND kadoka_merry_slime_fusion_test)

  # { 責務: [kadoka_merry_slime_budget_test: 残り予算の予約・重みに比例した配分・ノードの切り捨て・使用量の差し引きと予約超過の拒否・不正入力（取消不可・識別子重複を含む）の拒否を検証する], 依存: [kadoka_shogi_merry_slime] }
  add_executable(kadoka_merry_slime_budget_test tests/merry_slime_budget_test.cpp)
  target_link_libraries(kadoka_merry_slime_budget_test PRIVATE kadoka_shogi_merry_slime)
  add_test(NAME kadoka_merry_slime_budget_test COMMAND kadoka_merry_slime_budget_test)

  # { 責務: [kadoka_merry_slime_runner_test: 専門AIの実行器の宣言順・時間とノードの超過・例外・未登録・出力の不整合・不正な登録と、着手確定の期限切れ時の復帰を検証する], 依存: [kadoka_shogi_merry_slime] }
  add_executable(kadoka_merry_slime_runner_test tests/merry_slime_runner_test.cpp)
  target_link_libraries(kadoka_merry_slime_runner_test PRIVATE kadoka_shogi_merry_slime)
  add_test(NAME kadoka_merry_slime_runner_test COMMAND kadoka_merry_slime_runner_test)

  # { 責務: [kadoka_merry_slime_diagnosis_test: 局面診断の合法手数・利用可能時間・点推定の上位差（相手視点の反転と手ごとの最深値）・証明の有無・異尺度と非有限値の除外・不正入力の拒否を検証する], 依存: [kadoka_shogi_merry_slime] }
  add_executable(kadoka_merry_slime_diagnosis_test tests/merry_slime_diagnosis_test.cpp)
  target_link_libraries(kadoka_merry_slime_diagnosis_test PRIVATE kadoka_shogi_merry_slime)
  add_test(NAME kadoka_merry_slime_diagnosis_test COMMAND kadoka_merry_slime_diagnosis_test)
endif()

# { 責務: [kadoka_shogi_strategy_engine: StrategyEngine（Game Adapter・Strategy・Manifest の登録と契約検査）と、将棋の Game Adapter・ユキムラ（#305）・メリースライムの専門AI実行器（#443）への接続を提供する（Issue #210）], 依存: [kadoka_shogi_core] [kadoka_shogi_yukimura] [kadoka_shogi_merry_slime] [kadoka_shogi_search_family（テストのみ）] }
add_library(kadoka_shogi_strategy_engine tools/strategy_engine/src/shogi_connection.cpp)

target_include_directories(kadoka_shogi_strategy_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/strategy_engine/include ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_technique/include)

target_link_libraries(kadoka_shogi_strategy_engine PUBLIC kadoka_shogi_core kadoka_shogi_yukimura kadoka_shogi_merry_slime)

# { 責務: [kadoka_search_family_baseline: 将棋の固定局面で4ファミリを同じノード予算で計測する（Issue #210）], 依存: [kadoka_shogi_search_family] [kadoka_shogi_strategy_engine] }
add_executable(kadoka_search_family_baseline tools/search_family/src/baseline_main.cpp)
target_link_libraries(kadoka_search_family_baseline PRIVATE kadoka_shogi_search_family kadoka_shogi_strategy_engine)

if(BUILD_TESTING)
  # { 責務: [kadoka_strategy_engine_test: 登録・識別・契約違反の拒否、将棋の合法手と ExpertManifest の変換、ユキムラの時間制限つき決定、専門AI実行器の型への接続を検証する], 依存: [kadoka_shogi_strategy_engine] [kadoka_shogi_search_family] }
  add_executable(kadoka_strategy_engine_test tests/strategy_engine_test.cpp)
  target_link_libraries(kadoka_strategy_engine_test PRIVATE kadoka_shogi_strategy_engine kadoka_shogi_search_family)
  add_test(NAME kadoka_strategy_engine_test COMMAND kadoka_strategy_engine_test)
endif()

# { 責務: [kadoka_shogi_specialty: Specialty AIの共通骨組み（候補文脈・Objective I/F・EpisodeState・設定とhash・telemetry・Score Fusion adapter・Risk SearchからFearへの変換）と参照実装シーソーを提供する], 依存: [kadoka_shogi_core] [kadoka_shogi_json] [kadoka_shogi_score_fusion] [kadoka_shogi_risk_search] }
add_library(
  kadoka_shogi_specialty
  tools/specialty/src/objective.cpp
  tools/specialty/src/piece_symmetry_objective.cpp
  tools/specialty/src/score_fusion_adapter.cpp
  tools/specialty/src/specialty_config.cpp
  tools/specialty/src/flow_objective.cpp
  tools/specialty/src/flow_state.cpp
  tools/specialty/src/fear_transform.cpp
  tools/specialty/src/fear_components.cpp
  tools/specialty/src/fear_horizon.cpp
  tools/specialty/src/fear_ordering.cpp
  tools/specialty/src/fear_state.cpp
  tools/specialty/src/panic_controller.cpp
  tools/specialty/src/scariest_response.cpp
  tools/specialty/src/telemetry.cpp)

add_dependencies(kadoka_shogi_specialty kadoka_rule_check)

target_include_directories(kadoka_shogi_specialty PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/specialty/include)

target_link_libraries(kadoka_shogi_specialty PUBLIC kadoka_shogi_core kadoka_shogi_json kadoka_shogi_score_fusion
                                                    kadoka_shogi_risk_search)

if(BUILD_TESTING)
  # { 責務: [kadoka_specialty_test: Specialty共通骨組みの範囲検査・config解析とhash・telemetry JSON・対称性Objectiveの決定性を検証する], 依存: [kadoka_shogi_specialty] }
  add_executable(kadoka_specialty_test tests/specialty_test.cpp)
  target_link_libraries(kadoka_specialty_test PRIVATE kadoka_shogi_specialty)
  add_test(NAME kadoka_specialty_test COMMAND kadoka_specialty_test)
endif()

# { 責務: [kadoka_shogi_seesaw: シーソーの左右対称性（LR MirrorTransform・成分別の対称度・RepairGain）・着手選択・exploiter・対局実験・overlay JSON を提供する], 依存: [kadoka_shogi_specialty] }
add_library(
  kadoka_shogi_seesaw
  tools/specialty/src/seesaw_symmetry.cpp tools/specialty/src/seesaw_policy.cpp
  tools/specialty/src/seesaw_objective.cpp tools/specialty/src/seesaw_experiment.cpp
  tools/specialty/src/seesaw_registry.cpp)

target_include_directories(kadoka_shogi_seesaw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/specialty/include)

target_link_libraries(kadoka_shogi_seesaw PUBLIC kadoka_shogi_specialty kadoka_shogi_best_manifest)

if(BUILD_TESTING)
  # { 責務: [kadoka_seesaw_test: シーソーの左右鏡映・成分対称度・RepairGain・着手選択・exploiter・対局実験・overlay JSON を検証する], 依存: [kadoka_shogi_seesaw] }
  add_executable(kadoka_seesaw_test tests/seesaw_test.cpp)
  target_link_libraries(kadoka_seesaw_test PRIVATE kadoka_shogi_seesaw)
  add_test(NAME kadoka_seesaw_test COMMAND kadoka_seesaw_test)
endif()
# { 責務: [kadoka_shogi_fear_lab: 恐れ（逃げ恥 #376）の Courage ablation・Pure / Reference 参照実装・Fear ベンチマークを提供する], 依存: [kadoka_shogi_specialty] [kadoka_shogi_risk_search] }
add_library(kadoka_shogi_fear_lab tools/fear_lab/src/courage_ablation.cpp tools/fear_lab/src/pure_reference.cpp
                                  tools/fear_lab/src/fear_benchmark.cpp)

target_include_directories(kadoka_shogi_fear_lab PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/fear_lab/include)

target_link_libraries(kadoka_shogi_fear_lab PUBLIC kadoka_shogi_specialty kadoka_shogi_risk_search)

if(BUILD_TESTING)
  # { 責務: [kadoka_fear_lab_test: Courage ablation の選択・Pure / Reference 参照実装の値と一致・manifest・ベンチマークの集計を検証する], 依存: [kadoka_shogi_fear_lab] }
  add_executable(kadoka_fear_lab_test tests/fear_lab_test.cpp)
  target_link_libraries(kadoka_fear_lab_test PRIVATE kadoka_shogi_fear_lab)
  add_test(NAME kadoka_fear_lab_test COMMAND kadoka_fear_lab_test)
endif()

# { 責務: [kadoka_shogi_risk_search: 応手評価の平均より厳しい側を重視する危険度つき探索戦略（最悪・CVaR）を提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_risk_search tools/risk_search/src/risk_search_strategy.cpp)

target_include_directories(kadoka_shogi_risk_search PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/risk_search/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_risk_search_strategy_test: 最悪ケース・CVaR・候補選択・不正入力を検証する], 依存: [kadoka_shogi_risk_search] }
  add_executable(kadoka_risk_search_strategy_test tests/risk_search_strategy_test.cpp)
  target_link_libraries(kadoka_risk_search_strategy_test PRIVATE kadoka_shogi_risk_search)
  add_test(NAME kadoka_risk_search_strategy_test COMMAND kadoka_risk_search_strategy_test)

  # { 責務: [kadoka_best_manifest_test: 3層構成とmanifest変換をCTestで検証する], 依存: [kadoka_shogi_best_manifest] }
  add_executable(kadoka_best_manifest_test tests/kadoka_best_manifest_test.cpp)
  target_link_libraries(kadoka_best_manifest_test PRIVATE kadoka_shogi_best_manifest)
  add_test(NAME kadoka_best_manifest_test COMMAND kadoka_best_manifest_test)
  # { 責務: [kadoka_participant_registry_test: 競技個体のID・登録・保存復元を検証する], 依存: [kadoka_shogi_best_manifest] }
  add_executable(kadoka_participant_registry_test tests/kadoka_participant_registry_test.cpp)
  target_link_libraries(kadoka_participant_registry_test PRIVATE kadoka_shogi_best_manifest)
  add_test(NAME kadoka_participant_registry_test COMMAND kadoka_participant_registry_test)

  # { 責務: [kadoka_ai_technique_contract_test: Strategy / Trainer 共通契約と検査関数をCTestで検証する], 依存: [ヘッダのみ（tools/ai_technique/include）] }
  add_executable(kadoka_ai_technique_contract_test tests/kadoka_ai_technique_contract_test.cpp)
  target_include_directories(kadoka_ai_technique_contract_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_technique/include)
  add_test(NAME kadoka_ai_technique_contract_test COMMAND kadoka_ai_technique_contract_test)

  # { 責務: [kadoka_match_scheduler_test: 組合せ生成と再現性をCTestで検証する], 依存: [kadoka_shogi_league_scheduler] }
  add_executable(kadoka_match_scheduler_test tests/kadoka_match_scheduler_test.cpp)
  target_link_libraries(kadoka_match_scheduler_test PRIVATE kadoka_shogi_league_scheduler)
  add_test(NAME kadoka_match_scheduler_test COMMAND kadoka_match_scheduler_test)

  # { 責務: [kadoka_rating_store_test: rating更新と保存復元を検証する], 依存: [kadoka_shogi_rating_store] }
  add_executable(kadoka_rating_store_test tests/kadoka_rating_store_test.cpp)
  target_link_libraries(kadoka_rating_store_test PRIVATE kadoka_shogi_rating_store)
  add_test(NAME kadoka_rating_store_test COMMAND kadoka_rating_store_test)
  # { 責務: [kadoka_model_registry_test: manifest・互換判定・再読込の回帰検証をCTestへ登録する], 依存: [kadoka_shogi_model_registry] }
  add_executable(kadoka_model_registry_test tests/kadoka_model_registry_test.cpp)
  target_link_libraries(kadoka_model_registry_test PRIVATE kadoka_shogi_model_registry)
  add_test(NAME kadoka_model_registry_test COMMAND kadoka_model_registry_test
                                                   ${CMAKE_CURRENT_SOURCE_DIR}/models/examples/model_manifest_v1.json)

  # { 責務: [kadoka_confidence_scorer_test: 信頼度の計算と入力境界を検証する], 依存: [kadoka_shogi_confidence_scorer] }
  add_executable(kadoka_confidence_scorer_test tests/kadoka_confidence_scorer_test.cpp)
  target_link_libraries(kadoka_confidence_scorer_test PRIVATE kadoka_shogi_confidence_scorer)
  add_test(NAME kadoka_confidence_scorer_test COMMAND kadoka_confidence_scorer_test)

  # { 責務: [kadoka_relabeler_test: 複数AI評価と失敗処理を検証する], 依存: [kadoka_shogi_relabeler] }
  add_executable(kadoka_relabeler_test tests/kadoka_relabeler_test.cpp)
  target_link_libraries(kadoka_relabeler_test PRIVATE kadoka_shogi_relabeler)
  add_test(NAME kadoka_relabeler_test COMMAND kadoka_relabeler_test)

  add_executable(core_smoke_test tests/core_smoke_test.cpp)
  target_link_libraries(core_smoke_test PRIVATE kadoka_shogi_core)
  add_test(NAME core_smoke_test COMMAND core_smoke_test)

  add_executable(movegen_test tests/movegen_test.cpp)
  target_link_libraries(movegen_test PRIVATE kadoka_shogi_core)
  add_test(NAME movegen_test COMMAND movegen_test)

  add_executable(usi_engine_test tests/usi_engine_test.cpp)
  target_link_libraries(usi_engine_test PRIVATE kadoka_shogi_core)
  add_test(NAME usi_engine_test COMMAND usi_engine_test)

  add_test(NAME usi_engine_protocol_test
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/usi_engine_protocol_test.py
                   $<TARGET_FILE:kadoka_usi_engine>)

  # 番犬ヌーヌーの Opening Territory / TerritoryTracker の検査（#508）
  add_test(NAME banken_nunu_territory_test
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/banken_nunu/banken_nunu_territory_test.py)

  add_executable(legal_move_test tests/legal_move_test.cpp)
  target_link_libraries(legal_move_test PRIVATE kadoka_shogi_core)
  add_test(NAME legal_move_test COMMAND legal_move_test)

  add_executable(repetition_test tests/repetition_test.cpp)
  target_link_libraries(repetition_test PRIVATE kadoka_shogi_core)
  add_test(NAME repetition_test COMMAND repetition_test)

  add_executable(search_request_test tests/search_request_test.cpp)
  target_link_libraries(search_request_test PRIVATE kadoka_shogi_core)
  add_test(NAME search_request_test COMMAND search_request_test)

  add_executable(terminal_test tests/terminal_test.cpp)
  target_link_libraries(terminal_test PRIVATE kadoka_shogi_core)
  add_test(NAME terminal_test COMMAND terminal_test)

  add_executable(impasse_test tests/impasse_test.cpp)
  target_link_libraries(impasse_test PRIVATE kadoka_shogi_core)
  add_test(NAME impasse_test COMMAND impasse_test)

  add_executable(runtime_turn_runner_test tests/runtime_turn_runner_test.cpp)
  target_link_libraries(runtime_turn_runner_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME runtime_turn_runner_test COMMAND runtime_turn_runner_test)

  add_executable(player_api_test tests/player_api_test.cpp)
  target_link_libraries(player_api_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME player_api_test COMMAND player_api_test)

  add_executable(ai_package_json_observation_parser_test tests/ai_package_json_observation_parser_test.cpp)
  target_link_libraries(ai_package_json_observation_parser_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_json_observation_parser_test COMMAND ai_package_json_observation_parser_test)

  add_executable(model_hub_trust_store_test tests/model_hub_trust_store_test.cpp)
  target_link_libraries(model_hub_trust_store_test PRIVATE kadoka_shogi_model_registry)
  add_test(NAME model_hub_trust_store_test COMMAND model_hub_trust_store_test)

  add_executable(model_hub_security_profile_test tests/model_hub_security_profile_test.cpp)
  target_link_libraries(model_hub_security_profile_test PRIVATE kadoka_shogi_model_registry)
  add_test(NAME model_hub_security_profile_test COMMAND model_hub_security_profile_test)

  add_executable(model_hub_package_detail_test tests/model_hub_package_detail_test.cpp)
  target_link_libraries(model_hub_package_detail_test PRIVATE kadoka_shogi_model_registry kadoka_shogi_ai_package)
  add_test(NAME model_hub_package_detail_test COMMAND model_hub_package_detail_test)
endif()

add_library(kadoka_shogi_league_diversity_metrics tools/dataset_registry/src/league_diversity_metrics.cpp)
target_link_libraries(kadoka_shogi_league_diversity_metrics PUBLIC kadoka_shogi_json)
target_include_directories(
  kadoka_shogi_league_diversity_metrics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dataset_registry/include
                                               ${CMAKE_CURRENT_SOURCE_DIR}/tools/kadoka_best/include)

if(BUILD_TESTING)
  add_executable(league_diversity_metrics_test tests/league_diversity_metrics_test.cpp)
  target_link_libraries(league_diversity_metrics_test PRIVATE kadoka_shogi_league_diversity_metrics)
  add_test(NAME league_diversity_metrics_test COMMAND league_diversity_metrics_test)
endif()

add_library(kadoka_shogi_champion_gate STATIC tools/kadoka_best/src/champion_gate.cpp)
target_link_libraries(kadoka_shogi_champion_gate PUBLIC kadoka_shogi_json)
target_include_directories(kadoka_shogi_champion_gate PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/kadoka_best/include
                                                             ${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_league/include)

if(BUILD_TESTING)
  add_executable(champion_gate_test tests/champion_gate_test.cpp)
  target_link_libraries(champion_gate_test PRIVATE kadoka_shogi_champion_gate)
  add_test(NAME champion_gate_test COMMAND champion_gate_test)
endif()

# { 責務: [kadoka_shogi_official_runner: 公式モデル1世代のRunnerと、trainer_v1を使う学習フック（Issue #69）を提供する], 依存: [kadoka_shogi_champion_gate] [kadoka_shogi_json] [kadoka_shogi_trainer_v1] }
add_library(kadoka_shogi_official_runner STATIC tools/official_runner/src/generation_runner.cpp
                                                tools/official_runner/src/hooks.cpp)
target_link_libraries(kadoka_shogi_official_runner PUBLIC kadoka_shogi_champion_gate kadoka_shogi_json
                                                          kadoka_shogi_trainer_v1)
target_include_directories(kadoka_shogi_official_runner
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/official_runner/include)

# { 責務: [kadoka_official_generation: 公式モデル1世代を1回実行するCLI（selfplay・evaluate は Issue #69 で未接続）], 依存: [kadoka_shogi_official_runner] }
add_executable(kadoka_official_generation tools/official_runner/main.cpp)
target_link_libraries(kadoka_official_generation PRIVATE kadoka_shogi_official_runner)

if(BUILD_TESTING)
  add_executable(official_generation_runner_test tests/official_generation_runner_test.cpp)
  target_link_libraries(official_generation_runner_test PRIVATE kadoka_shogi_official_runner)
  add_test(NAME official_generation_runner_test COMMAND official_generation_runner_test)

  # { 責務: [official_hooks_test: trainer_v1 の学習フックと未接続フックの失敗扱いをCTestで検証する], 依存: [kadoka_shogi_official_runner] }
  add_executable(official_hooks_test tests/official_hooks_test.cpp)
  target_link_libraries(official_hooks_test PRIVATE kadoka_shogi_official_runner)
  add_test(NAME official_hooks_test COMMAND official_hooks_test)
endif()

add_library(kadoka_shogi_dataset_recipe_resolver STATIC tools/dataset_registry/src/dataset_recipe_resolver.cpp)
target_include_directories(kadoka_shogi_dataset_recipe_resolver
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dataset_registry/include)
target_compile_features(kadoka_shogi_dataset_recipe_resolver PUBLIC cxx_std_20)
target_link_libraries(kadoka_shogi_dataset_recipe_resolver PUBLIC kadoka_shogi_json)

if(BUILD_TESTING)
  add_executable(dataset_recipe_resolver_test tests/dataset_recipe_resolver_test.cpp)
  target_link_libraries(dataset_recipe_resolver_test PRIVATE kadoka_shogi_dataset_recipe_resolver)
  add_test(NAME dataset_recipe_resolver_test COMMAND dataset_recipe_resolver_test)

  add_executable(training_template_registry_test tests/training_template_registry_test.cpp)
  target_link_libraries(training_template_registry_test PRIVATE kadoka_shogi_training_recipe)
  add_test(NAME training_template_registry_test COMMAND training_template_registry_test)
endif()

add_library(kadoka_shogi_dataset_transformer STATIC tools/dataset_registry/src/dataset_transformer.cpp)
target_link_libraries(kadoka_shogi_dataset_transformer PUBLIC kadoka_shogi_json)
target_include_directories(kadoka_shogi_dataset_transformer
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dataset_registry/include)

if(BUILD_TESTING)
  add_executable(dataset_transformer_test tests/dataset_transformer_test.cpp)
  target_link_libraries(dataset_transformer_test PRIVATE kadoka_shogi_dataset_transformer)
  add_test(NAME dataset_transformer_test COMMAND dataset_transformer_test)

  add_executable(model_hub_security_view_test tests/model_hub_security_view_test.cpp)
  target_link_libraries(model_hub_security_view_test PRIVATE kadoka_shogi_model_registry kadoka_shogi_ai_package)
  add_test(NAME model_hub_security_view_test COMMAND model_hub_security_view_test)

  add_executable(ai_package_sandboxed_runner_test tests/ai_package_sandboxed_runner_test.cpp)
  target_link_libraries(ai_package_sandboxed_runner_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_sandboxed_runner_test COMMAND ai_package_sandboxed_runner_test)

  # { 責務: [posix_process_launcher_test: POSIX launcher の出力分離・作業ディレクトリ・環境・強制終了・起動失敗をCTestに登録する（Windowsでは対象外）] }
  if(NOT WIN32)
    add_executable(posix_process_launcher_test tests/posix_process_launcher_test.cpp)
    target_link_libraries(posix_process_launcher_test PRIVATE kadoka_shogi_ai_package)
    add_test(NAME posix_process_launcher_test COMMAND posix_process_launcher_test)
  endif()

  add_executable(ai_package_inference_stop_policy_test tests/ai_package_inference_stop_policy_test.cpp)
  target_link_libraries(ai_package_inference_stop_policy_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_inference_stop_policy_test COMMAND ai_package_inference_stop_policy_test)

  add_executable(ai_package_sandbox_backend_test tests/ai_package_sandbox_backend_test.cpp)
  target_link_libraries(ai_package_sandbox_backend_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_sandbox_backend_test COMMAND ai_package_sandbox_backend_test)

  add_executable(ai_package_manifest_permissions_test tests/ai_package_manifest_permissions_test.cpp)
  target_link_libraries(ai_package_manifest_permissions_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_manifest_permissions_test COMMAND ai_package_manifest_permissions_test)

  add_executable(ai_package_preset_manifest_test tests/ai_package_preset_manifest_test.cpp)
  target_link_libraries(ai_package_preset_manifest_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_preset_manifest_test COMMAND ai_package_preset_manifest_test)

  # { 責務: [preset_checkpoint_test: Preset checkpointの保存拒否・照合・名前空間・リセット・learning規則をCTestに登録する], 依存: [kadoka_shogi_preset_checkpoint] }
  add_executable(preset_checkpoint_test tests/preset_checkpoint_test.cpp)
  target_link_libraries(preset_checkpoint_test PRIVATE kadoka_shogi_preset_checkpoint)
  add_test(NAME preset_checkpoint_test COMMAND preset_checkpoint_test)

  # { 責務: [preset_catalog_test: Preset登録・公式AI分離・参考Preset・custom AI登録をCTestに登録する], 依存: [kadoka_shogi_preset_catalog kadoka_shogi_preset_checkpoint] }
  add_executable(preset_catalog_test tests/preset_catalog_test.cpp)
  target_link_libraries(preset_catalog_test PRIVATE kadoka_shogi_preset_catalog kadoka_shogi_preset_checkpoint)
  add_test(NAME preset_catalog_test COMMAND preset_catalog_test)
  add_test(NAME preset_cli_list_test COMMAND preset_cli list)
  add_test(NAME preset_cli_compose_test COMMAND preset_cli compose my-mix alpha-beta mcts-puct)
  # { 責務: [preset_cli_select_test: GUI の選択結果 JSON から custom AI を CLI で作れることをCTestに登録する], 依存: [preset_cli] }
  add_test(NAME preset_cli_select_test COMMAND preset_cli select
                                               ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/preset_selection_sample.json)
  # { 責務: [preset_cli_config_test: config ファイルの Preset を CLI が読めることをCTestに登録する], 依存: [preset_cli] }
  add_test(NAME preset_cli_config_test
           COMMAND preset_cli --config ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/preset_config_sample.json show
                   sample-tech)
  # { 責務: [ui_preset_select_test: Preset選択画面の配信と契約JSON生成をCTestに登録する], 依存: [python3 node] }
  add_test(
    NAME ui_preset_select_test
    COMMAND ${Python3_EXECUTABLE} -m unittest ${CMAKE_CURRENT_SOURCE_DIR}/tests/ui_preset_select_test.py
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  # { 責務: [training_sample_test: 学習sampleのround-trip・不正入力拒否・経路識別・exporterをCTestに登録する], 依存: [kadoka_shogi_training_sample] }
  add_executable(training_sample_test tests/training_sample_test.cpp)
  target_link_libraries(training_sample_test PRIVATE kadoka_shogi_training_sample)
  add_test(NAME training_sample_test COMMAND training_sample_test)

  # { 責務: [preset_training_test: Presetの学習テンプレート実行（trainable限定・続きからの学習・不正入力での不変）をCTestに登録する], 依存: [kadoka_shogi_preset_training] }
  add_executable(preset_training_test tests/preset_training_test.cpp)
  target_link_libraries(preset_training_test PRIVATE kadoka_shogi_preset_training)
  add_test(NAME preset_training_test COMMAND preset_training_test)

  # { 責務: [trainer_v1_test: Trainer v1 のpath-aware key・統計・不正入力拒否・JSON Lines集計・checkpoint保存読込をCTestに登録する], 依存: [kadoka_shogi_trainer_v1] }
  add_executable(trainer_v1_test tests/trainer_v1_test.cpp)
  target_link_libraries(trainer_v1_test PRIVATE kadoka_shogi_trainer_v1)
  add_test(NAME trainer_v1_test COMMAND trainer_v1_test)

  add_executable(ai_package_integrity_checker_test tests/ai_package_integrity_checker_test.cpp)
  target_link_libraries(ai_package_integrity_checker_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME ai_package_integrity_checker_test COMMAND ai_package_integrity_checker_test)

  add_executable(board_recognition_adapter_test tests/board_recognition_adapter_test.cpp)
  target_link_libraries(board_recognition_adapter_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME board_recognition_adapter_test COMMAND board_recognition_adapter_test)

  # { 責務: [path_history_test: 経路識別・保持上限・保存形式の回帰検証を登録する], 依存: [kadoka_shogi_ai_package] }
  add_executable(path_history_test tests/path_history_test.cpp)
  target_link_libraries(path_history_test PRIVATE kadoka_shogi_ai_package)
  add_test(NAME path_history_test COMMAND path_history_test)

  add_executable(game_history_test tests/game_history_test.cpp)
  target_link_libraries(game_history_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME game_history_test COMMAND game_history_test)

  add_executable(training_record_test tests/training_record_test.cpp)
  target_link_libraries(training_record_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME training_record_test COMMAND training_record_test)
  # { 責務: [pure_cma_es_test: CMA-ESの標本・更新・決定性・チェックポイント・AIの合法性・上限・中断・学習・昇格・比較・リーグを検証する（Issue #486）], 依存: [kadoka_shogi_pure_cma_es] [kadoka_shogi_pure_cma_es_engine] [kadoka_shogi_pure_cma_es_training] }
  add_executable(pure_cma_es_test tests/pure_cma_es_test.cpp)
  target_link_libraries(pure_cma_es_test PRIVATE kadoka_shogi_pure_cma_es kadoka_shogi_pure_cma_es_engine
                                                 kadoka_shogi_pure_cma_es_training)
  add_test(NAME pure_cma_es_test COMMAND pure_cma_es_test)

  add_executable(pure_tree_test tests/pure_tree_test.cpp)
  target_link_libraries(pure_tree_test PRIVATE kadoka_shogi_pure_tree)
  add_test(NAME pure_tree_test COMMAND pure_tree_test)
  if(MSVC)
    target_compile_options(pure_tree_test PRIVATE /UNDEBUG)
  else()
    target_compile_options(pure_tree_test PRIVATE -UNDEBUG)
  endif()

  # { 責務: [pure_tree_source_stats_test: 出所別統計の分離・集計・保存と従来形式の読込を検証する], 依存: [kadoka_shogi_pure_tree] }
  add_executable(pure_tree_source_stats_test tests/pure_tree_source_stats_test.cpp)
  target_link_libraries(pure_tree_source_stats_test PRIVATE kadoka_shogi_pure_tree)
  add_test(NAME pure_tree_source_stats_test COMMAND pure_tree_source_stats_test)
  if(MSVC)
    target_compile_options(pure_tree_source_stats_test PRIVATE /UNDEBUG)
  else()
    target_compile_options(pure_tree_source_stats_test PRIVATE -UNDEBUG)
  endif()

  # { 責務: [kadoka_pure_best_first_search_test: 合成木でのminimax一致・符号・終局優先・予算・時間・取り消し・決定性を検証する], 依存: [標準ライブラリのみ] }
  add_executable(kadoka_pure_best_first_search_test tests/pure_best_first_search_test.cpp)
  target_link_libraries(kadoka_pure_best_first_search_test PRIVATE kadoka_shogi_pure_best_first)
  add_test(NAME kadoka_pure_best_first_search_test COMMAND kadoka_pure_best_first_search_test)

  # { 責務: [kadoka_pure_best_first_core_test: Core局面での合法性・履歴・Registry登録・制限変換を検証する], 依存: [kadoka_shogi_pure_best_first] }
  add_executable(kadoka_pure_best_first_core_test tests/pure_best_first_core_test.cpp)
  target_link_libraries(kadoka_pure_best_first_core_test PRIVATE kadoka_shogi_pure_best_first)
  add_test(NAME kadoka_pure_best_first_core_test COMMAND kadoka_pure_best_first_core_test)

  # { 責務: [kadoka_pure_best_first_match_test: 固定条件の対局で合法性と決定性を確かめ、固定評価の αβ 基準と比較する記録を出す], 依存: [kadoka_shogi_pure_best_first] [kadoka_shogi_alpha_beta] }
  add_executable(kadoka_pure_best_first_match_test tests/pure_best_first_match_test.cpp)
  target_link_libraries(kadoka_pure_best_first_match_test PRIVATE kadoka_shogi_pure_best_first kadoka_shogi_alpha_beta)
  add_test(NAME kadoka_pure_best_first_match_test COMMAND kadoka_pure_best_first_match_test)
  add_executable(pure_thompson_test tests/pure_thompson_test.cpp)
  target_link_libraries(pure_thompson_test PRIVATE kadoka_shogi_pure_thompson kadoka_shogi_pure_thompson_league)
  add_test(NAME pure_thompson_test COMMAND pure_thompson_test)
  if(MSVC)
    target_compile_options(pure_thompson_test PRIVATE /UNDEBUG)
  else()
    target_compile_options(pure_thompson_test PRIVATE -UNDEBUG)
  endif()

  add_executable(pure_flat_monte_carlo_test tests/pure_flat_monte_carlo_test.cpp)
  target_link_libraries(pure_flat_monte_carlo_test PRIVATE kadoka_shogi_pure_flat_monte_carlo)
  add_test(NAME pure_flat_monte_carlo_test COMMAND pure_flat_monte_carlo_test)
  if(MSVC)
    target_compile_options(pure_flat_monte_carlo_test PRIVATE /UNDEBUG)
  else()
    target_compile_options(pure_flat_monte_carlo_test PRIVATE -UNDEBUG)
  endif()

  # { 責務: [pure_flat_monte_carlo_match_test: Flat Monte Carlo の Registry 登録、リーグ対局、固定 seed の再現、αβ 基準との対局を検証する], 依存: [kadoka_shogi_pure_flat_monte_carlo_league] [kadoka_shogi_alpha_beta] }
  add_executable(pure_flat_monte_carlo_match_test tests/pure_flat_monte_carlo_match_test.cpp)
  target_link_libraries(pure_flat_monte_carlo_match_test PRIVATE kadoka_shogi_pure_flat_monte_carlo_league
                                                                 kadoka_shogi_alpha_beta)
  add_test(NAME pure_flat_monte_carlo_match_test COMMAND pure_flat_monte_carlo_match_test)
  if(MSVC)
    target_compile_options(pure_flat_monte_carlo_match_test PRIVATE /UNDEBUG)
  else()
    target_compile_options(pure_flat_monte_carlo_match_test PRIVATE -UNDEBUG)
  endif()

  add_executable(training_parser_test tests/training_parser_test.cpp)
  target_link_libraries(training_parser_test PRIVATE kadoka_shogi_training_parser)
  add_test(NAME training_parser_test COMMAND training_parser_test)

  add_executable(recursive_training_importer_test tests/recursive_training_importer_test.cpp)
  target_link_libraries(recursive_training_importer_test PRIVATE kadoka_shogi_training_parser)
  add_test(NAME recursive_training_importer_test COMMAND recursive_training_importer_test)

  # { 責務: [dataset_registry_test: 登録・再読込・参照整合性の回帰検証をCTestに登録する], 依存: [kadoka_shogi_dataset_registry] }
  add_executable(dataset_registry_test tests/dataset_registry_test.cpp)
  target_link_libraries(dataset_registry_test PRIVATE kadoka_shogi_dataset_registry)
  add_test(NAME dataset_registry_test COMMAND dataset_registry_test)

  # { 責務: [checkpoint_manager_test: pointer公開とretentionの回帰検証をCTestに登録する], 依存: [kadoka_shogi_checkpoint_manager] }
  add_executable(checkpoint_manager_test tests/checkpoint_manager_test.cpp)
  target_link_libraries(checkpoint_manager_test PRIVATE kadoka_shogi_checkpoint_manager)
  add_test(NAME checkpoint_manager_test COMMAND checkpoint_manager_test)

  # { 責務: [checkpoint_store_test: checkpoint形式と破損・上書き拒否の回帰検証を登録する] 引数: [checkpoint_store_test.cpp: 独立した回帰テスト] 戻り値:
  # [CTestのcheckpoint_store_test] }
  add_executable(checkpoint_store_test tests/checkpoint_store_test.cpp)
  target_link_libraries(checkpoint_store_test PRIVATE kadoka_shogi_checkpoint_store)
  add_test(NAME checkpoint_store_test COMMAND checkpoint_store_test)

  # { 責務: [checkpoint_resume_continuity_test: 保存後の再開がRNGとoptimizer状態を含めて中断なしの学習と一致することを検証する] 依存: [kadoka_shogi_checkpoint_store] }
  add_executable(checkpoint_resume_continuity_test tests/checkpoint_resume_continuity_test.cpp)
  target_link_libraries(checkpoint_resume_continuity_test PRIVATE kadoka_shogi_checkpoint_store)
  add_test(NAME checkpoint_resume_continuity_test COMMAND checkpoint_resume_continuity_test)
endif()

# { 責務: [kadoka_shogi_reference_trainer: Trainer共通I/Fと線形モデルのreference trainerを提供する], 依存: [kadoka_rule_check]
# [kadoka_shogi_checkpoint_store] }
add_library(kadoka_shogi_reference_trainer tools/reference_trainer/src/reference_trainer.cpp)
add_dependencies(kadoka_shogi_reference_trainer kadoka_rule_check)
target_include_directories(kadoka_shogi_reference_trainer
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/reference_trainer/include)
target_link_libraries(kadoka_shogi_reference_trainer PUBLIC kadoka_shogi_checkpoint_store)

if(BUILD_TESTING)
  # { 責務: [reference_trainer_test: 学習の収束・決定性・checkpoint再開・不正入力の拒否をCTestに登録する] }
  add_executable(reference_trainer_test tests/reference_trainer_test.cpp)
  target_link_libraries(reference_trainer_test PRIVATE kadoka_shogi_reference_trainer)
  add_test(NAME reference_trainer_test COMMAND reference_trainer_test)
endif()

# { 責務: [kadoka_shogi_user_model_e2e: 指し手を採点する線形モデルと、作成・登録・読込のパイプラインを提供する], 依存: [kadoka_rule_check]
# [kadoka_shogi_reference_trainer, kadoka_shogi_model_registry, kadoka_shogi_runtime, kadoka_shogi_dataset_transformer] }
add_library(kadoka_shogi_user_model_e2e tools/user_model_e2e/src/linear_model_engine.cpp
                                        tools/user_model_e2e/src/pipeline.cpp)
add_dependencies(kadoka_shogi_user_model_e2e kadoka_rule_check)
target_include_directories(kadoka_shogi_user_model_e2e PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/user_model_e2e/include)
target_link_libraries(kadoka_shogi_user_model_e2e PUBLIC kadoka_shogi_reference_trainer kadoka_shogi_model_registry
                                                         kadoka_shogi_runtime kadoka_shogi_dataset_transformer)

# { 責務: [kadoka_user_model_e2e: ユーザーモデルの作成・登録・読込・対局・履歴出力を、ビルド成果物で通しで確かめる], 依存: [kadoka_rule_check]
# [kadoka_shogi_user_model_e2e] }
add_executable(kadoka_user_model_e2e tools/user_model_e2e/main.cpp)
add_dependencies(kadoka_user_model_e2e kadoka_rule_check)
target_link_libraries(kadoka_user_model_e2e PRIVATE kadoka_shogi_user_model_e2e)
install(TARGETS kadoka_user_model_e2e RUNTIME DESTINATION bin)
if(BUILD_TESTING)
  add_test(NAME kadoka_user_model_e2e
           COMMAND kadoka_user_model_e2e ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/user_model_e2e
                   ${CMAKE_BINARY_DIR}/user_model_e2e_work)
endif()

if(BUILD_TESTING)
  add_executable(semantic_action_test tests/semantic_action_test.cpp)
  target_link_libraries(semantic_action_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME semantic_action_test COMMAND semantic_action_test)

  add_executable(headless_match_test tests/headless_match_test.cpp)
  target_link_libraries(headless_match_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME headless_match_test COMMAND headless_match_test)

  add_executable(match_clock_test tests/match_clock_test.cpp)
  target_link_libraries(match_clock_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME match_clock_test COMMAND match_clock_test)

  add_executable(time_control_mode_test tests/time_control_mode_test.cpp)
  target_link_libraries(time_control_mode_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME time_control_mode_test COMMAND time_control_mode_test)

  add_executable(time_forfeit_test tests/time_forfeit_test.cpp)
  target_link_libraries(time_forfeit_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME time_forfeit_test COMMAND time_forfeit_test)

  add_executable(impasse_outcome_test tests/impasse_outcome_test.cpp)
  target_link_libraries(impasse_outcome_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME impasse_outcome_test COMMAND impasse_outcome_test)

  add_executable(headless_impasse_test tests/headless_impasse_test.cpp)
  target_link_libraries(headless_impasse_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME headless_impasse_test COMMAND headless_impasse_test)

  add_executable(process_ai_backend_helper tests/process_ai_backend_helper.cpp)

  add_executable(process_ai_backend_test tests/process_ai_backend_test.cpp)
  target_link_libraries(process_ai_backend_test PRIVATE kadoka_shogi_runtime)
  add_test(NAME process_ai_backend_test
           COMMAND process_ai_backend_test $<TARGET_FILE:process_ai_backend_helper> ${Python3_EXECUTABLE}
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/process_ai_backend_helper.py)
endif()

if(BUILD_TESTING)
  add_test(NAME usi_match_test COMMAND ${Python3_EXECUTABLE}
                                       ${CMAKE_CURRENT_SOURCE_DIR}/tests/usi_match/usi_match_test.py)
endif()

# { 責務: [kadoka_shogi_match_result_store: 対局結果を1行1対局のJSON Linesとして保存・読込する], 依存: [kadoka_shogi_json] [kadoka_shogi_runtime] [kadoka_rule_check] }
add_library(kadoka_shogi_match_result_store tools/match_result_store/src/match_result_store.cpp)

add_dependencies(kadoka_shogi_match_result_store kadoka_rule_check)

target_include_directories(kadoka_shogi_match_result_store
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/match_result_store/include)

target_link_libraries(kadoka_shogi_match_result_store PUBLIC kadoka_shogi_json kadoka_shogi_runtime)

if(BUILD_TESTING)
  add_executable(match_result_store_test tests/match_result_store_test.cpp)
  target_link_libraries(match_result_store_test PRIVATE kadoka_shogi_match_result_store)
  add_test(NAME match_result_store_test COMMAND match_result_store_test)
endif()

# { 責務: [kadoka_shogi_bad_move_label: 評価急落・駒損・玉の安全度低下から悪手の教師候補を生成する], 依存: [なし（独立）] }
add_library(kadoka_shogi_bad_move_label tools/bad_move_label/src/bad_move_label.cpp)

target_include_directories(kadoka_shogi_bad_move_label PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/bad_move_label/include)

if(BUILD_TESTING)
  add_executable(bad_move_label_test tests/bad_move_label_test.cpp)
  target_link_libraries(bad_move_label_test PRIVATE kadoka_shogi_bad_move_label)
  add_test(NAME bad_move_label_test COMMAND bad_move_label_test)
endif()

# { 責務: [kadoka_shogi_minimax_regret: 未来の場合ごとの後知恵最善との差（後悔）を行列にし、Minimax・期待・CVaR・頑健な後悔で候補手を選ぶ計算を提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_minimax_regret tools/minimax_regret/src/minimax_regret.cpp)

target_include_directories(kadoka_shogi_minimax_regret PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/minimax_regret/include)

if(BUILD_TESTING)
  # { 責務: [kadoka_minimax_regret_test: 後悔行列・後知恵最善・Minimax選択・欠損・同点・もっともらしさ・CVaR・頑健後悔・anytime区間・実現後悔と較正を検証する], 依存: [kadoka_shogi_minimax_regret] }
  add_executable(kadoka_minimax_regret_test tests/minimax_regret_test.cpp)
  target_link_libraries(kadoka_minimax_regret_test PRIVATE kadoka_shogi_minimax_regret)
  add_test(NAME kadoka_minimax_regret_test COMMAND kadoka_minimax_regret_test)
endif()

# { 責務: [kadoka_shogi_minimax_regret_ext: 場合の生成・Core（#217）から作る評価行列・学習器・Pure登録・局面単位のベンチマーク入口を提供する], 依存: [kadoka_shogi_core] [kadoka_shogi_minimax_regret] }
add_library(
  kadoka_shogi_minimax_regret_ext
  tools/minimax_regret/src/scenario_generator.cpp tools/minimax_regret/src/core_adapter.cpp
  tools/minimax_regret/src/regret_predictor.cpp tools/minimax_regret/src/pure_registry.cpp
  tools/minimax_regret/src/benchmark.cpp)

target_include_directories(kadoka_shogi_minimax_regret_ext
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/minimax_regret/include)

target_link_libraries(kadoka_shogi_minimax_regret_ext PUBLIC kadoka_shogi_minimax_regret kadoka_shogi_core)

if(BUILD_TESTING)
  # { 責務: [kadoka_minimax_regret_ext_test: 場合の直積、Core 接続の行列（合法手・取消・詰み・先後）、最悪応手、学習器、Pure登録、ベンチマークを検証する], 依存: [kadoka_shogi_minimax_regret_ext] }
  add_executable(kadoka_minimax_regret_ext_test tests/minimax_regret_ext_test.cpp)
  target_link_libraries(kadoka_minimax_regret_ext_test PRIVATE kadoka_shogi_minimax_regret_ext)
  add_test(NAME kadoka_minimax_regret_ext_test COMMAND kadoka_minimax_regret_ext_test)
endif()

# { 責務: [kadoka_shogi_rom: メタルスライムのロム v0（接触・離脱・逃走路・追撃費用・一方的利益・殴り合い危険・行き止まり危険の特徴量、RomObjective、Progress Floor の選択規則、RomEngine）を提供する], 依存: [kadoka_shogi_core] [kadoka_shogi_specialty] }
add_library(kadoka_shogi_rom tools/rom/src/rom_features.cpp tools/rom/src/rom_objective.cpp
                             tools/rom/src/rom_selector.cpp tools/rom/src/rom_engine.cpp)

add_dependencies(kadoka_shogi_rom kadoka_rule_check)

target_include_directories(kadoka_shogi_rom PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/rom/include)

target_link_libraries(kadoka_shogi_rom PUBLIC kadoka_shogi_core kadoka_shogi_specialty)

if(BUILD_TESTING)
  # { 責務: [kadoka_rom_test: ロム v0 の接触・一方的利益・離脱・評価・選択規則・RomEngine の振る舞いを検証する], 依存: [kadoka_shogi_rom] }
  add_executable(kadoka_rom_test tests/rom_test.cpp)
  target_link_libraries(kadoka_rom_test PRIVATE kadoka_shogi_rom)
  add_test(NAME kadoka_rom_test COMMAND kadoka_rom_test)
endif()

# { 責務: [kadoka_shogi_rom の追加ソース（ROM の判断記録の JSON Lines 保存と、Pressure 対 Disengagement の比較入口）を登録する] }
target_sources(kadoka_shogi_rom PRIVATE tools/rom/src/rom_telemetry.cpp tools/rom/src/rom_benchmark.cpp)
# { 責務: [kadoka_shogi_mei_promotion: 鳴の成り特化評価（PromotionUtility・PromotionDelta・成り機会・生存・連鎖・成りの波・成り/不成の選択・プリセット・タグ・Pure参照）を、特徴量を入力とする純粋関数として提供する], 依存: [標準ライブラリのみ] }
add_library(kadoka_shogi_mei_promotion tools/mei_promotion/src/mei_promotion.cpp)

target_include_directories(kadoka_shogi_mei_promotion PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/mei_promotion/include)

if(BUILD_TESTING)
  # { 責務: [mei_promotion_test: 成り評価の式・成り/不成の許容差・強制成りの扱い・identity metrics・Pure参照・タグ・検証を検査する], 依存: [kadoka_shogi_mei_promotion] }
  add_executable(mei_promotion_test tests/mei_promotion_test.cpp)
  target_link_libraries(mei_promotion_test PRIVATE kadoka_shogi_mei_promotion)
  add_test(NAME mei_promotion_test COMMAND mei_promotion_test)
endif()

# { 責務: [kadoka_shogi_mei_core: 鳴の評価入力を Core の盤面・合法手から作り（成り候補・PromotionDelta・侵入路・圧力・効用の各項）、固定条件の着手決定と Registry 登録を提供する], 依存: [kadoka_shogi_core, kadoka_shogi_mei_promotion, kadoka_shogi_best_manifest, kadoka_shogi_dataset_transformer] }
add_library(kadoka_shogi_mei_core tools/mei_promotion/src/core_adapter.cpp tools/mei_promotion/src/mei_decision.cpp)

target_include_directories(kadoka_shogi_mei_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/mei_promotion/include)
target_link_libraries(kadoka_shogi_mei_core PUBLIC kadoka_shogi_core kadoka_shogi_mei_promotion
                                                   kadoka_shogi_best_manifest kadoka_shogi_dataset_transformer)

if(BUILD_TESTING)
  # { 責務: [mei_core_test: Core 盤面からの成り候補・PromotionDelta・侵入路・圧力・効用の各項、固定条件の着手決定と Registry 登録を検証する], 依存: [kadoka_shogi_mei_core] }
  add_executable(mei_core_test tests/mei_core_test.cpp)
  target_link_libraries(mei_core_test PRIVATE kadoka_shogi_mei_core)
  add_test(NAME mei_core_test COMMAND mei_core_test)
endif()

# { 責務: [kadoka_shogi_dynamic_machine: 着手前後の盤面変化量（BoardDelta）と、その最大化を選ぶ公式AIを提供する], 依存: [kadoka_shogi_core] [kadoka_rule_check] }
add_library(kadoka_shogi_dynamic_machine tools/dynamic_machine/src/board_delta.cpp
                                         tools/dynamic_machine/src/dynamic_machine.cpp)

add_dependencies(kadoka_shogi_dynamic_machine kadoka_rule_check)

target_include_directories(kadoka_shogi_dynamic_machine
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/dynamic_machine/include)

target_link_libraries(kadoka_shogi_dynamic_machine PUBLIC kadoka_shogi_core)

if(BUILD_TESTING)
  add_executable(dynamic_machine_test tests/dynamic_machine_test.cpp)
  target_link_libraries(dynamic_machine_test PRIVATE kadoka_shogi_dynamic_machine)
  add_test(NAME dynamic_machine_test COMMAND dynamic_machine_test)
endif()
