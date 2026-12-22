#include "DreamComputeParser.h"

namespace DreamDCS
{
// Inline wrappers may return before reaching the user's code for out-of-domain
// lanes. A synchronization intrinsic must be reached by every lane in a group.
bool FindGroupRendezvous(const FDreamKernelDecl &Kernel, FDreamSourceSpan &Out)
{
    const FString &Text = Kernel.Source;
    bool bLineComment = false;
    bool bBlockComment = false;
    TCHAR Quote = 0;
    int32 Line = Kernel.SourceLine;
    int32 Column = Kernel.SourceColumn;
    for (int32 I = 0; I < Text.Len();)
    {
        const TCHAR C = Text[I];
        const TCHAR Next = Text.IsValidIndex(I + 1) ? Text[I + 1] : TCHAR(0);
        if (C == '\n')
        {
            ++Line;
            Column = 1;
            ++I;
            bLineComment = false;
            continue;
        }
        if (bLineComment)
        {
            ++I;
            ++Column;
            continue;
        }
        if (bBlockComment)
        {
            if (C == '*' && Next == '/')
            {
                bBlockComment = false;
                I += 2;
                Column += 2;
            }
            else
            {
                ++I;
                ++Column;
            }
            continue;
        }
        if (Quote)
        {
            if (C == '\\' && Next && Next != '\n')
            {
                I += 2;
                Column += 2;
                continue;
            }
            if (C == Quote)
                Quote = 0;
            ++I;
            ++Column;
            continue;
        }
        if (C == '/' && Next == '/')
        {
            bLineComment = true;
            I += 2;
            Column += 2;
            continue;
        }
        if (C == '/' && Next == '*')
        {
            bBlockComment = true;
            I += 2;
            Column += 2;
            continue;
        }
        if (C == '"' || C == '\'')
        {
            Quote = C;
            ++I;
            ++Column;
            continue;
        }
        if (IsNameStart(C))
        {
            const int32 Start = I++;
            while (I < Text.Len() && (IsNameStart(Text[I]) || FChar::IsDigit(Text[I])))
                ++I;
            const FStringView Word(*Text + Start, I - Start);
            if (Word == TEXT("GroupMemoryBarrierWithGroupSync") || Word == TEXT("DeviceMemoryBarrierWithGroupSync") ||
                Word == TEXT("AllMemoryBarrierWithGroupSync"))
            {
                Out = {Kernel.SourceFile, Line, Column, Line, Column + I - Start};
                return true;
            }
            Column += I - Start;
            continue;
        }
        ++I;
        ++Column;
    }
    return false;
}

bool FParser::Validate()
{
    TMap<FString, int32> RecordStrides;
    for (const auto &R : Plan.Records)
        RecordStrides.Add(R.Name.ToString(), R.Stride);
    auto StrideOf = [&](EDreamResourceKind Kind, const FString &T)
    {
        if (Kind == EDreamResourceKind::Texture2D || Kind == EDreamResourceKind::Texture2DArray)
            if (const int32 HalfBytes = HalfTexelStride(T))
                return HalfBytes;
        if (Kind != EDreamResourceKind::Buffer && Kind != EDreamResourceKind::Counter)
        {
            if (T != TEXT("float") && T != TEXT("float2") && T != TEXT("float4") &&
                T != TEXT("uint") && T != TEXT("uint2") && T != TEXT("uint4") && T != TEXT("int"))
                return 0;
            return BuiltinStride(T);
        }
        const int32 Basic = BuiltinStride(T);
        return Basic ? Basic : RecordStrides.FindRef(T);
    };
    for (auto &R : Plan.Resources)
    {
        R.Stride = StrideOf(R.Kind, R.ElementType);
        if (!R.Stride)
        {
            Fail(ECode::Declaration, R.Span, TEXT("Unknown element type '") + R.ElementType + TEXT("' for ") + KindName(R.Kind));
            return false;
        }
        if (int64(R.Stride) * R.Capacity > MAX_int32)
        {
            Fail(ECode::Capacity, R.Span, TEXT("Resource allocation exceeds 2 GiB"));
            return false;
        }
        if (R.Kind == EDreamResourceKind::Counter)
        {
            const auto *Owner = Plan.FindResource(R.CounterFor);
            if (!Owner || Owner->Kind != EDreamResourceKind::Buffer)
            {
                Fail(ECode::Declaration, R.Span, TEXT("Counter must name an existing buffer in of=..."));
                return false;
            }
        }
    }
    for (const auto &K : Plan.Kernels)
    {
        FDreamSourceSpan Rendezvous;
        if (!K.bExternal && FindGroupRendezvous(K, Rendezvous))
        {
            Fail(ECode::Barrier, Rendezvous,
                 TEXT("A group synchronization barrier requires a full external entry; guard individual memory accesses there"));
            return false;
        }
        for (const auto &Port : K.Ports)
        {
            if (!StrideOf(Port.Kind, Port.ElementType))
            {
                Fail(ECode::Kernel, Port.Span, TEXT("Unknown port element type '") + Port.ElementType + TEXT("' for ") + KindName(Port.Kind));
                return false;
            }
            if (Port.Access == EDreamPortAccess::Param && Port.ElementType != TEXT("float") && Port.ElementType != TEXT("uint") &&
                Port.ElementType != TEXT("int"))
            {
                Fail(ECode::Kernel, Port.Span, TEXT("Scalar kernel parameter must be float, uint or int"));
                return false;
            }
            if (Port.Kind == EDreamResourceKind::Texture3D && Port.Access != EDreamPortAccess::Read)
            {
                Fail(ECode::Kernel, Port.Span, TEXT("A texture3d port must be read-only"));
                return false;
            }
            if (Port.Kind == EDreamResourceKind::Texture3D && Port.Name == TEXT("DcsActiveCounter"))
            {
                Fail(ECode::Kernel, Port.Span, TEXT("DcsActiveCounter is reserved for indirect dispatch"));
                return false;
            }
            if (!K.bExternal &&
                (Port.Name == TEXT("Index") || Port.Name == TEXT("Cell") || Port.Name == TEXT("ActiveCount") ||
                 Port.Name == TEXT("Id") || Port.Name == TEXT("DreamGlobals") || Port.Name == TEXT("DreamKernelMain") ||
                 Port.Name.ToString().StartsWith(TEXT("Dcs"), ESearchCase::CaseSensitive)))
            {
                Fail(ECode::Kernel, Port.Span, TEXT("Port name collides with an inline kernel builtin"));
                return false;
            }
        }
    }
    for (const auto &P : Plan.Passes)
    {
        const auto *K = Plan.FindKernel(P.Kernel);
        if (!K)
        {
            Fail(ECode::Kernel, P.Span, TEXT("Unknown hlslfun '") + P.Kernel.ToString() + TEXT("'"));
            return false;
        }
        for (const auto &Entry : P.Bindings)
        {
            if (!K->Ports.ContainsByPredicate(
                    [&](const FDreamKernelPort &Port)
                    { return Port.Name.ToString().Equals(Entry.Key.ToString(), ESearchCase::CaseSensitive); }))
            {
                Fail(ECode::Kernel, BindingSpans.FindChecked(P.Name).FindChecked(Entry.Key),
                     TEXT("Unknown port '") + Entry.Key.ToString() + TEXT("' on ") + P.Kernel.ToString());
                return false;
            }
        }
        TSet<FName> Reads, Writes;
        for (const auto &Port : K->Ports)
        {
            const FName *Bound = P.Bindings.Find(Port.Name);
            if (!Bound)
            {
                Fail(ECode::Missing, P.Span, TEXT("Missing binding for '") + Port.Name.ToString() + TEXT("'"));
                return false;
            }
            const auto &At = BindingSpans.FindChecked(P.Name).FindChecked(Port.Name);
            if (Port.Access == EDreamPortAccess::Param)
            {
                const auto *Scalar = Plan.FindParam(*Bound);
                if (!Scalar || Scalar->Type != Port.ElementType)
                {
                    Fail(ECode::Scalar, At,
                         TEXT("Scalar binding requires ") + Port.ElementType + TEXT(" for '") + Port.Name.ToString() + TEXT("'"));
                    return false;
                }
                continue;
            }
            const auto *R = Plan.FindResource(*Bound);
            const bool bCounterBuffer = R && R->Kind == EDreamResourceKind::Counter && Port.Kind == EDreamResourceKind::Buffer;
            if (!R || (R->Kind != Port.Kind && !bCounterBuffer) || R->ElementType != Port.ElementType)
            {
                Fail(ECode::Storage, At,
                     TEXT("Resource binding for '") + Port.Name.ToString() + TEXT("' must match its storage and element type") +
                     FString::Printf(TEXT(" (pass %s, resource %s, expected %s<%s>, got %s<%s>)"),
                         *P.Name.ToString(), *Bound->ToString(), KindName(Port.Kind), *Port.ElementType,
                         R ? KindName(R->Kind) : TEXT("absent"), R ? *R->ElementType : TEXT("?")));
                return false;
            }
            if (Port.Access != EDreamPortAccess::Read && R->Life == EDreamResourceLife::Input)
            {
                Fail(ECode::Access, At, TEXT("Imported inputs are read-only: ") + R->Name.ToString());
                return false;
            }
            if (Writes.Contains(R->Name) || (Reads.Contains(R->Name) && Port.Access != EDreamPortAccess::Read))
            {
                Fail(ECode::Access, At, TEXT("Aliased writes to '") + R->Name.ToString() +
                             TEXT("' in the same pass; declare a single readwrite port"));
                return false;
            }
            if (Port.Access != EDreamPortAccess::Read)
                Writes.Add(R->Name);
            if (Port.Access != EDreamPortAccess::Write)
                Reads.Add(R->Name);
        }
        if (P.Domain.Kind == EDreamDomainKind::Elements)
        {
            const auto *Source = Plan.FindResource(P.Domain.Source);
            if (!Source)
            {
                Fail(ECode::Domain, P.Span, TEXT("Unknown elements() resource '") + P.Domain.Source.ToString() + TEXT("'"));
                return false;
            }
            if (Source->Kind == EDreamResourceKind::Texture3D)
            {
                Fail(ECode::Domain, P.Span, TEXT("Use fixed(x,y,z) or a different resource to dispatch a texture3d reader"));
                return false;
            }
        }
        if (P.Domain.Kind == EDreamDomainKind::Groups)
        {
            const auto* Count = Plan.FindResource(P.Domain.Source);
            if (!Count || Count->Kind != EDreamResourceKind::Counter)
            {
                Fail(ECode::Domain, P.Span, TEXT("groups() requires a GPU counter"));
                return false;
            }
            if (!K->bExternal && K->Ports.ContainsByPredicate([](const FDreamKernelPort& Port) {
                return Port.Name == TEXT("GroupId") || Port.Name == TEXT("GroupThreadId") || Port.Name == TEXT("GroupLane");
            }))
            {
                Fail(ECode::Domain, P.Span, TEXT("Port name collides with a groups() builtin"));
                return false;
            }
        }
    }

    // A temporary exists only in this invocation of the graph. Check dependencies
    // for each possible individual event (including an unmatched changed key).
    TMap<FName, TSet<FName>> TriggerKeys;
    for (const auto &P : Plan.Passes)
    {
        auto &Keys = TriggerKeys.FindOrAdd(P.Trigger);
        Keys.Add(NAME_None);
        for (const FName Key : P.Watch)
            Keys.Add(Key);
    }
    for (const auto &Group : TriggerKeys)
    {
        for (FName Key : Group.Value)
        {
            TSet<FName> Produced;
            for (const auto &P : Plan.Passes)
            {
                if (P.Trigger != Group.Key || (!P.Watch.IsEmpty() && !P.Watch.Contains(Key)))
                    continue;
                auto RequireReady = [&](const FDreamResourceDecl *R)
                {
                    if (R && R->Life == EDreamResourceLife::Temp && !Produced.Contains(R->Name))
                    {
                        Fail(ECode::Transient, P.Span, TEXT("Transient '") + R->Name.ToString() +
                                         TEXT("' is read before it is produced for event ") + Group.Key.ToString() +
                                         (Key.IsNone() ? FString{} : TEXT("(") + Key.ToString() + TEXT(")")));
                        return false;
                    }
                    return true;
                };
                if (P.Domain.Kind == EDreamDomainKind::Elements || P.Domain.Kind == EDreamDomainKind::Groups)
                {
                    const auto *R = Plan.FindResource(P.Domain.Source);
                    if (R->Kind == EDreamResourceKind::Counter && !RequireReady(R))
                        return false;
                }
                const FDreamKernelDecl *K = Plan.FindKernel(P.Kernel);
                for (const auto &Port : K->Ports)
                    if (Port.Access == EDreamPortAccess::Read || Port.Access == EDreamPortAccess::ReadWrite)
                        if (!RequireReady(Plan.FindResource(P.Bindings.FindChecked(Port.Name))))
                            return false;
                for (const auto &Port : K->Ports)
                    if (Port.Access == EDreamPortAccess::Write || Port.Access == EDreamPortAccess::ReadWrite)
                        Produced.Add(P.Bindings.FindChecked(Port.Name));
            }
        }
    }
    for (const auto &O : Plan.Outputs)
    {
        const auto *R = Plan.FindResource(O.Instances);
        if (!R || R->Life != EDreamResourceLife::State || R->Kind != EDreamResourceKind::Buffer ||
            R->ElementType != TEXT("DreamInstance"))
        {
            Fail(ECode::Output, O.Span, TEXT("instances() requires a persistent buffer<DreamInstance>"));
            return false;
        }
        if (O.RowsPerSite > R->Capacity)
        {
            Fail(ECode::Output, O.Span, TEXT("per_site exceeds the instance buffer capacity"));
            return false;
        }
        if (!O.Count.IsNone())
        {
            const auto *Count = Plan.FindResource(O.Count);
            if (!Count || Count->Kind != EDreamResourceKind::Counter || Count->Life != EDreamResourceLife::State ||
                Count->CounterFor != R->Name)
            {
                Fail(ECode::Output, O.Span, TEXT("instances() count must be a persistent counter attached to the instance buffer"));
                return false;
            }
        }
    }
    for (const auto &Mesh : Plan.TriangleMeshOutputs)
    {
        const auto PersistentBuffer = [&](FName Name, const TCHAR* Type)
        {
            const auto* R = Plan.FindResource(Name);
            return R && R->Life == EDreamResourceLife::State && R->Kind == EDreamResourceKind::Buffer &&
                   R->ElementType == Type ? R : nullptr;
        };
        const auto* Positions = PersistentBuffer(Mesh.Positions, TEXT("float4"));
        const auto* Normals = PersistentBuffer(Mesh.Normals, TEXT("float4"));
        if (!Positions || !Normals || Positions->Capacity != Normals->Capacity)
        {
            Fail(ECode::Output, Mesh.Span, TEXT("triangle_mesh() positions and normals require equal-capacity persistent buffer<float4> streams"));
            return false;
        }
        if (!PersistentBuffer(Mesh.Indices, TEXT("uint")))
        {
            Fail(ECode::Output, Mesh.Span, TEXT("triangle_mesh() indices require a persistent buffer<uint>"));
            return false;
        }
        const auto* Count = Plan.FindResource(Mesh.IndexCount);
        if (!Count || Count->Life != EDreamResourceLife::State || Count->Kind != EDreamResourceKind::Counter ||
            Count->CounterFor != Mesh.Indices)
        {
            Fail(ECode::Output, Mesh.Span, TEXT("triangle_mesh() index count must be a persistent counter attached to the index buffer"));
            return false;
        }
    }
    for (const auto &O : Plan.EventOutputs)
    {
        const auto *Data = Plan.FindResource(O.Buffer);
        if (!Data || Data->Life != EDreamResourceLife::State || Data->Kind != EDreamResourceKind::Buffer)
        {
            Fail(ECode::Output, O.Span, TEXT("events() requires a persistent event buffer"));
            return false;
        }
        const auto *Count = Plan.FindResource(O.Count);
        if (!Count || Count->Life != EDreamResourceLife::State || Count->Kind != EDreamResourceKind::Counter ||
            Count->CounterFor != O.Buffer)
        {
            Fail(ECode::Output, O.Span, TEXT("events() count must be a persistent counter attached to the event buffer"));
            return false;
        }
        if (O.Limit > Data->Capacity)
        {
            Fail(ECode::Output, O.Span, TEXT("events() limit exceeds the event buffer capacity"));
            return false;
        }
    }
    if (Plan.Passes.IsEmpty())
    {
        Fail(ECode::Domain, Token.Span, TEXT("Pipeline has no executable pass"));
        return false;
    }

    // State schema is canonical by name; reordering independent declarations
    // does not erase persistent buffers. Include the field schema, not just stride.
    TArray<FString> Schema;
    for (const auto &R : Plan.Resources)
    {
        if (R.Life == EDreamResourceLife::Temp)
            continue;
        FString Row = FString::Printf(TEXT("%s|%s|%s|%s|%d|%d|%d|%s"), LifeName(R.Life), *R.Name.ToString(), KindName(R.Kind),
                                      *R.ElementType, R.Capacity, R.Size.X, R.Size.Y, *R.CounterFor.ToString());
        if (R.Kind == EDreamResourceKind::Texture2DArray)
            Row += FString::Printf(TEXT("|layers=%d"), R.Layers);
        for (const auto &Record : Plan.Records)
            if (Record.Name.ToString() == R.ElementType)
                for (const auto &F : Record.Fields)
                    Row += TEXT("|") + F.Type + TEXT(":") + F.Name.ToString();
        Schema.Add(MoveTemp(Row));
    }
    Schema.Sort();
    Plan.LayoutHash = HashString(FString::Join(Schema, TEXT("\n")));
    return true;
}
} // namespace DreamDCS
