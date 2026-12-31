# CPU operation support

Generate the table for the CPU and build you actually use. From the repository root run

```sh
cmake --preset ravi
cmake --build build-ravi -j 6 --target test-backend-ops
mkdir -p docs/ops
build-ravi/bin/test-backend-ops support -b CPU --output csv > docs/ops/CPU.csv
python3 scripts/create_ops_docs.py
```

Read `docs/ops-local.md`. The script includes all CSV files in `docs/ops/`. For optional BLAS or ZenDNN builds, repeat the support command with the device name from that build and a separate CSV filename. Support queries describe the backend's declared capabilities. Run `test-backend-ops test -b CPU` for correctness checks.
