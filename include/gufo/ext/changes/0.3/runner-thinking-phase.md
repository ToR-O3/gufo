# Runner-managed thought boundaries

`sampling::SamplerState::SetRunnerThinking(bool)` selects the effective
temperature before a target draw in runners that parse their own thought
headers. Call it for each selection, including speculative verification.
The draw state, grammar and penalty history are preserved. A sampler with
its own reasoning budget keeps tracking that budget. Fixed-temperature
requests keep their current behavior.
