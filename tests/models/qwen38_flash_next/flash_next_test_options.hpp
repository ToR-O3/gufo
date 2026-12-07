#pragma once

#if defined(ENGINE_ENABLE_HIP)

#include <utility>

#include "src/families/qwen/qwen4exp_engine/engine.hpp"
#include "src/families/qwen/qwen4exp_engine/runner.hpp"
#include "src/families/qwen/qwen4exp_engine/stages.hpp"
#include "src/families/qwen/qwen4exp_engine/weight_source.hpp"
#include "src/models/qwen38_flash_next/kernels/rocm/model_ops.hpp"
#include "src/models/qwen38_flash_next/runner.hpp"
#include "src/models/qwen38_flash_next/traits.hpp"

namespace flash_next_test {

inline gufo::models::qwen4exp::ModelOptions Bind(
    gufo::models::qwen4exp::ModelOptions options) {
  options.traits = &gufo::models::qwen38_flash_next::Traits();
  options.ops = &gufo::models::qwen38_flash_next::rocm::Ops();
  return options;
}

template<class... Args>
auto Load(const std::string& path, gufo::models::qwen4exp::ModelOptions options,
          Args&&... args) {
  return gufo::models::qwen4exp::Model::Load(path, Bind(std::move(options)),
                                             std::forward<Args>(args)...);
}

template<class... Args>
auto CreateRunner(std::shared_ptr<gufo::models::qwen4exp::Model> model,
                  Args&&... args) {
  return gufo::models::qwen4exp::CreateQwen4expTextRunner(
      std::move(model), std::forward<Args>(args)...);
}

template<class... Args>
auto CreateRunner(const gufo::ext::TextRunnerOptions& options, Args&&... args) {
  return gufo::models::qwen38_flash_next::CreateQwenFlashNextTextRunner(
      options, std::forward<Args>(args)...);
}

}  // namespace flash_next_test

#endif
