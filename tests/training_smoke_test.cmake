# {
#   責務: [training_smoke_test.cmake: 学習煙試験 kadoka_training_smoke を実行し、終了コード・完了表示・checkpoint出力を検査してCTestに判定を返す],
#   引数: [SMOKE_EXE: kadoka_training_smoke の実行ファイル], [FIXTURE_DIR: 同梱の固定データのディレクトリ], [WORK_DIR: 出力先ディレクトリ]（-D で渡す）
#   戻り値: [なし: 検査に失敗した場合は FATAL_ERROR で CTest を失敗させる]
#   処理: [1: 引数の存在を確かめる 2: 出力先を空にする 3: 煙試験を120秒以内に実行する 4: 終了コード0と完了表示を確かめる 5: checkpoint が作られたことを確かめる]
# }

foreach(required SMOKE_EXE FIXTURE_DIR WORK_DIR)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "${required} を -D で指定してください")
  endif()
endforeach()

# 前回の出力が残っていると、保存の検査が古い結果を見てしまうため空にする。
file(REMOVE_RECURSE "${WORK_DIR}")

execute_process(
  COMMAND "${SMOKE_EXE}" "${FIXTURE_DIR}" "${WORK_DIR}"
  RESULT_VARIABLE smoke_result
  OUTPUT_VARIABLE smoke_output
  ERROR_VARIABLE smoke_error
  TIMEOUT 120)

if(NOT smoke_result EQUAL 0)
  message(FATAL_ERROR "training smoke の終了コードが0ではありません: ${smoke_result}\n${smoke_output}${smoke_error}")
endif()

if(NOT smoke_output MATCHES "Kadoka training smoke: OK")
  message(FATAL_ERROR "training smoke の完了表示がありません:\n${smoke_output}")
endif()

if(NOT EXISTS "${WORK_DIR}/tiny_linear.ckpt")
  message(FATAL_ERROR "checkpoint が出力されていません: ${WORK_DIR}/tiny_linear.ckpt")
endif()
