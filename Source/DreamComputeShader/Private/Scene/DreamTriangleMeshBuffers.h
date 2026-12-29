#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"

struct FDreamTriangleMeshOutputDecl;
struct FDreamTriangleMeshBuffers;

// A mesh with no spare tangent storage gets a slot here. Old scene proxies
// keep their slot alive even after their output is replaced on the render thread.
struct FDreamDrawPage
{
    TRefCountPtr<FRDGPooledBuffer> Buffer;
    TArray<TWeakPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe>> Owners;
    static constexpr uint32 Stride = 32;
    static constexpr uint32 Slots = 65536 / Stride;
};

// Persistent, draw-ready GPU views of one DCS output. All access is on the renderer side.
struct FDreamTriangleMeshBuffers
{
    int32 VertexCapacity = 0;
    int32 IndexCapacity = 0;
    TRefCountPtr<FRDGPooledBuffer> Positions, Tangents, UVs, Indices, Arguments;
    FName PositionSource, NormalSource, IndexSource, CountSource;
    bool bPublished = false;
    TSharedPtr<FDreamDrawPage, ESPMode::ThreadSafe> Page;
    uint32 ArgumentOffset = 0;
    ERHIAccess ArgumentAccess() const
    {
        return Page ? ERHIAccess::IndirectArgs :
            ERHIAccess::IndirectArgs | ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask;
    }
    void Allocate(int32 Vertices, int32 IndexSlots,
        const TSharedPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe>& Owner,
        TArray<TWeakPtr<FDreamDrawPage, ESPMode::ThreadSafe>>& Pages);
    bool Matches(const FDreamTriangleMeshOutputDecl& Output) const;
    void Publish(FRDGBuilder& Graph, const FDreamTriangleMeshOutputDecl& Output,
        FRDGBufferRef SourcePositions, FRDGBufferRef SourceNormals, FRDGBufferRef SourceIndices, FRDGBufferRef SourceCount, uint32 CountOffset = 0);
};
