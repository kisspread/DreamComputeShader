# Dream Compute quick reference

A UTF-8 `.dcomp` file declares one pipeline. Create project files under `DreamSource/Compute`. Each enabled plugin may publish files under the same relative directory. Use `plugin:Basics/Hello.dcomp` to address the built-in example, or `Plugin.Name:Folder/Unit.dcomp` to name a provider.

1. Read [Hello](../DreamSource/Compute/Basics/Hello.dcomp) for a buffer or [Ripple](../DreamSource/Compute/Basics/Ripple.dcomp) for a texture.
2. Call `check` before `compile`. Resolve diagnostics at the reported file, line and column.
3. Inspect the plan with `dump`. On a rendering host, try `inspect` with Hello or `preview` with Ripple and 30 steps.
4. When a pipeline needs scene inputs, run it on the actor providing those inputs. Reload keeps compatible state. Reset discards the instance's previous contents.

| Declaration | Meaning |
|---|---|
| `input`, `state`, `temp` | Host data, persistent storage, per-invocation storage |
| `buffer<float4>(capacity=65)` | 65 records of 16 bytes each |
| `counter(of=Items)` | GPU-written count clamped against the named buffer |
| `texture2d<half4>(size=(128,128))` | Four half channels in memory, float4 in HLSL |
| `param Speed:float=1;` | Scalar default, explicitly bound in each pass |
| `hlslfun` | Kernel ports and either inline HLSL or an external entry |
| `on init`, `on tick`, `on changed(Key)` | Start, step and update triggers |
| `over=elements(Items);` | Dispatch over a resource, including a counter for indirect work |
| `output` | instances, triangle_mesh or events |

Full [language reference](language/index.md) and [diagnostic catalog](diagnostics/index.md).
