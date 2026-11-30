# Rendering tests

CI runs every `gpu`-labelled CTest case in x64 Debug and RelWithDebInfo using
WARP. It deploys Microsoft.Direct3D.WARP 1.0.18, verifies the package SHA512,
and uses the Agility SDK Core and debug layer from the vcpkg baseline.
Missing capabilities or runtime initialization errors fail the job; tests do not
skip or fall back to hardware.

To reproduce locally from the repository root after building the preset:

```powershell
./.github/scripts/prepare_warp.ps1 -OutputDirectory out/build/x64-Debug/bin
$env:SKYLINE_TEST_ADAPTER = 'warp'
ctest --test-dir out/build/x64-Debug -L gpu -j 1 --output-on-failure --no-tests=error --timeout 120
```

Use `SKYLINE_TEST_ADAPTER=hardware`, or remove that environment variable, to
exercise the normal adapter selection. The environment variable is consumed only
by test code. SDK consumers select software rendering explicitly through
`RHI::AdapterPreference::Software` in `FrameDesc` or the `GraphicsEngine::init`
overload. Existing initialization calls retain their default behavior.

The WARP job checks the selected device's adapter LUID and software flag,
including the engine and swap-chain paths. It keeps the existing pixel readbacks
and D3D12 debug-layer assertions. This validates rendering correctness, not
hardware-specific performance or driver behavior.
