#pragma once

#include "CoreMinimal.h"

// The front end contains no RDG, RHI or UObject types. Names in a compiled plan
// resolve before any shader is compiled or any GPU resources are allocated.
enum class EDreamResourceKind : uint8
{
    Buffer,
    Texture2D,
    Counter,
    Texture3D,
    Texture2DArray
};
enum class EDreamResourceLife : uint8
{
    Input,
    State,
    Temp
};
enum class EDreamPortAccess : uint8
{
    Read,
    Write,
    ReadWrite,
    Param
};
enum class EDreamDomainKind : uint8
{
    One,
    Fixed,
    Elements,
    Groups,
    Range,
    Rect
};

struct FDreamSourceSpan
{
    FString File;
    int32 Line = 1;
    int32 Column = 1;
    int32 EndLine = 1;
    int32 EndColumn = 1;
};

struct FDreamResourceDecl
{
    FName Name;
    EDreamResourceKind Kind = EDreamResourceKind::Buffer;
    EDreamResourceLife Life = EDreamResourceLife::State;
    FString ElementType; // Storage type. half/half2/half4 textures expose float/float2/float4 in HLSL.
    int32 Stride = 0;
    int32 Capacity = 0; // records (for fixed textures: Size.X * Size.Y * Layers)
    FIntPoint Size = FIntPoint::ZeroValue;
    FName CounterFor; // counter bound to this resource's capacity
    FDreamSourceSpan Span;
    int32 Layers = 1; // Only texture2darray declares a slice count.
};

struct FDreamParamDecl
{
    FName Name;
    FString Type;
    double DefaultValue = 0;
    FDreamSourceSpan Span;
};

struct FDreamRecordField
{
    FString Type;
    FName Name;
    FDreamSourceSpan Span;
};

enum class EDreamButtonMode : uint8 { Pressed, Released, Held };

struct FDreamButtonAction
{
    FName Name;
    EDreamButtonMode Mode = EDreamButtonMode::Pressed;
    TArray<FName> Keys;
    bool operator==(const FDreamButtonAction&) const = default;
};

struct FDreamRecordDecl
{
    FName Name;
    TArray<FDreamRecordField> Fields;
    int32 Stride = 0;
    FDreamSourceSpan Span;
};

struct FDreamKernelPort
{
    FName Name;
    EDreamPortAccess Access = EDreamPortAccess::Read;
    EDreamResourceKind Kind = EDreamResourceKind::Buffer;
    FString ElementType;
    FDreamSourceSpan Span;
};

struct FDreamKernelDecl
{
    FName Name;
    FIntVector Threads = FIntVector(1, 1, 1);
    bool bThreadsSpecified = false;
    bool bExternal = false;
    FString Source;     // Inline entry body or full contents of the external HLSL unit
    FString SourceFile; // original diagnostic path
    int32 SourceLine = 1;
    int32 SourceColumn = 1;
    FString Entry; // external kernel entry; inline wrapper supplied by backend
    TArray<FDreamKernelPort> Ports;
    FDreamSourceSpan Span;
};

struct FDreamPassDomain
{
    EDreamDomainKind Kind = EDreamDomainKind::One;
    FIntVector Fixed = FIntVector(1, 1, 1); // logical element extent
    FName Source;                           // Elements: buffer/counter; Range/Rect: host-supplied dirty domain
    int32 Expand = 0;                       // halo in cells for range/rect
};

struct FDreamPassDecl
{
    FName Name;
    FName Kernel;
    FName Trigger;
    TArray<FName> Watch; // optional dirty keys for changed; empty = any
    FDreamPassDomain Domain;
    TMap<FName, FName> Bindings; // shader port -> graph resource or scalar parameter
    FDreamSourceSpan Span;
};

struct FDreamOutputDecl
{
    FName Name;
    FName Mesh; // host mesh input slot
    FName Instances;
    FName Count; // optional; defaults to the buffer capacity
    int32 RowsPerSite = 1; // instance rows produced by one item in a range dispatch
    FDreamSourceSpan Span;
};

/** Bind persistent local-space vertex streams and an indexed triangle list to a material slot. */
struct FDreamTriangleMeshOutputDecl
{
    FName Name;
    FName Material;
    FName Positions;
    FName Normals;
    FName Indices;
    FName IndexCount; // valid prefix of Indices, measured in indices
    FDreamSourceSpan Span;
};

/** Host-requested bounded snapshot of the valid prefix of a persistent event stream. */
struct FDreamEventOutputDecl
{
    FName Name;
    FName Buffer;
    FName Count;
    int32 Limit = 0;
    FDreamSourceSpan Span;
};

struct DREAMCOMPUTESHADER_API FDreamPipelinePlan
{
    FName Name;
    FString SourceFile;
    TArray<FDreamRecordDecl> Records;
    TArray<FDreamResourceDecl> Resources;
    TArray<FDreamParamDecl> Params;
    TArray<FDreamButtonAction> Actions;
    TArray<FDreamKernelDecl> Kernels;
    TArray<FDreamPassDecl> Passes;
    TArray<FDreamOutputDecl> Outputs;
    TArray<FDreamTriangleMeshOutputDecl> TriangleMeshOutputs;
    TArray<FDreamEventOutputDecl> EventOutputs;
    FString LayoutHash;  // resident input/state resource schemas, used to preserve compatible GPU allocations
    FString ProgramHash; // all .dcomp / external HLSL inputs
    const FDreamResourceDecl *FindResource(FName Key) const;
    const FDreamKernelDecl *FindKernel(FName Key) const;
    const FDreamParamDecl *FindParam(FName Key) const;
    FString Dump() const;
};

namespace DreamPipelineLanguage
{
// Failure leaves OutPlan untouched. Diagnostics use file:line:column.
DREAMCOMPUTESHADER_API bool CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error);
DREAMCOMPUTESHADER_API bool CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error);
// Resolve size=(width,height,batch) and capacity=batch at compile time. The overloads above use one layer.
DREAMCOMPUTESHADER_API bool CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error, int32 BatchSize);
DREAMCOMPUTESHADER_API bool CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error, int32 BatchSize);
} // namespace DreamPipelineLanguage
