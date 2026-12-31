# LLaVA

Ravi supports prepared GGUF models for LLaVA 1.5 and 1.6. Model and projector preparation is external to Ravi.

Run inference with a local language model GGUF and its matching projector GGUF:

```sh
llama-mtmd-cli -m model.gguf --mmproj mmproj-model.gguf --image image.jpg \
    --chat-template vicuna -p "What is in the image?"
```

A lower temperature such as `--temp 0.1` may be useful for this model family. Ravi's supported build is Linux x86_64 CPU-only.
