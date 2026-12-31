# Granite Vision

Ravi runs Granite Vision using prepared GGUF language model and projector files. Exporting or quantizing checkpoint weights is external to Ravi.

```sh
llama-mtmd-cli -m granite-model.gguf --mmproj mmproj-model.gguf \
    --image image.jpg -p "What is in the image?"
```

The headless HTTP server also supports multimodal requests for loaded models.
