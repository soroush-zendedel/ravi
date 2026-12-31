# MiniCPM-Llama3-V 2.5

Ravi runs this model family using already prepared GGUF model and multimodal projector files. Preparing or quantizing those files is outside Ravi.

```sh
llama-mtmd-cli -m ../MiniCPM-Llama3-V-2_5/model/model-8B-F16.gguf \
    --mmproj ../MiniCPM-Llama3-V-2_5/mmproj-model-f16.gguf \
    --image image.jpg -p "What is in the image?"
```

Ravi supports Linux x86_64 CPU inference.
