# Credits and third-party code

The [MIT license](LICENSE) covers original DreamComputeShader code, example sources and original example assets by kisspread and contributors. It does not relicense external works or the Unreal Engine.

| Component | Use and provenance | Terms |
|---|---|---|
| [DreamShader](https://github.com/TypeDreamMoon/DreamShader/tree/2848157275e1dc7db30baf8eb447abe12495539b/Source/DreamShaderEditor/Private/MCP) | Editor-side Dream MCP endpoint, busy counter, host loop, service and result serialization adapted for DCS | [MIT, TypeDreamMoon](ThirdParty/DreamShader/LICENSE) |
| [Cloud Surfing](https://github.com/Aureliengmz/cloud-surfing/tree/3a86fb12e9c078fe390b53e751409460f8a959d6) | Adapted cloud shaders and related examples | [MIT, Lumaris](DreamSource/Compute/CloudSurfing/LICENSE.CloudSurfing.txt) |
| [CompushadyUnreal](https://github.com/rdeioris/CompushadyUnreal/tree/c3ef8337c8bbaa9da538d37b405966dee71c98de) | Separate plugin dependency for shader compilation and reflection | [Upstream MIT license](https://github.com/rdeioris/CompushadyUnreal/blob/c3ef8337c8bbaa9da538d37b405966dee71c98de/LICENSE) and its third-party notices including DXC |
| Unreal Engine | Host application, APIs, built-in primitives and ProceduralMeshComponent | Supplied by the engine installation |

The Waterworks screenshot was captured from the separate ZerolUe integration example. That level uses independent installations of DreamGUI, DreamFX, DreamShader and DreamSimulation. The text toolchain follows the [Dream MCP protocol](https://github.com/TypeDreamMoon/dream-mcp/blob/main/docs/protocol.md). These projects do not imply an endorsement or a transfer of maintainership.
