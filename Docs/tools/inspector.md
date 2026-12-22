# Dream Compute inspector

![The inspector after 30 Ripple ticks](../../Images/Inspector.png)

In the level editor choose **Tools → Dream Compute**. A source selection generates a static plan. Refresh rescans the project and enabled plugin roots. On Windows, Open source tries VS Code and then Notepad. New example creates a numbered `.dcomp` file in the configured project source directory. It accepts valid inline programs and refuses to overwrite an existing file. When copying a multi-file program yourself, keep the import paths intact.

| Control | Result |
|---|---|
| Check | Parse, type, binding, domain and output validation |
| Plan | Names, declaration sizes, ordered passes and output mappings |
| Compile HLSL | Device compilation and resource reflection, without execution |
| Preview | RGB image for a 2D resource or XY point plot for positions |
| Inspect | Bounded numeric sample and digest |
| Time ticks | CPU submission and GPU timestamps for the selected number of steps |
| Compare runs | Two independent executions with identical defaults, byte-for-byte comparison |

Each probe has fresh state. Select a state resource by name from the dropdown, including its actual element type and capacity. The first persistent resource is selected initially. Copy JSON places the structured response on the clipboard. The step count applies to ticks after initialization at 60 Hz. Use Ripple for a texture and Crowd with Instances for a point plot. Use [MCP](dreammcp.md) when you need a persistent named probe, a second comparison file or a particular array layer. Only execute code you trust.

Within a level, select a Dream Pipeline Actor to edit parameters or reload its program. Errors leave a previously accepted plan available for compatible work. After a layout change, Reset GPU state and rebuild intentionally replaces state. Save any important simulation data first.
