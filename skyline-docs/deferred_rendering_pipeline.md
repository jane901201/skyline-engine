# SkylineEngine deferred rendering pipeline

This is one frame through the main `Renderer` in deferred mode. Read from top to bottom. An asterisk marks a conditional pass. [Frame setup and pass order](../MyDXEngineSDK/core/render_pass/renderer.cpp#L330) · [Environment and particle pass registration](../MyDXEngineSDK/core/render_pass/renderer.cpp#L218)

```text
          Frame begin
               |
               v
+-----------------------------+
| Clear Scene                 |  Clear the HDR scene color target
+-----------------------------+
               |
               v
+-----------------------------+
| G-buffer Geometry           |  Draw opaque meshes into two material targets
+-----------------------------+  and initialize scene depth
               |
               v
+-----------------------------+
| Sky (Common Pass)           |  Draw the sky gradient and sun glow behind geometry
+-----------------------------+
               |
               v
+-----------------------------+
| Deferred Lighting + Sun     |  Shade opaque pixels from the G-buffer and
+-----------------------------+  draw the sun disk on background pixels
               |
               v
+-----------------------------+
| Project Decals*             |  Use scene depth to project onto the lit HDR image
+-----------------------------+
               |
               v
+-----------------------------+
| Cloud Cells (compute)       |  Dispatch the cloud-cell update
+-----------------------------+
               |
               v
+-----------------------------+
| Clouds (ray march)          |  Ray-march cloud density up to opaque scene depth
+-----------------------------+
               |
               v
+-----------------------------+
| Mountains                   |  Composite distant silhouettes over the clouds
+-----------------------------+
               |
               v
+-----------------------------+
| Simulate Particles*         |  Compute shader updates the persistent GPU buffer
+-----------------------------+
               |
               v
+-----------------------------+
| Draw Particles*             |  Read that buffer and blend depth-tested billboards
+-----------------------------+
               |
               v
+-----------------------------+
| Tone Map                    |  Convert HDR scene color into the back buffer
+-----------------------------+
               |
               v
+-----------------------------+
| ImGui Overlay*              |  Draw UI into the back buffer
+-----------------------------+
               |
               v
            Present
```

## Resource flow

```text
G-buffer Geometry
  +-- Base color + metallic --+
  +-- Normal + roughness -----+--> Deferred Lighting --> HDR scene color
  +-- Scene depth ------------+
       |
       +--> Sky, Project Decals, Clouds, Mountains, Draw Particles

Simulate Particles --> Persistent GPU buffer (UAV -> SRV) --> Draw Particles

HDR scene color --> Tone Map --> Back buffer --> ImGui* --> Present
```

- The cloud-cell dispatch writes a separate buffer. That buffer is currently unused by the cloud ray march, which evaluates density in the pixel shader. [Cloud cells and draw passes](../MyDXEngineSDK/core/render_pass/cloud_pass.cpp#L277) · [Cloud density sampling](../iTHelpContest30/assets/shaders/cloud.hlsl#L510)
- Decals run when there are visible decals. Both particle stages run when the application calls `enableParticles()` before `init()`. ImGui runs when an overlay is attached. [Decals](../MyDXEngineSDK/core/render_pass/decal_pass.cpp#L82) · [Particle setup](../MyDXEngineSDK/core/render_pass/renderer.cpp#L241) · [ImGui registration](../MyDXEngineSDK/core/render_pass/renderer.cpp#L389)
