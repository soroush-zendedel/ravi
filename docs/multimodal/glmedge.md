# GLM-Edge

Ravi runs GLM-Edge multimodal inference from prepared GGUF model and projector files. Model preparation is external.

```sh
llama-mtmd-cli -m model.gguf --mmproj mmproj-model.gguf \
    --image image.jpg -p "What is in the image?"
```
