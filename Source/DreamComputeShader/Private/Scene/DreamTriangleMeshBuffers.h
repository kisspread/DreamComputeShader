#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"

struct FDreamTriangleMeshOutputDecl;

// Persistent, draw-ready GPU views of one DCS output. All access is on the renderer side.
struct FDreamTriangleMeshBuffers
{
    int32 VertexCapacity = 0;
    int32 IndexCapacity = 0;
    TRefCountPtr<FRDGPooledBuffer> Positions, Tangents, UVs, Indices, Arguments;
    FName PositionSource, NormalSource, IndexSource, CountSource;
    bool bPublished = false;
    void Allocate(int32 Vertices, int32 IndexSlots);
    bool Matches(const FDreamTriangleMeshOutputDecl& Output) const;
    void Publish(FRDGBuilder& Graph, const FDreamTriangleMeshOutputDecl& Output,
        FRDGBufferRef SourcePositions, FRDGBufferRef SourceNormals, FRDGBufferRef SourceIndices, FRDGBufferRef SourceCount, uint32 CountOffset = 0);
};
