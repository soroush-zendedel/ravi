#!/usr/bin/env bash
#
# Usage:
#
#   test-tokenizer-0.sh <name> <input> [fixture directory]
#

if [ $# -lt 2 ] || [ $# -gt 3 ]; then
    printf "Usage: $0 <name> <input> [fixture directory]\n"
    exit 1
fi

name=$1
input=$2
fixture_dir=${3:-./test-fixtures/vocab}
vocab="$fixture_dir/ggml-vocab-$name.gguf"
if [ ! -f "$vocab" ]; then
    printf "Vocabulary fixture not found: %s\nRun scripts/restore-ravi-vocab-fixtures.sh or pass a fixture directory.\n" "$vocab" >&2
    exit 1
fi

# Build using CMake if binary doesn't exist
if [ ! -f ./build/bin/test-tokenizer-0 ]; then
    printf "Building test-tokenizer-0 with CMake...\n"
    cmake -B build -DLLAMA_BUILD_TESTS=ON
    cmake --build build --target test-tokenizer-0 -j
fi

printf "Testing %s on %s ...\n" $name $input

set -e

printf "Tokenizing using (py)  Python AutoTokenizer ...\n"
python3 ./tests/test-tokenizer-0.py ./models/tokenizers/$name --fname-tok $input > /tmp/test-tokenizer-0-$name-py.log 2>&1

printf "Tokenizing using (cpp) llama.cpp ...\n"
./build/bin/test-tokenizer-0 "$vocab" "$input" > /tmp/test-tokenizer-0-$name-cpp.log 2>&1

cat /tmp/test-tokenizer-0-$name-py.log | grep "tokenized in"
cat /tmp/test-tokenizer-0-$name-cpp.log | grep "tokenized in"

set +e

diff $input.tok $input.tokcpp > /dev/null 2>&1

if [ $? -eq 0 ]; then
    printf "Tokenization is correct!\n"
else
    diff $input.tok $input.tokcpp | head -n 32

    printf "Tokenization differs!\n"
fi
