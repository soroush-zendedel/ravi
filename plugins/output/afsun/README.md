# Afsun output adapter

This static component owns Unix socket communication, authorization, text delivery, acknowledgements, session cleanup, and revocation reporting. The CLI retains generation, chat-template processing, sampling, and cancellation ownership. `ravi --output afsun` links this adapter when `LLAMA_AFSUN` is enabled.

The model-free mock endpoint regression is `test-afsun`, registered by `src/cli/CMakeLists.txt`.
