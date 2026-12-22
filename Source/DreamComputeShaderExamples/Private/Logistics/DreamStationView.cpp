#include "DreamStationView.h"
#include "Cistern/DreamCisternProps.h"
#include "Cistern/DreamCisternWater.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace DreamStationKit
{
using FPaint = FLinearColor;
const FPaint Dark(.021f,.049f,.057f,.35f);
const FPaint Paint(.029f,.19f,.20f,.28f);
const FPaint Brass(.87f,.41f,.045f,.18f);
const FPaint Pearl(.80f,.78f,.61f,.12f);
const FPaint Alloy(.38f,.45f,.48f,.72f);
const FPaint Edge(.63f,.67f,.65f,.80f);
const FPaint Rubber(.021f,.024f,.026f,.04f);
const FPaint Aqua(.022f,.52f,.57f,.18f);
const FVector X(1,0,0), Y(0,1,0), Z(0,0,1);

struct FStationGeometry
{
    FProcMeshSection Data;

    uint32 Add(const FVector& P, const FVector& N, const FVector& T, const FPaint& Tint)
    {
        const uint32 I=Data.ProcVertexBuffer.AddDefaulted();
        FProcMeshVertex& V=Data.ProcVertexBuffer[I];
        V.Position=P;
        V.Normal=N;
        V.Tangent=FProcMeshTangent(T,false);
        V.Color=Tint.ToFColor(false);
        Data.SectionLocalBox+=P;
        return I;
    }

    void Panel(FVector P, FVector U, FVector V, FPaint Tint)
    {
        const FVector T=U.GetSafeNormal(), N=T.Cross(V).GetSafeNormal();
        const uint32 I=Add(P-U-V,N,T,Tint);
        Add(P+U-V,N,T,Tint);
        Add(P+U+V,N,T,Tint);
        Add(P-U+V,N,T,Tint);
        Data.ProcIndexBuffer.Append({I,I+2,I+1,I,I+3,I+2});
    }

    // Box dimensions are full sizes. A narrow chamfer takes the hard corners
    // off the vertical seams of the machine and all platform rails.
    void Box(FVector P, FVector Size, FPaint Tint, double Chamfer=0)
    {
        const FVector H=Size*.5;
        const double B=FMath::Min(Chamfer,.8*FMath::Min(H.X,H.Y));
        for (const double S:{-1.,1.})
        {
            Panel(P+X*(S*H.X),Y*(S*(H.Y-B)),Z*H.Z,Tint);
            Panel(P+Y*(S*H.Y),-X*(S*(H.X-B)),Z*H.Z,Tint);
            Panel(P+Z*(S*H.Z),X*(S*(H.X-B)),Y*H.Y,Tint);
            if (B<=0) continue;
            for (const double D:{-1.,1.})
            {
                const FVector C=P+X*(D*(H.X-B))+Z*(S*H.Z);
                Panel(C+X*(D*B*.5),X*(S*B*.5),Y*(H.Y-B),Tint);
                for (const double K:{-1.,1.})
                {
                    const FVector N=Z*S;
                    const FVector Corner=C+Y*(K*(H.Y-B));
                    const uint32 I=Add(Corner,N,X,Tint);
                    Add(Corner+X*(D*B),N,X,Tint);
                    Add(Corner+Y*(K*B),N,X,Tint);
                    if (D*K*S>0) Data.ProcIndexBuffer.Append({I,I+2,I+1});
                    else Data.ProcIndexBuffer.Append({I,I+1,I+2});
                }
            }
            for (const double K:{-1.,1.})
                Panel(P+X*(S*(H.X-B*.5))+Y*(K*(H.Y-B*.5)),
                      (Y*S-X*K)*(B*.5),Z*H.Z,Tint);
        }
    }

    // Smooth axial frustum. A negative radial direction forms the inside
    // surface of the canister opening.
    void Shell(FVector A, FVector B, double RA, double RB, FPaint Tint, int Steps=16, bool Inner=false)
    {
        const FVector W=(B-A).GetSafeNormal();
        FVector U,V;
        W.FindBestAxisVectors(U,V);
        V=W.Cross(U);
        for (int I=0;I<=Steps;++I)
        {
            const double Angle=UE_DOUBLE_TWO_PI*(I%Steps)/Steps;
            const FVector D=U*FMath::Cos(Angle)+V*FMath::Sin(Angle);
            const FVector N=(D*(B-A).Size()+W*(RA-RB)).GetSafeNormal()*(Inner?-1.:1.);
            const FVector T=W.Cross(D);
            const uint32 L=Add(A+D*RA,N,T,Tint);
            Add(B+D*RB,N,T,Tint);
            if (I>0)
            {
                if (Inner) Data.ProcIndexBuffer.Append({L-2,L,L-1,L-1,L,L+1});
                else Data.ProcIndexBuffer.Append({L-2,L-1,L,L-1,L+1,L});
            }
        }
    }

    void Rod(FVector A, FVector B, double Radius, FPaint Tint, int Steps=12)
    {
        Shell(A,B,Radius,Radius,Tint,Steps);
        const FVector W=(B-A).GetSafeNormal();
        // Tiny conical crown on each end also catches highlights on fasteners.
        Shell(B,B+W*.06,Radius,0,Tint,Steps);
        Shell(A-W*.06,A,0,Radius,Tint,Steps);
    }

    void Drum(bool Sealed)
    {
        const FPaint Tint=Sealed ? Aqua : Pearl;
        Rod(Z*.5,Z*3,12,Dark);
        Shell(Z*3,Z*5,12,13,Tint);
        Shell(Z*5,Z*31,13,13,Tint);
        for (double H:{7.,28.}) Rod(Z*H,Z*(H+1.7),13.6,Alloy);
        Rod(Z*14,Z*21,13.22,Sealed ? Pearl : Brass);
        Shell(Z*31,Z*35,13,9,Sealed ? Paint : Brass);
        Shell(Z*35,Z*39,9,9,Dark);
        Shell(Z*39,Z*39.5,9,7,Edge);
        if (Sealed)
        {
            Rod(Z*38,Z*41,9.8,Brass);
            Rod(Z*41,Z*42,8.6,Pearl);
        }
        else
        {
            Shell(Z*32,Z*39.5,7,7,Rubber,16,true);
            Rod(Z*30,Z*32,7,Rubber);
        }
    }

    void Station()
    {
        Box({0,0,-5},{660,380,10},Dark,7);
        Box({0,0,-1},{654,374,2},FPaint(.20f,.25f,.26f,.29f),6);
        for (int i=-3;i<=3;++i) Panel({90.*i,0,.05},X*.45,Y*184,Dark);
        for(double S:{-1.,1.})
        {
            Box({0,181*S,.3},{630,3,.6},Brass);
            Box({318*S,0,.3},{3,364,.6},Brass);
            Box({0,190*S,-5},{650,2,3},Alloy);
        }

        // Eight roller bays. The roller tops share z=52 with the barrel bases.
        for(int I=0;I<32;++I)
        {
            const double Pos=-279.+I*18.;
            Rod({Pos,86,44},{Pos,136,44},8,I%4==0 ? Edge : Alloy);
        }
        for(double S:{-1.,1.})
        {
            const double Pos=111.+S*27.;
            Box({0,Pos,43},{584,5,15},Paint,1);
            Box({0,Pos,51},{584,5,.95},Edge);
            Box({0,Pos,58},{586,2.5,2.5},Alloy);
            for(int i=-4;i<=4;++i)
            {
                const double A=i*72.;
                Box({A,Pos,46},{5,6,24},Dark);
                Rod({A,Pos+3*S,43},{A,Pos+4.5*S,43},2.2,Brass,8);
                if (i%2==0)
                {
                    Box({A,Pos,19},{8,8,38},Paint,1.2);
                    Box({A,Pos,3},{16,13,5},Dark,.8);
                }
            }
        }
        // Powder-coated gantry with a feed from the actual cistern outlet.
        Box({-32,-30,66},{52,56,132},Dark,4);
        Box({-32,-30,125},{61,64,14},Paint,4);
        Box({-32,-30,9},{61,64,15},Alloy,3);
        Box({-32,0,78},{39,6,73},Pearl,1.5);
        for(int I=0;I<5;++I) Box({-32,3.5,57.+5*I},{29,2,2},Rubber);
        Box({-32,4,101},{30,3,16},Dark,1);
        Rod({-91,-30,64},{-58,-30,64},8.,Alloy);
        Rod({-73,-30,64},{-68,-30,64},10.,Brass);

        // Short sealed output rack with two rows. Empty buffer to its left.
        for (int Side=0;Side<2;++Side)
        {
            const double C=Side ? 209. : 61.;
            const double Base=Side ? 16. : 8.;
            const double W=Side ? 169. : 100.;
            Box({C,-50,Base*.5},{W,137,Base},Dark,3);
            Box({C,-50,Base-1},{W-3,134,2},Alloy,2);
            for (double S:{-1.,1.})
            {
                Box({C,-50+65*S,Base+3},{W-5,3,7},Side ? Brass:Paint);
                Box({C+S*(W*.5-3),-50,Base+3},{3,126,7},Paint);
            }
        }
        for (const double YPos:{76.,146.})
        {
            Box({252,YPos,67},{11,10,134},Dark,1.5);
            Box({252,YPos,15},{17,15,24},Paint,1.5);
            Box({252,YPos,96},{13,12,16},Brass,1);
        }
        Box({252,111,134},{52,91,17},Paint,4);
        Box({252,111,144},{46,86,3},Edge,1);
        Rod({252,111,111},{252,111,126},12.,Alloy);
        Rod({252,111,100},{252,111,112},5.,Brass);
        Rod({-32,-30,132},{-32,-30,161},5.,Alloy);
        Rod({-37,-30,161},{257,-30,161},5.,Paint);
        Rod({252,-35,161},{252,116,161},5.,Paint);
        Rod({252,111,143},{252,111,161},5.,Alloy);
        for(double A:{-28.,12.,159.,239.}) Rod({A,-30,161},{A+6,-30,161},6.6,Brass);

        // Tower lamp with a black isolating rim.
        Rod({-32,-30,132},{-32,-30,184},3.,Dark);
        Rod({-32,-30,177},{-32,-30,183},10.,Rubber);
        Rod({-32,-30,199},{-32,-30,202},10.,Rubber);
    }

    void Submit(UProceduralMeshComponent* Mesh,UMaterialInterface* Material) const
    {
        Mesh->SetProcMeshSection(0,Data);
        Mesh->SetMaterial(0,Material);
    }
};
}

