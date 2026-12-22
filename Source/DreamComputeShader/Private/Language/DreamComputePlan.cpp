#include "DreamComputeTypes.h"

const FDreamResourceDecl *FDreamPipelinePlan::FindResource(FName Key) const
{
    return Resources.FindByPredicate([Key](const FDreamResourceDecl &Item) { return Item.Name == Key; });
}
const FDreamKernelDecl *FDreamPipelinePlan::FindKernel(FName Key) const
{
    return Kernels.FindByPredicate([Key](const FDreamKernelDecl &Item) { return Item.Name == Key; });
}
const FDreamParamDecl *FDreamPipelinePlan::FindParam(FName Key) const
{
    return Params.FindByPredicate([Key](const FDreamParamDecl &Item) { return Item.Name == Key; });
}

FString FDreamPipelinePlan::Dump() const
{
    FString Out = FString::Printf(TEXT("pipeline %s\nlayout %s\nprogram %s\n"), *Name.ToString(), *LayoutHash, *ProgramHash);
    for (const auto &R : Resources)
    {
        Out += FString::Printf(TEXT("  %s %s %s<%s> capacity=%d stride=%d"), DreamDCS::LifeName(R.Life), *R.Name.ToString(),
                               DreamDCS::KindName(R.Kind), *R.ElementType, R.Capacity, R.Stride);
        if (R.Kind == EDreamResourceKind::Texture2DArray)
            Out += FString::Printf(TEXT(" size=(%d,%d,%d)"), R.Size.X, R.Size.Y, R.Layers);
        Out += TEXT("\n");
    }
    for (const auto &P : Params)
        Out += FString::Printf(TEXT("  param %s %s = %.9g\n"), *P.Type, *P.Name.ToString(), P.DefaultValue);
    for (const auto &A : Actions)
    {
        const TCHAR* Mode = A.Mode == EDreamButtonMode::Held ? TEXT("held") :
                            A.Mode == EDreamButtonMode::Released ? TEXT("released") : TEXT("pressed");
        Out += FString::Printf(TEXT("  action %s = %s(%s)\n"), *A.Name.ToString(), Mode,
            *FString::JoinBy(A.Keys, TEXT(", "), [](FName Key) { return Key.ToString(); }));
    }
    for (const auto &P : Passes)
    {
        const auto *K = FindKernel(P.Kernel);
        TArray<FString> Keys;
        for (FName Key : P.Watch)
            Keys.Add(Key.ToString());
        FString Domain;
        switch (P.Domain.Kind)
        {
        case EDreamDomainKind::One:
            Domain = TEXT("one");
            break;
        case EDreamDomainKind::Fixed:
            Domain = FString::Printf(TEXT("fixed(%d,%d,%d)"), P.Domain.Fixed.X, P.Domain.Fixed.Y, P.Domain.Fixed.Z);
            break;
        case EDreamDomainKind::Elements:
            Domain = TEXT("elements(") + P.Domain.Source.ToString() + TEXT(")");
            break;
        case EDreamDomainKind::Groups:
            Domain = TEXT("groups(") + P.Domain.Source.ToString() + TEXT(")");
            break;
        case EDreamDomainKind::Range:
            Domain = FString::Printf(TEXT("range(%s,%d)"), *P.Domain.Source.ToString(), P.Domain.Expand);
            break;
        case EDreamDomainKind::Rect:
            Domain = FString::Printf(TEXT("rect(%s,%d)"), *P.Domain.Source.ToString(), P.Domain.Expand);
            break;
        }
        const FString Threads = K->bThreadsSpecified
                                    ? FString::Printf(TEXT("(%d,%d,%d)"), K->Threads.X, K->Threads.Y, K->Threads.Z)
                                    : FString(TEXT("(reflected)"));
        Out += FString::Printf(TEXT("  on %s%s pass %s run=%s over=%s threads=%s\n"), *P.Trigger.ToString(),
                               *(Keys.IsEmpty() ? FString() : TEXT("(") + FString::Join(Keys, TEXT(",")) + TEXT(")")),
                               *P.Name.ToString(), *P.Kernel.ToString(), *Domain, *Threads);
        for (const auto &Port : K->Ports)
        {
            const TCHAR *Access = Port.Access == EDreamPortAccess::Read        ? TEXT("read")
                                  : Port.Access == EDreamPortAccess::Write     ? TEXT("write")
                                  : Port.Access == EDreamPortAccess::ReadWrite ? TEXT("readwrite")
                                                                               : TEXT("param");
            Out += FString::Printf(TEXT("    %s %s = %s\n"), Access, *Port.Name.ToString(),
                                   *P.Bindings.FindChecked(Port.Name).ToString());
        }
    }
    for (const auto &O : Outputs)
        Out += FString::Printf(TEXT("  output %s = instances(%s, %s%s%s)\n"), *O.Name.ToString(), *O.Mesh.ToString(),
            *O.Instances.ToString(), O.Count.IsNone() ? TEXT("") : *FString(TEXT(", ") + O.Count.ToString()),
            O.RowsPerSite == 1 ? TEXT("") : *FString::Printf(TEXT(", per_site=%d"), O.RowsPerSite));
    for (const auto &Mesh : TriangleMeshOutputs)
        Out += FString::Printf(TEXT("  output %s = triangle_mesh(%s, %s, %s, %s, %s)\n"),
            *Mesh.Name.ToString(), *Mesh.Material.ToString(), *Mesh.Positions.ToString(), *Mesh.Normals.ToString(),
            *Mesh.Indices.ToString(), *Mesh.IndexCount.ToString());
    for (const auto &O : EventOutputs)
        Out += FString::Printf(TEXT("  output %s = events(%s, %s, limit=%d)\n"), *O.Name.ToString(), *O.Buffer.ToString(),
                               *O.Count.ToString(), O.Limit);
    return Out;
}
