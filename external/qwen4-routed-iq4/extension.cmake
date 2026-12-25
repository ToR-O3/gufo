gufo_extension_target(
  NAME gufo_qwen4_routed_iq4
  INITIALIZER qwen4_routed_iq4_initialize
  SOURCES register.cpp
  LINK_LIBRARIES gufo::qwen4_35b_a3b gufo_ext_hip
)
gufo_extension_hip_sources(gufo_qwen4_routed_iq4 SOURCES routed_iq4.hip)

if(TARGET gufo_qwen4_routed_iq4 AND CMAKE_HIP_ARCHITECTURES STREQUAL "gfx1151"
    AND NOT CMAKE_HIP_FLAGS MATCHES "amdgpu-enable-vopd=false")
  # The pinned ROCm 10.1 compiler lacks the GFX11 VOPD interlock fix.
  target_compile_options(gufo_qwen4_routed_iq4 PRIVATE
    "$<$<COMPILE_LANGUAGE:HIP>:SHELL:-Xarch_device -mllvm=-amdgpu-enable-vopd=false>")
endif()

gufo_extension_target(
  NAME qwen4_routed_iq4_map_test
  SOURCES tests/route_map.cpp
  LINK_LIBRARIES gufo_qwen4_routed_iq4 gufo_ext_hip
)
if(TARGET qwen4_routed_iq4_map_test)
  add_test(NAME qwen4_routed_iq4.route_map COMMAND qwen4_routed_iq4_map_test)
  set_tests_properties(qwen4_routed_iq4.route_map PROPERTIES
    LABELS "qwen4exp;hip;gpu;gfx1151")
endif()
