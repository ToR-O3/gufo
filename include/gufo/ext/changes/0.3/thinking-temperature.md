# Thinking temperature

A sampling configuration may set an independent temperature for reasoning.
The runner can use ReasoningBudget::kUnlimited to track the reasoning
boundary without forcing its end. SamplerState::config() describes the
next token and updates its temperature when Accept commits a boundary.
SamplerState::may_use_random_sampling() also considers temperatures that
can become active after accepting tokens in a speculative block.

TextRunnerCapabilities::phase_aware_sampling advertises this support for
chat requests. A supporting runner must honor the active temperature in
normal and speculative token selection.

Extensions should rebuild against the new revision. Existing requests
without a thinking temperature retain their fixed temperature.
