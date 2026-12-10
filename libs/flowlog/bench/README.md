# Flowlog compilation benchmark

Build `strobe-flowlog-bench` in a Release configuration and run it from the
repository root.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DSTROBE_TRACY=OFF
cmake --build build-release --target strobe-flowlog-bench
./build-release/libs/flowlog/bench/strobe-flowlog-bench \
  --benchmark_min_time=0.15s --benchmark_repetitions=5 \
  --benchmark_report_aggregates_only=true --benchmark_enable_random_interleaving=true
```

Each pair records the same operations through the respective public API.
The timed interval is `end()` through creation of the dylib, including LLVM
optimization and linking. The harness reports recording time separately as
`record_ms` and artifact size as `image_bytes`. Execution and dylib loading
are outside the measurement.

## Release results

Median wall time in milliseconds over five interleaved repetitions on an
AMD Ryzen 7 7800X3D, pinned to one logical CPU. Clang and LLVM 23.1.5,
Tracy disabled. Count is the number of chain steps, forked producers,
or feedback steps, depending on the workload.

| Workload | Count | Pipeline depth | Repr (ms) | Frontend (ms) | Repr / Frontend |
| --- | ---: | ---: | ---: | ---: | ---: |
| Empty | 0 | 2 | 2.01 | 1.97 | 1.02× |
| Chain | 8 | 2 | 8.60 | 7.97 | 1.08× |
| Chain | 32 | 2 | 12.01 | 10.01 | 1.20× |
| Chain | 128 | 2 | 34.77 | 23.88 | 1.46× |
| Fork/join | 8 | 2 | 41.11 | 23.47 | 1.75× |
| Fork/join | 32 | 2 | 130.81 | 78.50 | 1.67× |
| Fork/join | 128 | 2 | 734.42 | 339.19 | 2.17× |
| Feedback | 8 | 1 | 11.08 | 7.77 | 1.42× |
| Feedback | 8 | 3 | 22.51 | 13.86 | 1.62× |
| Feedback | 32 | 1 | 22.26 | 10.89 | 2.04× |
| Feedback | 32 | 3 | 47.96 | 23.01 | 2.08× |

At 128 producers, the new compiler also reduced the fork/join dylib from
108,616 to 66,456 bytes. The two compilers make different scheduling
decisions, so these numbers measure the cost of compiling each workload
end to end.
