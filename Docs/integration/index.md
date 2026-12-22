# Dream ecosystem integration

## Selecting the owner of a simulation

A DreamShader Custom Pass runs at a renderer injection point. A DCS program advances when its host submits an event. For a camera-dependent effect choose the former. For separate gameplay clocks and persistent per-device state choose the latter. A single system can use both. A native UE render target, a material parameter and an agreed update cadence are sufficient at the boundary.

## Waterworks

![The operating station with both tanks and the GPU history monitor](../../Images/Waterworks.png)

The optional **Dream Waterworks** level lives in the ZerolUe host, at `/Game/Experiments/DreamWaterworks/L_DreamWaterworks`. It is separate from the single-plugin examples. Its own GameMode attaches a camera and control surface to a RECLAIM circuit.

| Source | Role |
|---|---|
| DreamSimulation | A 60 Hz local water loop, 5 Hz logistics steps, 10,000 remote sites and a finite power budget |
| `DreamSource/Compute/Experiments/DreamWaterworks/Telemetry.dcomp` | A rolling buffer with 256 samples and a 512 × 128 RGBA display texture |
| DreamShader | M_WaterworksScope consumes the texture. M_WaterworksMetal supplies the instanced industrial structure |
| DreamFX | NS_WaterworksSpray places droplets at measured stream contacts. It owns no water inventory |
| DreamGUI | WBP_Waterworks exposes six controls, two gauges and live readings at several viewport sizes |

At 20 samples per second the panel retains 12.8 seconds. Slow frames can skip display samples. The simulation clock and water inventory remain separate. The check mode dispatches UI events and reads one GPU sample to verify the displayed value. It has no role in normal playback.

## Other integrations

The plugin has no mandatory dependency on the other Dream tools. To expose a texture, allocate a render target with unordered access enabled in the expected format, keep it on the owning object, bind it by name in ExternalTextures and set it once on the consuming material. Document whether the consumer sees the same frame or the previous frame.

For non-rendering simulation or world partition, keep the authoritative inventory on a host that also runs without an RHI. Save enough state to reconstruct visible detail when the area becomes relevant. Never count cosmetic spray as an additional water withdrawal.
