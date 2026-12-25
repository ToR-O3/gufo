# Qwen4 routed IQ4_XS for Gufo

This compiled-in Linux HIP extension runs layers where both expert gate and up matrices use IQ4_XS. Orca Mix-33G motivated the extension and is the tested GGUF. The kernel selection does not depend on the model name or a layer index. The Qwen4-35B-A3B provider handles routing, the remaining weights, MTP, the vision projector and the cache.

Use the matching ToR-O3 checkout with the Qwen4 family registration function `RegisterRoutedIq4GatedF32`. This family header is experimental. The extension API version alone does not establish compatibility. In its pinned ROCm development environment, pass the extension directory explicitly. Run these commands from the host source root.

```sh
cmake --preset release -DGUFO_EXTENSIONS_FROM_LOCK=OFF \
  '-DGUFO_EXTENSIONS=qwen4_35b_a3b;qwen4_routed_iq4' \
  -DGUFO_EXTENSION_DIRS="$PWD/external/qwen4-routed-iq4"
cmake --build --preset release --target gufo
```

This selection builds the Qwen4 evaluation executable. The initializer registers the kernel before Qwen4 probes the GGUF. The HIP path requires 256 experts, width 2048, intermediate width 512 and eight routes per token.

For example, on Mix-33G trunk layers 0–23, prompt processing uses one executor routing map for both projections. The extension reads FP16 token rows and IQ4_XS weights, accumulates paired gate/up products with wave32 WMMA, applies SwiGLU in registers and writes FP16 slot rows. The host Q4_K down projection consumes those rows on the same map. Within each 128-row descriptor, the gate/up kernel uses a 16-row tile for a tail of at most 16 rows and stages all eight K32 groups together. Larger tiles use the existing two-group stage. See the [adaptive tile measurements](../../docs/internal/models/qwen4-35b-a3b/orca-mix-33g/ADAPTIVE-TILES.ja.md). Each output channel traverses K in a fixed order across token counts.

During decode the extension fuses FP32 gate/up and SwiGLU for one to eight rows. When the executor joins 9–64 target verification rows, pairs of slots for the same expert can share weight unpacking. The existing up buffer stores the route map. Each slot keeps its own FP32 reduction order. Down projection, speculative acceptance and rollback remain with the executor. Providers registering the optional FP32 callback must handle one to 64 rows, with a scratch buffer of 8 × 512 floats per row. Providers without this callback continue through the separate projection and SwiGLU path.

The bounded tile callback requires extension API 0.3.71. The GPU creates the tile list from the current prompt’s router counts. Both projections skip unused descriptors. Providers that register the earlier fused callback still receive exact-length tile lists. See the [fused route comparison and output checks](../../docs/internal/models/qwen4-35b-a3b/orca-mix-33g/FUSED-PREFILL.ja.md) and the [previous external WMMA results](../../docs/internal/models/qwen4-35b-a3b/orca-mix-33g/WMMA.ja.md).
