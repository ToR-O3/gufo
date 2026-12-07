Compiled-in library extensions can give a library target an `INITIALIZER` in
`gufo_extension_target`. Gufo links enabled targets and calls their
`void initializer()` during registry setup. The function must be idempotent.
The library adds no model provider or artifact key.
