# Pre-migration serialization check needs neither HIP nor model weights:
# it compiles continuation_identity.cpp itself for its own fixture path and
# a HIP-free compile, instead of linking gufo_serving.
add_executable(qwen38_flash_next_continuation_identity_test continuation_identity_test.cpp
  ${PROJECT_SOURCE_DIR}/src/families/qwen/qwen4exp_engine/continuation_identity.cpp
  ${PROJECT_SOURCE_DIR}/src/models/qwen38_flash_next/traits.cpp)
target_link_libraries(qwen38_flash_next_continuation_identity_test PRIVATE
  gufo_qwen_qwen4exp_model)
target_include_directories(qwen38_flash_next_continuation_identity_test PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(qwen38_flash_next_continuation_identity_test PRIVATE
  GUFO_IDENTITY_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/continuation_identity")
add_test(NAME qwen38_flash_next_continuation_identity_test COMMAND qwen38_flash_next_continuation_identity_test)
set_tests_properties(qwen38_flash_next_continuation_identity_test PROPERTIES LABELS "cpu;qwen38_flash_next;cache;correctness")

# Small operator checks are the default. Full-model qualification and
# diagnostic probes are built explicitly so routine iterations stay focused.
add_custom_target(qwen38_flash_next_tests)

function(add_qwen38_flash_next_test name library labels)
  set(target qwen38_flash_next_${name}_test)
  add_executable(${target} ${name}_test.cpp)
  target_link_libraries(${target} PRIVATE ${library})
  add_test(NAME qwen38_flash_next.${name} COMMAND ${target})
  set_tests_properties(qwen38_flash_next.${name} PROPERTIES
    LABELS "qwen38_flash_next;${labels}")
  add_dependencies(qwen38_flash_next_tests ${target})
endfunction()

add_qwen38_flash_next_test(runner_options gufo_qwen38_flash_next "cpu")
add_qwen38_flash_next_test(probe gufo_qwen38_flash_next "cpu")
add_qwen38_flash_next_test(config gufo_qwen38_flash_next "cpu")
add_qwen38_flash_next_test(float_weights gufo_qwen38_flash_next "cpu;quant")
add_qwen38_flash_next_test(native_quant gufo_qwen_qwen4exp_reference "cpu;quant")
target_link_libraries(qwen38_flash_next_native_quant_test PRIVATE gufo_test_source_path)
target_compile_definitions(qwen38_flash_next_native_quant_test PRIVATE
  GUFO_NATIVE_QUANT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/native_quant.bin")
add_qwen38_flash_next_test(continuation_layout gufo_qwen38_flash_next "cpu")
add_qwen38_flash_next_test(ngram gufo_qwen38_flash_next "cpu")
add_qwen38_flash_next_test(mtp_sampling gufo_qwen38_flash_next "cpu")
# The shared DFlash2 policy test uses the Flash-Next table. Preserve the
# model-specific CI target and test name while sharing its executable.
add_custom_target(qwen38_flash_next_dflash2_policy_test
  DEPENDS qwen4exp_dflash2_policy_test)
add_test(NAME qwen38_flash_next.dflash2_policy COMMAND qwen4exp_dflash2_policy_test)
set_tests_properties(qwen38_flash_next.dflash2_policy PROPERTIES
  LABELS "qwen38_flash_next;cpu")
add_dependencies(qwen38_flash_next_tests qwen38_flash_next_dflash2_policy_test)
add_qwen38_flash_next_test(rope_scaling gufo_qwen38_flash_next "cpu")
# The HF-oracle/off-bit-identity checks link the scalar model oracle, so
# (like ngram) this stays out of cmake/Checks.cmake's hosted check-pr set.
add_qwen38_flash_next_test(rope_scaling_oracle
  gufo_qwen_qwen4exp_reference "cpu")

add_executable(qwen38_flash_next_weights_probe EXCLUDE_FROM_ALL weights_probe.cpp)
target_link_libraries(qwen38_flash_next_weights_probe PRIVATE gufo_qwen38_flash_next)

if (ENGINE_ENABLE_HIP)
  add_library(qwen38_flash_next_test_hip INTERFACE)
  target_link_libraries(qwen38_flash_next_test_hip INTERFACE
    gufo_qwen38_flash_next_hip gufo_qwen_qwen4exp_mmq hip::host)
  target_compile_definitions(qwen38_flash_next_test_hip INTERFACE ENGINE_ENABLE_HIP=1)
  target_link_libraries(qwen38_flash_next_runner_options_test PRIVATE
    gufo_serving qwen38_flash_next_test_hip)
  foreach(name IN ITEMS mtp_ops blaslt_ops hc_mix_ops hc_route_ops gdn_ops
      attention_ops moe_epilogue_ops moe_ids_ops projection_ops routed_wmma_ops
      select_ops verification_sampling wide_verification
      float_upload native_expert_ops swiglu_half iq_expert_ops)
    add_qwen38_flash_next_test(${name} qwen38_flash_next_test_hip "hip;gpu;gfx1151")
  endforeach()
  foreach(name IN ITEMS native_expert_ops iq_expert_ops)
    target_compile_definitions(qwen38_flash_next_${name}_test PRIVATE
      GUFO_QUANT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
  endforeach()
  add_qwen38_flash_next_test(native_quant_ops gufo_qwen_qwen4exp_reference "hip;gpu;gfx1151;quant")
  add_dependencies(qwen38_flash_next_native_quant_ops_test gufo_qwen38_flash_next_hip)
  target_link_libraries(qwen38_flash_next_native_quant_ops_test PRIVATE qwen38_flash_next_test_hip)
  set_property(TEST qwen38_flash_next.native_quant qwen38_flash_next.native_quant_ops
    APPEND PROPERTY LABELS flash-next-shared-quant)
  # Reuse the synthetic model to distinguish dense and draft-head dispatch.
  add_test(NAME qwen38_flash_next.dense_dispatch
    COMMAND qwen38_flash_next_wide_verification_test --dense-dispatch-only)
  set_tests_properties(qwen38_flash_next.dense_dispatch PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;gfx1151")
  # Reuse the synthetic model fixture, with short prompts around a reduced
  # sparse budget. This exercises actual Executor capture/replay without GGUFs.
  add_test(NAME qwen38_flash_next.decode_graph
    COMMAND qwen38_flash_next_wide_verification_test --decode-graph-only)
  set_tests_properties(qwen38_flash_next.decode_graph PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;gfx1151")
  add_test(NAME qwen38_flash_next.invalid_expert_routing
    COMMAND qwen38_flash_next_wide_verification_test --invalid-router-only)
  set_tests_properties(qwen38_flash_next.invalid_expert_routing PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;gfx1151")
  # The rope phase and RMS checks compare against the scalar CPU oracle.
  target_link_libraries(qwen38_flash_next_attention_ops_test PRIVATE
    gufo_qwen_qwen4exp_reference)

  add_executable(qwen38_flash_next_host_pressure_probe EXCLUDE_FROM_ALL
    host_pressure_probe.cpp)
  target_link_libraries(qwen38_flash_next_host_pressure_probe PRIVATE
    gufo_serving qwen38_flash_next_test_hip)
  add_executable(qwen38_flash_next_session_test EXCLUDE_FROM_ALL session_test.cpp)
  target_link_libraries(qwen38_flash_next_session_test PRIVATE gufo_serving
    qwen38_flash_next_test_hip)
  add_test(NAME qwen38_flash_next.dflash_pair
    COMMAND qwen38_flash_next_session_test --dflash-pair 2)
  add_test(NAME qwen38_flash_next.dflash_snapshot
    COMMAND qwen38_flash_next_session_test --dflash-snapshot)
  set_tests_properties(qwen38_flash_next.dflash_pair qwen38_flash_next.dflash_snapshot PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;gfx1151;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 1800)
  add_executable(qwen38_flash_next_snapshot_test EXCLUDE_FROM_ALL snapshot_test.cpp
    device_headroom_fault.cpp)
  target_link_libraries(qwen38_flash_next_snapshot_test PRIVATE
    qwen38_flash_next_test_hip ${CMAKE_DL_LIBS})
  add_executable(qwen38_flash_next_continuation_adapter_test EXCLUDE_FROM_ALL
    continuation_adapter_test.cpp reset_submission_fault.cpp
    device_headroom_fault.cpp)
  target_link_libraries(qwen38_flash_next_continuation_adapter_test PRIVATE
    qwen38_flash_next_test_hip gufo_test_source_path ${CMAKE_DL_LIBS})
  target_compile_definitions(qwen38_flash_next_continuation_adapter_test PRIVATE
    GUFO_GDN_AR_PROMPT="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gdn-ar-c8.txt")
  add_test(NAME qwen38_flash_next.gdn_ar_c8
    COMMAND qwen38_flash_next_continuation_adapter_test --gdn-ar-c8)
  set_tests_properties(qwen38_flash_next.gdn_ar_c8 PROPERTIES
    LABELS "qwen38_flash_next;flash-next-gdn-ar;hip;gpu;gfx1151;external-model"
    SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 1800)
  # In-pass checkpoints through the component path against split passes, in
  # AR and MTP modes. Build it with qwen38_flash_next_model_tests. It needs
  # the model: QWEN38_FLASH_NEXT_MODEL names the first GGUF shard and
  # QWEN38_FLASH_NEXT_MTP_MODEL the MTP head. Without them it is skipped.
  add_test(NAME qwen38_flash_next.in_pass_checkpoints
    COMMAND qwen38_flash_next_continuation_adapter_test --in-pass-only)
  set_tests_properties(qwen38_flash_next.in_pass_checkpoints PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 1800)
  # A DFlash2 snapshot beside a peer's decode graph capture on the shared
  # execution stream. QWEN38_FLASH_NEXT_DFLASH_MODEL names the drafter.
  add_test(NAME qwen38_flash_next.dflash2_peer_graph_capture
    COMMAND qwen38_flash_next_continuation_adapter_test --peer-capture-only)
  set_tests_properties(qwen38_flash_next.dflash2_peer_graph_capture PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 600)
  # Layered prefill (SetPrefillYield) against lone runs, in AR and MTP modes.
  # Built with qwen38_flash_next_model_tests; needs the same model variables
  # and is skipped without them.
  add_executable(qwen38_flash_next_layered_prefill_test EXCLUDE_FROM_ALL
    layered_prefill_test.cpp)
  target_link_libraries(qwen38_flash_next_layered_prefill_test PRIVATE
    gufo_test_support qwen38_flash_next_test_hip)
  add_test(NAME qwen38_flash_next.layered_prefill
    COMMAND qwen38_flash_next_layered_prefill_test)
  set_tests_properties(qwen38_flash_next.layered_prefill PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 1800)
  # Stages and a weight source that tag projections with a format_state,
  # against the default model (stage_seam_test.cpp).
  add_executable(qwen38_flash_next_stage_seam_test EXCLUDE_FROM_ALL
    stage_seam_test.cpp)
  target_link_libraries(qwen38_flash_next_stage_seam_test PRIVATE
    qwen38_flash_next_test_hip)
  add_test(NAME qwen38_flash_next.stage_seam
    COMMAND qwen38_flash_next_stage_seam_test)
  set_tests_properties(qwen38_flash_next.stage_seam PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 1800)
  # Planned decoding (PlanDecode, PlanBatch), as a TP=2 runner runs it,
  # against unplanned decoding on one host with MTP. Built with
  # qwen38_flash_next_model_tests; needs the same model variables and is
  # skipped without them.
  add_executable(qwen38_flash_next_planned_decode_test EXCLUDE_FROM_ALL
    planned_decode_test.cpp)
  target_link_libraries(qwen38_flash_next_planned_decode_test PRIVATE
    qwen38_flash_next_test_hip)
  add_test(NAME qwen38_flash_next.planned_decode
    COMMAND qwen38_flash_next_planned_decode_test)
  set_tests_properties(qwen38_flash_next.planned_decode PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 600)
  # What TP=2 refuses (world size, DFlash2, LoRA, steering), and that a long
  # prefill reaches its first exchange, with a stub communicator on one
  # host. Needs the model variables; skipped without.
  add_executable(qwen38_flash_next_tp_refusal_test EXCLUDE_FROM_ALL
    tp_refusal_test.cpp)
  target_link_libraries(qwen38_flash_next_tp_refusal_test PRIVATE
    qwen38_flash_next_test_hip)
  add_test(NAME qwen38_flash_next.tp_refusal
    COMMAND qwen38_flash_next_tp_refusal_test)
  set_tests_properties(qwen38_flash_next.tp_refusal PROPERTIES
    LABELS "qwen38_flash_next;hip;gpu;rdna35;external-model"
    SKIP_RETURN_CODE 77
    RUN_SERIAL TRUE
    TIMEOUT 600)
  add_executable(qwen38_flash_next_continuation_probe EXCLUDE_FROM_ALL
    continuation_probe.cpp)
  target_link_libraries(qwen38_flash_next_continuation_probe PRIVATE
    qwen38_flash_next_test_hip)
  add_custom_target(qwen38_flash_next_model_tests
    DEPENDS qwen38_flash_next_session_test qwen38_flash_next_snapshot_test
      qwen38_flash_next_text_lora_test
      qwen38_flash_next_continuation_adapter_test
      qwen38_flash_next_layered_prefill_test
      qwen38_flash_next_stage_seam_test
      qwen38_flash_next_planned_decode_test qwen38_flash_next_tp_refusal_test)

  add_executable(qwen38_flash_next_dense_gemm_bench EXCLUDE_FROM_ALL
    dense_gemm_bench.cpp)
  target_link_libraries(qwen38_flash_next_dense_gemm_bench PRIVATE
    qwen38_flash_next_test_hip)

  add_executable(qwen38_flash_next_hc_mix_bench EXCLUDE_FROM_ALL
    hc_mix_bench.cpp)
  target_link_libraries(qwen38_flash_next_hc_mix_bench PRIVATE
    qwen38_flash_next_test_hip)

  add_executable(qwen38_flash_next_attn_bench EXCLUDE_FROM_ALL attn_bench.cpp)
  target_link_libraries(qwen38_flash_next_attn_bench PRIVATE
    qwen38_flash_next_test_hip)

  add_executable(qwen38_flash_next_decode_attn_bench EXCLUDE_FROM_ALL
    decode_attn_bench.cpp)
  target_link_libraries(qwen38_flash_next_decode_attn_bench PRIVATE
    qwen38_flash_next_test_hip)

  add_executable(qwen38_flash_next_native_expert_bench EXCLUDE_FROM_ALL
    native_expert_bench.cpp)
  target_link_libraries(qwen38_flash_next_native_expert_bench PRIVATE
    qwen38_flash_next_test_hip)

  add_executable(qwen38_flash_next_routed_gemm_bench EXCLUDE_FROM_ALL
    routed_gemm_bench.cpp)
  target_link_libraries(qwen38_flash_next_routed_gemm_bench PRIVATE
    qwen38_flash_next_test_hip)

endif()
