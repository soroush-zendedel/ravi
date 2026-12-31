# Model inputs

Ravi loads and executes prepared GGUF models. Model preparation is external:

**External model preparation → GGUF → Ravi inference**

Use upstream llama.cpp or another GGUF-compatible tool to convert, quantize, split, or prepare adapters. Ravi does not provide those preparation commands and does not invoke them during inference. No conversion package or Python environment is needed to load a GGUF model.

Run a prepared model with the [Ravi CLI](../README.md) or use the [headless HTTP server](../src/server/README.md). Ravi retains support for quantized and split GGUF models, supported LoRA adapters, control vectors, and PLE shards through runtime loading options.

For models with a per-layer embedding (PLE) table, prepare the backbone and PLE shard externally from the same checkpoint. Load them together with `-m backbone.gguf --shard ple.gguf`. `--ple` remains an alias for `--shard`; extra shard paths may be comma separated or supplied repeatedly. The loader validates split metadata and handles a separate PLE table as an overriding tensor.
