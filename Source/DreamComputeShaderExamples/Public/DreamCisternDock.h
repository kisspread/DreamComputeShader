#pragma once
#include "CoreMinimal.h"

class ADreamCisternLab;
struct FSpillDetail;

// Circuit interface, litres and centimetres. Only the CPU model owns water.
// The host steps at 60 Hz and presents once after all substeps.
struct DREAMCOMPUTESHADEREXAMPLES_API FCisternDock
{
    TSharedPtr<FSpillDetail> View;
    double Effluent=0,Initial=0,InTray=0,InAir=0,InPots=0,Flow=0,Captured=0;
    double CrateZ=0,Travel=0;
    int32 DetailSteps=0,FloorSteps=0;
    bool bRemote=false;

    void Install(ADreamCisternLab& Lab);
    void Reset(ADreamCisternLab& Lab);
    void SetRemote(ADreamCisternLab& Lab,bool Far);
    double Accept(ADreamCisternLab& Lab,double Litres);
    void Step(ADreamCisternLab& Lab);
    void Present(ADreamCisternLab& Lab,double Dt,double Reservoir,double ToSource,double ToReserve,bool Pumping,bool High);
    void Drag(ADreamCisternLab& Lab,int32 Pot,FVector2D Point);
    double OnSite(const ADreamCisternLab& Lab) const;
};
