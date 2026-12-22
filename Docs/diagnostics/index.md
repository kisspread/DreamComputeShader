# Diagnostic reference

Generated from the compiler catalog. Each diagnostic includes a stable code, a stage, a source span when available and a suggested fix. See [codes.json](codes.json) for tools.

| Code | Stage | Cause | Fix |
|---|---|---|---|
| DCS1001 | lexer | An incomplete literal or comment stops tokenization. | Close the comment, number or quoted source at the reported position. |
| DCS1002 | parser | A declaration or delimiter is missing. | Check the expected token and the preceding semicolon or brace. |
| DCS1003 | parser | A name or binding was declared more than once. | Keep one declaration per name in this scope. |
| DCS2001 | types | A resource, parameter or record declaration is invalid. | Check the supported element type, dimensions, capacity and qualifiers. |
| DCS2002 | types | A storage limit was exceeded. | Reduce the dimensions, layer count or capacity before allocation. |
| DCS3001 | binding | The referenced kernel or port is invalid. | Check the hlslfun name, port declarations and source entry. |
| DCS3002 | binding | A declared port has no binding. | Bind every kernel port in this pass. |
| DCS3003 | binding | A scalar parameter has the wrong type. | Bind a param with exactly the declared scalar type. |
| DCS3004 | binding | The resource and port have incompatible storage. | Match both resource kind and element type to the kernel port. |
| DCS3005 | binding | The pass writes an input or aliases a write. | Use a persistent resource for writes and one readwrite port when appropriate. |
| DCS4001 | dispatch | The work domain or trigger is invalid. | Check over, the resource that defines its extent and event ordering. |
| DCS4002 | dispatch | Temporary data is read before it is written. | Write the temporary in an earlier pass of the same trigger. |
| DCS4003 | dispatch | An inline kernel uses a group rendezvous. | Use a full external entry with uniform barrier participation. |
| DCS5001 | compiler | The HLSL compiler rejected a kernel. | Read the first compiler error in the source unit and check the entry and types. |
| DCS5002 | compiler | The dispatch contract does not match shader reflection. | Check numthreads, resource slots, names and the supported sampler declarations. |
| DCS6001 | runtime | Persistent state has an incompatible layout. | Migrate or explicitly reset the affected instance after reviewing the change. |
| DCS6002 | runtime | The operation needs a rendering device. | Use a rendering editor with D3D12 and SM6 for device validation. |
| DCS6003 | runtime | A runtime input or dispatch failed. | Check resource bindings, input spans and the invocation trigger. |
| DCS7001 | scene | A scene or event output has incompatible streams. | Check persistent storage, stride, capacity and the paired counter. |
| DCS8001 | performance | The requested inspection exceeds a tool budget. | Reduce the step count or inspect a smaller, self-contained sample. |
| DCS9001 | source | A source file was not found or could not be read. | Check source roots and resolve external HLSL relative to its importing file. |
| DCS9002 | source | A path is outside the permitted source roots. | Use a registered project or plugin source directory and regular files. |
| DCS9003 | tools | An action or argument is invalid. | Read the action help and supply the required arguments. |