void FDreamStationView::Build(AActor* Owner,FVector Anchor)
{
    using namespace DreamStationKit;
    Release();
    if(!IsValid(Owner)) return;
    auto Material=[](const TCHAR* Name)
    {
        const FString Path=FString::Printf(TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/%s.%s"),Name,Name);
        return LoadObject<UMaterialInterface>(nullptr,*Path);
    };
    auto* Metal=Material(TEXT("M_Plant"));
    auto* Glass=Material(TEXT("M_Glass"));
    auto* Water=Material(TEXT("M_Liquid"));
    if(!Metal || !Glass || !Water)
    {
        UE_LOG(LogTemp,Error,TEXT("Missing Cistern materials for the station view"));
        return;
    }
    Origin=Anchor;
    const auto Part=[this,Owner](FVector Offset,int Priority=0,bool Shadow=true)
    {
        auto* M=NewObject<UProceduralMeshComponent>(Owner,NAME_None,RF_Transient|RF_DuplicateTransient);
        Parts.Add(M);
        M->SetAbsolute(true,true,true);
        M->SetWorldLocation(Origin+Offset);
        M->SetCastShadow(Shadow);
        M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        M->SetCanEverAffectNavigation(false);
        M->SetTranslucentSortPriority(Priority);
        M->RegisterComponent();
        return M;
    };

    const FVector Reservoir(-200,-30,0);
    auto* Wheel=Part(Reservoir+FVector(88,22,64));
    BuildCisternTank(Part(Reservoir),Part(Reservoir,5,false),Wheel,Metal,Glass);
    auto* TankWater=Part(Reservoir+Z*45,1,false);
    Liquid=TankWater;
    Sides=UMaterialInstanceDynamic::Create(Water,TankWater);
    Surface=UMaterialInstanceDynamic::Create(Water,TankWater);
    Surface->SetScalarParameterValue(TEXT("Kind"),1.f);
    DreamCistern::BuildTankLiquid(TankWater,Sides.Get(),Surface.Get());
    FStationGeometry Structure;
    Structure.Station();
    Structure.Submit(Part(FVector::ZeroVector),Metal);

    FStationGeometry Open,Sealed,Green,Red;
    Open.Drum(false);
    Sealed.Drum(true);
    for(int I=0;I<8;++I)
    {
        const int Row=I/4, Column=I%4;
        Belt[I]=Part({-252.+I*72.,111,52});
        Outputs[I]=Part({149.+Column*40.,-19.-Row*58.,16});
        Inputs[I]=Part({28.+Column*22.,-19.-Row*58.,8});
        Open.Submit(Belt[I].Get(),Metal);
        Open.Submit(Inputs[I].Get(),Metal);
        Sealed.Submit(Outputs[I].Get(),Metal);
        Inputs[I]->SetWorldScale3D(FVector(.72));
    }
    Green.Rod({-32,-30,183},{-32,-30,199},9.,FPaint(.055f,1.f,.27f,0));
    Red.Rod({-32,-30,183},{-32,-30,199},9.,FPaint(1.f,.035f,.014f,0));
    Running=Part(FVector::ZeroVector);
    Stopped=Part(FVector::ZeroVector);
    Green.Submit(Running.Get(),Metal);
    Red.Submit(Stopped.Get(),Metal);
    Update(0,0,0,0,false,0);
}

void FDreamStationView::Update(double FillFraction,uint32 BeltMask,uint32 EmptyCount,uint32 FullCount,bool bPowered,double Clock)
{
    if(!Liquid.IsValid()) return;
    Liquid->SetVisibility(FillFraction>0);
    Liquid->SetWorldScale3D(FVector(1,1,160.*FMath::Clamp(FillFraction,.0001,1.)));
    Sides->SetScalarParameterValue(TEXT("Clock"),float(Clock));
    Surface->SetScalarParameterValue(TEXT("Clock"),float(Clock));
    Running->SetVisibility(bPowered);
    Stopped->SetVisibility(!bPowered);
    if(BeltMask!=LastMask)
    {
        AdvanceAt=(LastMask!=0 && ((LastMask<<1)&255u)==(BeltMask&254u)) ? Clock : -1.;
        LastMask=BeltMask;
    }
    const double Shift=72.*FMath::Clamp(1.-(Clock-AdvanceAt)*4.,0.,1.);
    for(uint32 I=0;I<8;++I)
    {
        const bool bOn=(BeltMask&(1u<<I))!=0;
        Belt[I]->SetVisibility(bOn);
        if(bOn) Belt[I]->SetWorldLocation(Origin+FVector(-252.+I*72.-(I==0 ? Shift*.28 : Shift),111,52));
        Inputs[I]->SetVisibility(I<EmptyCount);
        Outputs[I]->SetVisibility(I<FullCount);
    }
}

void FDreamStationView::Release()
{
    for (auto Mesh:Parts)
        if (Mesh.IsValid()) Mesh->DestroyComponent();
    Parts.Reset();
    Liquid.Reset();
    Sides.Reset();
    Surface.Reset();
    LastMask=0;
    AdvanceAt=-1.;
}
