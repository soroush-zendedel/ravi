# MobileVLM

Currently this implementation supports [MobileVLM-1.7B](https://huggingface.co/mtgv/MobileVLM-1.7B) / [MobileVLM_V2-1.7B](https://huggingface.co/mtgv/MobileVLM_V2-1.7B) variants.

for more information, please go to [Meituan-AutoML/MobileVLM](https://github.com/Meituan-AutoML/MobileVLM)

The implementation is based on llava, and is compatible with llava and mobileVLM. The usage is basically same as llava.


Model preparation happens outside Ravi. This page covers runtime use of prepared GGUF files.

## Usage

Build the `llama-mtmd-cli` binary.

After building, run: `./llama-mtmd-cli` to see the usage. For example:

```sh
./llama-mtmd-cli -m MobileVLM-1.7B/ggml-model-q4_k.gguf \
    --mmproj MobileVLM-1.7B/mmproj-model-f16.gguf \
    --chat-template deepseek
```

## Current limitations

MobileVLM image inference is available through Ravi's CPU multimodal CLI and HTTP server. This guide does not include mobile or GPU benchmark results.

## TODO

- Optimize LDP projector performance and reduce unnecessary tensor rearrangements.
- Support additional MobileVLM variants, such as MobileVLM-3B.

## Contributors

zhangjidong05, yangyang260, huyiming03, chenxiaotao03, ZiangWu-77
