# Compatibility policy

The public 1.x contract includes the .dcomp source spelling, the DreamComputeShader, DreamComputeShaderEditor and DreamComputeShaderExamples module names, /DreamComputeShader/ content mount, existing public includes, legacy `plugin:` form, commandlet and MCP action inputs. New features should extend these interfaces without renumbering published diagnostic codes.

## From 0.2

- The bundled Pipelines tree now lives under DreamSource/Compute. An old DCS plugin path is resolved against the new root. Move project-authored text into the project source root and keep imports relative.
- Use .skill/dcs.ps1 or the forwarding Scripts/dcs.ps1. Demo scripts can delegate to the same installed plugin.
- Builders are under Scripts/Build. Scene verification scripts moved to Tools/Tests/Scenes. Profilers moved to Tools/Performance. Keep host-specific paths in DCS_DEMO_ROOT and DCS_ENGINE_ROOT or a local Git configuration.
- The Cistern example keeps its reflected actor class and map. Its mechanics are now implemented by a reservoir component. The RECLAIM actor and the Cistern actor share ADreamReservoirDevice. Code that previously cast a RECLAIM actor to ADreamCisternLab should use ADreamReservoirDevice. The coupled DreamSimulation and DreamVegetationBays revisions must be built against the current headers.
- Legacy Blueprint redirects remain in [the plugin configuration](../../Config/DefaultDreamComputeShader.ini). Do not mass-resave maps to adopt an internal folder change.

## Limits

Use the matching C++ toolchain for the engine. A DLL built for another BuildId is not interchangeable. Only Win64 / D3D12 / SM6 is in the validation matrix. No cross-device bitwise guarantee is made for floating-point or atomic work. Device memory is transient. Replication, authoritative inventory, saves, collisions and navigation belong to the application.
