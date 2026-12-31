# MiniCPM-V 2.6

Ravi runs this model family using already prepared GGUF model and multimodal projector files. Preparing or quantizing those files is outside Ravi.

```sh
llama-mtmd-cli -m ../MiniCPM-V-2_6/model/ggml-model-Q4_K_M.gguf \
    --mmproj ../MiniCPM-V-2_6/mmproj-model-f16.gguf \
    --image image.jpg -p "What is in the image?"
```

Ravi supports Linux x86_64 CPU inference.
