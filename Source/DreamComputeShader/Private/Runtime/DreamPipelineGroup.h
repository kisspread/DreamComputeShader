#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "Scene/DreamTriangleMeshBuffers.h"

namespace DreamGraph
{
struct FMeshWrite
{
    TSharedPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe> Mesh;
    const FDreamTriangleMeshOutputDecl* Output;
    FRDGBufferRef Positions, Normals, Indices, Count;
    uint32 Offset;
    bool bIndicesOnly = false;

    void Publish(FRDGBuilder& Graph) const
    {
        Mesh->Publish(Graph, *Output, Positions, Normals, Indices, Count, Offset);
    }
};

// Lives for one graph. Each participating owner contributes at most one
// terminal pass, and distinct owners cannot share a counter range.
struct FGroupOutputs
{
    struct FPage
    {
        FRDGBufferUAVRef View = nullptr;
        TArray<FUintVector2> Limits;
    };
    TMap<FRDGBufferRef, FPage> Pages;
    TArray<FMeshWrite> Meshes;

    FRDGBufferUAVRef Writer(FRDGBuilder& Graph, FRDGBufferRef Buffer);
    void AddLimit(FRDGBufferRef Buffer, uint32 Offset, uint32 Limit);
    void Publish(FRDGBuilder& Graph, bool bCombine);
};
}
