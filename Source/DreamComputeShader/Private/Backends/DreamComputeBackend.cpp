#include "DreamComputeBackend.h"

#include "Misc/Paths.h"
#include "RHIStaticStates.h"
#include "RHIUniformBufferLayoutInitializer.h"

namespace DreamGraph
{
FString HlslType(const FString& Type)
{
    return Type == TEXT("Instance") ? TEXT("DreamInstance") : Type;
}

// Half is a storage contract. DXIL sees float lanes and the typed view performs
// conversion on load/store, independent of native 16-bit arithmetic support.
FString TextureValueType(const FString& Type)
{
    if (Type == TEXT("half")) return TEXT("float");
    if (Type == TEXT("half2")) return TEXT("float2");
    if (Type == TEXT("half4")) return TEXT("float4");
    return Type;
}

FString EscapedFilename(FString Path)
{
    Path.ReplaceInline(TEXT("\\"), TEXT("/"));
    Path.ReplaceInline(TEXT("\""), TEXT("_"));
    return Path;
}

FString InlineSource(const FDreamPipelinePlan& Plan, const FDreamKernelDecl& Kernel, bool bIndirect, bool bGroupCount)
{
    FString Text = TEXT("struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };\n");
    for (const auto& Record : Plan.Records)
    {
        Text += TEXT("struct ") + Record.Name.ToString() + TEXT(" {\n");
        for (const auto& Field : Record.Fields)
            Text += HlslType(Field.Type) + TEXT(" ") + Field.Name.ToString() + TEXT(";\n");
        Text += TEXT("};\n");
    }
    Text += TEXT("cbuffer DreamGlobals { uint4 DcsOrigin : packoffset(c0); uint4 DcsExtent : packoffset(c1);\n");
    int32 Param = 2;
    for (const FDreamKernelPort& Port : Kernel.Ports)
        if (Port.Access == EDreamPortAccess::Param)
            Text += FString::Printf(TEXT("%s %s : packoffset(c%d.x);\n"), *Port.ElementType, *Port.Name.ToString(), Param++);
    Text += TEXT("};\n");
    // DXC strips unused samplers and numbers the remaining declarations densely.
    Text += TEXT("SamplerState DcsLinearWrap;\nSamplerState DcsLinearClamp;\n");
    for (const FDreamKernelPort& Port : Kernel.Ports)
    {
        if (Port.Access == EDreamPortAccess::Param)
            continue;
        const FString Prefix = Port.Access == EDreamPortAccess::Read ? TEXT("") : TEXT("RW");
        const TCHAR* Type = Port.Kind == EDreamResourceKind::Texture3D ? TEXT("Texture3D")
                          : Port.Kind == EDreamResourceKind::Texture2DArray ? TEXT("Texture2DArray")
                          : Port.Kind == EDreamResourceKind::Texture2D ? TEXT("Texture2D")
                                                                     : TEXT("StructuredBuffer");
        Text += FString::Printf(TEXT("%s%s<%s> %s;\n"), *Prefix, Type, *(IsTexture(Port.Kind) ? TextureValueType(Port.ElementType) : HlslType(Port.ElementType)), *Port.Name.ToString());
    }
    if (bIndirect)
        Text += TEXT("StructuredBuffer<uint> DcsActiveCounter;\n");
    const TCHAR* Extra = bGroupCount ? TEXT(", uint3 GroupId:SV_GroupID, uint3 GroupThreadId:SV_GroupThreadID, uint GroupLane:SV_GroupIndex") : TEXT("");
    Text += FString::Printf(TEXT("[numthreads(%d,%d,%d)]\nvoid DreamKernelMain(uint3 DcsTid : SV_DispatchThreadID%s) {\n"),
                            Kernel.Threads.X, Kernel.Threads.Y, Kernel.Threads.Z, Extra);
    Text += bIndirect ? TEXT("uint ActiveCount = min(DcsActiveCounter[0], DcsExtent.w);\n")
                      : TEXT("uint ActiveCount = DcsExtent.w;\n");
    if (bGroupCount)
        Text += FString::Printf(TEXT("uint3 Id=DcsTid; uint2 Cell=Id.xy; uint Index=GroupId.x*%du+GroupLane;\n"),
            Kernel.Threads.X * Kernel.Threads.Y * Kernel.Threads.Z);
    else Text += TEXT("if (any(DcsTid >= DcsExtent.xyz)) return;\n")
        TEXT("uint DcsLinear = DcsTid.x + DcsExtent.x * (DcsTid.y + DcsExtent.y * DcsTid.z);\n")
            TEXT("if (DcsLinear >= ActiveCount) return;\n")
                TEXT("uint3 Id = DcsTid + DcsOrigin.xyz; uint2 Cell = Id.xy; uint Index = Id.x + DcsOrigin.w * (Id.y + "
                     "DcsExtent.y * Id.z);\n");
    Text += FString::Printf(TEXT("#line %d \"%s\"\n"), Kernel.SourceLine, *EscapedFilename(Kernel.SourceFile));
    Text += Kernel.Source + TEXT("\n}\n");
    return Text;
}

bool MakeStage(const FDreamPipelinePlan& Plan, const FDreamKernelDecl& K, bool bIndirect, bool bGroupCount, const FStage* Previous,
               FStage& Out, FString& Error)
{
    FString Text = K.bExternal ? K.Source : InlineSource(Plan, K, bIndirect, bGroupCount);
    if (K.bExternal)
    {
        Text = FString::Printf(TEXT("#line 1 \"%s\"\n"), *EscapedFilename(K.SourceFile)) + Text;
        if (K.Ports.ContainsByPredicate([](const auto& Port) { return Port.Kind == EDreamResourceKind::Texture3D; }))
        {
            // Compushady exposes binding names and slots. Let HLSL check volume resource types as well.
            Text += TEXT("\nvoid DcsCheckVolumePortTypes()\n{\n");
            for (const auto& Port : K.Ports)
                if (Port.Kind == EDreamResourceKind::Texture3D)
                    Text += FString::Printf(TEXT("#line %d \"%s\"\n{ Texture3D<%s> DcsExpectedVolume = %s; }\n"),
                                            Port.Span.Line, *EscapedFilename(Port.Span.File), *Port.ElementType,
                                            *Port.Name.ToString());
            Text += TEXT("}\n");
        }
    }
    // Validate typed views in external kernels even when reflection only gives
    // us the SRV/UAV name. In particular a 2D UAV cannot consume an array.
    if (K.bExternal)
    {
        for (const auto& Port : K.Ports)
        {
            const bool bArray = Port.Kind == EDreamResourceKind::Texture2DArray;
            if (!bArray && !(Port.Kind == EDreamResourceKind::Texture2D && Port.ElementType.StartsWith(TEXT("half"))))
                continue;
            Text += FString::Printf(TEXT("\n#line %d \"%s\"\nvoid DcsCheckView_%s() { %s%s<%s> Expected = %s; }\n"),
                Port.Span.Line, *EscapedFilename(Port.Span.File), *Port.Name.ToString(),
                Port.Access == EDreamPortAccess::Read ? TEXT("") : TEXT("RW"),
                bArray ? TEXT("Texture2DArray") : TEXT("Texture2D"), *TextureValueType(Port.ElementType), *Port.Name.ToString());
        }
    }
    // Graph edits that only reconnect resources / change domains do not recompile DXIL.
    FString Signature = Text + TEXT("\n") + K.Entry + K.Threads.ToString() + LexToString(K.bThreadsSpecified);
    for (const auto& Port : K.Ports)
        Signature += FString::Printf(TEXT("|%s:%s:%d:%d"), *Port.Name.ToString(), *Port.ElementType,
                                     static_cast<int32>(Port.Kind), static_cast<int32>(Port.Access));
    if (Previous && Previous->CompilationSignature == Signature)
    {
        Out = *Previous;
        return true;
    }
    Out.CompilationSignature = MoveTemp(Signature);
    const FString Entry = K.bExternal ? K.Entry : TEXT("DreamKernelMain");
    auto Compile = [&]()
    {
        Out.Reflection = {};
        Out.Shader = Compushady::Utils::CreateComputeShaderFromHLSL(Text, Entry, Out.Reflection, Out.Threads, Error);
        if (Out.Shader)
            return true;
        Error = FString::Printf(TEXT("%s:%d:%d: kernel %s compilation failed\n%s"), *K.Span.File, K.Span.Line, K.Span.Column,
                                *K.Name.ToString(), *Error);
        return false;
    };
    if (!Compile())
        return false;
    if ((!K.bExternal || K.bThreadsSpecified) && Out.Threads != K.Threads)
    {
        Error = FString::Printf(TEXT("%s:%d: kernel %s declares %s but bytecode uses %s"), *K.Span.File, K.Span.Line,
                                *K.Name.ToString(), *K.Threads.ToString(), *Out.Threads.ToString());
        return false;
    }
    if (bIndirect && !bGroupCount && (Out.Threads.Y != 1 || Out.Threads.Z != 1))
    {
        Error = TEXT("GPU element-count dispatch requires a one-dimensional thread group: ") + K.Name.ToString();
        return false;
    }
    for (const auto& CB : Out.Reflection.CBVs)
        if (CB.Name != TEXT("DreamGlobals"))
        {
            Error = TEXT("Unknown constant buffer: ") + CB.Name;
            return false;
        }
    // Compushady passes the number of active samplers to the RHI. A lone s1
    // would leave a hole in that table, so clamp alone must use s0 as well.
    const int32 NumSamplers = Out.Reflection.Samplers.Num();
    for (const auto& Binding : Out.Reflection.Samplers)
    {
        if (Binding.Name.Equals(TEXT("DcsLinearWrap"), ESearchCase::CaseSensitive) && Binding.SlotIndex == 0 &&
            Out.WrapSlot == INDEX_NONE)
            Out.WrapSlot = Binding.SlotIndex;
        else if (Binding.Name.Equals(TEXT("DcsLinearClamp"), ESearchCase::CaseSensitive) &&
                 Binding.SlotIndex == NumSamplers - 1 && NumSamplers <= 2 && Out.ClampSlot == INDEX_NONE)
            Out.ClampSlot = Binding.SlotIndex;
        else
        {
            Error = K.Name.ToString() + TEXT(": use DcsLinearWrap or DcsLinearClamp at register(s0) alone, ")
                TEXT("or DcsLinearWrap at register(s0) and DcsLinearClamp at register(s1) together");
            return false;
        }
    }
    if (K.bExternal && NumSamplers)
    {
        // Reflection lacks the distinction between SamplerState and SamplerComparisonState.
        for (const auto& Binding : Out.Reflection.Samplers)
            Text += FString::Printf(TEXT("\n#undef %s\nvoid DcsCheck_%s() { SamplerState Expected = %s; }\n"),
                *Binding.Name, *Binding.Name, *Binding.Name);
        if (!Compile())
            return false;
    }
    int32 Params = 0;
    for (const FDreamKernelPort& Port : K.Ports)
        if (Port.Access == EDreamPortAccess::Param)
            ++Params;
    Out.ConstantBytes = (2 + Params) * 16;
    if (Out.ConstantBytes > 65536)
    {
        Error = TEXT("Constant buffer exceeds 64 KiB");
        return false;
    }
    if (Out.Reflection.CBVs.Num())
    {
        FRHIUniformBufferLayoutInitializer Layout(TEXT("DcsGlobals"), Out.ConstantBytes);
        Out.Layout = RHICreateUniformBufferLayout(Layout);
    }
    for (int32 Mode = 0; Mode < 2; ++Mode)
    {
        const auto& Ref = Mode == 0 ? Out.Reflection.SRVs : Out.Reflection.UAVs;
        for (const auto& Binding : Ref)
        {
            if (bIndirect && Mode == 0 && Binding.Name == TEXT("DcsActiveCounter"))
                continue;
            const FDreamKernelPort* Port = K.Ports.FindByPredicate(
                [&](const auto& P) { return P.Name.ToString().Equals(Binding.Name, ESearchCase::CaseSensitive); });
            if (!Port || Port->Access == EDreamPortAccess::Param || (Port->Access == EDreamPortAccess::Read) != (Mode == 0))
            {
                Error = K.Name.ToString() + TEXT(": undeclared or mismatched HLSL binding ") + Binding.Name;
                return false;
            }
        }
        if (Ref.Num() > MaxBindings ||
            Ref.ContainsByPredicate([](const auto& B) { return B.SlotIndex < 0 || B.SlotIndex >= MaxBindings; }))
        {
            Error = TEXT("A kernel exceeds the 32 SRV/UAV slot limit");
            return false;
        }
    }
    Out.bUsesGPUCount = bIndirect;
    return true;
}

bool CreateHelpers(FHelpers& Out, FString& Error)
{
    const FString Args = TEXT("cbuffer Config : register(b0) {uint Capacity;uint GroupWidth;uint Base;uint Pad;};\n")
        TEXT("StructuredBuffer<uint> Source : register(t0); RWBuffer<uint> Args : register(u0);\n")
            TEXT("[numthreads(1,1,1)] void Main(uint3 Id:SV_DispatchThreadID) {uint n=min(Source[0],Capacity);Args[Base]=n / "
                 "GroupWidth + (n % GroupWidth != 0);Args[Base+1]=1;Args[Base+2]=1;}");
    const FString Clamp =
        TEXT("cbuffer Config : register(b0) {uint Capacity;uint3 Pad;}; RWStructuredBuffer<uint> Count : register(u0);\n")
            TEXT("[numthreads(1,1,1)] void Main(uint3 Id:SV_DispatchThreadID) {Count[0]=min(Count[0],Capacity);}");
    FIntVector Size;
    FCompushadyResourceBindings Ref;
    Out.Args = Compushady::Utils::CreateComputeShaderFromHLSL(Args, TEXT("Main"), Ref, Size, Error);
    if (!Out.Args)
        return false;
    Ref = {};
    Out.Clamp = Compushady::Utils::CreateComputeShaderFromHLSL(Clamp, TEXT("Main"), Ref, Size, Error);
    if (!Out.Clamp)
        return false;
    Out.Layout = RHICreateUniformBufferLayout(FRHIUniformBufferLayoutInitializer(TEXT("DcsCountConfig"), 16));
    return true;
}

}
